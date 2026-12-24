// JVPPBPort: the PC side. Opens the window, passes keyboard and mouse to
// input.c, and runs the game's frame loop at the GBA's speed. Also the
// Android and iOS window, lifecycle and frame loop (touch.c is the screen's
// cabinet and on-screen controls).
//
// The game's own loop (AgbMain in src/main.c) never returns. Once per frame it
// calls VBlankIntrWait(), which on the GBA sleeps until the screen finishes
// drawing. Here that call draws the frame scanline by scanline, shows it,
// reads input, waits out the rest of the frame time, and then runs the game's
// VBlank interrupt handler, just like the hardware would.
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>  // main() becomes SDL's entry point where needed (Windows, Android)
#ifdef __ANDROID__
#include <unistd.h>
#endif
#include "global.h"
#include "main.h"
#include "constants/fields.h"
#include "jvppbport.h"
#include "version.h"

#define GBA_FPS 59.7275

#define IO16(off) (*(u16 *)&gPortIo[off])

static SDL_Window *sWindow;
static SDL_Renderer *sRenderer;
static SDL_Texture *sTexture;
static int sTexW, sTexH;  // its size
static uint32_t sFrame[PORT_MENU_MAX_H * PORT_MENU_MAX_W];  // the canvas (see PortCanvasWidth)
static Uint64 sNextFrameTime;
static jmp_buf sResetJump;
static u32 sFrameCount;
static Uint64 sTimeLast;  // when the last part of the frame ended (TimeMark)
static int sHiddenWindow;  // a hidden copy drawing the table pictures (gamedata.c)

// Test mode, for checking the port without a person at the keyboard:
//   JVPPBPORT_SHOTS=60,300,900   save shot_<frame>.bmp in the data folder (system.c) at those frames
//   JVPPBPORT_EXIT=900           quit after that frame
//   JVPPBPORT_SNAPSHOT=4650      take an F12 bug snapshot at those frames
//   JVPPBPORT_FULLSCREEN=300,900 switch fullscreen at those frames, as F11 does
//   JVPPBPORT_PRESS, JVPPBPORT_HOLD_EVERY, JVPPBPORT_MOUSE: buttons, keys and
//                                     mouse at given frames, see input.c
//   JVPPBPORT_TEST_FIELD=3            the next game started plays this field instead
//                                     (0 Ruby, 1 Sapphire, 2 Dusclops, 3 Kecleon,
//                                     4 Kyogre, 5 Groudon, 6 Rayquaza, 7 Spheal)
//   JVPPBPORT_SAVE=path               use this save file instead of the real one
//   JVPPBPORT_TEST_EVO=4200            force evolution mode during a game (see testhooks.c)
//   JVPPBPORT_TIMING=1                log where each frame's time goes (TimeMark)
//   JVPPBPORT_FRAMEHASH=file          checksums of every picture shown (WriteFrameHash)
//   JVPPBPORT_FAST=1                  don't wait between frames (runs as fast as it can)
// Add SDL_VIDEODRIVER=offscreen to run without opening a window.
static const char *sShots;
static u32 sExitFrame;
static int sTestField = -1;
static bool8 sFast;

// The window's size and place are kept in jvppbport.ini ([Window], see
// settings.c) when the game closes or switches fullscreen, and restored next
// time if that place is still on a screen (else a default window is used).
// Normal size and place are remembered while maximized or fullscreen, so
// leaving those goes back to them.
static SDL_Rect sNormalRect;  // the window when neither maximized nor fullscreen

// A hidden copy drawing a table picture (Android and iOS, see gamedata.c)
// has no window, sound or input at all: it only runs the game.
static int sHeadless;

#if defined(__ANDROID__) || defined(JVPPBPORT_IOS)
static bool SDLCALL LifecycleWatch(void *userdata, SDL_Event *event);
#endif
#if defined(JVPPBPORT_IOS)
static void WaitWhileInBackground(void);
#endif

static int IsFullscreen(void)
{
    return (SDL_GetWindowFlags(sWindow) & SDL_WINDOW_FULLSCREEN) != 0;
}

// The screen the window is on (the main screen if that's unknown).
static SDL_DisplayID WindowDisplay(void)
{
    SDL_DisplayID display = sWindow ? SDL_GetDisplayForWindow(sWindow) : 0;

    return display ? display : SDL_GetPrimaryDisplay();
}

// Options -> SCREEN -> SCALE ([Display] Scale in jvppbport.ini: Fill, Snap
// or a number):
// - FILL (0): the picture as big as the window allows, keeping its shape
//   (the window can be any size).
// - SNAP FILL (PORT_SCALE_SNAP): the same, but only whole-number sizes (the
//   biggest that fits, centered on black), so every pixel (and LCD filter
//   cell) is the same size. Below 1x it shrinks as FILL does.
// - N: exactly N times (the window is made that size; in fullscreen or a
//   bigger window the picture stays N times, centered on black; a window too
//   small for it gets the biggest whole number that fits).
// On touch screens the same choices; there a whole-number scale changes how
// many picture pixels the screen has (touch.c lays it out, so it fills the
// screen at that scale).
#define MAX_SCALE 16
#define SCALE_UNREAD (-100)
static int sScale = SCALE_UNREAD;
static int sPicW = PORT_CANVAS_WIDTH, sPicH = PORT_CANVAS_HEIGHT;  // the picture last shown

int PortScaleMode(void)
{
    if (sScale == SCALE_UNREAD)
    {
        const char *s = PortSettingGet("Display", "Scale");

        sScale = s && SDL_strcasecmp(s, "Snap") == 0 ? PORT_SCALE_SNAP : s ? atoi(s) : 0;
        if (sScale < PORT_SCALE_SNAP || sScale > MAX_SCALE)
            sScale = 0;
    }
    return sScale;
}

// The smallest whole-number scale offered.
int PortScaleMin(void)
{
    int n = 1, max;

    if (PortTouchEnabled())
        PortTouchScaleRange(&n, &max);
    return n;
}

// The biggest scale offered: the most that fits the window's screen
// (in fullscreen).
int PortScaleMax(void)
{
    SDL_Rect bounds;
    int n;

    if (PortTouchEnabled())
    {
        int min;

        PortTouchScaleRange(&min, &n);
        return n;
    }
    if (!SDL_GetDisplayBounds(WindowDisplay(), &bounds))
        return 1;
    n = bounds.w / sPicW < bounds.h / sPicH ? bounds.w / sPicW : bounds.h / sPicH;
    return n < 1 ? 1 : n > MAX_SCALE ? MAX_SCALE : n;
}

// Makes a normal window w x h, keeping its middle where it was (moved back
// onto its screen if it would stick out).
static void ResizeWindowAroundMiddle(int w, int h)
{
    SDL_Rect usable;
    int x, y, oldW, oldH;

    if (SDL_GetWindowFlags(sWindow) & SDL_WINDOW_MAXIMIZED)
        SDL_RestoreWindow(sWindow);
    SDL_GetWindowPosition(sWindow, &x, &y);
    SDL_GetWindowSize(sWindow, &oldW, &oldH);
    x += oldW / 2 - w / 2;
    y += oldH / 2 - h / 2;
    if (SDL_GetDisplayUsableBounds(WindowDisplay(), &usable))
    {
        if (x + w > usable.x + usable.w)
            x = usable.x + usable.w - w;
        if (y + h > usable.y + usable.h)
            y = usable.y + usable.h - h;
        if (x < usable.x)
            x = usable.x;
        if (y < usable.y)
            y = usable.y;
    }
    SDL_SetWindowSize(sWindow, w, h);
    SDL_SetWindowPosition(sWindow, x, y);
}

// Makes a normal window the size of the chosen scale.
static void SizeWindowForScale(void)
{
    int n = PortScaleMode();

    if (sWindow && n > 0 && !IsFullscreen() && !PortTouchEnabled())
        ResizeWindowAroundMiddle(sPicW * n, sPicH * n);
}

void PortSetScaleMode(int n)
{
    if (n < PORT_SCALE_SNAP || n > MAX_SCALE || n == PortScaleMode())
        return;
    sScale = n;
    if (n == PORT_SCALE_SNAP)
        PortSettingSet("Display", "Scale", "Snap");
    else if (n == 0)
        PortSettingSet("Display", "Scale", "Fill");
    else
        PortSettingSetInt("Display", "Scale", n);
    PortSettingsSave();
    if (PortTouchEnabled())
        PortTouchRelayout();
    else
        SizeWindowForScale();
}

// Options -> SCREEN -> TATE MODE ([Display] Tate in jvppbport.ini): the
// picture turned a quarter, for a monitor stood on its side while Windows
// stays in landscape. Everything after the game's canvas sees a sideways
// picture (the window's shape, the scale, the LCD masks), so ON suits a
// monitor turned clockwise (most stands; Windows calls that Portrait) and
// REVERSE one turned the other way. Keys are unchanged; the mouse is mapped back
// (PortTateToCanvas). PC only.
static const char *const sTateNames[PORT_TATE_COUNT] = {"Off", "On", "Reverse"};
static int sTate = -1;

int PortTate(void)
{
    if (PortTouchEnabled() || !gPortStaticView)
        return PORT_TATE_OFF;
    if (sTate < 0)
    {
        const char *s = PortSettingGet("Display", "Tate");
        int i;

        sTate = PORT_TATE_OFF;
        for (i = 0; s && i < PORT_TATE_COUNT; i++)
            if (SDL_strcasecmp(s, sTateNames[i]) == 0)
                sTate = i;
    }
    return sTate;
}

void PortSetTate(int mode)
{
    int was = PortTate();

    if (PortTouchEnabled() || !gPortStaticView || mode < 0 || mode >= PORT_TATE_COUNT || mode == was)
        return;
    sTate = mode;
    PortSettingSet("Display", "Tate", sTateNames[mode]);
    PortSettingsSave();
    if ((was != PORT_TATE_OFF) == (mode != PORT_TATE_OFF))
        return;  // already sideways: the same window
    {
        int t = sPicW;

        sPicW = sPicH;
        sPicH = t;
    }
    if (!sWindow || IsFullscreen() || (SDL_GetWindowFlags(sWindow) & SDL_WINDOW_MAXIMIZED))
        return;  // those stay as they are; the picture just fits them
    if (PortScaleMode() > 0)
        SizeWindowForScale();
    else
    {
        // The window turned too, made smaller if that doesn't fit the screen.
        SDL_Rect usable;
        int w, h, t;

        SDL_GetWindowSize(sWindow, &w, &h);
        t = w, w = h, h = t;
        if (SDL_GetDisplayUsableBounds(WindowDisplay(), &usable))
        {
            if (w > usable.w)
                h = h * usable.w / w, w = usable.w;
            if (h > usable.h)
                w = w * usable.h / h, h = usable.h;
        }
        ResizeWindowAroundMiddle(w, h);
    }
}

// A point of the sideways picture, as the canvas's pixels.
void PortTateToCanvas(int *x, int *y)
{
    int px = *x, py = *y;

    if (PortTate() == PORT_TATE_ON)
        *x = sPicH - 1 - py, *y = px;
    else if (PortTate() == PORT_TATE_REVERSE)
        *x = py, *y = sPicW - 1 - px;
}

// Where the picture (w x h) goes in a window of outW x outH pixels: its
// top-left corner and its scale.
static void PictureRect(int outW, int outH, int w, int h, float *x, float *y, float *scale)
{
    float fit = (float)outW / w < (float)outH / h ? (float)outW / w : (float)outH / h;
    int n = PortScaleMode();

    if (PortTouchEnabled())
    {
        // touch.c made the picture the size for its scale: whole pixels if
        // one was chosen. (Not in a PC window that only pretends to be a phone.)
#if defined(__ANDROID__) || defined(JVPPBPORT_IOS)
        n = n != 0 && PortTouchPanelSize() == 100 && !PortPresetScale(0) ? (int)fit : 0;
#else
        n = 0;
#endif
    }
    if (n == PORT_SCALE_SNAP)
        n = fit >= 1 ? (int)fit : 0;  // the biggest whole number that fits
    *scale = fit;
    if (n > 0 && fit >= 1)
        *scale = (float)(n < (int)fit ? n : (int)fit);
    if (n > 0 && fit >= 1)
    {
        // Whole picture pixels from the corner, so SDL's mouse mapping
        // (which works in picture pixels) agrees.
        *x = (float)((outW - w * (int)*scale) / (2 * (int)*scale) * (int)*scale);
        *y = (float)((outH - h * (int)*scale) / (2 * (int)*scale) * (int)*scale);
        return;
    }
    *x = floorf((outW - w * fit) / 2);
    *y = floorf((outH - h * fit) / 2);
}

// Where the picture was last drawn, in window pixels: its top-left corner
// and scale. The mouse and fingers are mapped back through it
// (WindowToPicture); the picture is drawn there (PortPresent).
static float sViewX, sViewY, sViewScale = 1;

static void SetView(float x, float y, float scale)
{
    sViewX = x;
    sViewY = y;
    sViewScale = scale > 0 ? scale : 1;
}

// A point in window coordinates, as the picture's pixels (SDL2's logical
// size did this; SDL3 leaves it to us).
static void WindowToPicture(float wx, float wy, float *x, float *y)
{
    float density = sWindow ? SDL_GetWindowPixelDensity(sWindow) : 1;

    if (density <= 0)
        density = 1;
    *x = (wx * density - sViewX) / sViewScale;
    *y = (wy * density - sViewY) / sViewScale;
}

// The window's top edge (where it can be grabbed) is on some screen, and
// enough of it to see.
static int PlaceOnScreen(const SDL_Rect *r)
{
    int i, n = 0, found = FALSE;
    SDL_DisplayID *displays = SDL_GetDisplays(&n);

    for (i = 0; displays && i < n && !found; i++)
    {
        SDL_Rect screen, top = { r->x, r->y, r->w, 32 }, both;

        if (SDL_GetDisplayUsableBounds(displays[i], &screen) && SDL_GetRectIntersection(&top, &screen, &both)
            && both.w >= 64 && both.h >= 16)
            found = TRUE;
    }
    SDL_free(displays);
    return found;
}

// The texture the picture is copied to, w x h.
static void EnsureTexture(int w, int h)
{
    if (sTexture && sTexW == w && sTexH == h)
        return;
    if (sTexture)
        SDL_DestroyTexture(sTexture);
    sTexture = SDL_CreateTexture(sRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    sTexW = w;
    sTexH = h;
}

static void SaveWindowSettings(void)
{
    Uint32 flags;

#if defined(__ANDROID__) || defined(JVPPBPORT_IOS)
    return;  // always the whole screen
#endif
    if (!sWindow || getenv("JVPPBPORT_EXIT"))
        return;  // test runs leave the settings alone
    flags = SDL_GetWindowFlags(sWindow);
    PortSettingSetInt("Window", "X", sNormalRect.x);
    PortSettingSetInt("Window", "Y", sNormalRect.y);
    PortSettingSetInt("Window", "Width", sNormalRect.w);
    PortSettingSetInt("Window", "Height", sNormalRect.h);
    PortSettingSetInt("Window", "Maximized", (flags & SDL_WINDOW_MAXIMIZED) != 0);
    PortSettingSetInt("Window", "Fullscreen", (flags & SDL_WINDOW_FULLSCREEN) != 0);
    PortSettingsSave();
}

#if defined(__ANDROID__) || defined(JVPPBPORT_IOS)
// Lays the touch screen out for the window's size (again when it changes):
// the texture and the logical size are the whole screen's (touch.c).
static void FitToWindow(void)
{
    int w, h;

#ifdef JVPPBPORT_IOS
    // The window's real pixels (HIGH_PIXEL_DENSITY) and its safe area in
    // those pixels: touch.c keeps the table, menus and buttons out of the
    // notch, Dynamic Island and home indicator.
    int winW = 0, winH = 0, left = 0, top = 0, right = 0, bottom = 0;
    SDL_Rect safe;
    float density = SDL_GetWindowPixelDensity(sWindow);

    if (density <= 0)
        density = 1;
    SDL_GetWindowSizeInPixels(sWindow, &w, &h);
    SDL_GetWindowSize(sWindow, &winW, &winH);
    if (winW > 0 && winH > 0 && SDL_GetWindowSafeArea(sWindow, &safe))
    {
        left = (int)ceilf(safe.x * density);
        top = (int)ceilf(safe.y * density);
        right = (int)ceilf((winW - (safe.x + safe.w)) * density);
        bottom = (int)ceilf((winH - (safe.y + safe.h)) * density);
        if (left < 0) left = 0;
        if (top < 0) top = 0;
        if (right < 0) right = 0;
        if (bottom < 0) bottom = 0;
    }
    PortTouchSetSafeArea(left, top, right, bottom);
#else
    SDL_GetWindowSize(sWindow, &w, &h);
#endif
    PortTouchSetWindow(w, h);
    PortTouchScreenSize(&w, &h);
    EnsureTexture(w, h);
}
#endif

// A window at x, y (or SDL_WINDOWPOS_CENTERED), w x h, and its renderer.
// Textures are drawn with the nearest pixel unless told otherwise (SDL2's
// default; SDL3's is smoothed).
static void OpenWindow(int x, int y, int w, int h, SDL_WindowFlags flags)
{
    SDL_PropertiesID props = SDL_CreateProperties();

    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, PORT_NAME);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, x);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, y);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, h);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, flags);
    sWindow = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    sRenderer = sWindow ? SDL_CreateRenderer(sWindow, NULL) : NULL;
    if (!sWindow || !sRenderer)
    {
        fprintf(stderr, "JVPPBPort: could not open a window: %s\n", SDL_GetError());
        exit(1);
    }
    SDL_SetDefaultTextureScaleMode(sRenderer, SDL_SCALEMODE_NEAREST);
}

static void InitWindow(void)
{
    int width = PortCanvasWidth(), height = PortCanvasHeight();
    int windowWidth = width * 3, windowHeight = height * 3;
    int x = SDL_WINDOWPOS_CENTERED, y = SDL_WINDOWPOS_CENTERED;
    SDL_Rect usable, saved;
    // The hidden copies that draw the table pictures (gamedata.c) get no
    // visible window and leave the saved window place alone.
    int hidden = getenv("JVPPBPORT_TABLEDUMP") != NULL;

    sHiddenWindow = hidden;

    // (SDL3 draws at the screen's real resolution on Windows with display
    // scaling by itself, its window sizes in real pixels, as SDL2 did with
    // the per-monitor DPI hint.)
#ifdef __ANDROID__
    // The system bars hidden, and Back is a game key (input.c) instead of
    // closing the app. (The rotation: JVPPBActivity.java.)
    PortAndroidRotate(PortRotationChoice());
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    // Fingers are handled by touch.c (which makes mouse events where a
    // finger works like the mouse).
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    // SDL doesn't freeze this thread when the app goes to the background:
    // the game is saved first, then waits itself (InBackground).
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
#endif
#ifdef JVPPBPORT_IOS
    // Portrait only, full screen, at the screen's real pixel resolution; the
    // home indicator is dimmed (so it doesn't cover the flipper buttons) and
    // fingers are handled by touch.c (which makes mouse events where a finger
    // works like the mouse).
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
    {
        fprintf(stderr, "JVPPBPort: SDL_Init failed: %s\n", SDL_GetError());
        exit(1);
    }
#if defined(__ANDROID__) || defined(JVPPBPORT_IOS)
    SDL_AddEventWatch(LifecycleWatch, NULL);  // SDL3 sends life cycle events only this way
#endif
#ifdef JVPPBPORT_IOS
    {
        SDL_Rect bounds;
        int w = 0, h = 0;

        if (SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &bounds))
            w = bounds.w, h = bounds.h;
        if (w <= 0 || h <= 0)
            w = 390, h = 844;  // in points; SDL sizes the window to the screen itself
        OpenWindow(0, 0, w, h, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        FitToWindow();
        (void)hidden;
        return;
    }
#elif defined(__ANDROID__)
    OpenWindow(0, 0, 0, 0, SDL_WINDOW_FULLSCREEN);
    FitToWindow();
    (void)hidden;
    return;
#else
    if (PortTouchEnabled())
    {
        // JVPPBPORT_TOUCH: the touch layout in a window of that shape.
        int w, h;

        PortTouchTestWindow(&w, &h);
        PortTouchSetWindow(w, h);
        PortTouchScreenSize(&width, &height);
        windowHeight = SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable) ? usable.h * 9 / 10 : height * 2;
        windowWidth = windowHeight * width / height;
        OpenWindow(x, y, windowWidth, windowHeight, hidden ? SDL_WINDOW_HIDDEN : 0);
        EnsureTexture(width, height);
        return;
    }
#endif
    if (PortTate())
    {
        // Sideways from the start.
        width = PortCanvasHeight(), height = PortCanvasWidth();
        windowWidth = width * 3, windowHeight = height * 3;
        sPicW = width, sPicH = height;
    }
    // Default: as large as fits on the main screen (at most 3x), keeping the shape.
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable))
    {
        if (windowHeight > usable.h * 9 / 10)
        {
            windowHeight = usable.h * 9 / 10;
            windowWidth = windowHeight * width / height;
        }
        if (windowWidth > usable.w * 9 / 10)
        {
            windowWidth = usable.w * 9 / 10;
            windowHeight = windowWidth * height / width;
        }
    }
    saved.x = PortSettingGetInt("Window", "X", 0);
    saved.y = PortSettingGetInt("Window", "Y", 0);
    saved.w = PortSettingGetInt("Window", "Width", 0);
    saved.h = PortSettingGetInt("Window", "Height", 0);
    if (saved.w >= width / 2 && saved.h >= height / 2 && saved.w <= 16384 && saved.h <= 16384
        && PlaceOnScreen(&saved))
    {
        x = saved.x;
        y = saved.y;
        windowWidth = saved.w;
        windowHeight = saved.h;
    }
    if (PortScaleMode() > 0)
    {
        // A whole-number scale: that size (the saved place is kept).
        windowWidth = width * PortScaleMode();
        windowHeight = height * PortScaleMode();
    }
    OpenWindow(x, y, windowWidth, windowHeight, SDL_WINDOW_RESIZABLE | (hidden ? SDL_WINDOW_HIDDEN : 0));
    SDL_GetWindowPosition(sWindow, &sNormalRect.x, &sNormalRect.y);
    SDL_GetWindowSize(sWindow, &sNormalRect.w, &sNormalRect.h);
    // Maximized and fullscreen happen on the screen the window was put on
    // (the main screen if its old place is gone).
    if (PortSettingGetInt("Window", "Maximized", 0) && !hidden)
        SDL_MaximizeWindow(sWindow);
    if (PortSettingGetInt("Window", "Fullscreen", 0) && !hidden)
        SDL_SetWindowFullscreen(sWindow, true);  // (SDL3: borderless, the desktop's own mode)
    SDL_SyncWindow(sWindow);
    EnsureTexture(width, height);
}

// Keeps sNormalRect up to date as the window is moved or resized.
static void TrackWindow(const SDL_Event *event)
{
    if ((event->type != SDL_EVENT_WINDOW_MOVED && event->type != SDL_EVENT_WINDOW_RESIZED) || IsFullscreen()
        || (SDL_GetWindowFlags(sWindow) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)))
        return;
    if (event->type == SDL_EVENT_WINDOW_MOVED)
        SDL_GetWindowPosition(sWindow, &sNormalRect.x, &sNormalRect.y);
    else
        SDL_GetWindowSize(sWindow, &sNormalRect.w, &sNormalRect.h);
}

static int FrameListed(const char *list, u32 frame)
{
    while (list && *list)
    {
        if ((u32)strtoul(list, NULL, 10) == frame)
            return TRUE;
        list = strchr(list, ',');
        if (list)
            list++;
    }
    return FALSE;
}

static const uint32_t *ComposePicture(const uint32_t *canvas, int *width, int *height);

static void SaveScreenshot(void)
{
    char name[32], path[1100];
    const uint32_t *pixels = sFrame;
    int w = PortCanvasWidth(), h = PortCanvasHeight();
    SDL_Surface *surface;

    pixels = ComposePicture(sFrame, &w, &h);
    surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ARGB8888, (void *)pixels, w * 4);

    snprintf(name, sizeof(name), "shot_%u.bmp", sFrameCount);
    SDL_SaveBMP(surface, PortDataPath(path, sizeof(path), name));
    SDL_DestroySurface(surface);
    PortSecondShot(sFrameCount);
}

// EXIT, the SAVE AND QUIT key: closes the program as the
// window's close button does. On Android (Back on the main menu, input.c)
// the settings are written, then the activity is finished, so Android
// doesn't keep a dead screen around; once it has let go of the game's
// thread (SDL_EVENT_QUIT, sent from the activity's onDestroy) the process ends.
void PortQuit(void)
{
    PortConfirmAbort();
    SaveWindowSettings();
    PortHttpFinish(2000);
#ifdef __ANDROID__
    if (!sHeadless)
    {
        SDL_Event event;

        PortSettingsSave();
        PortRumble(0);
        PortAndroidFinish();
        while (SDL_WaitEventTimeout(&event, 3000))
        {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_TERMINATING)
                break;
        }
        fprintf(stderr, "JVPPBPort: closed\n");
        fflush(NULL);
        _exit(0);  // not exit(): SDL's Java side is still waiting for this thread
    }
#endif
    PortExit(0);
}

// The keyboard's letters as text events, for the log-in window
// (retrologin.c). Not on Android or iOS, where the system's keyboard would
// cover the window; the window has keys of its own (a hardware keyboard's
// key events still work).
void PortTextInput(int on)
{
#if !defined(__ANDROID__) && !defined(JVPPBPORT_IOS)
    if (on)
        SDL_StartTextInput(sWindow);
    else
        SDL_StopTextInput(sWindow);
#else
    (void)on;
#endif
}

// Alt+Enter or F11: borderless fullscreen on the current screen, and back.
static void ToggleFullscreen(void)
{
#ifdef JVPPBPORT_IOS
    return;  // always the whole screen
#endif
    SDL_SetWindowFullscreen(sWindow, !IsFullscreen());
    SDL_SyncWindow(sWindow);  // (SDL3 may switch a moment later: wait, so the setting saved is right)
    SaveWindowSettings();
#if !defined(__ANDROID__) && !defined(JVPPBPORT_IOS)
    PortWallpaperRecheck();  // a picture swapped meanwhile shows now
#endif
}

// Options -> SCREEN -> FULLSCREEN (PC only: touch screens are always the
// whole screen).
int PortFullscreen(void)
{
    return sWindow && !PortTouchEnabled() && IsFullscreen();
}

void PortSetFullscreen(int on)
{
    if (sWindow && !PortTouchEnabled() && !on != !IsFullscreen())
        ToggleFullscreen();
}

// The window's size and place, kept while a change may still be undone.
static SDL_Rect sRememberedRect;
static int sRememberedMaximized;

void PortWindowRemember(void)
{
    if (sWindow && !PortTouchEnabled())
    {
        sRememberedRect = sNormalRect;
        sRememberedMaximized = (SDL_GetWindowFlags(sWindow) & SDL_WINDOW_MAXIMIZED) != 0;
    }
}

void PortWindowRestore(void)
{
    if (!sWindow || PortTouchEnabled() || IsFullscreen())
        return;
    if (sRememberedMaximized)
    {
        SDL_MaximizeWindow(sWindow);
        return;
    }
    if (SDL_GetWindowFlags(sWindow) & SDL_WINDOW_MAXIMIZED)
        SDL_RestoreWindow(sWindow);
    SDL_SetWindowSize(sWindow, sRememberedRect.w, sRememberedRect.h);
    SDL_SetWindowPosition(sWindow, sRememberedRect.x, sRememberedRect.y);
}

#ifdef __ANDROID__
// SDL3 gives the app's comings and goings (WILL_ENTER_BACKGROUND,
// DID_ENTER_FOREGROUND) only to event watchers, called while events are
// pumped on this thread; they never reach the queue (SDL2 queued them). So
// the watcher only takes note, and PortPollEvent / InBackground act on it.
static volatile int sGoingToBackground, sBackInFront;

static bool SDLCALL LifecycleWatch(void *userdata, SDL_Event *event)
{
    (void)userdata;
    if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND)
    {
        sBackInFront = 0;
        sGoingToBackground = 1;
    }
    else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND)
        sBackInFront = 1;
    return true;
}

// The app went to the background (Home, another app, the screen turned
// off). A game in progress is saved as by the pause menu's SAVE, in case
// Android closes the app while it's away, and paused. Nothing is drawn
// until the app is back; then the save is taken back (the game goes on).
static void InBackground(void)
{
    SDL_Event event;
    int playing = gMain.mainState == STATE_GAME_MAIN && gMain.modeChangeFlags == 0;
    int saved = PortSaveGameInProgress();

    // Events that still matter once the app is back (the file picked in
    // Android's file picker comes as SDL_EVENT_DROP_FILE and can arrive before the
    // app is back in front, on some tablets), handed back to the game
    // then. Fingers, keys and the like are stale by then.
    SDL_Event kept[16];
    int keptCount = 0, i;

    PortRumble(0);
    PortTouchReset();
    PortAudioBackground(1);
    fprintf(stderr, "JVPPBPort: in the background%s\n", saved ? " (game saved)" : "");
    // (While the app is away, SDL waits up to 100 ms for Android's news at
    // each pump: so this loop is calm, and a game left running would crawl.)
    while (!sBackInFront)
    {
        if (!SDL_WaitEventTimeout(&event, 100))
            continue;
        if (event.type == SDL_EVENT_QUIT)
            exit(0);
        if ((event.type == SDL_EVENT_DROP_FILE || (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST))
            && keptCount < (int)ARRAY_COUNT(kept))
        {
            // SDL3 frees an event's file name at the next wait: keep our own
            // copy (a few bytes left over, once per picked file).
            if (event.type == SDL_EVENT_DROP_FILE)
                event.drop.data = SDL_strdup(event.drop.data);
            kept[keptCount++] = event;
        }
    }
    PortAudioBackground(0);
    for (i = 0; i < keptCount; i++)
        SDL_PushEvent(&kept[i]);
    if (saved)
        PortForgetGameInProgress();
    if (playing)
        PortInputPressBack();  // comes back paused
    sNextFrameTime = 0;
    sTimeLast = 0;
    fprintf(stderr, "JVPPBPort: back\n");
}
#elif defined(JVPPBPORT_IOS)
// iOS also gives SDL3 the app's comings and goings (WILL_ENTER_BACKGROUND,
// DID_ENTER_FOREGROUND) only to event watchers. The watcher just takes note;
// PortPollEvent saves the game and pauses the sound when the app goes to the
// background, and WaitWhileInBackground keeps the main thread pumping events
// (sleeping between pumps, never drawing) until the app is back in front.
// Then the save is taken back and a game in progress comes back paused.
static volatile int sGoingToBackground, sBackInFront, sInBackground;
static int sBgPlaying, sBgSaved;
static char *sBgDrops[4];
static int sBgDropCount;

// Hands a file path to the game as SDL's drop events. iOS's file picker works
// through this; SDL_SendDropFile is SDL's own private helper and is not one
// of SDL3.framework's exported symbols, so the events are pushed directly.
// The path strings must stay valid while the events wait in the queue: they
// are kept in this small ring of copies.
void PortIosPostDropFile(const char *path)
{
    static char *paths[8];
    static int next;
    SDL_Event event;
    char *copy = SDL_strdup(path ? path : "");

    if (!copy)
        return;
    if (paths[next])
        SDL_free(paths[next]);
    paths[next] = copy;
    next = (next + 1) % (int)ARRAY_COUNT(paths);

    SDL_zero(event);
    event.type = SDL_EVENT_DROP_BEGIN;
    SDL_PushEvent(&event);
    SDL_zero(event);
    event.type = SDL_EVENT_DROP_FILE;
    event.drop.data = copy;
    SDL_PushEvent(&event);
    SDL_zero(event);
    event.type = SDL_EVENT_DROP_COMPLETE;
    SDL_PushEvent(&event);
}

static bool SDLCALL LifecycleWatch(void *userdata, SDL_Event *event)
{
    (void)userdata;
    if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND)
    {
        sBackInFront = 0;
        sGoingToBackground = 1;
    }
    else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND)
        sBackInFront = 1;
    return true;
}

// A game in progress is saved as by the pause menu's SAVE, in case iOS ends
// the app while it is away, and paused.
static void EnterBackground(void)
{
    sBgPlaying = gMain.mainState == STATE_GAME_MAIN && gMain.modeChangeFlags == 0;
    sBgSaved = PortSaveGameInProgress();
    sInBackground = 1;
    PortRumble(0);
    PortTouchReset();
    PortAudioBackground(1);
    fprintf(stderr, "JVPPBPort: in the background%s\n", sBgSaved ? " (game saved)" : "");
}

static void ResumeFromBackground(void)
{
    int i;

    if (!sInBackground)
    {
        sBackInFront = 0;
        return;
    }
    sInBackground = 0;
    sBackInFront = 0;
    PortAudioBackground(0);
    if (sBgSaved)
        PortForgetGameInProgress();
    if (sBgPlaying)
        PortInputPressBack();  // comes back paused
    sBgPlaying = 0;
    sBgSaved = 0;
    sNextFrameTime = 0;
    for (i = 0; i < sBgDropCount; i++)
    {
        // A file picked just before the app went away: hand it to the setup screen now.
        PortIosPostDropFile(sBgDrops[i]);
        SDL_free(sBgDrops[i]);
    }
    sBgDropCount = 0;
    fprintf(stderr, "JVPPBPort: back\n");
}

// While the app is not in front: pump events (so SDL sees the life cycle
// notices and the UIKit run loop runs) and sleep a little, without drawing
// the game. A dropped file is kept, as SDL3 frees an event's string at the
// next pump.
static void WaitWhileInBackground(void)
{
    while (sInBackground)
    {
        SDL_Event event;

        SDL_PumpEvents();
        while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_DROP_FILE, SDL_EVENT_DROP_FILE) == 1)
        {
            if (sBgDropCount < (int)ARRAY_COUNT(sBgDrops))
            {
                char *copy = SDL_strdup(event.drop.data ? event.drop.data : "");

                if (copy)
                    sBgDrops[sBgDropCount++] = copy;
            }
        }
        if (sBackInFront)
            ResumeFromBackground();
        else
            SDL_Delay(16);
    }
}
#endif

// PortTateToCanvas for SDL3's mouse positions (fractions of a pixel).
static void TateToCanvasF(float *x, float *y)
{
    int ix = (int)floorf(*x), iy = (int)floorf(*y);

    PortTateToCanvas(&ix, &iy);
    if (!PortTouchEnabled())  // (touch.c adds it itself)
        ix += PortViewRect()->x, iy += PortViewRect()->y;
    *x = (float)ix;
    *y = (float)iy;
}

// The next event for the game (or the setup screen), after handling the
// window's own: closing, moving/resizing, fullscreen. Returns 0 when there
// are none left.
int PortPollEvent(SDL_Event *event)
{
    for (;;)
    {
        int got;

#ifdef JVPPBPORT_IOS
        if (sInBackground && !sBackInFront)
            WaitWhileInBackground();
#endif
        got = SDL_PollEvent(event);

#ifdef __ANDROID__
        if (sGoingToBackground)
        {
            // Events before it are stale once the app is back.
            sGoingToBackground = 0;
            if (!sHeadless)
                InBackground();
            continue;
        }
#elif defined(JVPPBPORT_IOS)
        if (sGoingToBackground)
        {
            // Events before it are stale once the app is back.
            sGoingToBackground = 0;
            if (!sHeadless && !sInBackground)
                EnterBackground();
            continue;
        }
        if (sInBackground && sBackInFront)
            ResumeFromBackground();
#endif
        if (!got)
            return 0;
        if (event->type == SDL_EVENT_QUIT)
        {
            PortConfirmAbort();
            SaveWindowSettings();
            PortHttpFinish(2000);
            exit(0);
        }
        TrackWindow(event);
#if !defined(__ANDROID__) && !defined(JVPPBPORT_IOS)
        if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED)
            PortWallpaperRecheck();  // back from Explorer: wallpaper.png may have changed
#endif
#ifdef __ANDROID__
        if (event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
            FitToWindow();
#elif defined(JVPPBPORT_IOS)
        if (event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event->type == SDL_EVENT_WINDOW_SAFE_AREA_CHANGED)
            FitToWindow();
#endif
        // The mouse in the picture's pixels (fingers: touch.c).
        if (event->type == SDL_EVENT_MOUSE_MOTION && event->motion.which != SDL_TOUCH_MOUSEID)
            WindowToPicture(event->motion.x, event->motion.y, &event->motion.x, &event->motion.y);
        else if ((event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP)
                 && event->button.which != SDL_TOUCH_MOUSEID)
            WindowToPicture(event->button.x, event->button.y, &event->button.x, &event->button.y);
        if (!PortTouchEvent(event))
            continue;
        if (event->type == SDL_EVENT_MOUSE_MOTION)
            TateToCanvasF(&event->motion.x, &event->motion.y);
        else if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP)
            TateToCanvasF(&event->button.x, &event->button.y);
        if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat
            && (event->key.scancode == SDL_SCANCODE_F11
                || ((event->key.mod & SDL_KMOD_ALT)
                    && (event->key.scancode == SDL_SCANCODE_RETURN
                        || event->key.scancode == SDL_SCANCODE_KP_ENTER))))
        {
            ToggleFullscreen();
            continue;
        }
        return 1;
    }
}

// A point of the window given as fractions of its size (how SDL reports
// fingers), in the pixels of the picture shown (the canvas, or the touch
// screen's layout), also where the picture doesn't fill the window
// (split screen, odd screen shapes: it's letterboxed then).
void PortWindowToPicture(float fx, float fy, float *x, float *y)
{
    int w, h;

    SDL_GetWindowSize(sWindow, &w, &h);
    WindowToPicture((float)(int)(fx * w), (float)(int)(fy * h), x, y);
}

uint32_t gPortWindowBarColor = 0xFF000000;

// A wallpaper is behind the game this frame (wallpaper.c; never on Android or iOS).
static int WallpaperShown(void)
{
#if !defined(__ANDROID__) && !defined(JVPPBPORT_IOS)
    return PortWallpaperShown();
#else
    return 0;
#endif
}

// The part `r` of a canvas (canvasW x canvasH), everything on it moved by dx,
// dy, black where the canvas ends. Goes into `out` (or stays where it is, if
// that's the whole canvas and nothing moved).
const uint32_t *PortViewCrop(const uint32_t *canvas, int canvasW, int canvasH, const struct PortRect *r, int dx, int dy,
                             uint32_t *out)
{
    int x, y, from = SDL_clamp(dx - r->x, 0, r->w), to = SDL_clamp(canvasW + dx - r->x, from, r->w);

    if (r->x == 0 && r->y == 0 && r->w == canvasW && r->h == canvasH && !dx && !dy)
        return canvas;
    for (y = 0; y < r->h; y++)
    {
        int cy = r->y + y - dy, on = cy >= 0 && cy < canvasH;
        uint32_t *row = &out[y * r->w];

        for (x = 0; x < (on ? from : r->w); x++)
            row[x] = 0xFF000000;
        if (!on)
            continue;
        memcpy(row + from, &canvas[cy * canvasW + r->x + from - dx], (to - from) * 4);
        for (x = to; x < r->w; x++)
            row[x] = 0xFF000000;
    }
    return out;
}

// The picture for the window: the part of the canvas it shows (view.c), in
// the touch screen's layout if there is one. *width and *height come in as the
// canvas's size and go out as the picture's.
static const uint32_t *ComposePicture(const uint32_t *canvas, int *width, int *height)
{
    static uint32_t view[PORT_CANVAS_HEIGHT * PORT_CANVAS_WIDTH];
    const struct PortRect *r = PortViewRect();
    int dx, dy;

    PortTableWobble(&dx, &dy);
    if (*width * *height <= PORT_CANVAS_WIDTH * PORT_CANVAS_HEIGHT && r->w * r->h <= PORT_CANVAS_WIDTH * PORT_CANVAS_HEIGHT
        && (!PortTouchEnabled() || r->h < *height))
    {
        // (On a touch screen the whole table moves inside its cabinet instead.)
        canvas = PortViewCrop(canvas, *width, *height, r, dx, dy, view);
        *width = r->w;
        *height = r->h;
        dx = dy = 0;
    }
    if (PortTouchEnabled())
    {
        canvas = PortTouchCompose(canvas, *width, *height, dx, dy);
        PortTouchScreenSize(width, height);
    }
    return canvas;
}

// ---- Where the frame's time goes ----
// [Display] Timing=1 in jvppbport.ini, or JVPPBPORT_TIMING=1; always on in
// Android test builds (their own app, see the Makefile). Every 600 frames one
// line in the log: the average milliseconds of each part of a frame, the
// slowest frame's work, and how many frames took longer than there's time for.
enum { TIME_GAME, TIME_DRAW, TIME_EXTRAS, TIME_SECOND, TIME_COMPOSE, TIME_SHOW, TIME_WAIT, TIME_COUNT };
static Uint64 sTimeSum[TIME_COUNT], sTimeFrame, sTimeWorst;
static int sTimeOn = -1, sTimeFrames, sTimeLate;

int PortTimingOn(void)
{
    if (sTimeOn < 0)
    {
        sTimeOn = getenv("JVPPBPORT_TIMING") != NULL || PortSettingGetInt("Display", "Timing", 0);
#ifdef __ANDROID__
        {
            const char *dir = SDL_GetAndroidExternalStoragePath();

            if (dir && strstr(dir, "com.jvppbport.test"))
                sTimeOn = 1;
        }
#endif
    }
    return sTimeOn && !sHeadless;
}

// The part `part` of the frame just ended.
static void TimeMark(int part)
{
    Uint64 now;

    if (!PortTimingOn())
        return;
    now = SDL_GetPerformanceCounter();
    if (sTimeLast)
    {
        sTimeSum[part] += now - sTimeLast;
        if (part != TIME_WAIT)
            sTimeFrame += now - sTimeLast;
    }
    sTimeLast = now;
}

static void TimeFrameDone(void)
{
    double ms = 1000.0 / SDL_GetPerformanceFrequency();
    int i;

    if (!PortTimingOn())
        return;
    if (sTimeFrame > sTimeWorst)
        sTimeWorst = sTimeFrame;
    sTimeLate += sTimeFrame * ms > 1000 / GBA_FPS;
    sTimeFrame = 0;
    if (++sTimeFrames < 600)
        return;
    ms /= sTimeFrames;
    fprintf(stderr, "JVPPBPort: ms a frame (state %d): game %.2f, draw %.2f, extras %.2f, second %.2f, compose %.2f, show %.2f, "
            "wait %.2f; slowest %.1f, late %d of %d\n", gMain.mainState, sTimeSum[TIME_GAME] * ms, sTimeSum[TIME_DRAW] * ms,
            sTimeSum[TIME_EXTRAS] * ms, sTimeSum[TIME_SECOND] * ms, sTimeSum[TIME_COMPOSE] * ms, sTimeSum[TIME_SHOW] * ms,
            sTimeSum[TIME_WAIT] * ms, sTimeWorst * ms * sTimeFrames, sTimeLate, sTimeFrames);
    PortAndroidSecondTiming();
    for (i = 0; i < TIME_COUNT; i++)
        sTimeSum[i] = 0;
    sTimeWorst = 0;
    sTimeFrames = sTimeLate = 0;
}

// Test mode: JVPPBPORT_FRAMEHASH=file writes a line per frame with checksums
// of the canvas, the window's picture and the second screen's, to show that a
// change to the drawing code leaves every pixel the same (compare two files).
static uint64_t PictureHash(const uint32_t *pixels, int w, int h)
{
    uint64_t hash = 14695981039346656037ULL;
    int i;

    for (i = 0; pixels && i < w * h; i++)
        hash = (hash ^ pixels[i]) * 1099511628211ULL;
    return hash ^ ((uint64_t)w << 32 | (uint32_t)h);
}

static void WriteFrameHash(const uint32_t *picture, int w, int h)
{
    static FILE *f;
    static int tried;
    const uint32_t *second;
    int w2 = 0, h2 = 0;

    if (!tried++ && getenv("JVPPBPORT_FRAMEHASH"))
        f = fopen(getenv("JVPPBPORT_FRAMEHASH"), "w");
    if (!f)
        return;
    second = PortSecondPicture(&w2, &h2);
    fprintf(f, "%u %d %016llx %016llx %016llx\n", (unsigned)sFrameCount, gMain.mainState,
            (unsigned long long)PictureHash(sFrame, PortCanvasWidth(), PortCanvasHeight()),
            (unsigned long long)PictureHash(picture, w, h), (unsigned long long)PictureHash(second, w2, h2));
    fflush(f);
}

// Shows a finished canvas (width x height) in the window.
void PortPresent(const uint32_t *canvas, int width, int height)
{
    int gx, gy, gw, gh;  // the game's canvas in the picture
    int outW, outH;
    float x, y, scale;

    if (sHeadless)
        return;
    gPortWindowBarColor = !PortTouchEnabled() && PortWindowBarsFromEdge() ? canvas[height / 2 * width] : 0xFF000000;
    PortSecondPresent(canvas, width, height);  // (has the LCD filter's colors done for itself)
    canvas = PortLcdProcess(canvas, width, height, FALSE, FALSE);
    TimeMark(TIME_SECOND);
    canvas = ComposePicture(canvas, &width, &height);
    TimeMark(TIME_COMPOSE);
    WriteFrameHash(canvas, width, height);
    gx = gy = 0, gw = width, gh = height;
    if (PortTouchEnabled())
        PortTouchCanvasRect(&gx, &gy, &gw, &gh);
    if (PortTate())
    {
        // The picture turned a quarter (see PortTate).
        static uint32_t *turned;
        int cx, cy, reverse = PortTate() == PORT_TATE_REVERSE;

        if (!turned)
            turned = malloc(PORT_MENU_MAX_W * PORT_MENU_MAX_H * sizeof(*turned));
        for (cy = 0; cy < height; cy++)
            for (cx = 0; cx < width; cx++)
                turned[reverse ? cx * height + height - 1 - cy : (width - 1 - cx) * height + cy] = canvas[cy * width + cx];
        canvas = turned;
        cx = width, width = height, height = cx;
        gw = width, gh = height;
    }
    EnsureTexture(width, height);
    SDL_UpdateTexture(sTexture, NULL, canvas, width * 4);
    sPicW = width;
    sPicH = height;
    if (!SDL_GetRenderOutputSize(sRenderer, &outW, &outH) || outW <= 0 || outH <= 0)
        outW = width, outH = height;
    if (!PortTouchEnabled())
        PortViewArea(PortTate() ? outH : outW, PortTate() ? outW : outH);  // (for the next frame)
    PictureRect(outW, outH, width, height, &x, &y, &scale);
#if !defined(__ANDROID__) && !defined(JVPPBPORT_IOS)
    // wallpaper.png behind the game, fullscreen or windowed (wallpaper.c):
    // the bars are black under it, also on the screens whose bars take the
    // edge color.
    if (PortWallpaperUpdate(sRenderer, !PortTouchEnabled() && !sHiddenWindow, outW, outH))
        gPortWindowBarColor = 0xFF000000;
#endif
    if (!PortLcdDraw(sRenderer, sTexture, width, height, x, y, scale, gx, gy, gw, gh))
    {
        SDL_SetRenderDrawColor(sRenderer, (gPortWindowBarColor >> 16) & 0xFF, (gPortWindowBarColor >> 8) & 0xFF,
                               gPortWindowBarColor & 0xFF, 255);
        SDL_RenderClear(sRenderer);
#if !defined(__ANDROID__) && !defined(JVPPBPORT_IOS)
        PortWallpaperDraw(sRenderer, x, y, width * scale, height * scale);
#endif
        {
            SDL_FRect dst = {x, y, width * scale, height * scale};

            SDL_RenderTexture(sRenderer, sTexture, NULL, &dst);
        }
    }
    if ((PortLcdFilter() != PORT_LCD_OFF || PortTate() || WallpaperShown()) && FrameListed(sShots, sFrameCount + 1))
    {
        // Test shots: the window as shown, filter and turning included.
        char name[32], path[1100];

        snprintf(name, sizeof(name), "win_%u.bmp", sFrameCount + 1);
        PortLcdSaveWindow(sRenderer, PortDataPath(path, sizeof(path), name));
    }
    SetView(x, y, scale);
    SDL_RenderPresent(sRenderer);
}

// How many lines at the top of the part of the canvas shown are beside or
// under the camera's cutout.
int PortCutoutLines(void)
{
    int gx = 0, gy = 0, gw = 0, gh = 0, top = PortAndroidCutoutTop();
    float lines;

    if (top <= 0)
        return 0;
    PortTouchCanvasRect(&gx, &gy, &gw, &gh);
    lines = ceilf((top - sViewY) / sViewScale) - gy;
    return lines > 0 ? lines < 80 ? (int)lines : 80 : 0;
}

// The window's Windows handle (HWND), for the file picker; NULL elsewhere.
void *PortNativeWindow(void)
{
#ifdef _WIN32
    if (sWindow)
        return SDL_GetPointerProperty(SDL_GetWindowProperties(sWindow), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
#endif
    return NULL;
}

// Bug snapshot (see PortBugSnapshot in testhooks.c): F12, or the frames
// listed in JVPPBPORT_SNAPSHOT (test mode).
static void BugSnapshot(void)
{
    char name[32], path[1100];
    SDL_Surface *surface = SDL_CreateSurfaceFrom(PortCanvasWidth(), PortCanvasHeight(), SDL_PIXELFORMAT_ARGB8888,
                                                 sFrame, PortCanvasWidth() * 4);

    snprintf(name, sizeof(name), "bug_%u.bmp", sFrameCount);
    SDL_SaveBMP(surface, PortDataPath(path, sizeof(path), name));
    SDL_DestroySurface(surface);
    PortBugSnapshot(sFrameCount);
    fprintf(stderr, "JVPPBPort: bug snapshot saved as %s (and .txt, .bin)\n", path);
}

// Test hooks ask for a snapshot here (e.g. JVPPBPORT_TEST_CATCHLOG when a
// rare Pokémon shows up); taken at the next frame's start.
static int sSnapshotRequested;
void PortRequestSnapshot(void)
{
    sSnapshotRequested = 1;
}

static void HandleEvents(void)
{
    SDL_Event event;

    if (FrameListed(getenv("JVPPBPORT_SNAPSHOT"), sFrameCount) || sSnapshotRequested)
    {
        sSnapshotRequested = 0;
        BugSnapshot();
    }
    if (!sHeadless && !PortTouchEnabled() && FrameListed(getenv("JVPPBPORT_FULLSCREEN"), sFrameCount))
        ToggleFullscreen();  // test mode: as F11 at those frames
    while (!sHeadless && PortPollEvent(&event))
    {
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_F12)
        {
            BugSnapshot();
            continue;
        }
        PortInputEvent(&event);
    }
    REG_KEYINPUT = KEYS_MASK & ~PortReadInput(sFrameCount);  // the GBA register reads 0 for "pressed"
}

static void WaitForNextFrame(void)
{
    Uint64 freq = SDL_GetPerformanceFrequency();
    Uint64 frameTicks = (Uint64)(freq / GBA_FPS);
    Uint64 now = SDL_GetPerformanceCounter();

    if (sNextFrameTime == 0 || now > sNextFrameTime + frameTicks * 4)
        sNextFrameTime = now;  // first frame, or we fell far behind: resync
    sNextFrameTime += frameTicks;
    while ((now = SDL_GetPerformanceCounter()) < sNextFrameTime)
    {
        Uint64 msLeft = (sNextFrameTime - now) * 1000 / freq;
        if (msLeft > 1)
            SDL_Delay((Uint32)(msLeft - 1));
    }
}

static int InterruptEnabled(u16 flag)
{
    return (IO16(REG_OFFSET_IME) & 1) && (IO16(REG_OFFSET_IE) & flag);
}

void PortVBlankIntrWait(void)
{
    int line;

#ifdef JVPPBPORT_IOS
    // In the background: keep pumping events (not drawing) until the app is back.
    WaitWhileInBackground();
#endif
    TimeMark(TIME_GAME);
    // Draw the visible lines. The game's VCount handler changes registers
    // partway down the screen (shop panel, cutscene bars), so it runs at its
    // chosen line, after that line is drawn (it waits for HBlank first).
    PortRenderBegin(sFrame);
    for (line = 0; line < PORT_SCREEN_HEIGHT; line++)
    {
        u16 dispstat = IO16(REG_OFFSET_DISPSTAT) & ~(DISPSTAT_VBLANK | DISPSTAT_HBLANK | DISPSTAT_VCOUNT);

        IO16(REG_OFFSET_VCOUNT) = line;
        IO16(REG_OFFSET_DISPSTAT) = dispstat;
        PortRenderScanline(line);

        if ((dispstat >> 8) == line)
        {
            IO16(REG_OFFSET_DISPSTAT) = dispstat | DISPSTAT_VCOUNT | DISPSTAT_HBLANK;
            if ((dispstat & DISPSTAT_VCOUNT_INTR) && InterruptEnabled(INTR_FLAG_VCOUNT) && *gVCountIntrFuncPtr)
                (*gVCountIntrFuncPtr)();
        }
    }

    PortRenderEnd();
    TimeMark(TIME_DRAW);
    PortDrawTexts(sFrame);
    PortConfirmFrame();
    PortConfirmDraw(sFrame);
    PortRetroFrame();
    PortRetroDraw(sFrame, PortCanvasWidth(), PortCanvasHeight());
    TimeMark(TIME_EXTRAS);
    PortPresent(sFrame, PortCanvasWidth(), PortCanvasHeight());
    TimeMark(TIME_SHOW);

    sFrameCount++;
    PortTestHooks(sFrameCount);
    // Test mode: swap the field of the game that is starting, during Field
    // Select's fade-out (its state 2): the choice is final by then, and the
    // board hasn't started loading. These gMain members are near its start,
    // where the PC and GBA layouts agree.
    if (sTestField >= 0 && gMain.mainState == STATE_FIELD_SELECT && gMain.subState == 2)
    {
        gMain.tempField = gMain.selectedField = sTestField;
        gMain.isBonusField = sTestField >= FIELD_BONUS_START;
        gMain.continueFromSave = FALSE;
        sTestField = -1;
    }
    if (FrameListed(sShots, sFrameCount))
        SaveScreenshot();
    if (sExitFrame && sFrameCount >= sExitFrame)
        PortExit(0);

    HandleEvents();
    TimeMark(TIME_EXTRAS);
    if (!sFast)
        WaitForNextFrame();
    TimeMark(TIME_WAIT);
    TimeFrameDone();

    PortAudioFrame();

    IO16(REG_OFFSET_VCOUNT) = PORT_SCREEN_HEIGHT;
    IO16(REG_OFFSET_DISPSTAT) = (IO16(REG_OFFSET_DISPSTAT) & ~(DISPSTAT_HBLANK | DISPSTAT_VCOUNT)) | DISPSTAT_VBLANK;
    if ((IO16(REG_OFFSET_DISPSTAT) & DISPSTAT_VBLANK_INTR) && InterruptEnabled(INTR_FLAG_VBLANK) && *gVBlankIntrFuncPtr)
        (*gVBlankIntrFuncPtr)();
}

uint32_t PortCurrentFrame(void)
{
    return sFrameCount;
}

void PortSoftReset(void)
{
    PortRetroReset();
    longjmp(sResetJump, 1);
}

int main(int argc, char **argv)
{
#ifdef __ANDROID__
    if (!gPortForkedCopy)
        PortAndroidTestEnv();
#endif
    sShots = getenv("JVPPBPORT_SHOTS");
    sFast = getenv("JVPPBPORT_FAST") != NULL;
    sTestField = getenv("JVPPBPORT_TEST_FIELD") ? (int)strtol(getenv("JVPPBPORT_TEST_FIELD"), NULL, 10) : -1;
    sExitFrame = getenv("JVPPBPORT_EXIT") ? strtoul(getenv("JVPPBPORT_EXIT"), NULL, 10) : 0;
    gPortStaticView = getenv("JVPPBPORT_GBAVIEW") == NULL;
    PortSystemInit();
    if (!gPortForkedCopy)
    {
        fprintf(stderr, "%s %s\n", PORT_NAME, PORT_VERSION);
        PortLogDataDir();
    }
    sHeadless = gPortForkedCopy;
    if (!sHeadless)
        InitWindow();
    PortSetup();
    PortInputInit();
#if defined(JVPPBPORT_IOS)
    if (!sHeadless)
        PortAudioInit(sFast);  // the hidden table-picture copy makes no sound (and must not start CoreAudio)
#else
    PortAudioInit(sFast);
#endif
    if (!sHeadless && !sHiddenWindow)
        PortRetroStart();
    REG_KEYINPUT = KEYS_MASK;
    setjmp(sResetJump);
    AgbMain();
    return 0;
}

// The start of a hidden copy of the program (gamedata.c, after setting its
// JVPPBPORT_ settings): on Android it was made with fork(), on iOS it runs in
// this process. It runs the game again from the start, without a window.
// Leaves with PortExit.
void PortRunForkedCopy(void)
{
    gPortForkedCopy = 1;
    PortSettingsForget();
    PortSaveForget();
    main(0, NULL);
    PortExit(1);
}
