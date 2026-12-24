// JVPPBPort: the second screen of handhelds that have two (Android; view.c
// picks what it shows). This file makes its picture each frame:
//   PORT_SECOND_TABLE  the other part of the table (a piece of the canvas)
//   PORT_SECOND_SCORE  the score panel drawn here: score, balls, coins,
//                      caught Pokémon, what's going on, the time left
//   PORT_SECOND_IDLE   menus: a dimmed piece of the last table
// touch.c puts it in its cabinet (PortTouchComposeSecond), and android.c
// shows it.
#include "jvppbport_layout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "global.h"
#include "main.h"
#include "constants/areas.h"
#include "constants/board/main_board.h"
#include "constants/fields.h"
#include "constants/species.h"
#include "jvppbport.h"

#define PANEL_W 320
#define PANEL_MAX_H 480

static uint32_t sPanel[PANEL_W * PANEL_MAX_H];
static int sPanelH, sPanelDrawn;
static const uint32_t *sShown;  // the picture last made (for test shots)
static int sShownW, sShownH;
static int sMaskFilter;
static const struct PortLcdMask *sMask;  // its LCD filter (lcd.c)
static int sRealW, sRealH;               // the screen's real pixels

static void Fill(int x, int y, int w, int h, uint32_t c)
{
    int i, j;

    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++)
            if (i >= 0 && i < PANEL_W && j >= 0 && j < sPanelH)
                sPanel[j * PANEL_W + i] = c;
}

static void Text(int x, int y, const char *s, uint32_t color, int scale)
{
    PortDrawTextOn(sPanel, PANEL_W, sPanelH, x + scale, y + scale, s, 0xFF000000, scale);
    PortDrawTextOn(sPanel, PANEL_W, sPanelH, x, y, s, color, scale);
}

static int TextWidth(const char *s, int scale)
{
    return PortTextWidth(s) * scale;
}

static void Centered(int x, int w, int y, const char *s, uint32_t color, int scale)
{
    Text(x + (w - TextWidth(s, scale)) / 2, y, s, color, scale);
}

// A number with commas: 12345678 as 12,345,678.
static void Commas(unsigned long long n, char *out, size_t size)
{
    char digits[32];
    int len = snprintf(digits, sizeof(digits), "%llu", n), i;
    size_t at = 0;

    for (i = 0; i < len && at + 2 < size; i++)
    {
        if (i > 0 && (len - i) % 3 == 0)
            out[at++] = ',';
        out[at++] = digits[i];
    }
    out[at] = '\0';
}

static const char *AreaName(void)
{
    static const char *const names[AREA_COUNT] = {
        "FOREST", "FOREST", "PLAINS", "PLAINS", "OCEAN", "OCEAN", "CAVE", "CAVE",
        "SAFARI ZONE", "VOLCANO", "LAKE", "WILDERNESS", "RUIN", "RUIN",
    };

    return gCurrentPinballGame->area >= 0 && gCurrentPinballGame->area < AREA_COUNT ? names[gCurrentPinballGame->area] : "";
}

static const char *StageName(void)
{
    static const char *const names[] = {"RUBY TABLE", "SAPPHIRE TABLE", "DUSCLOPS", "KECLEON", "KYOGRE", "GROUDON", "RAYQUAZA", "SPHEAL"};
    int f = gMain.selectedField;

    return f >= 0 && f < (int)ARRAY_COUNT(names) ? names[f] : "";
}

// What the main table is busy with (only what the table shows too: not
// which Pokémon is still hidden).
static const char *Doing(void)
{
    if (gMain.selectedField >= FIELD_BONUS_START)
        return "BONUS STAGE";
    switch (gCurrentPinballGame->boardState)
    {
    case MAIN_BOARD_STATE_BONUS_HOLE_ACTIVE:
    case MAIN_BOARD_STATE_BOSS_HOLE_ACTIVE:
        return "CENTER HOLE OPEN";
    case MAIN_BOARD_STATE_CATCH_EM_MODE:
        return "CATCH 'EM";
    case MAIN_BOARD_STATE_EGG_HATCH_MODE:
        return "EGG HATCHING";
    case MAIN_BOARD_STATE_EVO_MODE:
        return "EVOLUTION";
    case MAIN_BOARD_STATE_TRAVEL_MODE:
        return "TRAVEL";
    case MAIN_BOARD_STATE_JIRACHI_CATCH_MODE:
        return "JIRACHI";
    }
    return AreaName();
}

static void Cell(int x, int y, int w, int h, const char *label, const char *value, uint32_t color)
{
    Fill(x, y, w, h, 0xFF12161F);
    Centered(x, w, y + 5, label, 0xFF9AA6B8, 1);
    Centered(x, w, y + h / 2 + 1, value, color, 2);
}

// Draws the panel if something on it has changed.
static void DrawPanel(void)
{
    static struct
    {
        unsigned long long score;
        const char *stage, *doing;
        int height, lives, coins, caught, ball, time, dex;
    } shown, now;
    struct PinballGame *game = gCurrentPinballGame;
    int sapphire = gMain.selectedField == FIELD_SAPPHIRE || gMain.selectedField == FIELD_KYOGRE || gMain.selectedField == FIELD_SPHEAL;
    unsigned long long score = (unsigned long long)game->scoreHi * 100000000ULL + game->scoreLo;
    char text[40];
    int scoreH = sPanelH * 40 / 100, cellY, cellH, i, caught = 0;

    for (i = 0; i < NUM_SPECIES; i++)
        caught += gMain_saveData.pokedexFlags[i] == SPECIES_DEX_CAUGHT;
    now.score = score;
    now.stage = StageName();
    now.doing = Doing();
    now.height = sPanelH;
    now.lives = game->numLives;
    now.coins = game->coins;
    now.caught = game->caughtMonCount;
    now.ball = game->ballUpgradeType;
    now.time = game->eventTimerType != EVENT_TIMER_MODE_NONE ? game->eventTimer / 60 : -1;
    now.dex = caught;
    // (sPanel also holds the menus' picture.)
    if (sPanelDrawn && memcmp(&shown, &now, sizeof(now)) == 0)
        return;
    shown = now;
    sPanelDrawn = TRUE;
    Fill(0, 0, PANEL_W, sPanelH, sapphire ? 0xFF081A38 : 0xFF380812);
    Text(10, 8, StageName(), 0xFFFFE08A, 1);
    Text(PANEL_W - 10 - TextWidth(Doing(), 1), 8, Doing(), 0xFFFFFFFF, 1);
    Commas(score, text, sizeof(text));
    i = TextWidth(text, 4) <= PANEL_W - 16 ? 4 : TextWidth(text, 3) <= PANEL_W - 16 ? 3 : 2;
    Centered(0, PANEL_W, 18 + (scoreH - 18 - 7 * i) / 2, text, 0xFFFFFFFF, i);

    cellY = scoreH;
    cellH = (sPanelH - cellY - 12) / 2;
    if (cellH > 60)
        cellH = 60;
    snprintf(text, sizeof(text), "%d", game->numLives);
    Cell(8, cellY, 98, cellH, "BALLS", text, 0xFFFFFFFF);
    snprintf(text, sizeof(text), "%d", game->coins);
    Cell(111, cellY, 98, cellH, "COINS", text, 0xFFFFD84A);
    snprintf(text, sizeof(text), "%d", game->caughtMonCount);
    Cell(214, cellY, 98, cellH, "CAUGHT", text, 0xFFFFFFFF);
    cellY += cellH + 5;
    snprintf(text, sizeof(text), "X%d", game->ballUpgradeType + 1);
    Cell(8, cellY, 98, cellH, "BALL", text, 0xFFFFFFFF);
    if (game->eventTimerType != EVENT_TIMER_MODE_NONE)
        snprintf(text, sizeof(text), "%d:%02d", game->eventTimer / 60 / 60, game->eventTimer / 60 % 60);
    else
        snprintf(text, sizeof(text), "-");
    Cell(111, cellY, 98, cellH, "TIME", text, game->eventTimerType != EVENT_TIMER_MODE_NONE && game->eventTimer < 10 * 60 ? 0xFFFF6060 : 0xFFFFFFFF);
    snprintf(text, sizeof(text), "%d", caught);
    Cell(214, cellY, 98, cellH, "POKEDEX", text, 0xFFFFFFFF);
}

// Menus: the last table (or Ruby's picture), dimmed.
static void DrawIdle(int h)
{
    int field, x, y, k;
    const uint32_t *table = PortLastTable(&field);

    sPanelDrawn = FALSE;
    if (!table)
        table = gPortTablePictures;
    for (y = 0; y < h; y++)
        for (x = 0; x < PORT_TABLE_WIDTH; x++)
        {
            uint32_t c = table ? table[(PORT_TABLE_HEIGHT - h + y) * PORT_TABLE_WIDTH + x] : 0, out = 0xFF000000;

            for (k = 0; k < 24; k += 8)
                out |= ((c >> k & 0xFF) * 90 >> 8) << k;
            sPanel[y * PORT_TABLE_WIDTH + x] = out;
        }
}

// Once per frame, with the finished canvas (w x h): makes the second
// screen's picture and shows it.
void PortSecondPresent(const uint32_t *canvas, int w, int h)
{
    static uint32_t part[PORT_CANVAS_WIDTH * PORT_CANVAS_HEIGHT];
    static int lastKind = -1, lastW, lastMask, shown;
    int on, windowW, windowH, kind, dx, dy, gx, gy, gw, gh, version = sMask ? sMask->version : 0, pw = w, ph = h;
    struct PortRect r;

    // OFF: no window on the other screen, which can be used for other apps.
    on = PortTouchEnabled() && PortDualMode() != PORT_DUAL_OFF;
    if (on != shown)
        PortAndroidShowSecond(shown = on);
    if (!on)
    {
        lastKind = -1;
        sShown = NULL;
        return;
    }
    PortSecondSize(&windowW, &windowH);
    kind = PortSecondView(&r);
    if (kind == PORT_SECOND_IDLE && lastKind == kind && lastW == windowW && lastMask == version && sMaskFilter == PortLcdSecondFilter())
        return;  // still the same
    sMaskFilter = PortLcdSecondFilter();
    lastMask = version;
    lastKind = kind;
    lastW = windowW;
    if (kind == PORT_SECOND_TABLE)
    {
        PortTableWobble(&dx, &dy);
        canvas = PortViewCrop(canvas, w, h, &r, dx, dy, part);
        pw = r.w;
        ph = r.h;
    }
    else if (kind == PORT_SECOND_SCORE)
    {
        pw = PANEL_W;
        ph = sPanelH = SDL_min(PortTouchPanelHeight(windowW, windowH, PANEL_W), PANEL_MAX_H);
        DrawPanel();
        canvas = sPanel;
    }
    else
    {
        pw = PORT_TABLE_WIDTH;
        ph = SDL_clamp(PORT_TABLE_WIDTH * windowH / windowW, 64, PORT_TABLE_HEIGHT);
        DrawIdle(ph);
        canvas = sPanel;
    }
    canvas = PortLcdProcess(canvas, pw, ph, TRUE, kind == PORT_SECOND_IDLE);
    sShown = PortTouchComposeSecond(windowW, windowH, canvas, pw, ph, &sShownW, &sShownH);
    // (Masks made now are there from the next frame on, with their colors.)
    sRealW = windowW;
    sRealH = windowH;
    PortAndroidSecondSurfaceSize(&sRealW, &sRealH);
    PortTouchSecondCanvasRect(&gx, &gy, &gw, &gh);
    sMask = PortLcdSecondMask(sShownW, sShownH, sRealW, sRealH, gx, gy, gw, gh);
    PortAndroidSecondPicture(sShown, sShownW, sShownH, sMask);
}

// The picture on the second screen now, or NULL (test mode's checksums).
const uint32_t *PortSecondPicture(int *w, int *h)
{
    *w = sShownW;
    *h = sShownH;
    return sShown;
}

// Test shots (JVPPBPORT_SHOTS): the second screen too.
void PortSecondShot(uint32_t frame)
{
    char name[32], path[1100];
    SDL_Surface *surface;

    if (!sShown || !PortSecondScreen())
        return;
    surface = SDL_CreateSurfaceFrom(sShownW, sShownH, SDL_PIXELFORMAT_ARGB8888, (void *)sShown, sShownW * 4);
    snprintf(name, sizeof(name), "second_%u.bmp", (unsigned)frame);
    SDL_SaveBMP(surface, PortDataPath(path, sizeof(path), name));
    SDL_DestroySurface(surface);
    if (!sMask || !sMask->on)
        return;
    // With the filter: the screen's real pixels too.
    surface = SDL_CreateSurface(sRealW, sRealH, SDL_PIXELFORMAT_ARGB8888);
    PortLcdBlowUp(surface->pixels, sRealW, sRealH, surface->pitch / 4, sShown, sShownW, sShownH, sMask, FALSE);
    snprintf(name, sizeof(name), "win2_%u.bmp", (unsigned)frame);
    SDL_SaveBMP(surface, PortDataPath(path, sizeof(path), name));
    SDL_DestroySurface(surface);
}
