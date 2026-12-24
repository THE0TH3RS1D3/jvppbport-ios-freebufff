// JVPPBPort: the LCD filter (Options -> SCREEN -> FILTER). Makes the picture
// look like a handheld's LCD instead of sharp square pixels:
//   OFF  sharp pixels, as before.
//   SHARP  step 2 alone, without the grid, trail or color changes.
//   LCD  every game pixel is a little LCD cell: red, green and blue
//        subpixel stripes with thin dark gaps between cells.
//   GBA  the LCD cells plus the Game Boy Advance screen's own colors (paler
//        and darker than a PC's) and a little of its slow response
//        (moving things leave a short trail).
//
// How it's drawn (SDL's renderer only, so it works on Direct3D, OpenGL and
// Android's OpenGL ES alike; no shaders):
// 1. GBA colors, the trail and the color correction (see 5) are done on the
//    CPU, on the game's small canvas (a few lookups per pixel), before it
//    becomes the window's picture.
// 2. The picture is copied k times bigger (k = the window's scale rounded
//    up) into a texture, then shrunk to the window with smoothing ("sharp
//    bilinear"): every game pixel comes out the same size, also at scales
//    like 2.4x, with soft edges only where pixels meet.
// 3. The LCD cells are two thin masks multiplied over the game's area: one
//    row of window pixels (the subpixel stripes and the gaps between
//    columns, per color) stretched down, and one column (the gaps between
//    rows) stretched across. Each mask pixel holds how much of its window
//    pixel the stripe or gap covers, so the grid stays even at any scale
//    (no beat patterns from rounding).
// 4. The picture is added once more, faintly, to win back the brightness
//    the masks took (as LCD shaders in emulators do).
// 5. Step 4 can't make a channel brighter than full, so on its own it would
//    clip each color's own stripe in bright pixels and wash out pale colors
//    (the boards' peach and light blue lost about a quarter of their
//    color). So the masks are measured once (how bright each channel comes
//    out on average for every input level) and each pixel is first made
//    darker by just enough: all three channels by the same factor, from
//    the brightest one (so its hue and saturation stay), and only where
//    needed (bright pixels; mid-tones and darks come out as without the
//    filter). Whites end as bright as before.
// The grid is fixed to the window, like a real screen's: tilt wobble moves
// the picture under it. Menus outside the game's canvas (Android's cabinet)
// only get step 2. Small windows (under ~2x) get a fainter grid, since
// there's no room to draw cells there.
//
// On Android (opengles2) steps 2 to 4 take less (slow graphics chips; on
// handhelds with two screens the second one had to wait for them): at whole
// scales SDL's own "pixel art" scaling, and at all scales one mask of the window's size
// with everything in it, at half strength, blended as 2 * mask * picture.
// Where that can't be done, as above. JVPPBPORT_LCDFAST=0: not for a test.
//
// The second screen (Android handhelds with two) has no SDL renderer: its
// picture is blown up by the CPU, on a thread of its own (android.c), and
// PortLcdBlowUp does steps 3 and 4 there with the same masks. Steps 1 and 5
// are the same code, with tables and a trail of their own (sColors[1]).
//
// Test: JVPPBPORT_LCD=off|lcd|gba|sharp picks the filter without Options (not
// saved). JVPPBPORT_SHOTS also saves win_<frame>.bmp (the window's real
// pixels) while a filter is on.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdlhelp.h"
#include "jvppbport.h"

// The cell (a fraction of a game pixel).
#define GAP_X 0.14f        // dark gap between columns
#define GAP_Y 0.16f        // dark gap between rows
#define GAP_MIN_PX 0.6f    // but at least this much of a window pixel (small scales)
#define GAP_MAX 0.35f
#define GAP_LEVEL 0.0f     // how much light the gaps let through
#define STRIPE_LEAK 0.30f  // light of the other two colors in a subpixel stripe
#define BRIGHTNESS 1.0f    // average brightness after the masks (1 = as without)
#define SAMPLES 32         // per window pixel, when measuring how much a stripe covers it
// GBA colors: the screen's colors as measured by Pokefan531 (the numbers
// behind the "gba-color" shaders in RetroArch and other emulators), in linear
// light; DARKEN is how much darker than a PC's mid-tones the unlit GBA
// screen is (0 = none).
#define GBA_DARKEN 0.35
#define GBA_LUMINANCE 0.94
static const double sGbaColors[3][3] = {
    {0.82, 0.24, -0.06},   // red   from R, G, B
    {0.125, 0.665, 0.21},  // green
    {0.195, 0.075, 0.73},  // blue
};
#define TRAIL 96           // of 256: how much of the last frame stays (GBA)
#define KNEE 0.7           // colors up to this brightness come out unchanged (step 5)

static const char *const sNames[] = {"Off", "Lcd", "Gba", "Sharp"};
static int sMode = -1;

static int ModeFromName(const char *s)
{
    int i;

    for (i = 0; s && i < PORT_LCD_COUNT; i++)
        if (SDL_strcasecmp(s, sNames[i]) == 0)
            return i;
    return PORT_LCD_OFF;
}

int PortLcdFilter(void)
{
    if (sMode < 0)
        sMode = ModeFromName(getenv("JVPPBPORT_LCD") ? getenv("JVPPBPORT_LCD")
                                                     : PortSettingGet("Display", "LcdFilter"));
    return sMode;
}

void PortSetLcdFilter(int mode)
{
    if (mode < 0 || mode >= PORT_LCD_COUNT || mode == PortLcdFilter())
        return;
    sMode = mode;
    if (getenv("JVPPBPORT_LCD"))
        return;  // a test's choice isn't kept
    PortSettingSet("Display", "LcdFilter", sNames[mode]);
    PortSettingsSave();
}

// Options -> FILTER ON: the second screen has the filter too ([Display]
// FilterScreens = Both, Main). It's the CPU that draws it there, which can be
// too much for slow devices (pictures get dropped then).
static int sBoth = -1;

int PortLcdBoth(void)
{
    const char *s;

    if (sBoth < 0)
    {
        s = PortSettingGet("Display", "FilterScreens");
        sBoth = !s || SDL_strcasecmp(s, "Main") != 0;
    }
    return sBoth;
}

void PortSetLcdBoth(int on)
{
    sBoth = on != 0;
    PortSettingSet("Display", "FilterScreens", sBoth ? "Both" : "Main");
    PortSettingsSave();
}

// The second screen's filter.
int PortLcdSecondFilter(void)
{
    return PortLcdBoth() ? PortLcdFilter() : PORT_LCD_OFF;
}

// ---- 1. GBA colors and trail (CPU, on the canvas) ----

static uint32_t *sGbaLut;   // 6 bits per color in -> 0xFFRRGGBB out

// One for each screen.
static struct Colors
{
    uint32_t *out;          // the canvas after it (also the last frame, for the trail)
    int outW, outH, outSize, haveLast;
    // Step 5: the input level that comes out at target t/1023 (per channel),
    // and the factor for a pixel whose brightest channel is m, times
    // 1023/255*256 (so (c * knee[m]) >> 8 indexes inv). Made by MakeCorrection.
    uint8_t inv[3][1024];
    uint16_t knee[256];
    int haveCorrection;
} sColors[2];

static void MakeGbaLut(void)
{
    int i, c;
    double gamma = 2.2 + GBA_DARKEN;

    sGbaLut = malloc(64 * 64 * 64 * sizeof(*sGbaLut));
    for (i = 0; i < 64 * 64 * 64; i++)
    {
        double in[3], out;
        uint32_t argb = 0xFF000000;

        in[0] = pow(((i >> 12) & 63) / 63.0, gamma);
        in[1] = pow(((i >> 6) & 63) / 63.0, gamma);
        in[2] = pow((i & 63) / 63.0, gamma);
        for (c = 0; c < 3; c++)
        {
            out = (sGbaColors[c][0] * in[0] + sGbaColors[c][1] * in[1] + sGbaColors[c][2] * in[2]) * GBA_LUMINANCE;
            out = out < 0 ? 0 : out > 1 ? 1 : out;
            argb |= (uint32_t)(pow(out, 1 / 2.2) * 255 + 0.5) << (16 - 8 * c);
        }
        sGbaLut[i] = argb;
    }
}

static uint32_t Correct(const struct Colors *l, uint32_t c)
{
    int r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
    int m = r > g ? (r > b ? r : b) : (g > b ? g : b), k = l->knee[m];

    return 0xFF000000 | (uint32_t)l->inv[0][(r * k) >> 8] << 16 | (uint32_t)l->inv[1][(g * k) >> 8] << 8
           | l->inv[2][(b * k) >> 8];
}

// Part of the last frame left in this one, each color byte by itself (the
// alpha bytes are the same in both).
static void Trail(void *line, const uint8_t *last, int bytes)
{
    uint8_t *v = line;
    int i;

    for (i = 0; i < bytes; i++)
        v[i] = v[i] + (((last[i] - v[i]) * TRAIL) >> 8);
}

// `second`: for the second screen (the piece of the canvas it shows, or its
// own picture). `still`: no trail, for a picture that's only made once.
const uint32_t *PortLcdProcess(const uint32_t *canvas, int w, int h, int second, int still)
{
    struct Colors *l = &sColors[second != 0];
    int filter = second ? PortLcdSecondFilter() : PortLcdFilter();
    int x, y, n = w * h, gba = filter == PORT_LCD_GBA;

    if (filter == PORT_LCD_OFF || filter == PORT_LCD_SHARP || (!gba && !l->haveCorrection))
    {
        l->haveLast = 0;
        return canvas;
    }
    if (gba && !sGbaLut)
        MakeGbaLut();
    if (n > l->outSize)
    {
        free(l->out);
        l->out = malloc((size_t)n * sizeof(*l->out));
        l->outSize = n;
    }
    if (w != l->outW || h != l->outH || still)
        l->haveLast = 0;  // another screen size: no trail from it
    l->outW = w;
    l->outH = h;
    for (y = 0; y < h; y++)
    {
        const uint32_t *in = &canvas[y * w];
        uint32_t *out = &l->out[y * w];
        uint32_t line[PORT_MENU_MAX_W], was = ~in[0], now = 0;

        for (x = 0; x < w; x++)
        {
            uint32_t c = in[x];

            if (c != was)  // (pixels next to each other are often the same)
            {
                now = gba ? sGbaLut[((c >> 6) & 0x3F000) | ((c >> 4) & 0xFC0) | ((c >> 2) & 0x3F)] : c;
                if (l->haveCorrection)
                    now = Correct(l, now);
                was = c;
            }
            line[x] = now;
        }
        if (gba && l->haveLast)
            Trail(line, (const uint8_t *)out, w * 4);
        memcpy(out, line, w * 4);
    }
    l->haveLast = gba;
    return l->out;
}

// ---- 2-4. Drawing (GPU) ----

static SDL_Texture *sBig;    // the picture, k times bigger
static SDL_Texture *sCols;   // outW x 1: stripes and column gaps
static SDL_Texture *sRows;   // 1 x outH: row gaps
static int sBigW, sBigH, sK;
static int sMaskW, sMaskH, sMaskMode, sMaskTate;
static float sMaskScale, sMaskX, sMaskY, sAdd;
static SDL_Texture *sLight;  // outW x outH: all of it in one
static int sFast = -1;
static int sBroken;          // the renderer can't do it (no render targets): plain pixels

static float sGapX = GAP_X, sGapY = GAP_Y;  // for the window's scale (MakeMasks)

// The cell's light at position f (0..1 across one game pixel) for color c,
// at full strength. The gaps are at the cell's right and bottom edges (not
// split over both sides: at 2x that would darken both window pixels of a
// cell alike, and no grid would show).
static float Column(float f, int c)
{
    float lit = 1 - sGapX;

    if (f >= lit)
        return GAP_LEVEL;
    return (int)(f / lit * 3) == c ? 1.0f : STRIPE_LEAK;
}

static float Row(float f)
{
    return f >= 1 - sGapY ? GAP_LEVEL : 1.0f;
}

// Average of a cell profile over window pixel [p, p+1), whose game pixels
// start at `origin` and are `scale` window pixels big.
static float Cover(int p, float origin, float scale, int c, int across, int flip)
{
    float sum = 0;
    int i;

    for (i = 0; i < SAMPLES; i++)
    {
        float u = (p + (i + 0.5f) / SAMPLES - origin) / scale;
        float f = u - floorf(u);
        if (flip)
            f = 1 - f;  // TATE MODE: this axis runs against the game's
        sum += across ? Column(f, c) : Row(f);
    }
    return sum / SAMPLES;
}

static uint8_t Byte(float v)
{
    return (uint8_t)(v < 0 ? 0 : v > 1 ? 255 : v * 255 + 0.5f);
}

// Step 5: measures how bright each channel comes out of steps 2-4 for every
// input level (on average over the window, from the masks as the GPU gets
// them: whole bytes), and makes the tables that undo the clipping.
static void MakeCorrection(struct Colors *l, const uint32_t *cols, int outW, const uint32_t *rows, int outH, uint8_t add)
{
    static uint32_t colCount[3][256], rowCount[3][256];
    static float out[3][256];
    float reach = 1, knee;
    int x, y, c, v, t, a, b;

    memset(colCount, 0, sizeof(colCount));
    memset(rowCount, 0, sizeof(rowCount));
    for (x = 0; x < outW; x++)
        for (c = 0; c < 3; c++)
            colCount[c][(cols[x] >> (16 - 8 * c)) & 0xFF]++;
    for (y = 0; y < outH; y++)
        for (c = 0; c < 3; c++)
            rowCount[c][(rows[y] >> (16 - 8 * c)) & 0xFF]++;
    for (c = 0; c < 3; c++)
    {
        for (v = 0; v < 256; v++)
            out[c][v] = 0;
        for (a = 0; a < 256; a++)
            for (b = 0; colCount[c][a] && b < 256; b++)
            {
                float gain = a / 255.0f * (b / 255.0f) + add / 255.0f;
                float weight = (float)colCount[c][a] * rowCount[c][b] / ((float)outW * outH);

                if (!rowCount[c][b])
                    continue;
                for (v = 0; v < 256; v++)
                {
                    float o = v / 255.0f * gain;
                    out[c][v] += weight * (o > 1 ? 1 : o);
                }
            }
        if (out[c][255] < reach)
            reach = out[c][255];
        // Inverse: the lowest level reaching t (in between levels by line).
        for (t = 0, v = 0; t < 1024; t++)
        {
            float target = t / 1023.0f;

            while (v < 255 && out[c][v + 1] < target)
                v++;
            if (v == 255 || out[c][v + 1] <= out[c][v])
                l->inv[c][t] = v;
            else
            {
                float f = (target - out[c][v]) / (out[c][v + 1] - out[c][v]);
                f = f < 0 ? 0 : f > 1 ? 1 : f;
                l->inv[c][t] = (uint8_t)(v + f + 0.5f);
            }
        }
    }
    // Brightness m comes out as m up to `knee`, then bends smoothly down to
    // `reach` at full (a curve with slope 1 at the knee; the knee is moved
    // down if needed so the curve keeps rising).
    knee = 2 * reach - 1 < KNEE ? 2 * reach - 1 : KNEE;
    for (v = 0; v < 256; v++)
    {
        float m = v / 255.0f, to = m * reach;

        if (knee <= 0)
            to = m * reach;
        else if (m <= knee)
            to = m;
        else
        {
            float s = (m - knee) / (1 - knee), bend = (1 - knee) - (reach - knee);
            to = knee + (1 - knee) * s - bend * s * s;
        }
        l->knee[v] = (uint16_t)(v ? to / m * (1023.0f / 255.0f) * 256 + 0.5f : 1023.0f / 255.0f * 256);
    }
}

// One window pixel of the mask across the game's columns (stripes and gaps),
// for color c: with weak stripes, the stripe and the other two blend toward
// one gray cell.
static float ColumnMask(int p, float origin, float scale, float grid, float stripes, int c, int flip)
{
    float own = Cover(p, origin, scale, c, 1, flip);
    float neutral = (Cover(p, origin, scale, 0, 1, flip) + Cover(p, origin, scale, 1, 1, flip) + Cover(p, origin, scale, 2, 1, flip))
                    / (1 + 2 * STRIPE_LEAK);

    return 1 - grid * (1 - (neutral + (own - neutral) * stripes));
}

// One window pixel of the mask across the game's rows (the gaps).
static float RowMask(int p, float origin, float scale, float grid, int flip)
{
    return 1 - grid * (1 - Cover(p, origin, scale, 0, 0, flip));
}

// The two masks (ARGB) for a window of outW x outH whose game pixels start at
// (x0, y0) and are scale x scaleY big, and step 5's tables for them. Returns
// how strong the second copy is (step 4).
static float MaskLines(struct Colors *l, uint32_t *cols, int outW, uint32_t *rows, int outH, float x0, float y0,
                       float scale, float scaleY, int tate)
{
    // How strong the cells are: none below 1.5x, full from 2x; the subpixel
    // stripes only from 2.5x (full from 5x): at small sizes they'd only add
    // colored fringes. Gaps are at least GAP_MIN_PX wide, so they still
    // show as lines at 2x.
    float grid = (scale - 1.5f) / 0.5f, stripes = (scale - 2.5f) / 2.5f;

    sGapX = GAP_MIN_PX / scale > GAP_X ? GAP_MIN_PX / scale : GAP_X;
    sGapY = GAP_MIN_PX / scaleY > GAP_Y ? GAP_MIN_PX / scaleY : GAP_Y;
    sGapX = sGapX > GAP_MAX ? GAP_MAX : sGapX;
    sGapY = sGapY > GAP_MAX ? GAP_MAX : sGapY;
    double sumCol = 0, sumRow = 0;
    float add;
    int x, y, c;
    // TATE MODE: the picture is on its side, so the game's columns (with the
    // subpixel stripes) run along the window's y and its rows along x.
    int reverse = tate == PORT_TATE_REVERSE;

    grid = grid < 0 ? 0 : grid > 1 ? 1 : grid;
    stripes = stripes < 0 ? 0 : stripes > 1 ? 1 : stripes;
    for (x = 0; x < outW; x++)
    {
        uint32_t px = 0xFF000000;

        for (c = 0; c < 3; c++)
        {
            float v = tate ? RowMask(x, x0, scale, grid, reverse) : ColumnMask(x, x0, scale, grid, stripes, c, 0);

            px |= (uint32_t)Byte(v) << (16 - 8 * c);
            sumCol += v;
        }
        cols[x] = px;
    }
    for (y = 0; y < outH; y++)
    {
        uint32_t px = 0xFF000000;

        for (c = 0; c < 3; c++)
        {
            float v = tate ? ColumnMask(y, y0, scaleY, grid, stripes, c, !reverse) : RowMask(y, y0, scaleY, grid, 0);

            px |= (uint32_t)Byte(v) << (16 - 8 * c);
            sumRow += v;
        }
        rows[y] = px;
    }
    // The faint second copy brings the average back to BRIGHTNESS.
    add = BRIGHTNESS - (float)(sumCol / (3.0 * outW) * (sumRow / (3.0 * outH)));
    add = add < 0 ? 0 : add > 1 ? 1 : add;
    MakeCorrection(l, cols, outW, rows, outH, Byte(add));
    return add;
}

// The one mask, or NULL if it can't be made (then the two are used).
static SDL_Texture *MakeLight(SDL_Renderer *renderer, const uint32_t *cols, int outW, const uint32_t *rows, int outH, int add)
{
    SDL_BlendMode twice = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_DST_COLOR, SDL_BLENDFACTOR_SRC_COLOR, SDL_BLENDOPERATION_ADD,
                                                     SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
    SDL_Texture *texture;
    uint32_t *light;
    int x, y, c;

    if (sFast < 0)
    {
        // (Android's renderer only. Direct3D 11 has the pixel art scaling too,
        // but SNAP FILL with a filter was all black there, owner 2026-12-19.)
        static const char *const have[] = {"opengles2"};
        const char *env = getenv("JVPPBPORT_LCDFAST"), *name = SDL_GetRendererName(renderer);

        sFast = 0;
        for (c = 0; name && c < (int)SDL_arraysize(have); c++)
            sFast |= strcmp(name, have[c]) == 0;
        if (env && !atoi(env))
            sFast = 0;
        fprintf(stderr, "JVPPBPort: LCD filter on %s, %s\n", name ? name : "?", sFast ? "one mask" : "two masks");
    }
    if (!sFast)
        return NULL;
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, outW, outH);
    light = malloc((size_t)outW * outH * 4);
    if (!texture || !light || !SDL_SetTextureBlendMode(texture, twice))
    {
        fprintf(stderr, "JVPPBPort: LCD filter without the one mask: %s\n", SDL_GetError());
        sFast = 0;
        if (texture)
            SDL_DestroyTexture(texture);
        free(light);
        return NULL;
    }
    for (y = 0; y < outH; y++)
    {
        if (y > 0 && rows[y] == rows[y - 1])
        {
            memcpy(&light[y * outW], &light[(y - 1) * outW], outW * 4);
            continue;
        }
        for (x = 0; x < outW; x++)
        {
            uint32_t px = 0xFF000000;

            for (c = 0; c < 24; c += 8)
                px |= (uint32_t)((((cols[x] >> c & 0xFF) * (rows[y] >> c & 0xFF) + 127) / 255 + add + 1) / 2) << c;
            light[y * outW + x] = px;
        }
    }
    SDL_UpdateTexture(texture, NULL, light, outW * 4);
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    free(light);
    return texture;
}

static void MakeMasks(SDL_Renderer *renderer, int outW, int outH, float x0, float y0, float scale)
{
    uint32_t *cols = malloc(outW * 4), *rows = malloc(outH * 4);

    sAdd = MaskLines(&sColors[0], cols, outW, rows, outH, x0, y0, scale, scale, PortTate());
    if (sLight)
        SDL_DestroyTexture(sLight);
    sLight = MakeLight(renderer, cols, outW, rows, outH, Byte(sAdd));

    if (sCols)
        SDL_DestroyTexture(sCols);
    if (sRows)
        SDL_DestroyTexture(sRows);
    sCols = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, outW, 1);
    sRows = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, outH);
    if (sCols && sRows)
    {
        SDL_UpdateTexture(sCols, NULL, cols, outW * 4);
        SDL_UpdateTexture(sRows, NULL, rows, 4);
        SDL_SetTextureBlendMode(sCols, SDL_BLENDMODE_MOD);
        SDL_SetTextureBlendMode(sRows, SDL_BLENDMODE_MOD);
        SDL_SetTextureScaleMode(sCols, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureScaleMode(sRows, SDL_SCALEMODE_NEAREST);
    }
    free(cols);
    free(rows);
    sMaskW = outW;
    sMaskH = outH;
    sMaskScale = scale;
    sMaskX = x0;
    sMaskY = y0;
}

static int MakeBig(SDL_Renderer *renderer, int w, int h, int k)
{
    if (sBig && sK == k && sBigW == w * k && sBigH == h * k)
        return 1;
    if (sBig)
        SDL_DestroyTexture(sBig);
    sBig = NULL;
    sBig = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w * k, h * k);
    if (!sBig)
        return 0;
    SDL_SetTextureScaleMode(sBig, SDL_SCALEMODE_LINEAR);
    sBigW = w * k;
    sBigH = h * k;
    sK = k;
    return 1;
}

// Draws `picture` (w x h, nearest-pixel texture) with the filter, at
// (x0, y0) in the window's pixels, `scale` window pixels per picture pixel;
// the game's canvas is the rectangle (gx, gy, gw, gh) of it. Returns 0 if
// the filter is off (or can't be drawn): the caller draws as usual then.
int PortLcdDraw(SDL_Renderer *renderer, SDL_Texture *picture, int w, int h, float x0, float y0, float scale,
                int gx, int gy, int gw, int gh)
{
    int outW, outH, logicalW, logicalH, k, maxK, direct;
    int sharp = PortLcdFilter() == PORT_LCD_SHARP;
    SDL_FRect dst, gameDst, src, maskF;
    SDL_Rect maskRect;

    sColors[0].haveCorrection = 0;  // (until the masks are there: none without them)
    if (PortLcdFilter() == PORT_LCD_OFF || sBroken)
        return 0;
    if (!SDL_GetRenderOutputSize(renderer, &outW, &outH) || outW <= 0 || outH <= 0)
        return 0;
    // SHARP uses just the nearest enlargement and linear final pass.
    // At whole scales the ordinary draw already gives those exact pixels.
    if (sharp && fabsf(scale - roundf(scale)) < 0.0001f)
        return 0;
    if (!sharp && scale < 1.5f)
        return 0;  // no room for cells (and nothing to smooth)

    k = (int)ceilf(sharp ? scale : scale - 0.01f);
    maxK = 16;
    if (PortMaxTextureSize(renderer) > 0)
    {
        while (maxK > 1 && (w * maxK > PortMaxTextureSize(renderer) || h * maxK > PortMaxTextureSize(renderer)))
            maxK--;
    }
    if (k > maxK)
        k = maxK;
    // (The masks before the big picture: it may not be needed then.)
    if (!sharp && (outW != sMaskW || outH != sMaskH || scale != sMaskScale || x0 != sMaskX || y0 != sMaskY
        || PortLcdFilter() != sMaskMode || PortTate() != sMaskTate || !sCols || !sRows))
    {
        MakeMasks(renderer, outW, outH, x0, y0, scale);
        sMaskMode = PortLcdFilter();
        sMaskTate = PortTate();
    }
    // At whole scales SDL's scaling gives the very same pixels in one draw; in
    // between its edges are a little different, so the big picture stays.
    direct = !sharp && sLight && fabsf(scale - roundf(scale)) < 0.001f && fabsf(x0 - roundf(x0)) < 0.001f && fabsf(y0 - roundf(y0)) < 0.001f;
    if (!direct && !MakeBig(renderer, w, h, k))
    {
        fprintf(stderr, "JVPPBPort: LCD filter not available: %s\n", SDL_GetError());
        sBroken = 1;
        return 0;
    }
    sColors[0].haveCorrection = !sharp;

    // The window's pixels from here on (the logical size is put back after).
    PortGetLogicalSize(renderer, &logicalW, &logicalH);
    PortSetLogicalSize(renderer, 0, 0);

    SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_NONE);
    if (!direct)
    {
        SDL_SetRenderTarget(renderer, sBig);
        SDL_RenderTexture(renderer, picture, NULL, NULL);
        SDL_SetRenderTarget(renderer, NULL);
    }

    SDL_SetRenderDrawColor(renderer, (gPortWindowBarColor >> 16) & 0xFF, (gPortWindowBarColor >> 8) & 0xFF,
                           gPortWindowBarColor & 0xFF, 255);
    SDL_RenderClear(renderer);
#if !defined(__ANDROID__) && !defined(JVPPBPORT_IOS)
    PortWallpaperDraw(renderer, x0, y0, w * scale, h * scale);  // fullscreen only (wallpaper.c)
#endif
    dst = (SDL_FRect){x0, y0, w * scale, h * scale};
    if (direct)
    {
        SDL_SetTextureScaleMode(picture, SDL_SCALEMODE_PIXELART);
        SDL_RenderTexture(renderer, picture, NULL, &dst);
    }
    else
    {
        SDL_SetTextureBlendMode(sBig, SDL_BLENDMODE_NONE);
        SDL_SetTextureAlphaMod(sBig, 255);
        SDL_RenderTexture(renderer, sBig, NULL, &dst);
    }

    if (sharp)
    {
        PortSetLogicalSize(renderer, logicalW, logicalH);
        return 1;
    }

    // The cells, over the game's canvas only (whole window pixels: the
    // masks already hold the partly covered edges).
    maskRect.x = (int)floorf(x0 + gx * scale);
    maskRect.y = (int)floorf(y0 + gy * scale);
    maskRect.w = (int)ceilf(x0 + (gx + gw) * scale) - maskRect.x;
    maskRect.h = (int)ceilf(y0 + (gy + gh) * scale) - maskRect.y;
    if (maskRect.x < 0) maskRect.w += maskRect.x, maskRect.x = 0;
    if (maskRect.y < 0) maskRect.h += maskRect.y, maskRect.y = 0;
    if (maskRect.x + maskRect.w > outW) maskRect.w = outW - maskRect.x;
    if (maskRect.y + maskRect.h > outH) maskRect.h = outH - maskRect.y;
    SDL_RectToFRect(&maskRect, &maskF);
    if (maskRect.w > 0 && maskRect.h > 0 && sLight)
        SDL_RenderTexture(renderer, sLight, &maskF, &maskF);
    else if (maskRect.w > 0 && maskRect.h > 0)
    {
        src = (SDL_FRect){(float)maskRect.x, 0, (float)maskRect.w, 1};
        SDL_RenderTexture(renderer, sCols, &src, &maskF);
        src = (SDL_FRect){0, (float)maskRect.y, 1, (float)maskRect.h};
        SDL_RenderTexture(renderer, sRows, &src, &maskF);
        if (sAdd > 0)
        {
            src = (SDL_FRect){(float)(gx * sK), (float)(gy * sK), (float)(gw * sK), (float)(gh * sK)};
            gameDst = (SDL_FRect){x0 + gx * scale, y0 + gy * scale, gw * scale, gh * scale};
            SDL_SetTextureBlendMode(sBig, SDL_BLENDMODE_ADD);
            SDL_SetTextureAlphaMod(sBig, Byte(sAdd));
            SDL_RenderTexture(renderer, sBig, &src, &gameDst);
        }
    }

    PortSetLogicalSize(renderer, logicalW, logicalH);
    if (direct)
    {
        SDL_FlushRenderer(renderer);
        SDL_SetTextureScaleMode(picture, SDL_SCALEMODE_NEAREST);  // (as without the filter)
    }
    return 1;
}

// ---- The second screen (CPU) ----

static struct PortLcdMask sSecondMask;

// The masks for the second screen's picture (w x h, blown up to outW x outH,
// with the game's part at gx, gy, gw, gh in it). The colors made before they
// changed are the old ones': *version tells.
const struct PortLcdMask *PortLcdSecondMask(int w, int h, int outW, int outH, int gx, int gy, int gw, int gh)
{
    static int lastFilter, lastW, lastH;
    struct PortLcdMask *m = &sSecondMask;
    float sx = (float)outW / w, sy = (float)outH / h;
    int sharp = PortLcdSecondFilter() == PORT_LCD_SHARP;
    int on = PortLcdSecondFilter() != PORT_LCD_OFF && (sharp || (sx >= 1.5f && sy >= 1.5f)) && outW <= PORT_LCD_MASK_MAX && outH <= PORT_LCD_MASK_MAX;
    int x0 = (int)floorf(gx * sx), y0 = (int)floorf(gy * sy);
    int x1 = (int)ceilf((gx + gw) * sx), y1 = (int)ceilf((gy + gh) * sy), i;

    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > outW ? outW : x1, y1 = y1 > outH ? outH : y1;
    if (m->version && on == m->on && PortLcdSecondFilter() == lastFilter && w == lastW && h == lastH && outW == m->outW && outH == m->outH
        && x0 == m->x0 && y0 == m->y0 && x1 == m->x1 && y1 == m->y1)
        return m;
    lastFilter = PortLcdSecondFilter();
    lastW = w, lastH = h;
    m->version++;
    m->on = on;
    m->sharp = sharp;
    sColors[1].haveCorrection = on && !sharp;
    m->outW = outW, m->outH = outH;
    m->x0 = x0, m->y0 = y0, m->x1 = x1, m->y1 = y1;
    if (on && !sharp)
    {
        static uint32_t rows[PORT_LCD_MASK_MAX];

        m->add = Byte(MaskLines(&sColors[1], m->cols, outW, rows, outH, 0, 0, sx, sy, PORT_TATE_OFF));
        for (i = 0; i < outH; i++)
            m->rows[i] = rows[i] & 0xFF;  // (gray)
    }
    return m;
}

// One line of the game's part with the cells: steps 3 and 4 in one go, per
// color byte (light 128 = as bright as without).
static void MaskLine(uint8_t *restrict out, const uint8_t *restrict in, const uint8_t *restrict light, int bytes)
{
    int i;

    for (i = 0; i < bytes; i++)
    {
        uint16_t v = (uint16_t)(in[i] * light[i] + 64) >> 7;

        out[i] = v > 255 ? 255 : v;
    }
}

// The light for MaskLine in a line of the screen whose row mask is `row`:
// column mask * row mask + the second copy. Kept: a picture only has a few
// different ones.
static const uint8_t *LightLine(const struct PortLcdMask *m, int row, int swap)
{
    static uint8_t *lines[256];
    static int version;
    int x, c, i;

    if (version != m->version)
    {
        for (i = 0; i < 256; i++)
        {
            free(lines[i]);
            lines[i] = NULL;
        }
        version = m->version;
    }
    if (!lines[row])
    {
        lines[row] = malloc(m->outW * 4);
        for (x = 0; x < m->outW; x++)
            for (c = 0; c < 4; c++)
            {
                // (Bytes in the picture's order: blue, green, red, alpha, or red first.)
                int col = c == 3 ? 255 : m->cols[x] >> (swap ? 16 - 8 * c : 8 * c) & 0xFF;
                int v = (((col * row + 127) / 255 + m->add) * 128 + 127) / 255;

                lines[row][x * 4 + c] = v > 255 ? 255 : c == 3 ? 128 : v;
            }
    }
    return lines[row];
}

// The second display has no SDL renderer. Blend only where an output pixel
// straddles two source pixels. Weight is the fraction on the right/bottom.
// Work on red and blue together, without letting the channels overflow.
static uint32_t MixPixel(uint32_t a, uint32_t b, unsigned weight)
{
    unsigned rb = (a & 0xff00ff) * (256 - weight) + (b & 0xff00ff) * weight;
    unsigned g = (a & 0xff00) * (256 - weight) + (b & 0xff00) * weight;

    return 0xff000000 | (((rb + 0x800080) >> 8) & 0xff00ff) | (((g + 0x8000) >> 8) & 0xff00);
}

static void SharpSecond(uint32_t *out, int stride, const uint32_t *picture, int w, int h,
                        int outW, int outH, int swap)
{
    static uint32_t rows[2][PORT_LCD_MASK_MAX];
    int x, y, made = -1;

    for (y = 0; y < outH; y++, out += stride)
    {
        int sy = y * h / outH;
        int extra = (y + 1) * h - (sy + 1) * outH;
        uint32_t *row = rows[sy & 1];

        // Expand each source row just once, keeping the next for the blend.
        while (made < sy + (extra > 0))
        {
            const uint32_t *src = picture + (++made) * w;
            uint32_t *dest = rows[made & 1];

            for (x = 0; x < outW; x++)
            {
                int sx = x * w / outW;
                int right = (x + 1) * w - (sx + 1) * outW;
                uint32_t c = src[sx];

                if (right > 0)
                    c = MixPixel(c, src[sx + 1], (right * 256 + w / 2) / w);
                dest[x] = swap ? 0xff000000 | (c & 0xff00) | (c >> 16 & 0xff) | (c & 0xff) << 16 : c;
            }
        }
        if (extra > 0)
        {
            unsigned weight = (extra * 256 + h / 2) / h;
            const uint32_t *next = rows[(sy + 1) & 1];

            for (x = 0; x < outW; x++)
                out[x] = MixPixel(row[x], next[x], weight);
        }
        else
            memcpy(out, row, outW * sizeof(*row));
    }
}

// Blows a picture up to a screen's real pixels: square pixels, each the same
// size give or take one, with the filter's cells if there's a mask. `swap`:
// red and blue change places (Android's RGBX). Only one thread may use it.
void PortLcdBlowUp(uint32_t *out, int outW, int outH, int stride, const uint32_t *picture, int w, int h,
                   const struct PortLcdMask *m, int swap)
{
    static int *columns, columnsFor, columnsW;
    static uint32_t *plain, *line;  // (put together here: a screen's own memory can be very slow to read)
    int x, y, sy, row, lastSy = -1, lastRow = -1, masked = m && m->on && m->outW == outW && m->outH == outH;

    if (masked && m->sharp)
    {
        if (outW >= w && outH >= h)
        {
            SharpSecond(out, stride, picture, w, h, outW, outH, swap);
            return;
        }
        masked = 0;
    }
    if (columnsFor != w || columnsW != outW)
    {
        columns = SDL_realloc(columns, outW * sizeof(*columns));
        plain = SDL_realloc(plain, outW * sizeof(*plain));
        line = SDL_realloc(line, outW * sizeof(*line));
        for (x = 0; x < outW; x++)
            columns[x] = (int)((int64_t)x * w / outW);
        columnsFor = w;
        columnsW = outW;
    }
    for (y = 0; y < outH; y++)
    {
        sy = (int)((int64_t)y * h / outH);
        row = masked && y >= m->y0 && y < m->y1 ? m->rows[y] : -1;
        for (x = 0; x < outW && sy != lastSy; x++)
        {
            uint32_t c = picture[sy * w + columns[x]];

            plain[x] = swap ? 0xFF000000 | (c & 0xFF00) | (c >> 16 & 0xFF) | (c & 0xFF) << 16 : c;
        }
        if (sy != lastSy || row != lastRow)
        {
            memcpy(line, plain, outW * sizeof(*line));
            if (row >= 0)
                MaskLine((uint8_t *)&line[m->x0], (const uint8_t *)&plain[m->x0], LightLine(m, row, swap) + m->x0 * 4,
                         (m->x1 - m->x0) * 4);
        }
        memcpy(out + (size_t)y * stride, line, outW * 4);
        lastSy = sy;
        lastRow = row;
    }
}

// Saves the window's pixels as it is now (before it's shown), for test shots.
void PortLcdSaveWindow(SDL_Renderer *renderer, const char *path)
{
    int w, h, logicalW, logicalH;
    SDL_Surface *surface;

    if (!SDL_GetRenderOutputSize(renderer, &w, &h))
        return;
    // (SDL reads from the viewport's corner: the whole window, please.)
    PortGetLogicalSize(renderer, &logicalW, &logicalH);
    PortSetLogicalSize(renderer, 0, 0);
    surface = SDL_RenderReadPixels(renderer, NULL);  // (SDL3: a new surface, in the renderer's own format)
    if (surface)
        SDL_SaveBMP(surface, path);
    SDL_DestroySurface(surface);
    PortSetLogicalSize(renderer, logicalW, logicalH);
}
