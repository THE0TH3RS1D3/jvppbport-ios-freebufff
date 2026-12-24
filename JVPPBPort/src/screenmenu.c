// JVPPBPort: what the port adds to the Options screen in place of the GBA's
// BUTTON CONFIG box and under it (drawn by ppu.c, worked by src/options.c and
// mouse.c): a row of page tabs, and under it the boxes of the page shown.
// (Until 0.4.0 all the boxes were one long list.) Left/Right on the tab row,
// L/R anywhere or a tap on a tab change the page.
//   page SOUND
//     box SOUND
//       MUSIC   < slider >   the music's level, 0 (off) to 10 (audio.c)
//       EFFECTS < slider >   everything else's: sound effects, cries
//                            (both take effect at once, kept in the .ini)
//       LOW LATENCY < ON / OFF >   Android audio stream request
//   page CONTROLS
//     box PINBALL KEYS (in place of BUTTON CONFIG's TYPE A-D and EDIT: one set
//     of keys, each action free to change)
//       TOUCH   < BUTTONS / PLAIN / ZONES / OFF >   touch screens only: the
//                              on-screen flipper and pause buttons (PLAIN: the
//                              same without flipper pictures), or the screen's
//                              halves as flippers, or neither (touch.c)
//       (the name tabs, KEYS and PAD, are its first row: below)
//       LEFT FLIPPER ... TILT UP   the keys of each pinball action (input.c); A sets them
//       DEFAULTS    A puts the default keys back
//     box MENU KEYS
//       UP ... R    the keys of each menu action (input.c); A sets them
//       SAVE AND QUIT  (PC) saves a game in progress and closes the program
//       DEFAULTS    A puts the default keys back
//   page SCREEN
//     box SCREEN
//       VIEW        < WHOLE / CAMERA >   the whole table, or the table filling
//                                        the screen, following the ball (view.c)
//       DUAL SCREEN < OFF / SPLIT / SCORE >  with a second screen: the table
//                                        across both, or the score on it (view.c)
//       SWAP        < OFF / ON >         the two screens' places changed over
//       ROTATION    < PORTRAIT / LANDSCAPE >  (Android, android.c)
//       PRESET      AUTO, fixed handheld or MANUAL. DETECTED shows AUTO's choice.
//       BASE        MANUAL starts from the last confirmed choice.
//       TOP SIZE, BOTTOM SIZE    70% ... 100% of each half in MANUAL
//       RESET TO BASE    reset both sizes and the hinge in MANUAL
//       HINGE GAP   < OFF / 8 ... 48 >   SPLIT: table lines hidden behind the hinge
//       FULLSCREEN  < OFF / ON >         borderless fullscreen, as Alt+Enter or
//                                        F11 (platform.c; not on touch screens)
//       TATE MODE   < OFF / ON / REVERSE >   the picture turned for a monitor on
//                                        its side (platform.c; not on touch screens)
//       FILTER      < OFF / LCD / GBA / SHARP >  the LCD filter (lcd.c)
//       SCALE       < FILL / SNAP FILL / 1X / 2X ... >  the picture's scale (platform.c, touch.c)
//       BONUS STAGE < ORIGINAL / FULL >  the GBA's moving window or the whole stage (layouts.c)
//       (a note under them: filters look best at whole-number scales)
//       CONFIRM CHANGES   puts this box's choices to use. Until then Left/Right
//                                        only change what's shown; leaving asks
//                                        SAVE CHANGES? A change to the picture
//                                        then asks KEEP CHANGES? and goes back
//                                        by itself without an answer (confirm.c).
//   page TROPHIES
//     box RETROACHIEVEMENTS (retro.c)
//       LOG IN                  opens the login window (retro.c)
//       ACHIEVEMENTS < OFF / ON >
//       LOG OUT
//   page EXTRAS
//     box E-READER
//       UNLOCK / LOCK E-READER EXCLUSIVES   A marks Chikorita, Cyndaquil,
//                 Totodile and Aerodactyl "shared" in the Pokédex, as a
//                 link would (src/save.c), or takes that back
// The key boxes have two name tabs, KEYS and PAD (both always reachable,
// rather than switching by the last device used, which confuses): the keyboard's keys or the controller's buttons are shown
// and set. The cursor stops on the tabs (a row without a line of its own):
// Left/Right/A there, Left/Right on any of the box's key rows, or a tap on
// a tab switches; opening Options puts back the usual one (input.c); DEFAULTS puts back the ones shown. The tab not shown is
// darker (ppu.c draws them).
// The page tabs start at the GBA screen's line 64, where BUTTON CONFIG's box
// was (with JVPPBPORT_GBAVIEW there is nothing of this, and the GBA's box stays).
// The rows shown are numbered together: the page tabs are row 0. On a row
// with a value (SCREEN's, TOUCH) Left/Right change it and A goes to the
// next one (wrapping round).
#include <stdio.h>
#include "jvppbport.h"

#define BOX_HEIGHT(rows) (24 + PortOptionsRowH() * (rows))  // top, rows, bottom and the frame under it
#define FIRST_ROW_Y 18                        // the first row's text, from the box's top

#define PANEL_TOP 64                          // BUTTON CONFIG's box's top line
#define MAX_BOXES 6
#define SCREEN_NOTE "LCD/GBA LOOK BEST AT 'SNAP FILL' OR 2X+"

static const char *const sFilterNames[PORT_LCD_COUNT] = {"OFF", "LCD", "GBA", "SHARP"};

// Lines per row: 11 on PC, where all the boxes have to fit the 448-line
// canvas; roomy on touch screens, for fingers (the screen then scrolls, ppu.c).
int PortOptionsRowH(void)
{
    return PortTouchEnabled() ? 18 : 11;
}

int PortPinballKeyRows(void)
{
    if (!gPortStaticView)
        return 0;
    return 1 + PortTouchEnabled() + PortPinballKeyCount() + 1;  // the tabs, TOUCH, the actions, DEFAULTS
}

// The PC's own menu items: EXIT on the main menu, the SAVE AND QUIT key
// (not on touch screens: apps aren't closed there; not with
// JVPPBPORT_GBAVIEW).
int PortPcMenus(void)
{
    return gPortStaticView && !PortTouchEnabled();
}

// SCREEN's rows, those that make sense here, in this order.
enum
{
    SCREEN_VIEW, SCREEN_DUAL, SCREEN_PRESET, SCREEN_BASE, SCREEN_SWAP,
    SCREEN_GAP, SCREEN_TOP, SCREEN_BOTTOM, SCREEN_RESET, SCREEN_ROTATION, SCREEN_FULLSCREEN, SCREEN_TATE, SCREEN_FILTER, SCREEN_BOTH, SCREEN_SCALE,
    SCREEN_BONUS, SCREEN_CONFIRM, SCREEN_ITEMS
};

static int ScreenItemShown(int item)
{
    switch (item)
    {
    case SCREEN_VIEW:
        return !PortTouchEnabled() || PortViewMatters();
    case SCREEN_DUAL:
    case SCREEN_PRESET:
    case SCREEN_SWAP:
    case SCREEN_GAP:
    case SCREEN_TOP:
    case SCREEN_BOTTOM:
    case SCREEN_BASE:
    case SCREEN_RESET:
    case SCREEN_BOTH:
        return PortSecondScreen();
    case SCREEN_ROTATION:
#ifdef __ANDROID__
        return PortTouchEnabled();
#else
        return 0;  // (Android only: JVPPBActivity.java)
#endif
    case SCREEN_FULLSCREEN:
    case SCREEN_TATE:
        return !PortTouchEnabled();
    }
    return 1;
}

int PortScreenRows(void)
{
    int item, n = 0;

    if (!gPortStaticView)
        return 0;  // JVPPBPORT_GBAVIEW: no room under the GBA screen
    for (item = 0; item < SCREEN_ITEMS; item++)
        n += ScreenItemShown(item);
    return n;
}

// SCREEN's row i.
static int ScreenItem(int i)
{
    int item;

    for (item = 0; item < SCREEN_CONFIRM; item++)
        if (ScreenItemShown(item) && i-- == 0)
            break;
    return item;
}

int PortMenuKeyRows(void)
{
    if (!gPortStaticView)
        return 0;
    return 1 + PortMenuKeyCount() + 1;  // the tabs, the actions, DEFAULTS
}

// SOUND's volume sliders and Android audio mode (not with JVPPBPORT_GBAVIEW).
static int SoundRows(void)
{
    if (!gPortStaticView)
        return 0;
#ifdef __ANDROID__
    return 2 + PortTouchEnabled();
#else
    return 2;
#endif
}

// E-READER's one row (not with JVPPBPORT_GBAVIEW).
static int EReaderRows(void)
{
    return gPortStaticView ? 1 : 0;
}

enum { BOX_SOUND, BOX_PINBALL, BOX_MENU, BOX_SCREEN, BOX_RETRO, BOX_EREADER, BOX_TABS };

static const char *const sBoxNames[MAX_BOXES] = {"SOUND", "PINBALL KEYS", "MENU KEYS", "SCREEN", "RETROACHIEVEMENTS", "E-READER"};
static const char *const sPadBoxNames[MAX_BOXES] = {NULL, "PINBALL PAD", "MENU PAD", NULL, NULL, NULL};

// ---- The pages ----

enum { PAGE_SOUND, PAGE_CONTROLS, PAGE_SCREEN, PAGE_TROPHIES, PAGE_EXTRAS, PAGES };
static const char *const sPageNames[PAGES] = {"SOUND", "CONTROLS", "SCREEN", "TROPHIES", "EXTRAS"};
static const int8_t sBoxPage[MAX_BOXES] = {PAGE_SOUND, PAGE_CONTROLS, PAGE_CONTROLS, PAGE_SCREEN, PAGE_TROPHIES, PAGE_EXTRAS};
static int sPage;  // (stays as it was left, until the program closes)

#define PAGE_TAB_X 41     // the first tab's left edge (right of the hand cursor)
#define PAGE_TAB_END 233  // the last one's right edge

int PortOptionsPageCount(void)
{
    return gPortStaticView ? PAGES : 0;
}

int PortOptionsPage(void)
{
    return sPage;
}

void PortOptionsSetPage(int page)
{
    sPage = (page + PAGES) % PAGES;
}

// Lines of the tab row (with the gap to the first box).
int PortOptionsTabsHeight(void)
{
    return !gPortStaticView ? 0 : PortTouchEnabled() ? 26 : 17;
}

// Page tab `page`: its name and its place (GBA screen places).
const char *PortOptionsPageTab(int page, int *x, int *y, int *w, int *h)
{
    int i, text = 0, space, at = PAGE_TAB_X;

    // The names' widths, and the rest shared out between the tabs.
    for (i = 0; i < PAGES; i++)
        text += PortBoldTextWidth(sPageNames[i]);
    space = PAGE_TAB_END - PAGE_TAB_X - text;
    for (i = 0; i < page; i++)
        at += PortBoldTextWidth(sPageNames[i]) + space * (i + 1) / PAGES - space * i / PAGES;
    *x = at;
    *w = PortBoldTextWidth(sPageNames[page]) + space * (page + 1) / PAGES - space * page / PAGES - 1;
    *y = PANEL_TOP + 1;
    *h = PortOptionsTabsHeight() - 5;
    return sPageNames[page];
}

#define TAB_TEXT_X 17  // the first tab's name (as BUTTON CONFIG's)
#define TAB_STEP 14    // from a tab's name's end to the next tab's name (past its slanted edge)

static int BoxRows(int kind)
{
    if (sBoxPage[kind] != sPage)
        return 0;
    switch (kind)
    {
    case BOX_PINBALL:
        return PortPinballKeyRows();
    case BOX_SCREEN:
        return PortScreenRows();
    case BOX_MENU:
        return PortMenuKeyRows();
    case BOX_SOUND:
        return SoundRows();
    case BOX_RETRO:
        return gPortStaticView ? PortRetroRows() : 0;
    default:
        return EReaderRows();
    }
}

int PortOptionsRows(void)
{
    int kind, rows = gPortStaticView ? 1 : 0;  // the page tabs

    for (kind = 0; kind < MAX_BOXES; kind++)
        rows += BoxRows(kind);
    return rows;
}

int PortOptionsBoxCount(void)
{
    int kind, count = 0;

    for (kind = 0; kind < MAX_BOXES; kind++)
        count += BoxRows(kind) > 0;
    return count;
}

// A key box: its first row is its name tabs, which have no line of their own.
static int HasTabs(int kind)
{
    return kind == BOX_PINBALL || kind == BOX_MENU;
}

// The GBA screen line where the boxes start.
int PortOptionsPanelTop(void)
{
    return PANEL_TOP;
}

// The grey note above a box's last row, or NULL.
static const char *NoteFor(int kind)
{
    return kind == BOX_SCREEN ? SCREEN_NOTE : kind == BOX_RETRO ? PortRetroNote() : NULL;
}

// Box b (of those shown): its kind, first row, number of rows and top line
// (GBA screen lines, going on under the screen).
static int FindBox(int b, int *firstRow, int *rows, int *top)
{
    int kind;

    *firstRow = 1;  // (0: the page tabs)
    *top = PANEL_TOP + PortOptionsTabsHeight();
    for (kind = 0; kind < MAX_BOXES; kind++)
    {
        *rows = BoxRows(kind);
        if (*rows == 0)
            continue;
        if (b-- == 0)
            return kind;
        *firstRow += *rows;
        *top += BOX_HEIGHT(*rows - HasTabs(kind) + (NoteFor(kind) != NULL));
    }
    return -1;
}

// Its name, and the rows that have a line in it (not the name tabs).
void PortOptionsBox(int b, const char **name, int *firstRow, int *rows, int *top)
{
    int kind = FindBox(b, firstRow, rows, top);

    *name = sBoxNames[kind];
    *firstRow += HasTabs(kind);
    *rows -= HasTabs(kind);
}

// Box b's note (drawn as one more line under its rows), or NULL.
const char *PortOptionsBoxNote(int b)
{
    int first, rows, top;

    return NoteFor(FindBox(b, &first, &rows, &top));
}

// Box b's name tabs (1 or 2): their names, where their names start
// (GBA screen x) and which one is shown.
int PortOptionsBoxTabs(int b, const char *names[2], int textX[2], int *shown)
{
    int first, rows, top, kind = FindBox(b, &first, &rows, &top);

    names[0] = sBoxNames[kind];
    names[1] = sPadBoxNames[kind];
    textX[0] = TAB_TEXT_X;
    textX[1] = TAB_TEXT_X + PortBoldTextWidth(names[0]) + 1 + TAB_STEP;
    *shown = names[1] && PortPadTab(kind == BOX_MENU);
    return names[1] ? 2 : 1;
}

// Shows tab t of box b (a tap on it).
void PortOptionsSelectTab(int b, int t)
{
    int first, rows, top, kind = FindBox(b, &first, &rows, &top);

    if (kind == BOX_PINBALL || kind == BOX_MENU)
        PortSetPadTab(kind == BOX_MENU, t);
}

// The key boxes' rows before the actions (which count from 0).
#define TOUCH_ROW (-1)  // (PINBALL KEYS only)
#define TAB_ROW (-2)    // the name tabs

// Row r: its box's kind, and its place in that box (in PINBALL KEYS, the
// action; TOUCH_ROW and TAB_ROW for those rows).
static int RowKind(int row, int *index)
{
    int b, first, rows, top, kind;

    *index = 0;
    if (row == 0)
        return BOX_TABS;
    for (b = 0; (kind = FindBox(b, &first, &rows, &top)) >= 0; b++)
    {
        if (row < first + rows)
        {
            *index = row - first;
            if (HasTabs(kind))
                *index = *index == 0 ? TAB_ROW : *index - 1 - (kind == BOX_PINBALL && PortTouchEnabled());
            return kind;
        }
    }
    *index = 0;
    return -1;
}

// Lines of the page tabs and the page's boxes, from PortOptionsPanelTop().
int PortOptionsPanelHeight(void)
{
    int b, height = PortOptionsTabsHeight(), first, rows, top;
    const char *name;

    for (b = 0; b < PortOptionsBoxCount(); b++)
    {
        PortOptionsBox(b, &name, &first, &rows, &top);
        height += BOX_HEIGHT(rows + (PortOptionsBoxNote(b) != NULL));
    }
    return height;
}

// The same for the tallest page.
int PortOptionsTallestPage(void)
{
    int page = sPage, tallest = 0, h;

    for (sPage = 0; sPage < PAGES; sPage++)
    {
        h = PortOptionsPanelHeight();
        if (h > tallest)
            tallest = h;
    }
    sPage = page;
    return tallest;
}

// The GBA screen line where row r's text starts.
int PortOptionsRowY(int row)
{
    int b, first, rows, top;
    const char *name;

    if (row == 0)
    {
        int x, w, h;

        PortOptionsPageTab(0, &x, &top, &w, &h);
        return top + (h - 5) / 2;
    }
    for (b = 0; b < PortOptionsBoxCount(); b++)
    {
        PortOptionsBox(b, &name, &first, &rows, &top);
        if (row < first)
            return top + 4;  // its name tabs
        if (row < first + rows)
            // A box's note goes before its last row (CONFIRM CHANGES stays last).
            return top + FIRST_ROW_Y + (PortOptionsRowH() - 12) / 2 + PortOptionsRowH() * (row - first + (PortOptionsBoxNote(b) && row == first + rows - 1));
    }
    return 0;
}

// Row r is a key box's name tabs.
int PortOptionsRowIsTabs(int row)
{
    int i, kind = RowKind(row, &i);

    return kind >= 0 && HasTabs(kind) && i == TAB_ROW;
}

// Row r has a value between arrows (SCREEN's rows, TOUCH), not keys.
int PortOptionsRowHasArrows(int row)
{
    int i, kind = RowKind(row, &i);

    return (kind == BOX_SCREEN && ScreenItem(i) != SCREEN_CONFIRM && ScreenItem(i) != SCREEN_RESET) || (kind == BOX_PINBALL && i == TOUCH_ROW)
        || kind == BOX_SOUND || (kind == BOX_RETRO && PortRetroRowValue(i));
}

// Row r's slider level (SOUND's rows), or -1: ppu.c draws a bar of
// PORT_VOLUME_MAX steps between the arrows instead of a value.
int PortOptionsRowSlider(int row)
{
    int i, kind = RowKind(row, &i);

    if (kind != BOX_SOUND || i >= 2)
        return -1;
    return i == 0 ? PortMusicVolume() : PortEffectsVolume();
}

// Where a key row's keys are written (after the longest label in its box).
int PortOptionsRowKeysX(int row)
{
    int i;

    return RowKind(row, &i) == BOX_PINBALL ? 128 : 96;
}

// SCREEN's rows show what's being chosen; it's put to use by CONFIRM CHANGES
// (or SAVE on leaving).
static struct
{
    int view, dual, preset, swap, rotation, fullscreen, tate, filter, both, scale, bonus;
    struct PortCalibration manual;
} sPending;
static int sEdited;

static void PendingRead(void)
{
    if (sEdited)
        return;
    sPending.view = PortViewMode();
    sPending.dual = PortDualChoice();
    sPending.preset = PortSplitPreset();
    sPending.swap = PortSwapScreens();
    sPending.manual = PortCalibration();
    sPending.rotation = PortRotation();
    sPending.fullscreen = PortFullscreen();
    sPending.tate = PortTate();
    sPending.filter = PortLcdFilter();
    sPending.both = PortLcdBoth();
    sPending.scale = PortScaleMode();
    sPending.bonus = PortBonusFullChoice();
}

// SPLIT is (about to be) on.
static int SplitChosen(void)
{
    return PortSecondScreen() && sPending.dual == PORT_DUAL_SPLIT;
}

static int ManualChosen(void)
{
    return sPending.preset == PORT_MANUAL;
}

static int CalibrationEdited(void)
{
    struct PortCalibration saved = PortCalibration();
    return sPending.manual.base != saved.base || sPending.manual.top != saved.top
        || sPending.manual.bottom != saved.bottom || sPending.manual.gap != saved.gap;
}

static int PictureEdited(void)
{
    return sPending.fullscreen != PortFullscreen() || sPending.tate != PortTate()
        || sPending.filter != PortLcdFilter() || sPending.scale != PortScaleMode() || sPending.rotation != PortRotation();
}

// The choices that don't change this screen: no KEEP CHANGES? for them.
static int OtherEdited(void)
{
    return sPending.view != PortViewMode() || sPending.dual != PortDualChoice() || sPending.swap != PortSwapScreens()
        || sPending.preset != PortSplitPreset()
        || CalibrationEdited() || sPending.both != PortLcdBoth() || sPending.bonus != PortBonusFullChoice();
}

int PortOptionsEdited(void)
{
    return sEdited;
}

void PortOptionsDiscard(void)
{
    sEdited = 0;
}

// Puts the choices to use. Returns 1 if the KEEP CHANGES? window opened.
int PortOptionsApply(int leaveOnKeep)
{
    int ask;

    if (!sEdited)
        return 0;
    ask = PictureEdited();
    sEdited = 0;
    if (ask)
        PortConfirmBegin(leaveOnKeep);
    if (sPending.view != PortViewMode())
        PortSetViewMode(sPending.view);
    if (sPending.dual != PortDualChoice())
        PortSetDualMode(sPending.dual);
    if (sPending.preset != PortSplitPreset() || CalibrationEdited())
        PortSetSplitPreset(sPending.preset, sPending.manual);
    if (sPending.swap != PortSwapScreens())
        PortSetSwapScreens(sPending.swap);
    if (sPending.both != PortLcdBoth())
        PortSetLcdBoth(sPending.both);
    if (sPending.rotation != PortRotation())
        PortSetRotation(sPending.rotation);
    PortSetFullscreen(sPending.fullscreen);
    PortSetTate(sPending.tate);
    PortSetScaleMode(sPending.scale);
    PortSetLcdFilter(sPending.filter);
    if (sPending.bonus != PortBonusFullChoice())
        PortSetBonusFull(sPending.bonus);
    return ask;
}

const char *PortOptionsRowLabel(int row)
{
    int i, kind = RowKind(row, &i);

    if (kind == BOX_PINBALL && i == TOUCH_ROW)
        return "TOUCH";
    if (HasTabs(kind) && i == TAB_ROW)
        return "";  // (drawn with the box)
    if (kind == BOX_PINBALL)
        return i < PortPinballKeyCount() ? PortPinballKeyLabel(i) : "DEFAULTS";
    if (kind == BOX_MENU)
        return i < PortMenuKeyCount() ? PortMenuKeyLabel(i) : "DEFAULTS";
    if (kind == BOX_EREADER)
        return PortEReaderExclusivesShared() ? "LOCK E-READER EXCLUSIVES" : "UNLOCK E-READER EXCLUSIVES";
    if (kind == BOX_SOUND)
        return i == 0 ? "MUSIC" : i == 1 ? "EFFECTS" : "LOW LATENCY";
    if (kind == BOX_RETRO)
        return PortRetroRowLabel(i);
    if (kind == BOX_TABS)
        return "";  // (ppu.c draws them)
    switch (ScreenItem(i))
    {
    case SCREEN_VIEW:
        return "VIEW";
    case SCREEN_DUAL:
        return "DUAL SCREEN";
    case SCREEN_PRESET:
        return "PRESET";
    case SCREEN_SWAP:
        return "SWAP";
    case SCREEN_GAP:
        return "HINGE GAP";
    case SCREEN_TOP:
        return "TOP SIZE";
    case SCREEN_BOTTOM:
        return "BOTTOM SIZE";
    case SCREEN_BASE:
        PendingRead();
        return sPending.preset == PORT_AUTO ? "DETECTED" : "BASE";
    case SCREEN_RESET:
        return "RESET TO BASE";
    case SCREEN_ROTATION:
        return "ROTATION";
    case SCREEN_FULLSCREEN:
        return "FULLSCREEN";
    case SCREEN_TATE:
        return "TATE MODE";
    case SCREEN_FILTER:
        return "FILTER";
    case SCREEN_BOTH:
        return "FILTER ON";
    case SCREEN_BONUS:
        return "BONUS STAGE";
    case SCREEN_CONFIRM:
        return "CONFIRM CHANGES";
    }
    return "SCALE";
}

const char *PortOptionsRowValue(int row)
{
    static char text[32];
    int i, kind = RowKind(row, &i);

    if (kind == BOX_PINBALL && i == TOUCH_ROW)
    {
        switch (PortTouchControls())
        {
        case PORT_TOUCH_BUTTONS:
            return "BUTTONS";
        case PORT_TOUCH_PLAIN:
            return "PLAIN";
        case PORT_TOUCH_ZONES:
            return "ZONES";
        }
        return "OFF";
    }
    if (kind == BOX_SOUND && i == 2)
        return PortLowLatency() ? "ON" : "OFF";
    if (kind == BOX_SOUND)
    {
        int level = PortOptionsRowSlider(row);

        snprintf(text, sizeof(text), level ? "%d" : "OFF", level);  // (drawn as a bar)
        return text;
    }
    if (kind == BOX_RETRO)
        return PortRetroRowValue(i) ? PortRetroRowValue(i) : "";
    if (HasTabs(kind) && i == TAB_ROW)
        return "";
    if (kind != BOX_SCREEN)
    {
        text[0] = '\0';
        if (kind == BOX_PINBALL && i < PortPinballKeyCount())
            PortPinballKeyText(i, text, sizeof(text));
        else if (kind == BOX_MENU && i < PortMenuKeyCount())
            PortMenuKeyText(i, text, sizeof(text));
        return text;
    }
    PendingRead();
    switch (ScreenItem(i))
    {
    case SCREEN_VIEW:
        return sPending.view == PORT_VIEW_CAMERA ? "CAMERA" : "WHOLE";
    case SCREEN_DUAL:
        return sPending.dual == PORT_DUAL_SPLIT ? "SPLIT" : sPending.dual == PORT_DUAL_SCORE ? "SCORE" : "OFF";
    case SCREEN_PRESET:
        return PortPresetName(sPending.preset);
    case SCREEN_SWAP:
        return sPending.swap ? "ON" : "OFF";
    case SCREEN_BASE:
        if (sPending.preset == PORT_AUTO)
            return PortAutoName();
        return PortPresetName(ManualChosen() ? sPending.manual.base : sPending.preset);
    case SCREEN_RESET:
        return "";
    case SCREEN_TOP:
    case SCREEN_BOTTOM:
    {
        int size = ScreenItem(i) == SCREEN_TOP ? sPending.manual.top : sPending.manual.bottom;
        snprintf(text, sizeof(text), "%d%%", ManualChosen() ? size : 100);
        return text;
    }
    case SCREEN_GAP:
    {
        int gap = ManualChosen() ? sPending.manual.gap : PORT_DEFAULT_GAP;
        snprintf(text, sizeof(text), gap ? "%d" : "OFF", gap);
        return text;
    }
    case SCREEN_ROTATION:
        return sPending.rotation == PORT_ROTATION_LANDSCAPE ? "LANDSCAPE" : "PORTRAIT";
    case SCREEN_FULLSCREEN:
        return sPending.fullscreen ? "ON" : "OFF";
    case SCREEN_TATE:
        return sPending.tate == PORT_TATE_ON ? "ON" : sPending.tate == PORT_TATE_REVERSE ? "REVERSE" : "OFF";
    case SCREEN_FILTER:
        return sFilterNames[sPending.filter];
    case SCREEN_BOTH:
        return sPending.both ? "BOTH" : "MAIN";
    case SCREEN_BONUS:
        return sPending.bonus && !PortRetroOn() ? "FULL" : "ORIGINAL";
    case SCREEN_CONFIRM:
        return "";
    }
    if (sPending.scale == 0)
        return "FILL";
    if (sPending.scale == PORT_SCALE_SNAP || SplitChosen())
        return "SNAP FILL";
    snprintf(text, sizeof(text), "%dX", sPending.scale);
    return text;
}

// Left (dir -1), Right (1) or A (0) on row r. Returns 1 if that did something.
int PortOptionsRowChange(int row, int dir)
{
    int count, value, i, kind = RowKind(row, &i);

    if (kind == BOX_TABS)
    {
        if (dir == 0)
            return 0;
        PortOptionsSetPage(sPage + dir);
        return 1;
    }
    if (kind == BOX_RETRO)
        return PortRetroRowChange(i, dir);
    if (kind == BOX_PINBALL && i == TOUCH_ROW)
    {
        // BUTTONS, PLAIN, ZONES, OFF, round in that order (A goes on as Right does).
        static const int order[4] = {PORT_TOUCH_BUTTONS, PORT_TOUCH_PLAIN, PORT_TOUCH_ZONES, PORT_TOUCH_OFF};
        int at = 0;

        while (at < 3 && order[at] != PortTouchControls())
            at++;
        PortSetTouchControls(order[(at + (dir < 0 ? 3 : 1)) % 4]);
        return 1;
    }
    if (kind == BOX_SOUND && i == 2)
    {
        PortToggleLowLatency();
        return 1;
    }
    if (kind == BOX_SOUND)
    {
        // Left/Right: one step (A does nothing). Changing EFFECTS plays the
        // menu sound (options.c) at the new level, so it can be heard.
        int level = PortOptionsRowSlider(row) + dir;

        if (dir == 0 || level < 0 || level > PORT_VOLUME_MAX)
            return 0;
        if (i == 0)
            PortSetMusicVolume(level);
        else
            PortSetEffectsVolume(level);
        return 1;
    }
    if (kind == BOX_EREADER)
    {
        if (dir != 0)
            return 0;  // A only
        PortSetEReaderExclusivesShared(!PortEReaderExclusivesShared());
        return 1;
    }
    if ((kind == BOX_PINBALL || kind == BOX_MENU) && (dir != 0 || i == TAB_ROW))
    {
        // Left/Right: the other tab (KEYS, PAD).
        PortSetPadTab(kind == BOX_MENU, !PortPadTab(kind == BOX_MENU));
        return 1;
    }
    if (kind == BOX_PINBALL)
    {
        if (i < PortPinballKeyCount())
            PortKeyCaptureStart(i);
        else
            PortPinballKeysDefault();
        return 1;
    }
    if (kind == BOX_MENU)
    {
        if (i < PortMenuKeyCount())
            PortMenuKeyCaptureStart(i);
        else
            PortMenuKeysDefault();
        return 1;
    }
    if (ScreenItem(i) == SCREEN_CONFIRM)
    {
        if (dir != 0 || !sEdited)
            return 0;
        PortOptionsApply(0);
        return 1;
    }
    PendingRead();
    if (ScreenItem(i) == SCREEN_RESET && dir != 0)
        return 0;
    if (dir == 0)
        dir = 1;
    switch (ScreenItem(i))
    {
    case SCREEN_VIEW:
        sPending.view = !sPending.view;
        break;
    case SCREEN_DUAL:
        sPending.dual = (sPending.dual + dir + PORT_DUAL_COUNT) % PORT_DUAL_COUNT;
        break;
    case SCREEN_PRESET:
        if (!SplitChosen())
            return 0;
        count = PortPresetCount();
        sPending.preset = (sPending.preset + dir + count) % count;
        break;
    case SCREEN_SWAP:
        sPending.swap = !sPending.swap;
        break;
    case SCREEN_BASE:
        if (!SplitChosen() || !ManualChosen())
            return 0;
        sPending.manual.base = (sPending.manual.base + dir + PORT_MANUAL) % PORT_MANUAL;
        break;
    case SCREEN_RESET:
        if (!SplitChosen() || !ManualChosen())
            return 0;
        sPending.manual.top = sPending.manual.bottom = 100;
        sPending.manual.gap = PORT_DEFAULT_GAP;
        break;
    case SCREEN_TOP:
    case SCREEN_BOTTOM:
    {
        int *size = ScreenItem(i) == SCREEN_TOP ? &sPending.manual.top : &sPending.manual.bottom;
        value = *size + dir;
        if (!SplitChosen() || !ManualChosen() || value < PORT_TOP_MIN || value > 100)
            return 0;
        *size = value;
        break;
    }
    case SCREEN_GAP:
        if (!SplitChosen() || !ManualChosen())
            return 0;
        value = (sPending.manual.gap / PORT_GAP_STEP + dir) * PORT_GAP_STEP;
        if (value < 0 || value > PORT_GAP_MAX)
            return 0;
        sPending.manual.gap = value;
        break;
    case SCREEN_ROTATION:
        sPending.rotation = sPending.rotation == PORT_ROTATION_PORTRAIT ? PORT_ROTATION_LANDSCAPE : PORT_ROTATION_PORTRAIT;
        break;
    case SCREEN_FULLSCREEN:
        sPending.fullscreen = !sPending.fullscreen;
        break;
    case SCREEN_TATE:
        sPending.tate = (sPending.tate + dir + PORT_TATE_COUNT) % PORT_TATE_COUNT;
        break;
    case SCREEN_BONUS:
        if (PortRetroOn())
            return 0;
        sPending.bonus = !sPending.bonus;
        break;
    case SCREEN_FILTER:
        sPending.filter = (sPending.filter + dir + PORT_LCD_COUNT) % PORT_LCD_COUNT;
        break;
    case SCREEN_BOTH:
        if (sPending.filter == PORT_LCD_OFF || sPending.dual == PORT_DUAL_OFF)
            return 0;
        sPending.both = !sPending.both;
        break;
    default:
    {
        // In order: FILL, SNAP FILL, then the whole-number sizes that fit
        // (not with SPLIT, which always fills both screens).
        int min = PortScaleMin(), max = PortScaleMax();

        if (SplitChosen())
        {
            sPending.scale = sPending.scale == 0 ? PORT_SCALE_SNAP : 0;
            break;
        }
        count = 2 + (max >= min ? max - min + 1 : 0);
        value = sPending.scale == PORT_SCALE_SNAP ? 1 : sPending.scale == 0 ? 0 : 2 + sPending.scale - min;
        if (value < 0)
            value = 2;
        if (value >= count)
            value = count - 1;
        value = (value + dir + count) % count;
        sPending.scale = value == 1 ? PORT_SCALE_SNAP : value == 0 ? 0 : value - 2 + min;
        break;
    }
    }
    sEdited = PictureEdited() || OtherEdited();
    return 1;
}

// A SCREEN row whose shown value isn't in use yet (drawn yellow).
int PortOptionsRowEdited(int row)
{
    int i, kind = RowKind(row, &i);

    if (kind != BOX_SCREEN || !sEdited)
        return 0;
    switch (ScreenItem(i))
    {
    case SCREEN_VIEW:
        return sPending.view != PortViewMode();
    case SCREEN_DUAL:
        return sPending.dual != PortDualChoice();
    case SCREEN_PRESET:
        return sPending.preset != PortSplitPreset();
    case SCREEN_SWAP:
        return sPending.swap != PortSwapScreens();
    case SCREEN_BASE:
        return ManualChosen() && sPending.manual.base != PortCalibration().base;
    case SCREEN_TOP:
        return ManualChosen() && sPending.manual.top != PortCalibration().top;
    case SCREEN_BOTTOM:
        return ManualChosen() && sPending.manual.bottom != PortCalibration().bottom;
    case SCREEN_GAP:
        return ManualChosen() && sPending.manual.gap != PortCalibration().gap;
    case SCREEN_ROTATION:
        return sPending.rotation != PortRotation();
    case SCREEN_FULLSCREEN:
        return sPending.fullscreen != PortFullscreen();
    case SCREEN_TATE:
        return sPending.tate != PortTate();
    case SCREEN_FILTER:
        return sPending.filter != PortLcdFilter();
    case SCREEN_BOTH:
        return sPending.both != PortLcdBoth();
    case SCREEN_SCALE:
        return sPending.scale != PortScaleMode();
    case SCREEN_BONUS:
        return sPending.bonus != PortBonusFullChoice();
    }
    return 0;
}

// CONFIRM CHANGES with nothing to confirm, HINGE GAP and FILTER ON where they
// do nothing, or BONUS STAGE while achievements
// keep it on ORIGINAL (drawn grey).
int PortOptionsRowDim(int row)
{
    int i, kind = RowKind(row, &i);

    if (kind == BOX_SCREEN && ScreenItem(i) == SCREEN_BONUS)
        return PortRetroOn();
    if (kind == BOX_SCREEN && ScreenItem(i) >= SCREEN_PRESET && ScreenItem(i) <= SCREEN_RESET && ScreenItem(i) != SCREEN_SWAP)
    {
        PendingRead();
        return !SplitChosen() || (ScreenItem(i) != SCREEN_PRESET && !ManualChosen());
    }
    if (kind == BOX_SCREEN && ScreenItem(i) == SCREEN_BOTH)
    {
        PendingRead();
        return sPending.filter == PORT_LCD_OFF || sPending.dual == PORT_DUAL_OFF;
    }
    return kind == BOX_SCREEN && ScreenItem(i) == SCREEN_CONFIRM && !sEdited;
}
