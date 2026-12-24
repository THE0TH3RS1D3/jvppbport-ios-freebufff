// JVPPBPort: which part of the game's picture each screen shows.
//
// The renderer (ppu.c) always draws the whole 256x448 canvas. This file
// picks the rectangle of it that is shown:
//   VIEW WHOLE   the whole canvas, the whole table standing still.
//   VIEW CAMERA  the table fills the screen's width and the picture follows
//                the ball, for screens that aren't tall (square and 16:9
//                handhelds). As many lines as the screen's shape has room
//                for, never fewer than the GBA's 160. It follows the game's
//                own camera (which the game always moves), centered on it.
// And with a second screen (Android handhelds with two, android.c):
//   DUAL SPLIT   the table runs across both screens: its upper part on the
//                top one, the flippers on the bottom one, at the same real size.
//   DUAL SCORE   the table on one screen, the score, the ball count and so
//                on, with big flipper buttons, on the other (second.c).
// Things that don't belong to the table's surface are put where the shown
// part is: the score row and the timer (PortHudSpot), pop-ups (PortPopupSpot).
// Only drawing changes: the game never knows.
//
// Settings: jvppbport.ini [Display] View (Whole, Camera), DualScreen (Off,
// Split, Score), SwapScreens (0, 1), HingeGap (lines), TopSize (%), Rotation. Without a choice: CAMERA on touch
// devices whose screen is square or wider, WHOLE elsewhere; OFF (the other
// screen is left alone).
//
// Test mode: JVPPBPORT_SECOND=1280x960 pretends there is a second screen of
// that size (1280x960@400,381: both screens' dpi too); its picture is saved as second_<frame>.bmp with the screenshots.
#include "jvppbport_layout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "global.h"
#include "main.h"
#include "constants/fields.h"
#include "jvppbport.h"

#define SLIDE_SPEED 8  // lines per frame the bottom screen moves to show a scene

static int sView = -1, sDual = -1, sSwap = -1;
static int sAreaW, sAreaH;        // the window pixels the game's picture has
static int sSecondW, sSecondH;    // the second screen (0: none)
static float sMainDpi, sSecondDpi;
static struct PortRect sMain = {0, 0, PORT_CANVAS_WIDTH, PORT_CANVAS_HEIGHT};
static struct PortRect sSecond;
static int sSecondKind;
static int sSplitLine;            // SPLIT: the first line of the bottom screen

// ---- Settings ----

int PortViewMode(void)
{
    if (!gPortStaticView)
        return PORT_VIEW_WHOLE;
    if (sView < 0)
    {
        const char *s = PortSettingGet("Display", "View");

        if (s)
            sView = SDL_strcasecmp(s, "Camera") == 0 ? PORT_VIEW_CAMERA : PORT_VIEW_WHOLE;
    }
    if (sView < 0)  // no choice made: by the screen's shape
        return PortTouchWide() ? PORT_VIEW_CAMERA : PORT_VIEW_WHOLE;
    return sView;
}

// The menus are the port's tall ones (layouts.c). On touch screens that are
// square or wider they'd be small, so the GBA's own fill the screen there.
int PortTallMenus(void)
{
    return gPortStaticView && !PortTouchWide();
}

void PortSetViewMode(int mode)
{
    sView = mode;
    PortSettingSet("Display", "View", mode == PORT_VIEW_CAMERA ? "Camera" : "Whole");
    PortSettingsSave();
}

// Square or wider: the cabinet strip doesn't go under the table there.
int PortWideScreen(int w, int h)
{
    return w * 10 >= h * 9;
}

int PortSecondScreen(void)
{
    static int tested;

    if (!tested++)
    {
        const char *s = getenv("JVPPBPORT_SECOND");
        int w, h;
        float dpi = 0, dpi2 = 0;

        if (s && sscanf(s, "%dx%d@%f,%f", &w, &h, &dpi, &dpi2) >= 2)
        {
            PortSecondArea(w, h, dpi, dpi2, 0, 0, getenv("JVPPBPORT_MODEL"));
            PortSecondApply();
        }
    }
    return gPortStaticView && sSecondW > 0;
}

static int sPanelW, sPanelH;
static char sModel[96];
static struct { int w, h, mainW, mainH; float mainDpi, secondDpi; int set; char model[96]; } sNewArea;
static SDL_SpinLock sNewAreaLock;

// The second screen's size (0, 0: gone), and both screens' real pixels per
// inch (0: not known). Android calls this on its own thread, so it's only
// put to use between frames (PortSecondApply).
void PortSecondArea(int w, int h, float mainDpi, float secondDpi, int mainW, int mainH, const char *model)
{
    SDL_LockSpinlock(&sNewAreaLock);
    sNewArea.w = w;
    sNewArea.h = h;
    sNewArea.mainDpi = mainDpi;
    sNewArea.secondDpi = secondDpi;
    sNewArea.mainW = mainW;
    sNewArea.mainH = mainH;
    SDL_strlcpy(sNewArea.model, model ? model : "", sizeof(sNewArea.model));
    sNewArea.set = 1;
    SDL_UnlockSpinlock(&sNewAreaLock);
}

void PortSecondApply(void)
{
    SDL_LockSpinlock(&sNewAreaLock);
    if (sNewArea.set)
    {
        sSecondW = sNewArea.w;
        sSecondH = sNewArea.h;
        sMainDpi = sNewArea.mainDpi;
        sSecondDpi = sNewArea.secondDpi;
        sPanelW = sNewArea.mainW;
        sPanelH = sNewArea.mainH;
        SDL_strlcpy(sModel, sNewArea.model, sizeof(sModel));
        sNewArea.set = 0;
        fprintf(stderr, "JVPPBPort: second screen %dx%d, %.1f dpi (first %.1f dpi)\n", sSecondW, sSecondH, sSecondDpi, sMainDpi);
    }
    SDL_UnlockSpinlock(&sNewAreaLock);
}

void PortSecondSize(int *w, int *h)
{
    *w = sSecondW;
    *h = sSecondH;
}

// What was chosen, also while there's no second screen.
int PortDualChoice(void)
{
    if (sDual < 0)
    {
        const char *s = PortSettingGet("Display", "DualScreen");

        sDual = !s ? PORT_DUAL_OFF : SDL_strcasecmp(s, "Split") == 0 ? PORT_DUAL_SPLIT
              : SDL_strcasecmp(s, "Score") == 0 ? PORT_DUAL_SCORE : PORT_DUAL_OFF;
    }
    return sDual;
}

int PortDualMode(void)
{
    return PortSecondScreen() ? PortDualChoice() : PORT_DUAL_OFF;
}

// The scale the screen is laid out for. SPLIT always fills both screens with
// their halves of the table: a chosen 1X, 2X... counts as SNAP FILL there.
int PortLayoutScale(void)
{
    int n = PortScaleMode();

    return n > 0 && PortDualMode() == PORT_DUAL_SPLIT ? PORT_SCALE_SNAP : n;
}

void PortSetDualMode(int mode)
{
    static const char *const names[] = {"Off", "Split", "Score"};

    sDual = mode;
    PortSettingSet("Display", "DualScreen", names[mode]);
    PortSettingsSave();
    if (PortTouchEnabled())
        PortTouchRelayout();  // (PortLayoutScale)
}

// The window is on the bottom screen and the second screen is the top one
// (if the device gives them to us that way round).
int PortSwapScreens(void)
{
    if (sSwap < 0)
        sSwap = PortSettingGetInt("Display", "SwapScreens", 0) != 0;
    return sSwap;
}

void PortSetSwapScreens(int on)
{
    sSwap = on != 0;
    PortSettingSetInt("Display", "SwapScreens", sSwap);
    PortSettingsSave();
}

// ---- Rotation (Android) ----
// [Display] Rotation = Portrait, Landscape. Fixed, never by how the device is
// held. Nothing chosen yet: the way the device is built (JVPPBActivity.java).
static int sRotation = -1;

int PortRotationChoice(void)
{
    if (sRotation < 0)
    {
        const char *s = PortSettingGet("Display", "Rotation");

        sRotation = !s ? PORT_ROTATION_UNSET : SDL_strcasecmp(s, "Portrait") == 0 ? PORT_ROTATION_PORTRAIT
                  : SDL_strcasecmp(s, "Landscape") == 0 ? PORT_ROTATION_LANDSCAPE : PORT_ROTATION_UNSET;
    }
    return sRotation;
}

int PortRotation(void)
{
    if (PortRotationChoice() != PORT_ROTATION_UNSET)
        return sRotation;
    return PortTouchWide() ? PORT_ROTATION_LANDSCAPE : PORT_ROTATION_PORTRAIT;
}

void PortSetRotation(int mode)
{
    sRotation = mode;
    PortSettingSet("Display", "Rotation", mode == PORT_ROTATION_LANDSCAPE ? "Landscape" : "Portrait");
    PortSettingsSave();
    PortAndroidRotate(mode);
}

// ---- The hinge (SPLIT) ----
// [Display] HingeGap = 0-48: so many lines of the table are left out between
// the screens, as if they were behind the hinge, so that what crosses it goes
// on in a straight line. (The whole hinge would be 75-85 lines on a Retroid
// Pocket Duo Lite, too much of the table to hide.) The rest gets bigger.
// Panel pixels per inch, main and secondary. Use the panel specs instead
// of Android's reported density, which can be identical on different panels.
// Keep names stable: they are also the [Display] SplitPreset values.
static const struct { const char *name; float main, second; } sPresets[] = {
    {"AUTO", 0, 0},
    {"AYN THOR", 367.2f, 419.5f},
    {"DUO", 400.5f, 355.6f},
    {"DUO LITE", 400.5f, 381.0f},
    {"RG DDS", 300, 300},
    {"RG DS", 200, 200},
    {"POCKET DS", 314.7f, 256},
    {"MANUAL", 0, 0}
};
static int sPreset = -1;

int PortPresetCount(void)
{
    return sizeof(sPresets) / sizeof(sPresets[0]);
}

const char *PortPresetName(int preset)
{
    return sPresets[preset].name;
}

static struct PortCalibration sManual;
static int sManualSaved;

static int ReadPreset(const char *key, int limit)
{
    const char *name = PortSettingGet("Display", key);
    for (int i = 1; name && i < limit; i++)
        if (!SDL_strcasecmp(name, PortPresetName(i)))
            return i;
    return PORT_AUTO;
}

int PortSplitPreset(void)
{
    if (sPreset < 0)
    {
        sPreset = ReadPreset("SplitPreset", PortPresetCount());
        sManual.top = SDL_clamp(PortSettingGetInt("Display", "TopSize", 100), PORT_TOP_MIN, 100);
        sManual.bottom = SDL_clamp(PortSettingGetInt("Display", "BottomSize", 100), PORT_TOP_MIN, 100);
        sManual.gap = SDL_clamp(PortSettingGetInt("Display", "HingeGap", PORT_DEFAULT_GAP), 0, PORT_GAP_MAX);
        sManualSaved = PortSettingGet("Display", "ManualBase") != NULL;
        sManual.base = sManualSaved ? ReadPreset("ManualBase", PORT_MANUAL)
                     : sPreset == PORT_MANUAL ? PORT_AUTO : sPreset;
        // An older install may already have a custom hinge or top size.
        if (!sManualSaved && (sManual.top != 100 || sManual.bottom != 100 || sManual.gap != PORT_DEFAULT_GAP))
            sPreset = PORT_MANUAL;
        if (sPreset == PORT_MANUAL)
            sManualSaved = 1;
    }
    return sPreset;
}

struct PortCalibration PortCalibration(void)
{
    PortSplitPreset();
    return sManual;
}

void PortSetSplitPreset(int preset, struct PortCalibration manual)
{
    // Until MANUAL is used, start it from the last confirmed preset.
    if (preset == PORT_MANUAL || manual.base != sManual.base || manual.top != sManual.top
        || manual.bottom != sManual.bottom || manual.gap != sManual.gap)
        sManualSaved = 1;
    if (!sManualSaved)
        manual.base = preset;
    sPreset = preset;
    sManual = manual;
    PortSettingSet("Display", "SplitPreset", PortPresetName(preset));
    if (sManualSaved)
    {
        PortSettingSet("Display", "ManualBase", PortPresetName(manual.base));
        PortSettingSetInt("Display", "TopSize", manual.top);
        PortSettingSetInt("Display", "BottomSize", manual.bottom);
        PortSettingSetInt("Display", "HingeGap", manual.gap);
    }
    PortSettingsSave();
}

int PortTopSize(void) { return PortSplitPreset() == PORT_MANUAL ? sManual.top : 100; }
int PortBottomSize(void) { return PortSplitPreset() == PORT_MANUAL ? sManual.bottom : 100; }
int PortHingeGap(void) { return PortSplitPreset() == PORT_MANUAL ? sManual.gap : PORT_DEFAULT_GAP; }

// Match the real panel pair, independent of rotation, window insets and SWAP.
// Avoid mistaking a phone connected to an external monitor for a handheld.
static int AutoPreset(void)
{
    int w = sPanelW ? sPanelW : sAreaW, h = sPanelH ? sPanelH : sAreaH;
    int x = SDL_max(w, h), y = SDL_min(w, h);
    int a = SDL_max(sSecondW, sSecondH), b = SDL_min(sSecondW, sSecondH);

    if (x == 1920 && y == 1080)
    {
        if (a == 1240 && b == 1080)
            return PORT_THOR;
        if (a == 1280 && b == 960)
        {
            // Same pixel counts, different physical widths. Prefer the model.
            if (SDL_strcasestr(sModel, "lite"))
                return PORT_LITE;
            if (SDL_strcasestr(sModel, "duo"))
                return PORT_DUO;
            if (sMainDpi > 390 && sMainDpi < 410)
            {
                if (sSecondDpi > 345 && sSecondDpi < 366)
                    return PORT_DUO;
                if (sSecondDpi > 371 && sSecondDpi < 390)
                    return PORT_LITE;
            }
        }
    }
    if (x == 1200 && y == 720 && a == 960 && b == 720)
        return PORT_DDS;
    if (x == 640 && y == 480 && a == 640 && b == 480)
        return PORT_DS;
    if (x == 1920 && y == 1080 && a == 1024 && b == 768)
        return PORT_POCKET;
    return PORT_AUTO;
}

static int CanEstimate(void)
{
    return sMainDpi >= 100 && sMainDpi <= 800 && sSecondDpi >= 100 && sSecondDpi <= 800
        && sMainDpi < 2 * sSecondDpi && sSecondDpi < 2 * sMainDpi && sMainDpi != sSecondDpi;
}

const char *PortAutoName(void)
{
    int preset = AutoPreset();
    return preset ? PortPresetName(preset) : CanEstimate() ? "ESTIMATED" : "FALLBACK";
}

static int EffectivePreset(void)
{
    int preset = PortSplitPreset();
    if (preset == PORT_MANUAL)
        preset = sManual.base;
    return preset ? preset : AutoPreset();
}

// ---- This frame's rectangles ----

// The window pixels there are for the game's picture (platform.c, touch.c).
void PortViewArea(int w, int h)
{
    sAreaW = w;
    sAreaH = h;
}

static int Clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

// How many lines of the table CAMERA shows: the screen's height at the scale
// that fills its width (or at the whole-number scale chosen).
static int CameraLines(void)
{
    int n = PortLayoutScale(), lines;

    if (sAreaW <= 0 || sAreaH <= 0)
        return PORT_CANVAS_HEIGHT;
    if (n == PORT_SCALE_SNAP)
    {
        n = sAreaW / PORT_CANVAS_WIDTH;
        if (n > sAreaH / PORT_SCREEN_HEIGHT)
            n = sAreaH / PORT_SCREEN_HEIGHT;
    }
    lines = n > 0 ? sAreaH / n : (int)((long)PORT_CANVAS_WIDTH * sAreaH / sAreaW);
    return Clamp(lines, PORT_SCREEN_HEIGHT, PORT_CANVAS_HEIGHT);
}

// CAMERA would look different from WHOLE here: the whole table doesn't fill
// the screen's width.
int PortViewMatters(void)
{
    return CameraLines() < PORT_CANVAS_HEIGHT;
}

// SPLIT: the top screen's lines with the table at the same real size on both.
static int EvenSplitLines(void)
{
    int topH = PortSwapScreens() ? sSecondH : sAreaH, bottomH = PortSwapScreens() ? sAreaH : sSecondH;
    float topDpi = PortSwapScreens() ? sSecondDpi : sMainDpi, bottomDpi = PortSwapScreens() ? sMainDpi : sSecondDpi;
    float top = topH, bottom = bottomH;
    int lines = PORT_CANVAS_HEIGHT - PortHingeGap();

    int preset = EffectivePreset();
    if (preset)
    {
        topDpi = PortSwapScreens() ? sPresets[preset].second : sPresets[preset].main;
        bottomDpi = PortSwapScreens() ? sPresets[preset].main : sPresets[preset].second;
    }
    if (topDpi > 0 && bottomDpi > 0)
        top /= topDpi, bottom /= bottomDpi;
    if (top + bottom <= 0)
        return lines / 2;
    return Clamp((int)(lines * top / (top + bottom) + 0.5f), PORT_SPLIT_MIN, lines - PORT_SPLIT_MIN);
}

// SPLIT: how many lines the top screen shows, so that both show the table
// at the same real size. With SNAP FILL the split moves a little, to where the
// main screen is filled at a whole number (the nearest to the same real size).
static int SplitLines(void)
{
    int n = PortLayoutScale(), lines = EvenSplitLines(), both = PORT_CANVAS_HEIGHT - PortHingeGap(), mine;

    if (n == 0 || sAreaW <= 0 || sAreaH <= 0)
        return lines;
    mine = PortSwapScreens() ? both - lines : lines;
    n = (sAreaH + mine / 2) / mine;
    if (n > sAreaW / PORT_CANVAS_WIDTH)
        n = sAreaW / PORT_CANVAS_WIDTH;
    if (n < 1)
        return lines;
    mine = Clamp(sAreaH / n, PORT_SPLIT_MIN, both - PORT_SPLIT_MIN);
    return PortSwapScreens() ? both - mine : mine;
}

// Pick one physical size that fits both panels. In particular, the Thor's
// lower panel can run out of width even when the heights match perfectly.
// SNAP still selects the split line. Matching widths can need a fraction.
float PortPresetScale(int second)
{
    int preset = EffectivePreset();
    float mainFit, secondFit, inches;

    float mainDpi = preset ? sPresets[preset].main : sMainDpi;
    float secondDpi = preset ? sPresets[preset].second : sSecondDpi;

    if ((!preset && !CanEstimate()) || !sSplitLine || sAreaW <= 0 || sAreaH <= 0 || sSecondW <= 0 || sSecondH <= 0)
        return 0;
    mainFit = SDL_min((float)sAreaW / sMain.w, (float)sAreaH / sMain.h);
    secondFit = SDL_min((float)sSecondW / sSecond.w, (float)sSecondH / sSecond.h);
    inches = SDL_min(mainFit / mainDpi, secondFit / secondDpi);
    return inches * (second ? secondDpi : mainDpi);
}

static struct PortRect Rows(int y, int h)
{
    struct PortRect r = {0, y, PORT_CANVAS_WIDTH, h};

    return r;
}

static void SetSplit(int top, int bottomY)
{
    struct PortRect upper = Rows(0, top), lower = Rows(bottomY, PORT_CANVAS_HEIGHT - top - PortHingeGap());

    sMain = PortSwapScreens() ? lower : upper;
    sSecond = PortSwapScreens() ? upper : lower;
    sSecondKind = PORT_SECOND_TABLE;
}

// A main board is being drawn; `camera`: the board line at the top of the
// game's own 160-line screen. Call before asking for PortPopupSpot/PortHudSpot.
void PortViewTable(int camera, int framed, int snap)
{
    static int bottomY;

    sSecondKind = PortDualMode() == PORT_DUAL_SCORE ? PORT_SECOND_SCORE : PORT_SECOND_IDLE;
    if (PortDualMode() == PORT_DUAL_SPLIT)
    {
        // The bottom screen moves up a little while the game shows a scene
        // around its camera (a catch, the center hole), so it's in one piece.
        int top = SplitLines(), under = top + PortHingeGap(), h = PORT_CANVAS_HEIGHT - under, target = under;

        if (framed)
            target = Clamp(camera - (h - PORT_SCREEN_HEIGHT) / 2, 0, under);
        if (snap || sSplitLine != top)
            bottomY = target;
        bottomY = bottomY < target - SLIDE_SPEED ? bottomY + SLIDE_SPEED : bottomY > target + SLIDE_SPEED ? bottomY - SLIDE_SPEED : target;
        sSplitLine = top;
        SetSplit(top, bottomY);
        return;
    }
    sSplitLine = 0;
    if (PortViewMode() == PORT_VIEW_CAMERA)
    {
        int lines = CameraLines();

        sMain = Rows(Clamp(camera - (lines - PORT_SCREEN_HEIGHT) / 2, 0, PORT_CANVAS_HEIGHT - lines), lines);
    }
    else
        sMain = Rows(0, PORT_CANVAS_HEIGHT);
}

// Anything else on the game's 256x448 canvas: a bonus stage (its lines
// `top` to `bottom`), or the GBA's screen in the middle (a board loading).
void PortViewScene(int top, int bottom)
{
    sSplitLine = 0;
    sSecondKind = PortDualMode() != PORT_DUAL_OFF ? PORT_SECOND_SCORE : PORT_SECOND_IDLE;
    if (PortDualMode() == PORT_DUAL_SPLIT || PortViewMode() == PORT_VIEW_CAMERA)
    {
        int lines = CameraLines();

        if (PortDualMode() == PORT_DUAL_SPLIT && lines > 256)
            lines = 256;
        if (lines < bottom - top)
            lines = bottom - top;
        if (PortDualMode() == PORT_DUAL_SPLIT && PortLayoutScale() == PORT_SCALE_SNAP && sAreaH > 0)
        {
            // A few more lines around it, so the whole number fills the height.
            int n = sAreaW / PORT_CANVAS_WIDTH < sAreaH / lines ? sAreaW / PORT_CANVAS_WIDTH : sAreaH / lines;

            if (n > 0)
                lines = Clamp(sAreaH / n, lines, PORT_CANVAS_HEIGHT);
        }
        sMain = Rows(Clamp((top + bottom - lines) / 2, 0, PORT_CANVAS_HEIGHT - lines), lines);
    }
    else
        sMain = Rows(0, PORT_CANVAS_HEIGHT);
}

// A menu: all of its canvas (w x h).
void PortViewMenu(int w, int h)
{
    sMain = (struct PortRect){0, 0, w, h};
    sSecondKind = PORT_SECOND_IDLE;
    sSplitLine = 0;
}

const struct PortRect *PortViewRect(void)
{
    return &sMain;
}

// The second screen's picture: PORT_SECOND_*, and for TABLE its part of the canvas.
int PortSecondView(struct PortRect *r)
{
    *r = sSecond;
    return PortDualMode() == PORT_DUAL_OFF ? PORT_SECOND_IDLE : sSecondKind;
}

// The board line at the top of the 160-line screen that pop-ups are drawn
// in: the middle of what's shown. SPLIT: the upper screen's, but things to
// answer (the pause panel, the shops, prompts) on the lower one.
int PortPopupSpot(int answer)
{
    if (sSplitLine)
        return answer ? (sSplitLine + PortHingeGap() + PORT_CANVAS_HEIGHT - PORT_SCREEN_HEIGHT) / 2 : (sSplitLine - PORT_SCREEN_HEIGHT) / 2;
    return sMain.y + (sMain.h - PORT_SCREEN_HEIGHT) / 2;
}

// The lines the score row and the timer belong to: the bottom and the top of
// the part of the table shown. FALSE: they stay at the table's own places.
int PortHudFollows(int *top, int *bottom)
{
    *top = sMain.y;
    *bottom = sMain.y + sMain.h;
    return !sSplitLine && sMain.h < PORT_CANVAS_HEIGHT;
}

// The score row is on the second screen instead.
int PortHudRowHidden(void)
{
    return sSecondKind == PORT_SECOND_SCORE && PortDualMode() == PORT_DUAL_SCORE;
}
