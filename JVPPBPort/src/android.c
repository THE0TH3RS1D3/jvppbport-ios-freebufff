// JVPPBPort: calls into the Android app's Java side
// (JVPPBPort/android/java/com/jvppbport/JVPPBActivity.java). Empty on other
// systems (iOS has its own bridge in JVPPBPort/ios/JVPPBPort-Bridging.m).
#ifndef __ANDROID__
#include "jvppbport.h"

void PortAndroidVibrate(int on)
{
    (void)on;
}

int PortAndroidPadVibrate(int on)
{
    (void)on;
    return 0;
}

void PortAndroidFinish(void)
{
}

int PortAndroidCutoutTop(void)
{
    return 0;
}

void PortAndroidRotate(int mode)
{
    (void)mode;
}

void PortAndroidShowSecond(int on)
{
    (void)on;
}

void PortAndroidSecondPicture(const uint32_t *pixels, int w, int h, const struct PortLcdMask *mask)
{
    (void)pixels, (void)w, (void)h, (void)mask;  // (JVPPBPORT_SECOND: only test shots)
}

void PortAndroidSecondTiming(void)
{
}

void PortAndroidSecondSurfaceSize(int *w, int *h)
{
    (void)w, (void)h;
}
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jni.h>
#include <android/native_window_jni.h>
#include <SDL3/SDL.h>
#include "jvppbport.h"

// The name the Java side gives its copy of the picked file (in the app's cache folder).
#define PICKED_NAME "/jvppbport-rom.gba"

// Calls a static method of the app's activity that takes nothing, or one
// boolean (arg >= 0), and returns nothing.
static void CallActivity(const char *method, int arg)
{
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    jobject activity = SDL_GetAndroidActivity();
    jclass cls;
    jmethodID id;

    if (!env || !activity)
        return;
    // The activity's own class: FindClass can't see the app's classes from this thread.
    cls = (*env)->GetObjectClass(env, activity);
    id = (*env)->GetStaticMethodID(env, cls, method, arg < 0 ? "()V" : "(Z)V");
    if (id && arg < 0)
        (*env)->CallStaticVoidMethod(env, cls, id);
    else if (id)
        (*env)->CallStaticVoidMethod(env, cls, id, (jboolean)(arg != 0));
    if ((*env)->ExceptionCheck(env))
    {
        (*env)->ExceptionClear(env);
        fprintf(stderr, "JVPPBPort: Java method %s failed\n", method);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, activity);
}

// The same for a method that takes an int.
static void CallActivityInt(const char *method, int arg)
{
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    jobject activity = SDL_GetAndroidActivity();
    jclass cls;
    jmethodID id;

    if (!env || !activity)
        return;
    cls = (*env)->GetObjectClass(env, activity);
    id = (*env)->GetStaticMethodID(env, cls, method, "(I)V");
    if (id)
        (*env)->CallStaticVoidMethod(env, cls, id, (jint)arg);
    if ((*env)->ExceptionCheck(env))
    {
        (*env)->ExceptionClear(env);
        fprintf(stderr, "JVPPBPort: Java method %s failed\n", method);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, activity);
}

// The camera cutout's height at the top of the screen, in pixels (0: none).
int PortAndroidCutoutTop(void)
{
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    jobject activity = SDL_GetAndroidActivity();
    jclass cls;
    jmethodID id;
    int top = 0;

    if (!env || !activity)
        return 0;
    cls = (*env)->GetObjectClass(env, activity);
    id = (*env)->GetStaticMethodID(env, cls, "cutoutTop", "()I");
    if (id)
        top = (*env)->CallStaticIntMethod(env, cls, id);
    if ((*env)->ExceptionCheck(env))
    {
        (*env)->ExceptionClear(env);
        top = 0;
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, activity);
    return top;
}

// Options -> ROTATION (view.c).
void PortAndroidRotate(int mode)
{
    CallActivityInt("rotate", mode);
}

// ---- The second screen ----
// The Java side (SecondScreen) owns the window; its surface comes here. The
// game's thread leaves each finished picture in sPicture, and a thread of its
// own blows it up to the surface's real pixels, so that the game never waits
// for the second screen. If that thread is late, pictures are skipped.
#define MAX_PICTURE (1 << 20)
static SDL_Mutex *sSecondLock;        // sPicture, sPictureW/H, sNew
static SDL_Mutex *sSurfaceLock;       // sSurface (held while drawing on it)
static SDL_Condition *sSecondWake;
static ANativeWindow *sSurface;
static uint32_t *sPicture;
static int sPictureW, sPictureH, sNew;
static struct PortLcdMask sPictureMask;  // the LCD filter for it
static volatile int sSurfaceW, sSurfaceH;
// For the timing log: pictures shown and the time they took (drawing, waiting
// for the surface, handing it over), changed pictures given, and those never
// shown because the next one came first.
static SDL_AtomicInt sBlowUps, sBlowUpUs, sLockUs, sPostUs, sGiven, sDropped;
static volatile int sNotShown;         // the last picture didn't make it to the surface

static int MicrosSince(Uint64 *start)
{
    Uint64 was = *start;

    *start = SDL_GetPerformanceCounter();
    return (int)((*start - was) * 1000000 / SDL_GetPerformanceFrequency());
}

static void DrawSecond(const uint32_t *picture, int w, int h, const struct PortLcdMask *mask)
{
    static uint32_t *ready;
    static int readySize;
    ANativeWindow_Buffer out;
    Uint64 start = SDL_GetPerformanceCounter();
    int y, masked = mask->on && mask->outW == sSurfaceW && mask->outH == sSurfaceH;

    // With the filter there's more to do: that's done here, before waiting
    // for the surface (the last picture is still being shown).
    if (masked)
    {
        if (readySize < mask->outW * mask->outH)
        {
            readySize = mask->outW * mask->outH;
            ready = SDL_realloc(ready, readySize * sizeof(*ready));
        }
        PortLcdBlowUp(ready, mask->outW, mask->outH, mask->outW, picture, w, h, mask, 1);
        SDL_AddAtomicInt(&sBlowUpUs, MicrosSince(&start));
    }

    if (ANativeWindow_lock(sSurface, &out, NULL) != 0)
    {
        sNotShown = 1;
        return;
    }
    SDL_AddAtomicInt(&sLockUs, MicrosSince(&start));
    if (masked && out.width == mask->outW && out.height == mask->outH)
        for (y = 0; y < out.height; y++)
            memcpy((uint32_t *)out.bits + (size_t)y * out.stride, ready + (size_t)y * out.width, out.width * 4);
    else
        PortLcdBlowUp(out.bits, out.width, out.height, out.stride, picture, w, h, mask, 1);
    SDL_AddAtomicInt(&sBlowUps, 1);
    SDL_AddAtomicInt(&sBlowUpUs, MicrosSince(&start));
    ANativeWindow_unlockAndPost(sSurface);
    SDL_AddAtomicInt(&sPostUs, MicrosSince(&start));
}

void PortAndroidSecondTiming(void)
{
    static const char *const duals[] = {"off", "split", "score"}, *const filters[] = {"off", "lcd", "gba", "sharp"};
    int n = SDL_SetAtomicInt(&sBlowUps, 0), us = SDL_SetAtomicInt(&sBlowUpUs, 0), lock = SDL_SetAtomicInt(&sLockUs, 0);
    int post = SDL_SetAtomicInt(&sPostUs, 0), given = SDL_SetAtomicInt(&sGiven, 0), dropped = SDL_SetAtomicInt(&sDropped, 0);
    double each = 1000.0 * (n > 0 ? n : 1);

    if (n > 0 || given > 0)
        fprintf(stderr, "JVPPBPort: second screen (%s, filter %s, there %s): %d new pictures, %d shown, %d dropped; ms each: "
                "wait %.2f, draw %.2f, post %.2f\n", duals[PortDualMode()], filters[PortLcdFilter()], filters[PortLcdSecondFilter()],
                given, n, dropped, lock / each, us / each, post / each);
}

static int SDLCALL SecondThread(void *unused)
{
    static struct PortLcdMask mask;
    uint32_t *mine = SDL_malloc(MAX_PICTURE * 4);
    int w, h;

    (void)unused;
    while (mine)
    {
        SDL_LockMutex(sSecondLock);
        while (!sNew)
            SDL_WaitCondition(sSecondWake, sSecondLock);
        sNew = 0;
        w = sPictureW;
        h = sPictureH;
        memcpy(mine, sPicture, (size_t)w * h * 4);
        if (mask.version != sPictureMask.version)
            mask = sPictureMask;
        SDL_UnlockMutex(sSecondLock);
        SDL_LockMutex(sSurfaceLock);
        if (sSurface && w > 0 && h > 0)
            DrawSecond(mine, w, h, &mask);
        SDL_UnlockMutex(sSurfaceLock);
    }
    return 0;
}

// Made on Android's main thread (nativeSecondArea comes before anything else).
static void StartSecond(void)
{
    SDL_Thread *thread;

    if (sSecondLock)
        return;
    sPicture = SDL_calloc(MAX_PICTURE, 4);
    sSurfaceLock = SDL_CreateMutex();
    sSecondWake = SDL_CreateCondition();
    sSecondLock = SDL_CreateMutex();
    thread = SDL_CreateThread(SecondThread, "second screen", NULL);
    SDL_DetachThread(thread);
}

// (A window's size without asking its surface each frame; not known yet: 0.)
void PortAndroidSecondSurfaceSize(int *w, int *h)
{
    if (sSurfaceW > 0 && sSurfaceH > 0)
    {
        *w = sSurfaceW;
        *h = sSurfaceH;
    }
}

void PortAndroidSecondPicture(const uint32_t *pixels, int w, int h, const struct PortLcdMask *mask)
{
    if (!sSecondLock || !sPicture || w <= 0 || h <= 0 || (int64_t)w * h > MAX_PICTURE)
        return;
    // (Only this thread writes sPicture.) The score panel stays the same for
    // many frames in a row: nothing to blow up and show again then.
    if (!sNotShown && w == sPictureW && h == sPictureH && mask->version == sPictureMask.version && memcmp(sPicture, pixels, (size_t)w * h * 4) == 0)
        return;
    SDL_LockMutex(sSecondLock);
    memcpy(sPicture, pixels, (size_t)w * h * 4);
    if (mask->version != sPictureMask.version)
        sPictureMask = *mask;
    sPictureW = w;
    sPictureH = h;
    sNotShown = 0;
    SDL_AddAtomicInt(&sGiven, 1);
    SDL_AddAtomicInt(&sDropped, sNew);
    sNew = 1;
    SDL_SignalCondition(sSecondWake);
    SDL_UnlockMutex(sSecondLock);
}

// Puts the game's window on the second screen, or takes it away.
void PortAndroidShowSecond(int on)
{
    CallActivity("showSecond", on != 0);
}

JNIEXPORT void JNICALL Java_com_jvppbport_JVPPBActivity_nativeSecondArea(JNIEnv *env, jclass cls, jint w, jint h,
                                                                         jfloat mainDpi, jfloat secondDpi,
                                                                         jint mainW, jint mainH, jstring model)
{
    const char *name = model ? (*env)->GetStringUTFChars(env, model, NULL) : NULL;

    (void)cls;
    if (w > 0)
        StartSecond();
    PortSecondArea(w, h, mainDpi, secondDpi, mainW, mainH, name);
    if (name)
        (*env)->ReleaseStringUTFChars(env, model, name);
}

JNIEXPORT void JNICALL Java_com_jvppbport_JVPPBActivity_nativeSecondSurface(JNIEnv *env, jclass cls, jobject surface)
{
    (void)cls;
    StartSecond();
    SDL_LockMutex(sSurfaceLock);
    if (sSurface)
        ANativeWindow_release(sSurface);
    sSurface = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
    if (sSurface)
    {
        ANativeWindow_setBuffersGeometry(sSurface, 0, 0, WINDOW_FORMAT_RGBX_8888);
        sSurfaceW = ANativeWindow_getWidth(sSurface);
        sSurfaceH = ANativeWindow_getHeight(sSurface);
    }
    SDL_UnlockMutex(sSurfaceLock);
    // The last picture again: menus don't send a new one each frame.
    SDL_LockMutex(sSecondLock);
    sNew = surface && sPictureW > 0;
    if (sNew)
        SDL_SignalCondition(sSecondWake);
    SDL_UnlockMutex(sSecondLock);
}

JNIEXPORT void JNICALL Java_com_jvppbport_JVPPBActivity_nativeSecondTouch(JNIEnv *env, jclass cls, jint what, jint id,
                                                                          jfloat x, jfloat y)
{
    (void)env, (void)cls;
    PortSecondFinger(what, id, x, y);
}

// ---- The log-in window (retrologin.c) ----
// Android's own text fields, for the player's keyboard and password manager.
// The answer comes on Android's thread and waits here for the game's.
static SDL_SpinLock sLogInLock;
static int sLogInResult;
static char sLogInText[2][PORT_LOGIN_TEXT];

void PortAndroidLogIn(const char *user, const char *message)
{
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    jobject activity = SDL_GetAndroidActivity();
    jclass cls;
    jmethodID id;

    SDL_LockSpinlock(&sLogInLock);
    sLogInResult = 0;
    SDL_UnlockSpinlock(&sLogInLock);
    if (!env || !activity)
        return;
    cls = (*env)->GetObjectClass(env, activity);
    id = (*env)->GetStaticMethodID(env, cls, "logIn", "([B[B)V");
    if (id)
    {
        const char *text[2] = {user, message};
        jbyteArray array[2];
        int i;

        for (i = 0; i < 2; i++)
        {
            array[i] = (*env)->NewByteArray(env, (jsize)strlen(text[i]));
            (*env)->SetByteArrayRegion(env, array[i], 0, (jsize)strlen(text[i]), (const jbyte *)text[i]);
        }
        (*env)->CallStaticVoidMethod(env, cls, id, array[0], array[1]);
        (*env)->DeleteLocalRef(env, array[0]);
        (*env)->DeleteLocalRef(env, array[1]);
    }
    if ((*env)->ExceptionCheck(env))
    {
        (*env)->ExceptionClear(env);
        fprintf(stderr, "JVPPBPort: Java method logIn failed\n");
        SDL_LockSpinlock(&sLogInLock);
        sLogInResult = 2;
        SDL_UnlockSpinlock(&sLogInLock);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, activity);
}

int PortAndroidLogInResult(char *user, char *password)
{
    int result;

    SDL_LockSpinlock(&sLogInLock);
    result = sLogInResult;
    sLogInResult = 0;
    if (result == 1)
    {
        memcpy(user, sLogInText[0], PORT_LOGIN_TEXT);
        memcpy(password, sLogInText[1], PORT_LOGIN_TEXT);
    }
    if (result)
        SDL_memset(sLogInText, 0, sizeof(sLogInText));
    SDL_UnlockSpinlock(&sLogInLock);
    return result;
}

// LOG IN was tapped, or (user NULL) the window was closed.
JNIEXPORT void JNICALL Java_com_jvppbport_JVPPBActivity_nativeLogIn(JNIEnv *env, jclass cls, jbyteArray user, jbyteArray password)
{
    jbyteArray array[2] = {user, password};
    int i;

    (void)cls;
    SDL_LockSpinlock(&sLogInLock);
    for (i = 0; user && i < 2; i++)
    {
        jsize n = (*env)->GetArrayLength(env, array[i]);

        if (n > PORT_LOGIN_TEXT - 1)
            n = PORT_LOGIN_TEXT - 1;
        (*env)->GetByteArrayRegion(env, array[i], 0, n, (jbyte *)sLogInText[i]);
        sLogInText[i][n] = '\0';
    }
    sLogInResult = user ? 1 : 2;
    SDL_UnlockSpinlock(&sLogInLock);
}

// Closes the app's screen (Back on the main menu): the activity's finish(),
// on Android's own thread.
void PortAndroidFinish(void)
{
    CallActivity("finishApp", -1);
}

// Opens Android's file picker. The Java side copies the chosen file into the
// app's cache folder and hands it over as if dropped on the window
// (SDL_EVENT_DROP_FILE), so the setup screen takes it like a dropped file.
void PortAndroidPickRom(void)
{
    CallActivity("pickRom", -1);
}

// Deletes the copy made by the file picker once the setup screen has read it.
void PortAndroidPickedFileDone(const char *path)
{
    size_t len = strlen(path);

    if (len > strlen(PICKED_NAME) && strcmp(path + len - strlen(PICKED_NAME), PICKED_NAME) == 0)
        remove(path);
}

// Test mode in the emulator: testenv.txt in the app's data folder holds
// JVPPBPORT_ settings, one NAME=value per line, read at the start (Android
// apps get no environment from adb). Delete the file after testing.
void PortAndroidTestEnv(void)
{
    char path[1024], line[1024];
    const char *dir = SDL_GetAndroidExternalStoragePath();
    FILE *f;

    if (!dir)
        return;
    snprintf(path, sizeof(path), "%s/testenv.txt", dir);
    if (!(f = fopen(path, "r")))
        return;
    while (fgets(line, sizeof(line), f))
    {
        char *eq = strchr(line, '=');

        line[strcspn(line, "\r\n")] = '\0';
        if (eq && strncmp(line, "JVPPBPORT_", 10) == 0)
        {
            *eq = '\0';
            setenv(line, eq + 1, 1);
            fprintf(stderr, "JVPPBPort: test setting %s=%s\n", line, eq + 1);
        }
    }
    fclose(f);
}

// The phone's vibration motor (the game's rumble, see PortRumble in
// pad.c): on until told off.
void PortAndroidVibrate(int on)
{
    CallActivity("rumble", on != 0);
}

// The connected controllers' vibration motors, as Android reaches them (for
// pads SDL can't rumble itself). Returns 1 if a controller has one.
int PortAndroidPadVibrate(int on)
{
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    jobject activity = SDL_GetAndroidActivity();
    jclass cls;
    jmethodID id;
    int done = 0;

    if (!env || !activity)
        return 0;
    cls = (*env)->GetObjectClass(env, activity);
    id = (*env)->GetStaticMethodID(env, cls, "rumblePads", "(Z)Z");
    if (id)
        done = (*env)->CallStaticBooleanMethod(env, cls, id, (jboolean)(on != 0));
    if ((*env)->ExceptionCheck(env))
    {
        (*env)->ExceptionClear(env);
        fprintf(stderr, "JVPPBPort: Java method rumblePads failed\n");
        done = 0;
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, activity);
    return done;
}
#endif
