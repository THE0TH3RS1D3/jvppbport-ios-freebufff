// JVPPBPort: the only place the port talks to the internet, and only to
// RetroAchievements, and only once the player has logged in (retro.c).
//
// Requests are sent one after the other by a thread of their own, with what
// the system has: WinHTTP on Windows, Java's HttpsURLConnection on Android
// (JVPPBActivity.http), libcurl on Linux if it's installed. The reply is
// handed over on the game's thread, between two frames (PortHttpPump).
//
// Safety: only https:// and only the one address below; the system checks
// the server's certificate, and nothing here can turn that off; redirects
// aren't followed. Requests hold the password (log-in) or the token, so they
// are wiped from memory once sent and never written to the log.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "jvppbport.h"
#include "version.h"

#define ONLY_HOST "https://retroachievements.org/"
#define TIMEOUT_SECONDS 30
#define MAX_REPLY (8 << 20)

struct Request
{
    char *url, *post, *type;
    PortHttpDone done;
    void *data;
    int status;  // the server's (200...), or PORT_HTTP_*
    char *body;
    size_t length;
    struct Request *next;
};

static SDL_Mutex *sLock;
static SDL_Condition *sWake;
static struct Request *sTodo, *sReady;  // oldest first
static struct Request *sSending;
static int sPending;

static void Append(struct Request **list, struct Request *r)
{
    while (*list)
        list = &(*list)->next;
    r->next = NULL;
    *list = r;
}

static void Wipe(char *s)
{
    volatile char *p = s;

    while (p && *p)
        *p++ = 0;
}

static int Grow(struct Request *r, const void *data, size_t size)
{
    char *bigger;

    if (r->length + size > MAX_REPLY || !(bigger = realloc(r->body, r->length + size + 1)))
        return 0;
    memcpy(bigger + r->length, data, size);
    r->body = bigger;
    r->length += size;
    bigger[r->length] = '\0';
    return 1;
}

// "JVPPBPort/0.5.0 (Windows 11) rcheevos/12.5.0", as RetroAchievements asks.
static const char *UserAgent(void);
#define AGENT_FORMAT "JVPPBPort/" PORT_VERSION " (%s) %s"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>

static const char *SystemName(void)
{
    static char name[32];
    LONG (WINAPI *version)(OSVERSIONINFOW *) = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW v = {sizeof(v)};

    if (!version || version(&v) != 0)
        return "Windows";
    if (v.dwMajorVersion == 10)
        return v.dwBuildNumber >= 22000 ? "Windows 11" : "Windows 10";
    snprintf(name, sizeof(name), "Windows %lu.%lu", v.dwMajorVersion, v.dwMinorVersion);
    return name;
}

static void Wide(wchar_t *out, int size, const char *s)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, size))
        out[0] = 0;
}

static void Send(struct Request *r)
{
    wchar_t agent[128], path[2048], header[160];
    char text[160];
    char piece[4096];
    HINTERNET session, connection = NULL, request = NULL;
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER, status = 0, size = sizeof(status), got, length = (DWORD)strlen(r->post);

    r->status = PORT_HTTP_NO_REPLY;
    Wide(agent, 128, UserAgent());
    Wide(path, 2048, r->url + strlen(ONLY_HOST) - 1);
    snprintf(text, sizeof(text), "Content-Type: %s", r->type);
    Wide(header, 160, text);
    session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)  // (before Windows 8.1)
        session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session)
    {
        WinHttpSetTimeouts(session, TIMEOUT_SECONDS * 1000, TIMEOUT_SECONDS * 1000, TIMEOUT_SECONDS * 1000, TIMEOUT_SECONDS * 1000);
        connection = WinHttpConnect(session, L"retroachievements.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
    }
    if (connection)
        request = WinHttpOpenRequest(connection, length ? L"POST" : L"GET", path, NULL, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (request)
        WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof(never));
    if (request
        && WinHttpSendRequest(request, length ? header : WINHTTP_NO_ADDITIONAL_HEADERS, (DWORD)-1, length ? r->post : NULL,
                              length, length, 0)
        && WinHttpReceiveResponse(request, NULL)
        && WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                               &status, &size, WINHTTP_NO_HEADER_INDEX))
    {
        int ok = 1;

        for (;;)
        {
            if (!WinHttpReadData(request, piece, sizeof(piece), &got))
                ok = 0;
            else if (got > 0)
            {
                if (Grow(r, piece, got))
                    continue;
                ok = 0;
            }
            break;
        }
        if (ok)
            r->status = (int)status;
    }
    if (r->status == PORT_HTTP_NO_REPLY)
        fprintf(stderr, "JVPPBPort: no reply from RetroAchievements (Windows error %lu)\n", GetLastError());
    if (request)
        WinHttpCloseHandle(request);
    if (connection)
        WinHttpCloseHandle(connection);
    if (session)
        WinHttpCloseHandle(session);
}

#elif defined(__ANDROID__)
#include <jni.h>
#include <sys/system_properties.h>

static const char *SystemName(void)
{
    static char name[PROP_VALUE_MAX + 16];
    char version[PROP_VALUE_MAX] = "";

    __system_property_get("ro.build.version.release", version);
    snprintf(name, sizeof(name), "Android %s", version);
    return name;
}

static jbyteArray Bytes(JNIEnv *env, const char *s)
{
    jsize n = (jsize)strlen(s);
    jbyteArray a = (*env)->NewByteArray(env, n);

    if (a)
        (*env)->SetByteArrayRegion(env, a, 0, n, (const jbyte *)s);
    return a;
}

static void Send(struct Request *r)
{
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    jobject activity = env ? SDL_GetAndroidActivity() : NULL;
    jclass cls;
    jmethodID id;
    jbyteArray reply = NULL;

    r->status = PORT_HTTP_NO_REPLY;
    if (!activity || (*env)->PushLocalFrame(env, 16) != 0)
        return;
    cls = (*env)->GetObjectClass(env, activity);
    id = (*env)->GetStaticMethodID(env, cls, "http", "(Ljava/lang/String;[BLjava/lang/String;Ljava/lang/String;I)[B");
    if (id)
        reply = (*env)->CallStaticObjectMethod(env, cls, id, (*env)->NewStringUTF(env, r->url), Bytes(env, r->post),
                                               (*env)->NewStringUTF(env, r->type), (*env)->NewStringUTF(env, UserAgent()),
                                               (jint)(TIMEOUT_SECONDS * 1000));
    if ((*env)->ExceptionCheck(env))
        (*env)->ExceptionClear(env);
    else if (reply)
    {
        // Two bytes of status, then the body.
        jsize n = (*env)->GetArrayLength(env, reply);
        jbyte *b = (*env)->GetByteArrayElements(env, reply, NULL);

        if (b && n >= 2 && Grow(r, b + 2, n - 2))
            r->status = (b[0] & 0xFF) << 8 | (b[1] & 0xFF);
        if (b)
            (*env)->ReleaseByteArrayElements(env, reply, b, JNI_ABORT);
    }
    (*env)->PopLocalFrame(env, NULL);
    (*env)->DeleteLocalRef(env, activity);
    if (r->status == PORT_HTTP_NO_REPLY)
        fprintf(stderr, "JVPPBPort: no reply from RetroAchievements\n");
}

#elif defined(JVPPBPORT_IOS)

static const char *SystemName(void)
{
    return "iOS";
}

// The request runs through Foundation's NSURLSession in
// JVPPBPort-Bridging.m (the app's UIKit side); the reply is copied here.
static void Send(struct Request *r)
{
    int status = 0;
    char *body = NULL;
    size_t length = 0;

    r->status = PORT_HTTP_NO_REPLY;
    if (PortIosHttpRequest(r->url, r->post, r->type, UserAgent(), TIMEOUT_SECONDS * 1000, &status, &body, &length))
    {
        if (Grow(r, body, length))
            r->status = status;
    }
    free(body);
    if (r->status == PORT_HTTP_NO_REPLY)
        fprintf(stderr, "JVPPBPort: no reply from RetroAchievements\n");
}

#else

static const char *SystemName(void)
{
    return "Linux";
}

static size_t CurlWrite(char *data, size_t size, size_t count, void *r)
{
    return Grow(r, data, size * count) ? size * count : 0;
}

// libcurl is looked up while running, so it isn't needed to build or play.
// (The numbers are curl/curl.h's, which never change.)
static void Send(struct Request *r)
{
    enum { OPT_WRITEDATA = 10001, OPT_URL = 10002, OPT_POSTFIELDS = 10015, OPT_USERAGENT = 10018, OPT_HTTPHEADER = 10023,
           OPT_WRITEFUNCTION = 20011, OPT_TIMEOUT = 13, OPT_NOSIGNAL = 99, OPT_PROTOCOLS_STR = 10318, INFO_STATUS = 0x200002 };
    static SDL_SharedObject *lib;
    static void *(*init)(void);
    static int (*setopt)(void *, int, ...), (*perform)(void *), (*getinfo)(void *, int, ...);
    static void (*cleanup)(void *), (*freeList)(void *);
    static void *(*append)(void *, const char *);
    char header[160];
    void *curl, *headers;
    long status = 0;
    int error;

    r->status = PORT_HTTP_NO_REPLY;
    if (!lib)
    {
        if (!(lib = SDL_LoadObject("libcurl.so.4")))
        {
            fprintf(stderr, "JVPPBPort: RetroAchievements needs libcurl (libcurl.so.4)\n");
            return;
        }
        init = (void *(*)(void))SDL_LoadFunction(lib, "curl_easy_init");
        setopt = (int (*)(void *, int, ...))SDL_LoadFunction(lib, "curl_easy_setopt");
        perform = (int (*)(void *))SDL_LoadFunction(lib, "curl_easy_perform");
        getinfo = (int (*)(void *, int, ...))SDL_LoadFunction(lib, "curl_easy_getinfo");
        cleanup = (void (*)(void *))SDL_LoadFunction(lib, "curl_easy_cleanup");
        append = (void *(*)(void *, const char *))SDL_LoadFunction(lib, "curl_slist_append");
        freeList = (void (*)(void *))SDL_LoadFunction(lib, "curl_slist_free_all");
    }
    if (!init || !setopt || !perform || !getinfo || !cleanup || !append || !freeList || !(curl = init()))
        return;
    snprintf(header, sizeof(header), "Content-Type: %s", r->type);
    headers = append(NULL, header);
    setopt(curl, OPT_URL, r->url);
    setopt(curl, OPT_PROTOCOLS_STR, "https");
    setopt(curl, OPT_USERAGENT, UserAgent());
    setopt(curl, OPT_TIMEOUT, (long)TIMEOUT_SECONDS);
    setopt(curl, OPT_NOSIGNAL, 1L);
    setopt(curl, OPT_WRITEFUNCTION, CurlWrite);
    setopt(curl, OPT_WRITEDATA, r);
    if (r->post[0])
    {
        setopt(curl, OPT_HTTPHEADER, headers);
        setopt(curl, OPT_POSTFIELDS, r->post);
    }
    error = perform(curl);
    if (error == 0 && getinfo(curl, INFO_STATUS, &status) == 0)
        r->status = (int)status;
    else
        fprintf(stderr, "JVPPBPort: no reply from RetroAchievements (curl error %d)\n", error);
    cleanup(curl);
    freeList(headers);
}
#endif

static const char *UserAgent(void)
{
    static char agent[128];

    if (!agent[0])
        snprintf(agent, sizeof(agent), AGENT_FORMAT, SystemName(), PortRetroLibrary());
    return agent;
}

// Test: JVPPBPORT_RA_FAKE=folder answers from files there instead of the
// internet: login2.json for a request with r=login2, and so on.
static int FakeReply(struct Request *r, const char *folder)
{
    char path[1100], name[32] = "";
    const char *p = strstr(r->post, "r=");
    size_t size;
    void *data;

    if (p)
        snprintf(name, sizeof(name), "%.*s", (int)strcspn(p + 2, "&"), p + 2);
    snprintf(path, sizeof(path), "%s/%s.json", folder, name);
    data = SDL_LoadFile(path, &size);
    p = strstr(r->post, "&a=");  // (what comes after the user and the token)
    fprintf(stderr, "test: %s request%s%s, %s\n", name, p ? " " : "", p ? p : "", data ? "answered" : "no answer");
    r->status = data && Grow(r, data, size) ? 200 : PORT_HTTP_NO_REPLY;
    SDL_free(data);
    return 1;
}

static int SDLCALL Worker(void *unused)
{
    const char *fake = getenv("JVPPBPORT_RA_FAKE");

    (void)unused;
    for (;;)
    {
        struct Request *r;

        SDL_LockMutex(sLock);
        while (!sTodo)
            SDL_WaitCondition(sWake, sLock);
        r = sTodo;
        sTodo = r->next;
        sSending = r;
        SDL_UnlockMutex(sLock);

        if (fake)
            FakeReply(r, fake);
        else if (strncmp(r->url, ONLY_HOST, strlen(ONLY_HOST)) == 0)
            Send(r);
        else
            r->status = PORT_HTTP_REFUSED;
        Wipe(r->post);
        Wipe(r->url);

        SDL_LockMutex(sLock);
        sSending = NULL;
        Append(&sReady, r);
        SDL_UnlockMutex(sLock);
    }
    return 0;
}

static char *Copy(const char *s)
{
    return SDL_strdup(s ? s : "");
}

void PortHttpSend(const char *url, const char *post, const char *type, PortHttpDone done, void *data)
{
    struct Request *r = calloc(1, sizeof(*r));

    if (!r)
        return;
    if (!sLock)
    {
        sWake = SDL_CreateCondition();
        sLock = SDL_CreateMutex();
        SDL_DetachThread(SDL_CreateThread(Worker, "retroachievements", NULL));
    }
    r->url = Copy(url);
    r->post = Copy(post);
    r->type = Copy(type ? type : "application/x-www-form-urlencoded");
    r->done = done;
    r->data = data;
    SDL_LockMutex(sLock);
    sPending++;
    Append(&sTodo, r);
    SDL_SignalCondition(sWake);
    SDL_UnlockMutex(sLock);
}

// Once per frame on the game's thread: replies that came.
void PortHttpPump(void)
{
    while (sPending > 0)
    {
        struct Request *r;

        SDL_LockMutex(sLock);
        r = sReady;
        if (r)
            sReady = r->next;
        SDL_UnlockMutex(sLock);
        if (!r)
            return;
        sPending--;
        if (r->done)
            r->done(r->status, r->body ? r->body : "", r->length, r->data);
        Wipe(r->body);  // (a log-in's reply holds the token)
        free(r->body);
        SDL_free(r->url);
        SDL_free(r->post);
        SDL_free(r->type);
        free(r);
    }
}

// Nobody waits for the replies any more (the requests are still sent).
void PortHttpForget(void)
{
    struct Request *r;

    if (!sLock)
        return;
    SDL_LockMutex(sLock);
    for (r = sTodo; r; r = r->next)
        r->done = NULL;
    for (r = sReady; r; r = r->next)
        r->done = NULL;
    if (sSending)
        sSending->done = NULL;
    SDL_UnlockMutex(sLock);
}

// The program is closing: waits a moment for requests still on their way
// (an achievement just earned).
void PortHttpFinish(int milliseconds)
{
    while (sPending > 0 && milliseconds > 0)
    {
        PortHttpPump();
        SDL_Delay(10);
        milliseconds -= 10;
    }
}
