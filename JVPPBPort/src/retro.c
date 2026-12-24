// JVPPBPort: RetroAchievements (https://retroachievements.org), casual mode.
//
// The achievements are RetroAchievements' own set for the GBA game, used as
// it is. Their library (JVPPBPort/rcheevos) reads the GBA's memory once per
// frame (retromem.c makes that memory) and decides what was earned; http.c
// sends what it wants sent. What's earned without a connection is kept on
// disk until the server has it (retrounsent.c).
//
// Off until the player logs in (Options -> TROPHIES; the window is in
// retrologin.c). Nothing is sent before that. The password is only used to
// log in and never kept; what's kept is the token RetroAchievements gives,
// in jvppbport.ini:
//   [RetroAchievements] User, Token, Enabled (0: turned off in Options)
// LOG OUT deletes it. The token and the password are never logged.
//
// What the achievements were made for is the GBA's game, so while they're on
// (PortRetroOn) the port's two changes to it are off: bonus stages are
// ORIGINAL (layouts.c) and FAST isn't offered (src/field_select.c). The
// player's own choices stay in jvppbport.ini and come back with them off. A
// game that was saved at FAST goes on at FAST, without achievements.
//
// The pop-ups' pictures come from the player's own ROM: the Pokémon an
// achievement names, or a ball (drawn here). No pictures are downloaded.
//
// Test: JVPPBPORT_RA_FAKE (http.c), JVPPBPORT_RA_TOAST=frame shows a pop-up.
#include "jvppbport_layout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "global.h"
#include "main.h"
#include "rc_client.h"
#include "rc_api_runtime.h"
#include "jvppbport.h"

#define GAME_MD5 "ba6d0fbff297b8937d3c8e7f2c25fa0f"  // the only ROM the port takes
#define RETRY_FRAMES (60 * 60)                      // offline: tries again every minute
#define SECTION "RetroAchievements"

enum { IDLE, WORKING, READY, OFFLINE, REFUSED };

static rc_client_t *sClient;
static int sState;
static int sRetry;
static int sAllowed;          // the program the player sees, not one of its hidden copies
static int sEnabled = -1;
static int sSuspended;        // a FAST game: no achievements for now
static int sSaidOffline;

// ---- Pop-ups ----

#define TOAST_FRAMES (60 * 5)
#define SLIDE_FRAMES 12
#define TOAST_W 236
#define TOAST_H 40
#define MAX_TOASTS 8

static struct Toast
{
    char title[64], text[160];
    int ball;  // the default picture
    uint32_t picture[PORT_DEX_PORTRAIT_W * PORT_DEX_PORTRAIT_H];
} sToasts[MAX_TOASTS];
static int sToastCount, sToastFrame;

// The port's font is ASCII: accents off, the rest dropped.
static void Plain(char *out, size_t size, const char *s)
{
    static const struct { const char *from; char to; } map[] = {
        {"é", 'e'}, {"É", 'E'}, {"è", 'e'}, {"ê", 'e'}, {"á", 'a'}, {"à", 'a'}, {"ö", 'o'}, {"ü", 'u'}, {"ñ", 'n'},
        {"’", '\''}, {"‘", '\''}, {"“", '"'}, {"”", '"'}, {"–", '-'}, {"—", '-'}, {"…", '.'}};
    size_t n = 0, i;

    while (*s && n + 1 < size)
    {
        if ((unsigned char)*s < 0x80)
        {
            out[n++] = *s < ' ' ? ' ' : *s;
            s++;
            continue;
        }
        for (i = 0; i < SDL_arraysize(map) && strncmp(s, map[i].from, strlen(map[i].from)) != 0; i++)
            ;
        if (i < SDL_arraysize(map))
        {
            out[n++] = map[i].to;
            s += strlen(map[i].from);
        }
        else
            for (s++; ((unsigned char)*s & 0xC0) == 0x80; s++)
                ;
    }
    out[n] = '\0';
}

static void Toast(const char *title, const char *text)
{
    struct Toast *t;
    const uint32_t *picture;
    char both[256];

    if (sToastCount == MAX_TOASTS)
        return;
    t = &sToasts[sToastCount++];
    if (sToastCount == 1)
        sToastFrame = 0;
    Plain(t->title, sizeof(t->title), title);
    Plain(t->text, sizeof(t->text), text);
    snprintf(both, sizeof(both), "%s %s", t->title, t->text);
    picture = PortMonPictureFor(both);
    t->ball = !picture;
    if (picture)
        memcpy(t->picture, picture, sizeof(t->picture));
}

static uint32_t *sCanvas;
static int sCanvasW, sCanvasH;

static void Fill(int x, int y, int w, int h, uint32_t c)
{
    int i, j;

    for (j = SDL_max(y, 0); j < SDL_min(y + h, sCanvasH); j++)
        for (i = SDL_max(x, 0); i < SDL_min(x + w, sCanvasW); i++)
            sCanvas[j * sCanvasW + i] = c;
}

static void Ball(int cx, int cy, int r)
{
    int x, y;

    for (y = -r; y <= r; y++)
        for (x = -r; x <= r; x++)
        {
            int d = x * x + y * y;

            if (d > r * r + r / 2)
                continue;
            Fill(cx + x, cy + y, 1, 1, d > (r - 1) * (r - 1) || (y >= -1 && y <= 1 && d > 12) || (d > 12 && d <= 24) ? 0xFF181818
                                       : y < 0 && d > 24 ? 0xFFE03838 : 0xFFF4F4F4);
        }
}

// As much of s as fits into w goes into out; returns the rest of s.
static const char *Line(char *out, size_t size, const char *s, int w)
{
    size_t n = 0, good = 0;

    while (s[n] && n + 1 < size)
    {
        out[n] = s[n];
        out[n + 1] = '\0';
        if (PortPlainTextWidth(out) > w)
            break;
        n++;
        if (!s[n] || s[n] == ' ')
            good = n;
    }
    if (!good)
        good = n;
    out[good] = '\0';
    s += good;
    while (*s == ' ')
        s++;
    return s;
}

static void DrawToast(void)
{
    struct Toast *t = &sToasts[0];
    const struct PortRect *view = PortViewRect();
    static int clear;  // lines kept free for the camera's cutout
    int x, y, w, i, j, slide = SLIDE_FRAMES;
    char line[64];
    const char *rest;

    if (sToastCount == 0)
        return;
    if (sToastFrame == 0)
        clear = PortCutoutLines();
    if (sToastFrame < SLIDE_FRAMES)
        slide = sToastFrame;
    else if (sToastFrame > TOAST_FRAMES - SLIDE_FRAMES)
        slide = TOAST_FRAMES - sToastFrame;
    w = SDL_min(TOAST_W, view->w - 8);
    x = view->x + (view->w - w) / 2;
    y = view->y + 4 + clear - (TOAST_H + 6 + clear) * (SLIDE_FRAMES - slide) / SLIDE_FRAMES;
    // (While it slides it must not show above the part of the table seen.)
    for (j = SDL_max(y, view->y); j < y + TOAST_H; j++)
        Fill(x, j, w, 1, j == y || j == y + TOAST_H - 1 ? 0xFFFFD800 : 0xFF202838);
    if (y >= view->y)
    {
        Fill(x, y, 1, TOAST_H, 0xFFFFD800);
        Fill(x + w - 1, y, 1, TOAST_H, 0xFFFFD800);
        if (t->ball)
            Ball(x + 4 + PORT_DEX_PORTRAIT_W / 2, y + TOAST_H / 2, 13);
        for (j = 0; j < PORT_DEX_PORTRAIT_H && !t->ball; j++)
            for (i = 0; i < PORT_DEX_PORTRAIT_W; i++)
                if (t->picture[j * PORT_DEX_PORTRAIT_W + i])
                    Fill(x + 4 + i, y + 4 + j, 1, 1, t->picture[j * PORT_DEX_PORTRAIT_W + i]);
        Line(line, sizeof(line), t->title, w - 64);
        PortDrawPlainText(sCanvas, sCanvasW, sCanvasH, x + 57, y + 5, line, 0xFFFFE08A);
        rest = Line(line, sizeof(line), t->text, w - 64);
        PortDrawPlainText(sCanvas, sCanvasW, sCanvasH, x + 57, y + 17, line, 0xFFFFFFFF);
        Line(line, sizeof(line), rest, w - 64);
        PortDrawPlainText(sCanvas, sCanvasW, sCanvasH, x + 57, y + 27, line, 0xFFFFFFFF);
    }
    if (++sToastFrame > TOAST_FRAMES)
    {
        sToastCount--;
        memmove(&sToasts[0], &sToasts[1], sToastCount * sizeof(sToasts[0]));
        sToastFrame = 0;
    }
}

void PortRetroDraw(uint32_t *canvas, int w, int h)
{
    sCanvas = canvas;
    sCanvasW = w;
    sCanvasH = h;
    PortRetroLoginDraw(canvas, w, h);
    DrawToast();
}

// ---- The library ----

const char *PortRetroLibrary(void)
{
    static char name[32];

    if (!name[0])
        rc_client_get_user_agent_clause(NULL, name, sizeof(name));
    return name;
}

struct Call
{
    rc_client_server_callback_t callback;
    void *data;
    unsigned award;  // the achievement it sends, 0: something else
};

static rc_api_server_response_t Response(int status, const char *body, size_t length)
{
    rc_api_server_response_t response;

    memset(&response, 0, sizeof(response));
    response.body = body;
    response.body_length = length;
    response.http_status_code = status == PORT_HTTP_NO_REPLY ? RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR
                              : status == PORT_HTTP_REFUSED ? RC_API_SERVER_RESPONSE_CLIENT_ERROR : status;
    return response;
}

// The answer to an earned achievement. Once the server has it (or says it
// never will), it needn't be kept on disk any more. Returns 1 if it has it.
static int AwardReplied(unsigned id, const rc_api_server_response_t *response)
{
    rc_api_award_achievement_response_t award;
    int status = response->http_status_code;
    int result = rc_api_process_award_achievement_server_response(&award, response);
    int has = result == RC_OK && award.response.succeeded;
    // (A busy server, a log-in that doesn't count any more, or a page from
    // something in between, like a hotel's Wi-Fi: not an answer about it.)
    int never = !has && award.response.error_message && (status == 200 || status == 404 || status == 422)
             && result != RC_INVALID_JSON && result != RC_INVALID_CREDENTIALS && result != RC_EXPIRED_TOKEN && result != RC_ACCESS_DENIED;

    if (has || never)
        PortUnsentRemove(PortSettingGet(SECTION, "User"), id);
    if (never)
        fprintf(stderr, "JVPPBPort: achievement %u not taken by the server (%d, %d)\n", id, status, result);
    rc_api_destroy_award_achievement_response(&award);
    return has;
}

static void Replied(int status, const char *body, size_t length, void *data)
{
    struct Call *call = data;
    rc_api_server_response_t response = Response(status, body, length);

    if (call->award)
        AwardReplied(call->award, &response);
    call->callback(&response, call->data);
    free(call);
}

static void RC_CCONV ServerCall(const rc_api_request_t *request, rc_client_server_callback_t callback, void *data, rc_client_t *client)
{
    struct Call *call = malloc(sizeof(*call));

    (void)client;
    call->callback = callback;
    call->data = data;
    call->award = 0;
    if (request->post_data && strstr(request->post_data, "r=awardachievement&"))
    {
        const char *id = strstr(request->post_data, "&a=");

        call->award = id ? (unsigned)strtoul(id + 3, NULL, 10) : 0;
        PortUnsentAdd(PortSettingGet(SECTION, "User"), call->award);
    }
    PortHttpSend(request->url, request->post_data, request->content_type, Replied, call);
}

static uint32_t RC_CCONV ReadMemory(uint32_t address, uint8_t *buffer, uint32_t count, rc_client_t *client)
{
    (void)client;
    return PortRetroMemRead(address, buffer, count);
}

static void RC_CCONV Event(const rc_client_event_t *event, rc_client_t *client)
{
    char text[200];
    rc_client_user_game_summary_t summary;

    switch (event->type)
    {
    case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
        snprintf(text, sizeof(text), "%s (%u)", event->achievement->description, (unsigned)event->achievement->points);
        Toast(event->achievement->title, text);
        fprintf(stderr, "JVPPBPort: achievement %u earned\n", (unsigned)event->achievement->id);
        break;
    case RC_CLIENT_EVENT_GAME_COMPLETED:
        rc_client_get_user_game_summary(client, &summary);
        snprintf(text, sizeof(text), "All %u achievements earned!", (unsigned)summary.num_core_achievements);
        Toast("Congratulations!", text);
        break;
    case RC_CLIENT_EVENT_DISCONNECTED:
        Toast("RetroAchievements", "No connection. What you earn is sent once it's back.");
        break;
    case RC_CLIENT_EVENT_RECONNECTED:
        Toast("RetroAchievements", "Connected again, everything sent.");
        break;
    case RC_CLIENT_EVENT_SERVER_ERROR:
        Toast("RetroAchievements", event->server_error->error_message ? event->server_error->error_message : "Server error");
        fprintf(stderr, "JVPPBPort: RetroAchievements server error (%s)\n", event->server_error->api ? event->server_error->api : "?");
        break;
    }
}

static void CloseClient(void)
{
    if (sClient)
    {
        PortHttpForget();  // (nothing may call back into it after this)
        rc_client_destroy(sClient);
    }
    sClient = NULL;
    sState = IDLE;
}

static void OpenClient(void)
{
    CloseClient();
    sClient = rc_client_create(ReadMemory, ServerCall);
    rc_client_set_hardcore_enabled(sClient, 0);  // casual mode only, as agreed for ports
    rc_client_set_event_handler(sClient, Event);
    sState = WORKING;
}

// Not reached, or an answer that isn't about the player: tried again later.
static void Failed(int result, const char *message)
{
    const char *why = message && message[0] ? message : "no connection";

    fprintf(stderr, "JVPPBPort: RetroAchievements: %s (%d)\n", rc_error_str(result), result);
    sState = OFFLINE;
    sRetry = RETRY_FRAMES;
    if (!sSaidOffline)
        Toast("RetroAchievements is off", why);
    sSaidOffline = 1;
}

static void RC_CCONV GameLoaded(int result, const char *message, rc_client_t *client, void *data)
{
    rc_client_user_game_summary_t summary;
    const rc_client_user_t *user = rc_client_get_user_info(client);
    char title[80], text[120];

    (void)data;
    if (result != RC_OK)
    {
        Failed(result, message);
        return;
    }
    sState = READY;
    sSaidOffline = 0;
    rc_client_get_user_game_summary(client, &summary);
    snprintf(title, sizeof(title), "Hello, %s!", user ? user->display_name : "player");
    snprintf(text, sizeof(text), "%u of %u achievements earned. Casual mode.", (unsigned)summary.num_unlocked_achievements,
             (unsigned)summary.num_core_achievements);
    Toast(title, text);
    fprintf(stderr, "JVPPBPort: RetroAchievements ready, %u achievements\n", (unsigned)summary.num_core_achievements);
}

static void LoadGame(void)
{
    PortRetroMemUpdate();
    rc_client_begin_load_game(sClient, GAME_MD5, GameLoaded, NULL);
}

// What was earned without a connection and is still on disk goes first, one
// after the other, so that it counts as earned when the game is loaded.
static int sUnsentAt, sUnsentSent;

static void SendUnsent(void);

static void UnsentReplied(int status, const char *body, size_t length, void *data)
{
    rc_api_server_response_t response = Response(status, body, length);
    const char *user = PortSettingGet(SECTION, "User");
    unsigned id = (unsigned)(uintptr_t)data, ago;

    if (AwardReplied(id, &response))
    {
        sUnsentSent++;
        fprintf(stderr, "JVPPBPort: achievement %u sent, earned earlier\n", id);
    }
    if (status == PORT_HTTP_NO_REPLY)
        sUnsentAt = 1 << 20;  // the others wait as well
    else if (PortUnsentGet(user, sUnsentAt, &ago) == id)
        sUnsentAt++;          // stays on disk
    SendUnsent();
}

static void SendUnsent(void)
{
    rc_api_award_achievement_request_t params;
    rc_api_request_t request;
    char text[64];

    memset(&params, 0, sizeof(params));
    params.username = PortSettingGet(SECTION, "User");
    params.api_token = PortSettingGet(SECTION, "Token");
    params.achievement_id = PortUnsentGet(params.username, sUnsentAt, &params.seconds_since_unlock);
    params.game_hash = GAME_MD5;
    if (params.achievement_id && rc_api_init_award_achievement_request(&request, &params) == RC_OK)
    {
        PortHttpSend(request.url, request.post_data, request.content_type, UnsentReplied, (void *)(uintptr_t)params.achievement_id);
        rc_api_destroy_request(&request);
        return;
    }
    if (sUnsentSent)
    {
        snprintf(text, sizeof(text), "%d earned without a connection, sent now.", sUnsentSent);
        Toast("RetroAchievements", text);
    }
    LoadGame();
}

static void LoggedIn(void)
{
    sUnsentAt = sUnsentSent = 0;
    SendUnsent();
}

static void ForgetToken(void)
{
    PortSettingsClearSection(SECTION);
    PortSettingsSave();
    sEnabled = -1;
}

static void RC_CCONV TokenLogin(int result, const char *message, rc_client_t *client, void *data)
{
    (void)client, (void)data;
    if (result == RC_OK)
        LoggedIn();
    else if (result == RC_INVALID_CREDENTIALS || result == RC_EXPIRED_TOKEN || result == RC_ACCESS_DENIED)
    {
        // The token doesn't count any more (a new password, for example).
        ForgetToken();
        sState = REFUSED;
        Toast("RetroAchievements", "Please log in again: Options, TROPHIES.");
        fprintf(stderr, "JVPPBPort: RetroAchievements wants a new log-in (%d)\n", result);
    }
    else
        Failed(result, message);
}

static void RC_CCONV PasswordLogin(int result, const char *message, rc_client_t *client, void *data)
{
    const rc_client_user_t *user = rc_client_get_user_info(client);

    (void)data;
    if (result != RC_OK || !user)
    {
        fprintf(stderr, "JVPPBPort: RetroAchievements log-in failed (%d)\n", result);
        sState = IDLE;
        PortRetroLoginDone(message && message[0] ? message : "No connection.");
        return;
    }
    PortSettingSet(SECTION, "User", user->username);
    PortSettingSet(SECTION, "Token", user->token);
    PortSettingSet(SECTION, "Enabled", "1");
    PortSettingsSave();
    sEnabled = -1;
    PortRetroLoginDone(NULL);
    LoggedIn();
}

// The log-in window's LOG IN.
void PortRetroLogIn(const char *user, const char *password)
{
    OpenClient();
    rc_client_begin_login_with_password(sClient, user, password, PasswordLogin, NULL);
}

// ---- On and off ----

static int HasToken(void)
{
    return PortSettingGet(SECTION, "User") && PortSettingGet(SECTION, "Token");
}

int PortRetroOn(void)
{
    if (sEnabled < 0)
        sEnabled = sAllowed && gPortStaticView && HasToken() && PortSettingGetInt(SECTION, "Enabled", 1);
    return sEnabled;
}

static void Connect(void)
{
    OpenClient();
    rc_client_begin_login_with_token(sClient, PortSettingGet(SECTION, "User"), PortSettingGet(SECTION, "Token"), TokenLogin, NULL);
}

// At the start of the program (not of its hidden copies, gamedata.c).
void PortRetroStart(void)
{
    sAllowed = 1;
    sEnabled = -1;
    if (PortRetroOn())
        Connect();
}

// The game starts over (its soft reset), as if the GBA was switched on.
void PortRetroReset(void)
{
    if (sClient && sState == READY)
        rc_client_reset(sClient);
}

// Once per frame, after the game's work for that frame.
void PortRetroFrame(void)
{
    static int toastAt = -1;
    int fast;

    if (!sAllowed)
        return;
    if (toastAt < 0)
        toastAt = getenv("JVPPBPORT_RA_TOAST") ? atoi(getenv("JVPPBPORT_RA_TOAST")) : 0;
    if (toastAt && (int)PortCurrentFrame() == toastAt)
        Toast("A Test Achievement (100%)", "Catch Pikachu without losing a ball & reach 1,000,000 points. [25]");
    if (!sClient && !PortRetroOn())
        return;
    PortHttpPump();
    if (PortRetroOn() && sState == OFFLINE && --sRetry <= 0)
        Connect();
    if (!sClient || sState != READY)
        return;
    // A game saved at FAST before they were turned on.
    fast = gMain.mainState == STATE_GAME_MAIN && gCurrentPinballGame && gCurrentPinballGame->ballSpeed == BALL_SPEED_FAST;
    if (fast != sSuspended)
    {
        sSuspended = fast;
        if (fast)
            Toast("No achievements in this game", "It was started with the FAST ball speed.");
        else
            rc_client_reset(sClient);
    }
    if (sSuspended)
    {
        rc_client_idle(sClient);
        return;
    }
    PortRetroMemUpdate();
    rc_client_do_frame(sClient);
}

// ---- Options: the TROPHIES page's box (screenmenu.c) ----

enum { ROW_STATUS, ROW_ON, ROW_LOG_OUT, ROWS };

int PortRetroRows(void)
{
    return HasToken() ? ROWS : 2;  // (NOT LOGGED IN, LOG IN)
}

const char *PortRetroNote(void)
{
    return "TURNS OFF FAST BALL AND FULL BONUS STAGES";
}

const char *PortRetroRowLabel(int i)
{
    static char status[64];
    rc_client_user_game_summary_t summary;

    if (!HasToken())
        return i == 0 ? "NOT LOGGED IN" : "LOG IN";
    if (i == ROW_ON)
        return "ACHIEVEMENTS";
    if (i == ROW_LOG_OUT)
        return "LOG OUT";
    if (PortRetroOn() && sState == READY)
    {
        rc_client_get_user_game_summary(sClient, &summary);
        snprintf(status, sizeof(status), "%.20s - %u OF %u EARNED", PortSettingGet(SECTION, "User"),
                 (unsigned)summary.num_unlocked_achievements, (unsigned)summary.num_core_achievements);
    }
    else
        snprintf(status, sizeof(status), "%.20s - %s", PortSettingGet(SECTION, "User"),
                 !PortRetroOn() ? "OFF" : sState == OFFLINE ? "NO CONNECTION" : "CONNECTING...");
    return status;
}

const char *PortRetroRowValue(int i)
{
    return HasToken() && i == ROW_ON ? PortRetroOn() ? "ON" : "OFF" : NULL;
}

int PortRetroRowChange(int i, int dir)
{
    if (!HasToken())
    {
        if (dir != 0 || i == 0)
            return 0;
        PortRetroLoginStart();
        return 1;
    }
    if (i == ROW_ON)
    {
        PortSettingSet(SECTION, "Enabled", PortRetroOn() ? "0" : "1");
        PortSettingsSave();
        sEnabled = -1;
        sSaidOffline = 0;
        if (PortRetroOn())
            Connect();
        else
            CloseClient();
        return 1;
    }
    if (i == ROW_LOG_OUT && dir == 0)
    {
        ForgetToken();
        CloseClient();
        return 1;
    }
    return 0;
}
