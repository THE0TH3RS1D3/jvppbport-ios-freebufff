// JVPPBPort: software renderer for the GBA picture, one scanline at a time.
// Covers what this game uses: display mode 0 (four tiled backgrounds),
// regular and rotated/scaled sprites, priorities, alpha blending and
// brightness fades. Not covered (unused by the game): bitmap modes, affine
// backgrounds, windows, mosaic.
//
// Tall view: the picture is a canvas taller than the GBA screen.
// During a Ruby/Sapphire game the board's three layers (BG1-BG3) are drawn
// for the whole table at once, with the table's sprites at their places, and
// the GBA's 240x160 screen (BG0: score row, banners, panels; and the sprites
// fixed to the screen) is drawn over it at the spot PortPopupWindow picks:
// the middle of the table, or the game's camera during scenes it frames on
// the board. Short screens with a layout (layouts.c) are rearranged piece by
// piece; any other screen is drawn centered.
// JVPPBPORT_GBAVIEW=1 gives the original 240x160 picture instead.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "global.h"
#include "main.h"
#include "constants/fields.h"
#include "jvppbport.h"

#define IO16(off) (*(u16 *)&gPortIo[off])

enum { LAYER_BG0, LAYER_BG1, LAYER_BG2, LAYER_BG3, LAYER_OBJ, LAYER_BD };

// How layers are kept, and why: the whole table is drawn 60 times a second,
// by slow phone and handheld processors too, so the work is done a tile or a
// line at a time, in plain loops over short arrays that the compiler turns
// into vector code.
//
// A background's line is an array of BGR555 colors with the top bit (OPAQUE)
// set; 0 is a transparent pixel. A sprite line has the same, and a second
// array with each pixel's key: priority << 9 | OAM index (the lower key is
// in front), with KEY_SEMI added if it's semi-transparent.
#define OPAQUE 0x8000
#define KEY_SEMI 0x8000
#define KEY_ORDER 0x7FFF
#define KEY_PRIORITY(key) (((key) >> 9) & 3)
_Static_assert(PORT_MAX_SPRITES <= 512, "sprite keys have 9 bits for the index");

// Which priorities (bits 0-3) a sprite line's pixels may have, and if any
// may be semi-transparent (SEEN_SEMI). 0: no sprites, the arrays hold nothing.
#define SEEN_SEMI 0x10
#define MAX_LINE PORT_MENU_MAX_W

static const u8 sObjSize[3][4][2] = {
    {{8, 8}, {16, 16}, {32, 32}, {64, 64}},   // square
    {{16, 8}, {32, 8}, {32, 16}, {64, 32}},   // wide
    {{8, 16}, {8, 32}, {16, 32}, {32, 64}},   // tall
};

// The palettes as drawn: OPAQUE set, and color 0 of each 16 transparent
// (RefreshPalette: made again if the game has changed them, looked at before
// each part of the picture).
static u16 sPalette[0x200];

static void RefreshPalette(void)
{
    static u16 last[0x200];
    static int made;
    const u16 *now = (const u16 *)gPortPltt;
    int i;

    if (made && memcmp(last, now, sizeof(last)) == 0)
        return;
    memcpy(last, now, sizeof(last));
    for (i = 0; i < 0x200; i++)
        sPalette[i] = i & 15 ? now[i] | OPAQUE : 0;
    made = TRUE;
}

static inline u32 Load32(const u8 *p)
{
    u32 v;

    memcpy(&v, p, 4);
    return v;
}

// One line of a 16-color tile (4 bytes) as 8 pixels.
static inline void TileLine(u32 pixels, const u16 *palette, int flipped, u16 *out)
{
    if (pixels == 0)
    {
        memset(out, 0, 16);
        return;
    }
    if (flipped)
    {
        out[7] = palette[pixels & 15];
        out[6] = palette[pixels >> 4 & 15];
        out[5] = palette[pixels >> 8 & 15];
        out[4] = palette[pixels >> 12 & 15];
        out[3] = palette[pixels >> 16 & 15];
        out[2] = palette[pixels >> 20 & 15];
        out[1] = palette[pixels >> 24 & 15];
        out[0] = palette[pixels >> 28];
        return;
    }
    out[0] = palette[pixels & 15];
    out[1] = palette[pixels >> 4 & 15];
    out[2] = palette[pixels >> 8 & 15];
    out[3] = palette[pixels >> 12 & 15];
    out[4] = palette[pixels >> 16 & 15];
    out[5] = palette[pixels >> 20 & 15];
    out[6] = palette[pixels >> 24 & 15];
    out[7] = palette[pixels >> 28];
}

struct BgInfo
{
    const u8 *chars;
    int charBlock, is8bpp, screenBase, width, height;
};

static void ReadBgInfo(int bg, struct BgInfo *b)
{
    u16 cnt = IO16(REG_OFFSET_BG0CNT + bg * 2);
    int size = (cnt >> 14) & 3;

    b->charBlock = (cnt >> 2) & 3;
    b->chars = &gPortVram[b->charBlock * 0x4000];
    b->is8bpp = (cnt >> 7) & 1;
    b->screenBase = ((cnt >> 8) & 0x1F) * 0x800;
    b->width = (size & 1) ? 512 : 256;
    b->height = (size & 2) ? 512 : 256;
}

static inline int BgPriority(int bg)
{
    return IO16(REG_OFFSET_BG0CNT + bg * 2) & 3;
}

static inline u16 MapEntry(const struct BgInfo *b, int tileX, int y)
{
    int block = (tileX >> 5) + ((y >> 8) * (b->width >> 8));
    const u16 *map = (const u16 *)&gPortVram[(b->screenBase + block * 0x800) & 0xFFFF];

    return map[((y & 255) >> 3) * 32 + (tileX & 31)];
}

// One line of a tiled background: `count` pixels from map position (hofs,
// line + vofs), all of `out` written.
static void RenderTextBg(int bg, int line, int hofs, int vofs, int count, u16 *out)
{
    struct BgInfo b;
    u16 tiles[PORT_TABLE_WIDTH + 16];
    int y, tileX, first, n, i;

    ReadBgInfo(bg, &b);
    y = (line + vofs) & (b.height - 1);
    hofs &= b.width - 1;
    tileX = hofs >> 3;
    first = hofs & 7;
    for (n = 0; n < first + count; n += 8, tileX++)
    {
        u16 entry = MapEntry(&b, tileX & ((b.width >> 3) - 1), y);
        int tile = entry & 0x3FF, py = entry & 0x800 ? 7 - (y & 7) : y & 7;

        if (b.is8bpp)
        {
            for (i = 0; i < 8; i++)
            {
                int color = b.chars[(tile * 64 + py * 8 + (entry & 0x400 ? 7 - i : i)) & 0xFFFF];

                tiles[n + i] = color ? ((const u16 *)gPortPltt)[color] | OPAQUE : 0;
            }
            continue;
        }
        TileLine(Load32(&b.chars[(tile * 32 + py * 4) & 0xFFFF]), &sPalette[(entry >> 12) * 16], entry & 0x400, &tiles[n]);
    }
    memcpy(out, tiles + first, count * sizeof(*out));
}

// Main boards: board tiles come from staticview.c (PortStreamedTile), which
// has all 56 rows, not just the 22 in VRAM.
#define STREAMED_SLOTS 22

// A main board's whole background layer from map position (0, 0), tile by
// tile: char-block-2 board tiles from all of the board's rows instead of VRAM.
static void RenderBoardBg(int bg, u16 out[PORT_TABLE_HEIGHT][PORT_TABLE_WIDTH])
{
    struct BgInfo b;
    int tx, ty, py;

    ReadBgInfo(bg, &b);
    if (b.is8bpp)
    {
        for (ty = 0; ty < PORT_TABLE_HEIGHT; ty++)
            RenderTextBg(bg, ty, 0, 0, PORT_TABLE_WIDTH, out[ty]);
        return;
    }
    for (ty = 0; ty < PORT_TABLE_HEIGHT / 8; ty++)
    {
        int y = (ty * 8) & (b.height - 1);

        for (tx = 0; tx < PORT_TABLE_WIDTH / 8; tx++)
        {
            u16 entry = MapEntry(&b, tx, y);
            int tile = entry & 0x3FF;
            const u8 *board = b.charBlock == 2 && tile < STREAMED_SLOTS * 32 ? PortStreamedTile(tile, y >> 3) : NULL;

            for (py = 0; py < 8; py++)
            {
                int line = entry & 0x800 ? 7 - py : py;

                TileLine(Load32(board ? board + line * 4 : &b.chars[(tile * 32 + line * 4) & 0xFFFF]),
                         &sPalette[(entry >> 12) * 16], entry & 0x400, &out[ty * 8 + py][tx * 8]);
            }
        }
    }
}

// The sprite list being drawn: the hardware OAM, or in the static table view
// the game's full list (gPortSprites), one entry per OAM index.
static struct PortSprite sSprites[PORT_MAX_SPRITES];
static int sSpriteCount;

// The sprites of it that show somewhere, worked out once a frame.
static struct DrawnSprite
{
    int index, kind;
    int x, y, w, h, boundsW, boundsH;  // the place its attributes say
    int affine, semi, is8bpp, flipX, flipY, tile;
    u16 key;
    s16 pa, pb, pc, pd;
    const u16 *palette;                // 16 colors (or 256), OPAQUE set
} sDrawn[PORT_MAX_SPRITES];
static int sDrawnCount;
static u16 sOwnPalettes[PORT_MAX_SPRITES][16];

static void LoadHardwareSprites(void)
{
    const u16 *oam = (const u16 *)gPortOam;
    int i;

    for (i = 0; i < 128; i++)
    {
        memcpy(sSprites[i].attr, &oam[i * 4], 8);
        sSprites[i].kind = PORT_SPRITE_SCREEN;
        sSprites[i].ownPalette = FALSE;
    }
    sSpriteCount = 128;
}

// Goes through sSprites for this frame (after any changes to it).
static void PrepareSprites(void)
{
    int i, k;

    sDrawnCount = 0;
    for (i = 0; i < sSpriteCount; i++)
    {
        const struct PortSprite *sprite = &sSprites[i];
        struct DrawnSprite *d = &sDrawn[sDrawnCount];
        u16 attr0 = sprite->attr[0], attr1 = sprite->attr[1], attr2 = sprite->attr[2];
        int doubleSize = (attr0 >> 9) & 1, mode = (attr0 >> 10) & 3, shape = (attr0 >> 14) & 3, size = (attr1 >> 14) & 3;

        d->affine = (attr0 >> 8) & 1;
        if (sprite->kind == PORT_SPRITE_HIDDEN || (!d->affine && doubleSize))
            continue;  // hidden
        if (shape == 3 || mode == 2 || mode == 3)
            continue;  // invalid shape / object window (unused)
        d->index = i;
        d->kind = sprite->kind;
        d->w = sObjSize[shape][size][0];
        d->h = sObjSize[shape][size][1];
        d->boundsW = d->w << (d->affine && doubleSize);
        d->boundsH = d->h << (d->affine && doubleSize);
        d->semi = mode == 1;
        d->is8bpp = (attr0 >> 13) & 1;
        d->flipX = !d->affine && (attr1 & 0x1000);
        d->flipY = !d->affine && (attr1 & 0x2000);
        d->tile = attr2 & 0x3FF;
        d->key = ((attr2 >> 10) & 3) << 9 | i | (d->semi ? KEY_SEMI : 0);
        if (sprite->kind == PORT_SPRITE_TABLE)
        {
            d->x = sprite->x;
            d->y = sprite->y;
        }
        else
        {
            d->y = attr0 & 0xFF;
            if (d->y + d->boundsH > 256)
                d->y -= 256;  // wraps from the bottom of the 256-line space
            d->x = attr1 & 0x1FF;
            if (d->x >= 256)
                d->x -= 512;
        }
        if (d->affine)
        {
            int m = (attr1 >> 9) & 0x1F;
            d->pa = sSprites[m * 4].attr[3];
            d->pb = sSprites[m * 4 + 1].attr[3];
            d->pc = sSprites[m * 4 + 2].attr[3];
            d->pd = sSprites[m * 4 + 3].attr[3];
        }
        d->palette = NULL;
        if (sprite->ownPalette)
        {
            for (k = 0; k < 16; k++)
                sOwnPalettes[i][k] = gPortSpritePalettes[i][k] | OPAQUE;
            d->palette = sOwnPalettes[i];
        }
        sDrawnCount++;
    }
}

static int sOnlySprite = -1;  // >= 0: sprites other than this OAM index aren't drawn

// Screen sprites drawn across the whole table (PortRenderScanline): out[0]
// is screen x -sScreenLeft, and only sprites that show at least partly on the
// GBA's own 240 columns are drawn (the game parks some just off its edges).
static int sScreenLeft, sScreenWide;

// One line (`row` lines down from its top) of a sprite at column x0 of a
// sprite line of `width` pixels, where it's in front of what's there.
static void SpriteLine(const struct DrawnSprite *d, int row, int x0, int width, u16 *colors, u16 *keys)
{
    int oneDimensional = (IO16(REG_OFFSET_DISPCNT) & DISPCNT_OBJ_1D_MAP) != 0;
    int from = x0 < 0 ? -x0 : 0, to = x0 + d->boundsW > width ? width - x0 : d->boundsW;
    int tileStep = d->is8bpp ? 2 : 1, rowStep = oneDimensional ? (d->w >> 3) * tileStep : 32;
    const u8 *tiles = &gPortVram[0x10000];
    const u16 *palette = d->palette;
    u16 key = d->key;
    int x;

    if (from >= to)
        return;
    if (!palette)
        palette = &sPalette[0x100 + (d->is8bpp ? 0 : (sSprites[d->index].attr[2] >> 12) * 16)];
    if (!d->affine && !d->is8bpp)
    {
        // The usual kind, 8 pixels at a time.
        int ty = d->flipY ? d->h - 1 - row : row, column, i;

        for (column = from >> 3; column * 8 < to; column++)
        {
            int tile = d->tile + (ty >> 3) * rowStep + (d->flipX ? (d->w >> 3) - 1 - column : column);
            u32 pixels = Load32(&tiles[(tile & 0x3FF) * 32 + (ty & 7) * 4]);
            u16 line[8];

            if (pixels == 0)
                continue;
            if (d->palette)
            {
                // (Its color 0 isn't marked transparent.)
                for (i = 0; i < 8; i++)
                {
                    int color = pixels >> (4 * i) & 15;

                    line[d->flipX ? 7 - i : i] = color ? palette[color] : 0;
                }
            }
            else
                TileLine(pixels, palette, d->flipX, line);
            for (i = column * 8 < from ? from - column * 8 : 0; i < 8 && column * 8 + i < to; i++)
            {
                int at = x0 + column * 8 + i;

                if (line[i] && (key & KEY_ORDER) < (keys[at] & KEY_ORDER))
                {
                    colors[at] = line[i];
                    keys[at] = key;
                }
            }
        }
        return;
    }
    for (x = from; x < to; x++)
    {
        int tx = x, ty = row, color, at = x0 + x;
        const u8 *tile;

        if ((key & KEY_ORDER) >= (keys[at] & KEY_ORDER))
            continue;
        if (d->affine)
        {
            // Rotate/scale about the sprite's center.
            int cx = x - d->boundsW / 2, cy = row - d->boundsH / 2;
            tx = ((d->pa * cx + d->pb * cy) >> 8) + d->w / 2;
            ty = ((d->pc * cx + d->pd * cy) >> 8) + d->h / 2;
            if (tx < 0 || tx >= d->w || ty < 0 || ty >= d->h)
                continue;
        }
        if (d->flipX)
            tx = d->w - 1 - tx;
        if (d->flipY)
            ty = d->h - 1 - ty;
        tile = &tiles[((d->tile + (ty >> 3) * rowStep + (tx >> 3) * tileStep) & 0x3FF) * 32];
        if (d->is8bpp)
            color = tile[(ty & 7) * 8 + (tx & 7)];
        else
            color = tile[(ty & 7) * 4 + ((tx & 7) >> 1)] >> (tx & 1 ? 4 : 0) & 15;
        if (color == 0)
            continue;
        // (256-color sprites use colors 16, 32... too, which sPalette says are transparent.)
        colors[at] = d->palette ? palette[color & 15]
                   : d->is8bpp ? ((const u16 *)gPortPltt)[0x100 + color] | OPAQUE : palette[color];
        keys[at] = key;
    }
}

// Draws line `line` of the GBA screen's sprites (kind SCREEN or PAUSE) into
// `colors` and `keys` (`width` pixels), positions from the OAM bits like the
// GBA. Returns the line's SEEN_ bits.
static int RenderSprites(int kind, int line, int width, u16 *colors, u16 *keys, int opaqueOnly)
{
    int i, seen = 0;

    for (i = 0; i < sDrawnCount; i++)
    {
        const struct DrawnSprite *d = &sDrawn[i];
        int x = d->x;

        if (line < d->y || line >= d->y + d->boundsH || d->kind != kind)
            continue;
        if ((sOnlySprite >= 0 && d->index != sOnlySprite) || (opaqueOnly && d->semi))
            continue;
        if (sScreenWide)
        {
            if (x + d->boundsW <= 0 || x >= PORT_SCREEN_WIDTH)
                continue;
            x += sScreenLeft;
        }
        if (!seen)
        {
            memset(colors, 0, width * sizeof(*colors));
            memset(keys, 0xFF, width * sizeof(*keys));
        }
        seen |= 1 << KEY_PRIORITY(d->key) | (d->semi ? SEEN_SEMI : 0);
        SpriteLine(d, line - d->y, x, width, colors, keys);
    }
    return seen;
}

// A main board's sprites, all lines at once (positions: the sprites' x, y).
static u16 sTableColors[PORT_TABLE_HEIGHT][PORT_TABLE_WIDTH], sTableKeys[PORT_TABLE_HEIGHT][PORT_TABLE_WIDTH];
static u8 sTableSeen[PORT_TABLE_HEIGHT];  // SEEN_ bits; a line's arrays hold something only where it isn't 0

static void RenderTableSprites(void)
{
    int i, y;

    for (i = 0; i < sDrawnCount; i++)
    {
        const struct DrawnSprite *d = &sDrawn[i];

        if (d->kind != PORT_SPRITE_TABLE || d->x >= PORT_TABLE_WIDTH || d->x + d->boundsW <= 0)
            continue;
        for (y = max(0, d->y); y < PORT_TABLE_HEIGHT && y < d->y + d->boundsH; y++)
        {
            if (!sTableSeen[y])
            {
                memset(sTableColors[y], 0, sizeof(sTableColors[y]));
                memset(sTableKeys[y], 0xFF, sizeof(sTableKeys[y]));
            }
            sTableSeen[y] |= 1 << KEY_PRIORITY(d->key) | (d->semi ? SEEN_SEMI : 0);
            SpriteLine(d, y - d->y, d->x, PORT_TABLE_WIDTH, sTableColors[y], sTableKeys[y]);
        }
    }
}

// The registers that decide how layers are combined.
struct BlendRegs
{
    u16 dispcnt, bldcnt;
    int effect, eva, evb, evy;
    u16 backdrop;
};

static void ReadBlendRegs(struct BlendRegs *r)
{
    u16 bldalpha = IO16(REG_OFFSET_BLDALPHA);

    r->dispcnt = IO16(REG_OFFSET_DISPCNT);
    r->bldcnt = IO16(REG_OFFSET_BLDCNT);
    r->effect = (r->bldcnt >> 6) & 3;
    r->eva = bldalpha & 0x1F;
    r->evb = (bldalpha >> 8) & 0x1F;
    r->evy = IO16(REG_OFFSET_BLDY) & 0x1F;
    r->backdrop = ((const u16 *)gPortPltt)[0];
    if (r->eva > 16) r->eva = 16;
    if (r->evb > 16) r->evb = 16;
    if (r->evy > 16) r->evy = 16;
}

// The layers of one line to combine. NULL (or seen 0): nothing there.
struct Layers
{
    const u16 *bg[4];
    u8 priority[4];
    const u16 *obj, *objKeys;
    int seen;  // SEEN_ bits of the sprites
};

// Combining a line works from the back to the front: each layer's opaque
// pixels go on top of what's there, and what they cover becomes `second`,
// the layer a blend mixes with. top and second are colors; topId and
// secondId have the bit of their layer (1 << LAYER_...), as in BLDCNT, with
// ID_SEMI for a semi-transparent sprite.
#define ID_SEMI 0x40

// (These loops pick with masks, not with ?: on the stored value: clang's ARM
// code stays one pixel at a time otherwise.)

// Only what's on top (when nothing on the line can blend or fade).
static void OverBg(const u16 *restrict bg, int n, u16 *restrict top)
{
    int x;

    for (x = 0; x < n; x++)
    {
        u16 on = bg[x] & OPAQUE ? 0xFFFF : 0;

        top[x] = (bg[x] & on) | (top[x] & ~on);
    }
}

static void OverObj(const u16 *restrict obj, const u16 *restrict keys, int priority, int n, u16 *restrict top)
{
    int x;

    for (x = 0; x < n; x++)
    {
        u16 on = (keys[x] & (KEY_ORDER & ~0x1FF)) == priority << 9 ? 0xFFFF : 0;

        top[x] = (obj[x] & on) | (top[x] & ~on);
    }
}

static void OverBgIds(const u16 *restrict bg, u16 id, int n, u16 *restrict top, u16 *restrict topId,
                      u16 *restrict second, u16 *restrict secondId)
{
    int x;

    for (x = 0; x < n; x++)
    {
        u16 on = bg[x] & OPAQUE ? 0xFFFF : 0;

        second[x] = (top[x] & on) | (second[x] & ~on);
        secondId[x] = (topId[x] & on) | (secondId[x] & ~on);
        top[x] = (bg[x] & on) | (top[x] & ~on);
        topId[x] = (id & on) | (topId[x] & ~on);
    }
}

static void OverObjIds(const u16 *restrict obj, const u16 *restrict keys, int priority, int n, u16 *restrict top,
                       u16 *restrict topId, u16 *restrict second, u16 *restrict secondId)
{
    int x;

    for (x = 0; x < n; x++)
    {
        u16 on = (keys[x] & (KEY_ORDER & ~0x1FF)) == priority << 9 ? 0xFFFF : 0;
        u16 id = 1 << LAYER_OBJ | (keys[x] & KEY_SEMI ? ID_SEMI : 0);

        second[x] = (top[x] & on) | (second[x] & ~on);
        secondId[x] = (topId[x] & on) | (secondId[x] & ~on);
        top[x] = (obj[x] & on) | (top[x] & ~on);
        topId[x] = (id & on) | (topId[x] & ~on);
    }
}

// top mixed with second where both are blend targets (or top is a
// semi-transparent sprite); those pixels' topId becomes 0: no fade for them.
static void BlendLine(const struct BlendRegs *r, int n, u16 *restrict top, u16 *restrict topId,
                      const u16 *restrict second, const u16 *restrict secondId)
{
    u16 first = ID_SEMI | (r->effect == 1 ? r->bldcnt & 0x3F : 0), under = (r->bldcnt >> 8) & 0x3F;
    u16 eva = r->eva, evb = r->evb;
    int x;

    for (x = 0; x < n; x++)
    {
        u16 a = top[x], b = second[x];
        u16 on = (topId[x] & first ? 0xFFFF : 0) & (secondId[x] & under ? 0xFFFF : 0);
        u16 red = (u16)((a & 31) * eva + (b & 31) * evb) >> 4;
        u16 green = (u16)((a >> 5 & 31) * eva + (b >> 5 & 31) * evb) >> 4;
        u16 blue = (u16)((a >> 10 & 31) * eva + (b >> 10 & 31) * evb) >> 4;

        red = red > 31 ? 31 : red;
        green = green > 31 ? 31 : green;
        blue = blue > 31 ? 31 : blue;
        top[x] = ((red | green << 5 | blue << 10) & on) | (a & ~on);
        topId[x] &= ~on;
    }
}

// Whole-screen fades to white (effect 2) or black (3).
static void FadeLine(const struct BlendRegs *r, int n, u16 *restrict top, const u16 *restrict topId)
{
    u16 first = r->bldcnt & 0x3F, evy = r->evy;
    int x;

    if (r->effect == 2)
        for (x = 0; x < n; x++)
        {
            u16 c = top[x], on = topId[x] & first ? 0xFFFF : 0;
            u16 red = c & 31, green = c >> 5 & 31, blue = c >> 10 & 31;

            red += (u16)((31 - red) * evy) >> 4;
            green += (u16)((31 - green) * evy) >> 4;
            blue += (u16)((31 - blue) * evy) >> 4;
            top[x] = ((red | green << 5 | blue << 10) & on) | (c & ~on);
        }
    else
        for (x = 0; x < n; x++)
        {
            u16 c = top[x], on = topId[x] & first ? 0xFFFF : 0;
            u16 red = c & 31, green = c >> 5 & 31, blue = c >> 10 & 31;

            red -= (u16)(red * evy) >> 4;
            green -= (u16)(green * evy) >> 4;
            blue -= (u16)(blue * evy) >> 4;
            top[x] = ((red | green << 5 | blue << 10) & on) | (c & ~on);
        }
}

static void LineToArgb(const u16 *restrict in, int n, uint32_t *restrict out)
{
    int x;

    for (x = 0; x < n; x++)
    {
        u32 c = in[x];
        u32 rgb = (c & 31) << 19 | (c >> 5 & 31) << 11 | (c >> 10 & 31) << 3;

        out[x] = 0xFF000000 | rgb | (rgb >> 5 & 0x070707);
    }
}

// Combines `n` pixels of the layers into the final colors, as the GBA does:
// a lower priority number is in front; sprites beat backgrounds of equal
// priority; BG0 beats BG1 and so on.
static void Composite(const struct Layers *l, const struct BlendRegs *r, int n, uint32_t *out)
{
    u16 top[MAX_LINE], topId[MAX_LINE], second[MAX_LINE], secondId[MAX_LINE];
    int blends = (l->seen & SEEN_SEMI) || (r->effect == 1 && (r->bldcnt & 0x3F));
    int fades = r->effect >= 2 && r->evy && (r->bldcnt & 0x3F);
    int p, bg, x;

    for (x = 0; x < n; x++)
        top[x] = r->backdrop;
    if (blends || fades)
        for (x = 0; x < n; x++)
        {
            topId[x] = secondId[x] = 1 << LAYER_BD;
            second[x] = r->backdrop;
        }
    for (p = 3; p >= 0; p--)
    {
        for (bg = 3; bg >= 0; bg--)
        {
            if (!l->bg[bg] || l->priority[bg] != p)
                continue;
            if (blends || fades)
                OverBgIds(l->bg[bg], 1 << bg, n, top, topId, second, secondId);
            else
                OverBg(l->bg[bg], n, top);
        }
        if (!(l->seen & (1 << p)))
            continue;
        if (blends || fades)
            OverObjIds(l->obj, l->objKeys, p, n, top, topId, second, secondId);
        else
            OverObj(l->obj, l->objKeys, p, n, top);
    }
    if (blends)
        BlendLine(r, n, top, topId, second, secondId);
    if (fades)
        FadeLine(r, n, top, topId);
    LineToArgb(top, n, out);
}

// The GBA screen's backgrounds (those of `mask` that are on) on one line, for
// Composite.
static void ScreenBgs(int line, const struct BlendRegs *regs, int mask, int count, u16 (*out)[PORT_SCREEN_WIDTH],
                      struct Layers *l)
{
    int bg;

    for (bg = 0; bg < 4; bg++)
    {
        l->bg[bg] = NULL;
        if (!(mask & (1 << bg)) || !(regs->dispcnt & (DISPCNT_BG0_ON << bg)))
            continue;
        RenderTextBg(bg, line, IO16(REG_OFFSET_BG0HOFS + bg * 4) & 0x1FF, IO16(REG_OFFSET_BG0VOFS + bg * 4) & 0x1FF,
                     count, out[bg]);
        l->bg[bg] = out[bg];
        l->priority[bg] = BgPriority(bg);
    }
}

// Some background of `l` has a pixel at x.
static inline int AnyBg(const struct Layers *l, int x)
{
    return (l->bg[0] && l->bg[0][x]) || (l->bg[1] && l->bg[1][x]) || (l->bg[2] && l->bg[2][x]) || (l->bg[3] && l->bg[3][x]);
}

// Draws one line of the GBA screen (all layers, current registers).
static void RenderGbaLine(int line, uint32_t *out)
{
    static u16 bgs[4][PORT_SCREEN_WIDTH], obj[PORT_SCREEN_WIDTH], keys[PORT_SCREEN_WIDTH];
    struct BlendRegs regs;
    struct Layers l = {0};
    int x;

    ReadBlendRegs(&regs);
    if (regs.dispcnt & DISPCNT_FORCED_BLANK)
    {
        for (x = 0; x < PORT_SCREEN_WIDTH; x++)
            out[x] = 0xFFFFFFFF;
        return;
    }
    ScreenBgs(line, &regs, 0xF, PORT_SCREEN_WIDTH, bgs, &l);
    if (regs.dispcnt & DISPCNT_OBJ_ON)
    {
        l.seen = RenderSprites(PORT_SPRITE_SCREEN, line, PORT_SCREEN_WIDTH, obj, keys, FALSE);
        l.obj = obj;
        l.objKeys = keys;
    }
    Composite(&l, &regs, PORT_SCREEN_WIDTH, out);
}

// Draws lines y..y+h-1, columns 0..w-1 of the backgrounds as they are now
// (no sprites, no blending or fades) into `out` (w pixels per line). For
// layouts that show more than the game draws at once (see pokedex.c).
void PortCaptureBgLines(int y, int h, int w, uint32_t *out)
{
    PortCaptureBgLayers(y, h, w, out, 0xF);
}

// One background's lines 0..h-1 from map x `mapX` (its own vertical scroll),
// ignoring the game's horizontal scroll; alpha 0 where it has no pixel.
void PortCaptureBgMap(int bg, int mapX, int w, int h, uint32_t *out)
{
    u16 line[PORT_SCREEN_WIDTH];
    int y, x;

    RefreshPalette();
    for (y = 0; y < h; y++)
    {
        if (IO16(REG_OFFSET_DISPCNT) & (DISPCNT_BG0_ON << bg))
            RenderTextBg(bg, y, mapX & 0x1FF, IO16(REG_OFFSET_BG0VOFS + bg * 4) & 0x1FF, w, line);
        else
            memset(line, 0, sizeof(line));
        LineToArgb(line, w, &out[y * w]);
        for (x = 0; x < w; x++)
            if (!line[x])
                out[y * w + x] = 0;
    }
}

// The same with only some backgrounds (bit n: BGn); where none of them has a
// pixel, the picture is see-through (alpha 0: layouts draw what's under it).
void PortCaptureBgLayers(int y, int h, int w, uint32_t *out, int mask)
{
    static u16 bgs[4][PORT_SCREEN_WIDTH];
    struct BlendRegs regs;
    struct Layers l = {0};
    int line, x;

    RefreshPalette();
    ReadBlendRegs(&regs);
    regs.bldcnt = 0;
    regs.effect = 0;
    for (line = y; line < y + h; line++)
    {
        uint32_t *row = &out[(line - y) * w];

        ScreenBgs(line, &regs, mask, w, bgs, &l);
        Composite(&l, &regs, w, row);
        for (x = 0; x < w; x++)
            if (!AnyBg(&l, x))
                row[x] = 0;
    }
}

// ---- The tall canvas ----

static uint32_t *sCanvas;
static int sTableMode;           // drawing a whole main board this frame
static int sWindowX, sWindowY;   // canvas position of the GBA screen's top-left
static int sBoardX, sBoardY;     // board position where the GBA screen is drawn (PortPopupWindow)
// The pause panel drawn apart from the GBA screen (PortPauseSprite): its
// board position, and its finished pixels per GBA line (alpha 0: none).
static int sPauseX, sPauseY, sPauseSplit;
static uint32_t sPauseLines[PORT_SCREEN_HEIGHT][PORT_TABLE_WIDTH];
static void DrawPausePanel(void);
static int sPopupAtCamera;       // ... and that is where the game's camera is
// The board layers BG1-BG3 for the whole table, drawn once per frame (the
// table's sprites: sTableColors).
static u16 sBoard[3][PORT_TABLE_HEIGHT][PORT_TABLE_WIDTH];
static u8 sBoardPriority[3], sBoardOn[3];
_Static_assert(PORT_TABLE_X == 0 && PORT_TABLE_Y == 0 && PORT_TABLE_WIDTH == PORT_CANVAS_WIDTH
               && PORT_TABLE_HEIGHT == PORT_CANVAS_HEIGHT, "the table is the whole canvas (PortRenderBegin)");
// The HUD's pixels (see TakeHudPixels), by GBA screen line.
static u16 sHud[PORT_SCREEN_HEIGHT][PORT_SCREEN_WIDTH];
static u8 sHudPriority[PORT_SCREEN_HEIGHT];
static struct BlendRegs sHudRegs[PORT_SCREEN_HEIGHT];
static s16 sHudRightFrom[PORT_SCREEN_HEIGHT];  // screen x where the score row's right half starts, or -1
static s16 sHudBoltFrom[PORT_SCREEN_HEIGHT];   // screen x of the bolt's column on the score row
static s16 sHudTimerFrom[PORT_SCREEN_HEIGHT];  // screen x where the timer starts on this line, or -1
static s8 sHudTimerRow[PORT_SCREEN_HEIGHT];    // the timer's pixel row (0-15) on this line

// This frame's canvas size (see PortRenderBegin), and the menu size.
static int sFrameW = PORT_CANVAS_WIDTH, sFrameH = PORT_CANVAS_HEIGHT;
static int sMenuW = PORT_CANVAS_WIDTH, sMenuH = PORT_CANVAS_HEIGHT;

void PortSetMenuSize(int w, int h)
{
    sMenuW = w < PORT_CANVAS_WIDTH ? PORT_CANVAS_WIDTH : w > PORT_MENU_MAX_W ? PORT_MENU_MAX_W : w;
    sMenuH = h < PORT_CANVAS_HEIGHT ? PORT_CANVAS_HEIGHT : h > PORT_MENU_MAX_H ? PORT_MENU_MAX_H : h;
}

void PortMenuSize(int *w, int *h)
{
    *w = sMenuW;
    *h = sMenuH;
}

int PortCanvasWidth(void)
{
    return gPortStaticView ? sFrameW : PORT_SCREEN_WIDTH;
}

int PortCanvasHeight(void)
{
    return gPortStaticView ? sFrameH : PORT_SCREEN_HEIGHT;
}

// A Ruby/Sapphire board is on screen (set up in all_board_pinball_game_main.c:
// BG3 is the 256x512 board background on char block 2, screen block 0).
static int MainBoardShown(void)
{
    u16 bg3cnt = IO16(REG_OFFSET_BG3CNT);

    if (gMain.mainState != STATE_GAME_MAIN && gMain.mainState != STATE_GAME_IDLE)
        return FALSE;
    if (gMain.selectedField >= FIELD_BONUS_START)
        return FALSE;
    return (bg3cnt & (BGCNT_TXT256x512 | (3 << 2) | (0x1F << 8))) == (BGCNT_TXT256x512 | BGCNT_CHARBASE(2) | BGCNT_SCREENBASE(0));
}

static void KeepTable(const struct BlendRegs *regs);

// ---- Short screens rearranged by a layout ----

static const struct PortLayout *sLayout;  // this frame's layout, or NULL
#define FILL_MAX 64
static u16 sFill[FILL_MAX][FILL_MAX];  // the fill pattern

// The fill pattern under canvas pixels (x, y) to (x + n - 1, y).
static void FillLine(int x, int y, int n, u16 *out)
{
    const u16 *line = sFill[y % sLayout->fillH];
    int i, at = x % sLayout->fillW;

    for (i = 0; i < n; i++)
    {
        out[i] = line[at];
        if (++at == sLayout->fillW)
            at = 0;
    }
}

// Whole-screen fades (every layer shown is a fade target) apply to pictures
// too.
static u32 FadeArgb(u32 c, const struct BlendRegs *regs)
{
    int k, evy = regs->evy;
    u32 out = 0xFF000000;

    if ((regs->bldcnt & 0x1F) != ((regs->dispcnt >> 8) & 0x1F) || (regs->effect != 2 && regs->effect != 3) || evy == 0)
        return c;
    for (k = 0; k < 24; k += 8)
    {
        int v = (c >> k) & 0xFF;
        v = regs->effect == 2 ? v + (((255 - v) * evy) >> 4) : v - ((v * evy) >> 4);
        out |= (u32)v << k;
    }
    return out;
}

static u32 Scale(u32 c, int brightness)
{
    u32 out = 0xFF000000;
    int k;

    for (k = 0; k < 24; k += 8)
    {
        u32 v = (((c >> k) & 0xFF) * brightness) >> 8;
        out |= (v > 255 ? 255 : v) << k;
    }
    return out;
}

// Averages the source pixels under one pixel of a picture drawn at another
// size.
static u32 ScaledPixel(const struct PortLayoutImage *im, int x, int y, int dw, int dh)
{
    int x0 = x * im->w / dw, x1 = (x + 1) * im->w / dw;
    int y0 = y * im->h / dh, y1 = (y + 1) * im->h / dh;
    u32 r = 0, g = 0, b = 0, n = 0;
    int sx, sy;

    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;
    for (sy = y0; sy < y1; sy++)
    {
        for (sx = x0; sx < x1; sx++)
        {
            u32 q = im->pixels[sy * im->w + sx];
            r += (q >> 16) & 0xFF;
            g += (q >> 8) & 0xFF;
            b += q & 0xFF;
            n++;
        }
    }
    return 0xFF000000 | ((r / n) << 16) | ((g / n) << 8) | (b / n);
}

static void DrawLayoutImage(uint32_t *canvas, const struct PortLayoutImage *im, const struct BlendRegs *regs)
{
    int w = im->dw ? im->dw : im->w, h = im->dh ? im->dh : im->h;
    int x, y;

    for (y = 0; y < h; y++)
    {
        int cy = im->dy + y;
        if (cy < 0 || cy >= PortCanvasHeight())
            continue;
        for (x = 0; x < w; x++)
        {
            int cx = im->dx + x;
            u32 c;
            if (cx < 0 || cx >= PortCanvasWidth())
                continue;
            if (!im->pixels)
                c = im->color;
            else if (w != im->w || h != im->h)
                c = ScaledPixel(im, x, y, w, h);
            else
                c = im->pixels[y * im->w + x];
            if (!(c >> 24))
                continue;  // see-through (PortCaptureBgLayers)
            if (im->brightness != 256)
                c = Scale(c, im->brightness);
            if ((c >> 24) != 0xFF)
            {
                // Half see-through (e.g. a shadow): mixed with what's there.
                u32 a = c >> 24, under = canvas[cy * PortCanvasWidth() + cx], over = FadeArgb(c | 0xFF000000, regs), mix = 0xFF000000;
                int k;

                for (k = 0; k < 24; k += 8)
                    mix |= ((((over >> k) & 0xFF) * a + ((under >> k) & 0xFF) * (255 - a)) / 255) << k;
                canvas[cy * PortCanvasWidth() + cx] = mix;
                continue;
            }
            canvas[cy * PortCanvasWidth() + cx] = FadeArgb(c, regs);
        }
    }
}

static void DrawLayoutTile(uint32_t *canvas, const struct PortLayoutTile *t, const struct BlendRegs *regs)
{
    u16 patch[FILL_MAX];
    uint32_t colors[FILL_MAX];
    struct Layers l = {0};
    int x, y, row;

    if (!(regs->dispcnt & (DISPCNT_BG0_ON << t->bg)))
        return;
    l.bg[t->bg] = patch;
    l.priority[t->bg] = BgPriority(t->bg);
    for (row = 0; row < t->h; row++)
    {
        RenderTextBg(t->bg, row, t->mapX, t->mapY, t->w, patch);
        Composite(&l, regs, t->w, colors);
        for (y = row; y < t->dh; y += t->h)
        {
            int cy = t->dy + y;

            if (cy < 0 || cy >= PortCanvasHeight())
                continue;
            for (x = 0; x < t->dw; x++)
            {
                int cx = t->dx + x;

                if (cx >= 0 && cx < PortCanvasWidth())
                    canvas[cy * PortCanvasWidth() + cx] = colors[x % t->w];
            }
        }
    }
}

static void LayoutBegin(uint32_t *canvas)
{
    int width = PortCanvasWidth(), height = PortCanvasHeight(), bg = sLayout->fillBg;
    struct BlendRegs regs;
    struct Layers l = {0};
    u16 fill[MAX_LINE];
    int x, y;

    ReadBlendRegs(&regs);
    if (regs.dispcnt & DISPCNT_FORCED_BLANK)
    {
        for (x = 0; x < width * height; x++)
            canvas[x] = 0xFFFFFFFF;
        return;
    }
    memset(sFill, 0, sizeof(sFill));
    if (bg >= 0)
    {
        for (y = 0; y < sLayout->fillH && (regs.dispcnt & (DISPCNT_BG0_ON << bg)); y++)
            RenderTextBg(bg, sLayout->fillY + y, (IO16(REG_OFFSET_BG0HOFS + bg * 4) + sLayout->fillX) & 0x1FF,
                         IO16(REG_OFFSET_BG0VOFS + bg * 4) & 0x1FF, sLayout->fillW, sFill[y]);
        l.bg[bg] = fill;
        l.priority[bg] = BgPriority(bg);
    }
    for (y = 0; y < height; y++)
    {
        uint32_t *row = &canvas[y * width];
        int period = bg >= 0 ? sLayout->fillH : 1;

        if (sLayout->image)
        {
            for (x = 0; x < width; x++)
                row[x] = FadeArgb(sLayout->image[y * PORT_CANVAS_WIDTH + x], &regs);
            continue;
        }
        if (y >= period)
        {
            memcpy(row, row - period * width, width * 4);
            continue;
        }
        if (bg >= 0)
            FillLine(0, y, width, fill);
        Composite(&l, &regs, width, row);
    }
    for (x = 0; x < sLayout->tileCount; x++)
        DrawLayoutTile(canvas, &sLayout->tiles[x], &regs);
    for (x = 0; x < sLayout->imageCount; x++)
        DrawLayoutImage(canvas, &sLayout->images[x], &regs);
}

// Draws the parts of GBA screen line `line` that the layout places somewhere.
static void LayoutScanline(int line)
{
    static u16 bgs[4][PORT_SCREEN_WIDTH], own[4][PORT_SCREEN_WIDTH];
    // The sprites, and only those that aren't semi-transparent.
    static u16 obj[2][PORT_SCREEN_WIDTH], keys[2][PORT_SCREEN_WIDTH];
    int width = PortCanvasWidth(), height = PortCanvasHeight();
    struct BlendRegs regs;
    struct Layers screen = {0};
    int seen[2] = {-1, -1};  // (-1: not drawn yet)
    int i, bg, x, any = FALSE;

    for (i = 0; i < sLayout->pieceCount && !any; i++)
        any = line >= sLayout->pieces[i].sy && line < sLayout->pieces[i].sy + sLayout->pieces[i].h;
    if (!any)
        return;

    ReadBlendRegs(&regs);
    if (regs.dispcnt & DISPCNT_FORCED_BLANK)
        return;
    ScreenBgs(line, &regs, 0xF, PORT_SCREEN_WIDTH, bgs, &screen);

    for (i = 0; i < sLayout->pieceCount; i++)
    {
        const struct PortLayoutPiece *pc = &sLayout->pieces[i];
        int r, from, n, solid = pc->opaqueObjOnly != 0;

        if (line < pc->sy || line >= pc->sy + pc->h)
            continue;
        // The piece's columns that are on the screen and on the canvas.
        from = max(0, max(-pc->sx, -pc->dx));
        n = min(pc->w, min(PORT_SCREEN_WIDTH - pc->sx, width - pc->dx)) - from;
        if (n <= 0)
            continue;
        // Every canvas row showing this line (more than one if stretched, dh).
        for (r = line - pc->sy; r < (pc->dh ? pc->dh : pc->h); r += pc->h)
        {
            int cy = pc->dy + r, sx = pc->sx + from;
            struct Layers l = {0};
            u16 fill[PORT_SCREEN_WIDTH];
            uint32_t colors[PORT_SCREEN_WIDTH], *out;

            if (cy < 0 || cy >= height)
                continue;
            for (bg = 0; bg < 4; bg++)
            {
                l.priority[bg] = BgPriority(bg);
                if (!(pc->layers & (1 << bg)))
                    continue;
                if (pc->bgX && (regs.dispcnt & (DISPCNT_BG0_ON << bg)))
                {
                    // The piece's own scroll: its backgrounds drawn again, from map
                    // x (bgX - 1) at the rectangle's left edge.
                    RenderTextBg(bg, line, (pc->bgX - 1 - pc->sx) & 0x1FF, IO16(REG_OFFSET_BG0VOFS + bg * 4) & 0x1FF,
                                 PORT_SCREEN_WIDTH, own[bg]);
                    l.bg[bg] = own[bg] + sx;
                }
                else if (screen.bg[bg])
                    l.bg[bg] = screen.bg[bg] + sx;
            }
            if ((pc->layers & (1 << LAYER_OBJ)) && (regs.dispcnt & DISPCNT_OBJ_ON))
            {
                if (seen[solid] < 0)
                    seen[solid] = RenderSprites(PORT_SPRITE_SCREEN, line, PORT_SCREEN_WIDTH, obj[solid], keys[solid], solid);
                l.seen = seen[solid];
                l.obj = obj[solid] + sx;
                l.objKeys = keys[solid] + sx;
            }
            out = &sCanvas[cy * width + pc->dx + from];
            if (pc->fillUnder)
            {
                // Nothing of this piece at a pixel: keep what's under it.
                u8 shown[PORT_SCREEN_WIDTH];

                for (x = 0; x < n; x++)
                    shown[x] = AnyBg(&l, x) || (l.seen && l.obj[x]);
                if (sLayout->fillBg >= 0 && !(pc->layers & (1 << sLayout->fillBg)))
                {
                    FillLine(pc->dx + from, cy, n, fill);
                    l.bg[sLayout->fillBg] = fill;
                }
                Composite(&l, &regs, n, colors);
                for (x = 0; x < n; x++)
                    if (!shown[x])
                        colors[x] = 0;
            }
            else
                Composite(&l, &regs, n, colors);
            if (pc->darken)
            {
                struct BlendRegs dark = regs;
                dark.bldcnt = 0x1F | (3 << 6);
                dark.dispcnt = 0x1F00;
                dark.effect = 3;
                dark.evy = pc->darken;
                for (x = 0; x < n; x++)
                    if (colors[x])
                        colors[x] = FadeArgb(colors[x], &dark);
            }
            for (x = 0; x < n; x++)
                out[x] = colors[x] ? colors[x] : out[x];
        }
    }
}


// ---- Options: the port's boxes, PINBALL KEYS, SCREEN and MENU KEYS (screenmenu.c) ----
// Drawn over the GBA screen from BUTTON CONFIG's box down (line 64) and on
// under it, made from the Options screen's own backgrounds, so they look
// like part of it: the orange frame and BUTTON CONFIG's box (its top with
// the name tab, shortened for the box's name; its plain middle; its rounded
// bottom) are repeated, and the rows are written in the game's label style
// (text.c). Lines are
// taken with matching odd/even rows, so the stripes run on. The game's hand
// cursor (put out of sight by options.c) is drawn at its row.
#define PANEL_TAB_TEXT_X 17   // strokes of the box's name (as BUTTON CONFIG's)
#define PANEL_LABEL_X 41      // as TYPE A's
#define PANEL_VALUE_X 124     // the value's middle, between its arrows
static uint32_t sBgLines[PORT_SCREEN_HEIGHT][PORT_SCREEN_WIDTH];
static struct BlendRegs sPanelRegs;

static int PanelRows(void)
{
    return gPortStaticView && gMain.mainState == STATE_OPTIONS ? PortOptionsRows() : 0;
}

// Lines of the panel under the GBA screen (it starts on the screen; short
// boxes get the frame drawn on to the screen's end).
static int PanelHeight(void)
{
    if (!PanelRows())
        return 0;
    return max(0, PortOptionsPanelTop() + PortOptionsPanelHeight() - PORT_SCREEN_HEIGHT);
}

static void PanelPut(int x, int y, u32 color)
{
    int cx = sWindowX + x, cy = sWindowY + y;

    if (x >= 0 && x < PORT_SCREEN_WIDTH && cx >= 0 && cx < PortCanvasWidth() && cy >= 0 && cy < PortCanvasHeight())
        sCanvas[cy * PortCanvasWidth() + cx] = FadeArgb(color, &sPanelRegs);
}

// The Options screen's backgrounds at line sy, column sx (for confirm.c's windows).
uint32_t PortOptionsLinePixel(int sx, int sy)
{
    return sBgLines[sy][sx] | 0xFF000000;
}

// A small arrow like the sound test's, pointing left (dir -1) or right:
// white with a 1-pixel black outline, the Options font's colors and style
// (PortDrawBoldText outlines its strokes the same way, all 8 neighbors).
static int PanelArrowCell(int c, int r, int dir)
{
    if (PortTouchEnabled())
    {
        // For fingers: a triangle 7 wide and 13 tall, 9x15 with its outline.
        return r >= -6 && r <= 6 && c >= 0 && c < 7 - abs(r);
    }
    if (dir > 0)
        c = 2 - c;
    return r >= 0 && r < 5 && c >= 0 && c < 3 && c >= (r < 3 ? 2 - r : r - 2);
}

static void PanelArrow(int x, int y, int dir)
{
    int r, c, dr, dc;
    int touch = PortTouchEnabled();
    int r0 = touch ? -7 : -1, r1 = touch ? 7 : 5, c0 = -1, c1 = touch ? 7 : 3;

    for (r = r0; r <= r1; r++)
        for (c = c0; c <= c1; c++)
        {
            // Screen spot: touch triangles grow away from x + 1 (left) or
            // x + 1 (right), filling x - 6 .. x + 2 or x .. x + 8 with the outline.
            int px = touch ? (dir < 0 ? x + 1 - c : x + 1 + c) : x + c;
            int py = touch ? y + 2 + r : y + r;
            int near = FALSE;

            if (PanelArrowCell(c, r, dir))
            {
                PanelPut(px, py, 0xFFFFFFFF);
                continue;
            }
            for (dr = -1; dr <= 1 && !near; dr++)
                for (dc = -1; dc <= 1; dc++)
                    if (PanelArrowCell(c + dc, r + dr, dir))
                        near = TRUE;
            if (near)
                PanelPut(px, py, 0xFF000000);
        }
}

// SOUND's level bar between a row's arrows: PORT_VOLUME_MAX steps, lit
// (white) up to `level`, dark grey after, each 3 pixels wide, in a black
// frame. As tall as the arrows: 5 lines on PC, 11 on touch screens.
static void PanelSlider(int y, int level)
{
    int touch = PortTouchEnabled();
    int x0 = PANEL_VALUE_X - 20, x1 = x0 + 4 * PORT_VOLUME_MAX;  // frame columns
    int y0 = touch ? y - 4 : y - 1, y1 = touch ? y + 8 : y + 5;  // frame lines
    int x, yy;

    for (yy = y0; yy <= y1; yy++)
        for (x = x0; x <= x1; x++)
        {
            int step = (x - x0 - 1) / 4, inside = x > x0 && x < x1 && yy > y0 && yy < y1 && (x - x0) % 4 != 0;

            PanelPut(x, yy, !inside ? 0xFF000000 : step < level ? 0xFFFFFFFF : 0xFF585858);
        }
}

// The source pixel (on the GBA screen) for panel pixel (x, y): box lines
// from BUTTON CONFIG's box, frame lines from the frame. *dim: it is part
// of a name tab that isn't shown (drawn darker).
//
// A box's top is a yellow band (its first 4 lines) with the name tab
// hanging under it, its right edge slanting in from 10 pixels past the
// name to 3. A box with two tabs (KEYS, PAD) gets the second one after the
// first's slanted edge, its left edge the same slant 2 pixels on.
#define TAB_GAP 2
#define PANEL_HAND_LEFT 24
#define PANEL_BOX_X 10  // a box's left edge

// What PanelSource needs about one panel line, worked out once per line
// (finding the box and measuring its tab names for each pixel cost ~20 ms
// a frame on PC, far more on phones).
struct PanelLine
{
    int sy;        // the source line
    int top;       // in a box's top (its first 12 lines): the rest is used
    int k, tabs, shown, textEnd, slant, end2;
};

static void PanelLineInfo(int y, struct PanelLine *p)
{
    int b, first, rows, top, k;
    const char *name;

    p->sy = 158 + (y & 1);  // the frame
    p->top = FALSE;
    for (b = 0; b < PortOptionsBoxCount(); b++)
    {
        PortOptionsBox(b, &name, &first, &rows, &top);
        rows += PortOptionsBoxNote(b) != NULL;  // the note takes a row's lines
        k = y - top;
        if (k < 0 || k >= 20 + PortOptionsRowH() * rows)
            continue;
        if (k < 12)
        {
            // The box's top: the tab shortened to fit the name.
            const char *names[2];
            int textX[2];

            p->top = TRUE;
            p->k = k;
            p->tabs = PortOptionsBoxTabs(b, names, textX, &p->shown);
            p->textEnd = textX[0] + PortBoldTextWidth(names[0]) + 1;  // the name's outline ends here
            p->slant = 14 - k;  // the tab's yellow goes this far past textEnd (on its lines, k >= 4)
            p->end2 = p->tabs == 2 ? textX[1] + PortBoldTextWidth(names[1]) + 1 : 0;
            p->sy = 64 + k;
            return;  // boxes don't overlap
        }
        if (k < 16 + PortOptionsRowH() * rows)
            p->sy = 76 + (y & 1);              // the box's middle
        else
            p->sy = 148 + k - (16 + PortOptionsRowH() * rows);  // its bottom
        return;
    }
}

static void PanelSource(const struct PanelLine *p, int x, int *sx, int *sy, int *dim)
{
    int k = p->k, textEnd = p->textEnd, slant = p->slant, shown = p->shown;

    *sx = x;
    *sy = p->sy;
    *dim = FALSE;
    if (!p->top)
        return;
    if (p->tabs == 2)
    {
        int end2 = p->end2, tab;

        if (k >= 4 && x >= textEnd + slant + TAB_GAP && x < end2)
        {
            *sx = 15;  // the second tab
            *dim = shown != 1;
            return;
        }
        if (x >= end2 && x < end2 + 51)
        {
            *sx = 69 + x - end2;  // its slanted edge
            *dim = shown != 1 && k >= 4 && x < end2 + slant;
            return;
        }
        tab = k >= 4 && x >= PANEL_BOX_X && x < textEnd + slant;  // the first tab's yellow
        *dim = tab && shown != 0;
        if (x >= end2 + 51)
        {
            if (x < 200)
                *sx = 120;
            return;
        }
    }
    if (x >= PANEL_TAB_TEXT_X - 1 && x < textEnd)
        *sx = 15;
    else if (x >= textEnd && x < textEnd + 51)
        *sx = 69 + x - textEnd;
    else if (x >= textEnd + 51 && x < 200)
        *sx = 120;
}

// Draws the panel; returns the canvas line under it (the canvas's height
// when it goes on to the bottom, on touch screens).
static int DrawOptionsPanel(void)
{
    static u16 bgs[4][PORT_SCREEN_WIDTH];
    struct Layers l = {0};
    int rows = PanelRows(), panelTop = PortOptionsPanelTop(), height = PanelHeight();
    // (The frame is as tall on every page.)
    int last = max(PORT_SCREEN_HEIGHT, panelTop + PortOptionsTallestPage());
    int line, x, y, r, b;

    RefreshPalette();
    ReadBlendRegs(&sPanelRegs);
    // The GBA screen's lines, backgrounds only (no cursor or arrows).
    for (line = 0; line < PORT_SCREEN_HEIGHT; line++)
    {
        if (sPanelRegs.dispcnt & DISPCNT_FORCED_BLANK)
        {
            memset(sBgLines[line], 0xFF, sizeof(sBgLines[line]));
            continue;
        }
        ScreenBgs(line, &sPanelRegs, 0xF, PORT_SCREEN_WIDTH, bgs, &l);
        Composite(&l, &sPanelRegs, PORT_SCREEN_WIDTH, sBgLines[line]);
    }
    if (PortCanvasWidth() != PORT_CANVAS_WIDTH || PortCanvasHeight() != PORT_CANVAS_HEIGHT)
        last = PortCanvasHeight() - sWindowY;  // the frame goes on to the bottom
    for (y = panelTop; y < last; y++)
    {
        struct PanelLine info;
        int cy = sWindowY + y;

        if (cy < 0 || cy >= PortCanvasHeight())
            continue;  // scrolled out of sight (PanelPut would skip it all)
        PanelLineInfo(y, &info);
        for (x = 0; x < PORT_SCREEN_WIDTH; x++)
        {
            int sx, sy, dim;

            PanelSource(&info, x, &sx, &sy, &dim);
            if (sy < PORT_SCREEN_HEIGHT && sx < PORT_SCREEN_WIDTH)
            {
                u32 c = sBgLines[sy][sx];

                if (dim && (c >> 16 & 0xFF) > 200 && (c >> 8 & 0xFF) > 150 && (c & 0xFF) < 100)  // a tab not shown: darker yellow
                    c = (((c >> 16 & 0xFF) * 190 >> 8) << 16) | (((c >> 8 & 0xFF) * 170 >> 8) << 8) | ((c & 0xFF) * 170 >> 8);
                PanelPut(x, y, c | 0xFF000000);
            }
        }
    }
    // The names and the rows (the game's label colors: white in black).
    for (b = 0; b < PortOptionsBoxCount(); b++)
    {
        const char *name;
        int first, count, top;

        const char *names[2];
        int textX[2], shown, t, tabs;

        PortOptionsBox(b, &name, &first, &count, &top);
        tabs = PortOptionsBoxTabs(b, names, textX, &shown);
        for (t = 0; t < tabs; t++)
            PortDrawBoldText(textX[t], top + 4, names[t], t == shown ? 0xFFFFFFFF : 0xFFB0B0B0, 0xFF000000, PanelPut);
        if ((name = PortOptionsBoxNote(b)) != NULL)
            PortDrawBoldText(PANEL_LABEL_X, PortOptionsRowY(first + count - 2) + PortOptionsRowH(), name, 0xFFB0B0B0, 0xFF000000, PanelPut);
    }
    // The page tabs, on the frame: yellow, the ones not shown darker.
    for (b = 0; b < PortOptionsPageCount(); b++)
    {
        int tx, ty, tw, th, i, j, on = b == PortOptionsPage();
        const char *name = PortOptionsPageTab(b, &tx, &ty, &tw, &th);

        for (j = 0; j < th; j++)
            for (i = 0; i < tw; i++)
            {
                int corner = (i == 0 || i == tw - 1) + (j == 0 || j == th - 1) == 2;

                if (!corner)
                    PanelPut(tx + i, ty + j, i == 0 || i == tw - 1 || j == 0 || j == th - 1 ? 0xFF000000 : on ? 0xFFFFD800 : 0xFFB88A10);
            }
        PortDrawBoldText(tx + (tw - PortBoldTextWidth(name)) / 2, ty + (th - 5) / 2, name, on ? 0xFFFFFFFF : 0xFFD8D8D8, 0xFF000000, PanelPut);
    }
    for (r = 1; r < rows; r++)
    {
        const char *value = PortOptionsRowValue(r);
        int ry = PortOptionsRowY(r);

        PortDrawBoldText(PANEL_LABEL_X, ry, PortOptionsRowLabel(r), PortOptionsRowDim(r) ? 0xFFA0A0A0 : 0xFFFFFFFF, 0xFF000000, PanelPut);
        if (PortOptionsRowSlider(r) >= 0)
        {
            PanelArrow(PANEL_VALUE_X - 26, ry, -1);
            PanelArrow(PANEL_VALUE_X + 24, ry, 1);
            PanelSlider(ry, PortOptionsRowSlider(r));
        }
        else if (PortOptionsRowHasArrows(r))
        {
            int dim = PortOptionsRowDim(r);
            if (!dim)
            {
                PanelArrow(PANEL_VALUE_X - 26, ry, -1);
                PanelArrow(PANEL_VALUE_X + 24, ry, 1);
            }
            PortDrawBoldText(PANEL_VALUE_X - PortBoldTextWidth(value) / 2, ry, value,
                             dim ? 0xFFA0A0A0 : PortOptionsRowEdited(r) ? 0xFFFFD84A : 0xFFFFFFFF, 0xFF000000, PanelPut);
        }
        else
        {
            PortDrawBoldText(PortOptionsRowKeysX(r), ry, value, 0xFFFFFFFF, 0xFF000000, PanelPut);
        }
    }
    return sWindowY + last;
}

// Over everything else, the screen's carried-out edges too (PortRenderEnd).
static void DrawOptionsHand(void)
{
    static u16 obj[PORT_SCREEN_WIDTH], keys[PORT_SCREEN_WIDTH];
    struct Layers l = {0};
    int line, x, handRow, shift, left;

    // The hand cursor, when options.c put it on a row: its sprite's lines
    // at PORT_OPTIONS_HAND_Y are drawn `shift` lines lower, at the row.
    sOnlySprite = PortOptionsHandSprite(&handRow);
    shift = sOnlySprite >= 0 ? PortOptionsRowY(handRow) - 2 - PORT_OPTIONS_HAND_Y : 0;
    // (On a box's name tabs: beside them, at the box's edge.)
    left = sOnlySprite >= 0 && PortOptionsRowIsTabs(handRow) ? PANEL_HAND_LEFT : 0;
    if (sOnlySprite >= 0 && (sPanelRegs.dispcnt & DISPCNT_OBJ_ON))
    {
        for (line = PORT_SCREEN_HEIGHT; line < 256; line++)
        {
            uint32_t colors[PORT_SCREEN_WIDTH];
            int cy = sWindowY + line + shift;

            memset(&l, 0, sizeof(l));
            l.seen = RenderSprites(PORT_SPRITE_SCREEN, line, PORT_SCREEN_WIDTH, obj, keys, FALSE);
            l.obj = obj;
            l.objKeys = keys;
            if (!l.seen || cy < 0 || cy >= PortCanvasHeight())
                continue;
            Composite(&l, &sPanelRegs, PORT_SCREEN_WIDTH, colors);
            for (x = 0; x < PORT_SCREEN_WIDTH; x++)
            {
                int cx = sWindowX + x - left;

                if (obj[x] && cx >= 0 && cx < PortCanvasWidth())
                    sCanvas[cy * PortCanvasWidth() + cx] = colors[x];
            }
        }
    }
    sOnlySprite = -1;
}

// After the frame's lines: a GBA-sized screen (no layout) on a menu canvas
// bigger than 256x448 (touch screens) has its outermost pixels carried out
// to the canvas's edges, so it fills the screen (Options' orange border goes
// on to the edges, a white screen stays white), fades included. Not the
// intro (black bars).
// Options taller than the screen (touch screens' roomy rows; on PC since
// the SOUND box) scrolls: a finger drags it (PortOptionsScrollBy) and it
// follows the cursor when keys, a pad or the mouse wheel move it. On touch
// screens it starts under the BACK button.
#define OPTIONS_TOP_CLEAR (PortTouchEnabled() && PortTallMenus() ? 40 : 0)
#define OPTIONS_BOTTOM_CLEAR (PortTouchEnabled() ? 8 : 0)
#define WIDE_EDGE 6
static int sOptionsScroll, sOptionsMaxScroll, sOptionsLastRow = -2;

int PortOptionsScrollBy(int dy)
{
    if (sOptionsMaxScroll <= 0)
        return FALSE;
    sOptionsScroll -= dy;
    return TRUE;
}

static void OptionsScrollFollow(int height)
{
    int row = -1;

    if (PortOptionsHandSprite(&row) < 0)
        row = -1;
    if (row != sOptionsLastRow)
    {
        sOptionsLastRow = row;
        if (row < 0)
            sOptionsScroll = 0;
        else
        {
            int y = OPTIONS_TOP_CLEAR - sOptionsScroll + PortOptionsRowY(row) - 3;

            if (row == PortOptionsRows() - 1)
                sOptionsScroll = sOptionsMaxScroll;  // the last box's bottom too
            else if (y < OPTIONS_TOP_CLEAR)
                sOptionsScroll -= OPTIONS_TOP_CLEAR - y;
            else if (y + (PortTouchEnabled() ? 24 : 16) > height)
                sOptionsScroll += y + (PortTouchEnabled() ? 24 : 16) - height;
        }
    }
    if (sOptionsScroll > sOptionsMaxScroll)
        sOptionsScroll = sOptionsMaxScroll;
    if (sOptionsScroll < 0)
        sOptionsScroll = 0;
}

static void FinishCanvas(void)
{
    int width = PortCanvasWidth(), height = PortCanvasHeight(), x, y;
    int x0 = sWindowX, x1 = sWindowX + PORT_SCREEN_WIDTH, y0 = sWindowY, y1 = sWindowY + PORT_SCREEN_HEIGHT;

    if (sTableMode && sPauseSplit)
        DrawPausePanel();
    if (gPortStaticView && !sTableMode && !sLayout && x0 >= 0 && (y0 >= 0 || PanelRows()) && PanelRows())
        y1 = DrawOptionsPanel();
    if (!gPortStaticView || sTableMode || sLayout
        || (width == PORT_CANVAS_WIDTH && height == PORT_CANVAS_HEIGHT) || x0 < 0 || (y0 < 0 && !PanelRows()))
        return;
    if (gMain.mainState == STATE_INTRO)
        return;  // the intro's moving scenes would smear; black bars there
    for (y = y0 < 0 ? 0 : y0; y < y1 && y < height; y++)  // (Options, scrolled: y0 is above the canvas)
    {
        uint32_t *row = &sCanvas[y * width];

        if (PortTouchWide() && gMain.mainState != STATE_TITLE)
        {
            // The GBA's own menus on a wide screen: most end in a thin grey
            // and black edge, so what's just inside it is carried out.
            for (x = 0; x < x0 + WIDE_EDGE; x++)
                row[x] = row[x0 + WIDE_EDGE];
            for (x = x1 - WIDE_EDGE; x < width; x++)
                row[x] = row[x1 - WIDE_EDGE - 1];
            continue;
        }
        for (x = 0; x < x0; x++)
            row[x] = row[x0];
        for (x = x1; x < width; x++)
            row[x] = row[x1 - 1];
    }
    for (y = 0; y < y0; y++)
        memcpy(&sCanvas[y * width], &sCanvas[y0 * width], width * 4);
    for (y = y1; y < height; y++)
        memcpy(&sCanvas[y * width], &sCanvas[(y1 - 1) * width], width * 4);
}

// Table line y's board layers and sprites, those that `regs` has on.
static void BoardLayers(int y, const struct BlendRegs *regs, struct Layers *l)
{
    int bg;

    for (bg = 1; bg < 4; bg++)
    {
        l->bg[bg] = sBoardOn[bg - 1] && (regs->dispcnt & (DISPCNT_BG0_ON << bg)) ? sBoard[bg - 1][y] : NULL;
        l->priority[bg] = sBoardPriority[bg - 1];
    }
    l->seen = regs->dispcnt & DISPCNT_OBJ_ON ? sTableSeen[y] : 0;
    l->obj = sTableColors[y];
    l->objKeys = sTableKeys[y];
}

void PortRenderEnd(void)
{
    FinishCanvas();
    if (!sTableMode && !sLayout && sWindowX >= 0 && PanelRows())
        DrawOptionsHand();
}

void PortRenderBegin(uint32_t *canvas)
{
    int width, height, menu;
    struct BlendRegs regs;
    int i, y, bg;
    int wasTable, cameraX, cameraY;

    // A game keeps the table's canvas; everything else gets the menu size.
    menu = !MainBoardShown() && gMain.mainState != STATE_GAME_MAIN;
    sFrameW = menu ? sMenuW : PORT_CANVAS_WIDTH;
    sFrameH = menu ? sMenuH : PORT_CANVAS_HEIGHT;
    if (menu && PortTouchWide())
        // (Options has more to show than the GBA's 160 lines.)
        PortTouchMenuSize(gMain.mainState == STATE_OPTIONS ? 240 : PORT_SCREEN_HEIGHT, &sFrameW, &sFrameH);
    width = PortCanvasWidth();
    height = PortCanvasHeight();
    sCanvas = canvas;
    sLayout = NULL;
    wasTable = sTableMode;
    sTableMode = gPortStaticView && MainBoardShown();
    if (sTableMode)
    {
        memcpy(sSprites, gPortSprites, gPortSpriteCount * sizeof(sSprites[0]));
        sSpriteCount = gPortSpriteCount;
    }
    else
    {
        LoadHardwareSprites();
        PrepareSprites();
    }
    RefreshPalette();
    if (!gPortStaticView)
    {
        sWindowX = sWindowY = 0;
        PortViewMenu(width, height);
        return;
    }
    if (menu)
        PortViewMenu(width, height);
    else if (!sTableMode)
    {
        int top = (PORT_CANVAS_HEIGHT - PORT_SCREEN_HEIGHT) / 2, bottom = top + PORT_SCREEN_HEIGHT;

        if (gMain.selectedField >= FIELD_BONUS_START)
            PortBonusSceneLines(&top, &bottom);
        PortViewScene(top, bottom);
    }
    if (!sTableMode && (sLayout = PortScreenLayout()) != NULL)
    {
        LayoutBegin(canvas);
        return;
    }
    if (!sTableMode)
    {
        // The GBA screen centered, on black (on a bigger menu canvas its
        // edges are carried out to the canvas's edges, PortRenderEnd).
        sWindowX = (width - PORT_SCREEN_WIDTH) / 2;
        // Options: centered as if its tallest page was shown, so the screen
        // stays where it is when the page changes.
        sWindowY = (height - (PanelRows() ? PortOptionsPanelTop() + PortOptionsTallestPage() : PORT_SCREEN_HEIGHT)) / 2;
        if (sWindowY < (PanelRows() ? OPTIONS_TOP_CLEAR : 0))
            sWindowY = PanelRows() ? OPTIONS_TOP_CLEAR : 0;
        if (gMain.mainState != STATE_OPTIONS)
            sOptionsScroll = 0, sOptionsLastRow = -2;
        sOptionsMaxScroll = 0;
        if (PanelRows())
        {
            sOptionsMaxScroll = OPTIONS_TOP_CLEAR + PortOptionsPanelTop() + PortOptionsPanelHeight() + OPTIONS_BOTTOM_CLEAR - height;
            if (sOptionsMaxScroll > 0)
            {
                OptionsScrollFollow(height);
                sWindowY = OPTIONS_TOP_CLEAR - sOptionsScroll;
            }
        }
        for (i = 0; i < width * height; i++)
            canvas[i] = 0xFF000000;
        return;
    }

    cameraX = IO16(REG_OFFSET_BG3HOFS) & 0x1FF;
    cameraY = IO16(REG_OFFSET_BG3VOFS) & 0x1FF;
    if (cameraX >= 256) cameraX -= 512;
    if (cameraY >= 256 + 128) cameraY -= 512;  // small negative scrolls (shake at the top)
    {
        // (The picture's own place doesn't follow tilts and shakes: the
        // whole table is drawn moved for those, PortTableWobble.)
        int dx, dy;

        PortTableWobble(&dx, &dy);
        PortViewTable(cameraY + dy, PortSceneFramed(), !wasTable);
    }
    PortPopupWindow(cameraX, cameraY, !wasTable, &sBoardX, &sBoardY);
    sPopupAtCamera = sBoardX == cameraX && sBoardY == cameraY;
    // Paused while the GBA screen is somewhere else (a scene at the camera,
    // or sliding): the pause panel's sprites go in the middle by themselves.
    PortPauseSpot(&sPauseX, &sPauseY);
    sPauseSplit = FALSE;
    if (sPauseX != sBoardX || sPauseY != sBoardY)
    {
        for (i = 0; i < sSpriteCount; i++)
        {
            if (sSprites[i].kind == PORT_SPRITE_SCREEN && PortPauseSprite(i))
            {
                sSprites[i].kind = PORT_SPRITE_PAUSE;
                sPauseSplit = TRUE;
            }
        }
    }
    if (sPauseSplit)
        memset(sPauseLines, 0, sizeof(sPauseLines));
    PrepareSprites();
    sWindowX = PORT_TABLE_X + sBoardX;
    sWindowY = PORT_TABLE_Y + sBoardY;

    ReadBlendRegs(&regs);
    if (regs.dispcnt & DISPCNT_FORCED_BLANK)
    {
        for (i = 0; i < width * height; i++)
            canvas[i] = 0xFFFFFFFF;
        return;
    }

    for (bg = 1; bg < 4; bg++)
    {
        sBoardPriority[bg - 1] = BgPriority(bg);
        sBoardOn[bg - 1] = (regs.dispcnt & (DISPCNT_BG0_ON << bg)) != 0;
        if (sBoardOn[bg - 1])
            RenderBoardBg(bg, sBoard[bg - 1]);
    }
    memset(sTableSeen, 0, sizeof(sTableSeen));
    memset(sHud, 0, sizeof(sHud));
    memset(sHudRightFrom, -1, sizeof(sHudRightFrom));
    memset(sHudTimerFrom, -1, sizeof(sHudTimerFrom));
    if (regs.dispcnt & DISPCNT_OBJ_ON)
        RenderTableSprites();

    // Everything outside the GBA screen: board layers and the table's
    // sprites. The screen part gets drawn over this line by line in
    // PortRenderScanline.
    for (y = 0; y < PORT_TABLE_HEIGHT; y++)
    {
        struct Layers l = {0};

        BoardLayers(y, &regs, &l);
        Composite(&l, &regs, PORT_TABLE_WIDTH, &canvas[y * PORT_TABLE_WIDTH]);
    }
    KeepTable(&regs);
}

// The last table frame (see PortLastTable).
static uint32_t sLastTable[PORT_TABLE_HEIGHT * PORT_TABLE_WIDTH];
static int sLastTableField = -1;
static int sTableFrames;  // frames since a table appeared

const uint32_t *PortLastTable(int *field)
{
    *field = sLastTableField;
    return sLastTableField >= 0 ? sLastTable : NULL;
}

// Keeps the table part of the canvas (drawn so far: board and table sprites)
// unless a fade is going on. JVPPBPORT_TABLEDUMP=file: the build's way to
// take gPortTablePictures; writes this after 400 frames of a table and quits.
static void KeepTable(const struct BlendRegs *regs)
{
    const char *dump = getenv("JVPPBPORT_TABLEDUMP");
    int y;

    if ((regs->effect == 2 || regs->effect == 3) && regs->evy != 0)
        return;
    for (y = 0; y < PORT_TABLE_HEIGHT; y++)
        memcpy(&sLastTable[y * PORT_TABLE_WIDTH], &sCanvas[(PORT_TABLE_Y + y) * PORT_CANVAS_WIDTH + PORT_TABLE_X],
               PORT_TABLE_WIDTH * 4);
    sLastTableField = gMain.selectedField;
    if (dump && ++sTableFrames == 400)
    {
        FILE *f = fopen(dump, "wb");
        if (!f || fwrite(sLastTable, sizeof(sLastTable), 1, f) != 1)
        {
            fprintf(stderr, "JVPPBPort: can't write %s\n", dump);
            PortExit(1);
        }
        fclose(f);
        PortExit(0);
    }
}

// The HUD: BG0 pixels of the score row (map rows 62-63, shown on the GBA
// screen's last 16 lines by the game's VCount handler) and of the mode timer
// (map rows 11-12, columns 25-28) are not drawn with the rest of the GBA
// screen but where they'd be with the camera at the bottom (PortHudSpot).
// The right half of the score row (Pokémon caught, coins, balls, charge
// icon: map columns 17 and up) is moved 8 pixels further right, to sit
// centered on the red area there (the GBA has it 8 px left).
#define HUD_SCORE_MAP_ROW 62
#define HUD_RIGHT_MAP_COL 17
#define HUD_RIGHT_SHIFT 8
// The full-charge bolt (map column 29, the last) moves only 4: centered
// between the ball count and the table's edge.
#define HUD_BOLT_MAP_COL 29
#define HUD_BOLT_SHIFT 4
#define HUD_TIMER_MAP_ROW 11
#define HUD_TIMER_MAP_COL 25
// The mode timer goes in the table's top-right corner (over part of the
// Mart on Ruby), instead of with the score row. Board
// position of its top-left corner:
#define HUD_TIMER_W 32
#define HUD_TIMER_X (PORT_TABLE_WIDTH - 8 - HUD_TIMER_W)
#define HUD_TIMER_Y 8

// Returns TRUE on the score row's lines (none of BG0 there belongs to the screen).
static int TakeHudPixels(int line, u16 *bg0, const struct BlendRegs *regs)
{
    int hofs = IO16(REG_OFFSET_BG0HOFS) & 0x1FF;
    int mapRow = (((line + IO16(REG_OFFSET_BG0VOFS)) & 0x1FF) >> 3);
    int x, from = 0, to = 0;

    sHudRightFrom[line] = -1;
    sHudTimerFrom[line] = -1;
    if (mapRow == HUD_SCORE_MAP_ROW || mapRow == HUD_SCORE_MAP_ROW + 1)
    {
        to = PORT_SCREEN_WIDTH;
        sHudRightFrom[line] = HUD_RIGHT_MAP_COL * 8 - hofs;
        sHudBoltFrom[line] = HUD_BOLT_MAP_COL * 8 - hofs;
    }
    else if ((mapRow == HUD_TIMER_MAP_ROW || mapRow == HUD_TIMER_MAP_ROW + 1) && PortHudTimerShown())
    {
        from = HUD_TIMER_MAP_COL * 8 - hofs;
        to = from + HUD_TIMER_W;
        sHudTimerFrom[line] = from;
        sHudTimerRow[line] = ((line + IO16(REG_OFFSET_BG0VOFS)) & 0x1FF) - HUD_TIMER_MAP_ROW * 8;
    }
    sHudRegs[line] = *regs;
    sHudPriority[line] = BgPriority(0);
    for (x = from < 0 ? 0 : from; x < to && x < PORT_SCREEN_WIDTH; x++)
    {
        sHud[line][x] = bg0[x];
        bg0[x] = 0;
    }
    return mapRow == HUD_SCORE_MAP_ROW || mapRow == HUD_SCORE_MAP_ROW + 1;
}

// HUD pixels `hud` (a whole table line, 0: none) over table line y, combined
// with the registers of their GBA line.
static void DrawHudLine(int line, int y, const u16 *hud)
{
    uint32_t colors[PORT_TABLE_WIDTH], *out = &sCanvas[y * PORT_TABLE_WIDTH];
    struct Layers l = {0};
    int x;

    BoardLayers(y, &sHudRegs[line], &l);
    l.bg[0] = hud;
    l.priority[0] = sHudPriority[line];
    Composite(&l, &sHudRegs[line], PORT_TABLE_WIDTH, colors);
    for (x = 0; x < PORT_TABLE_WIDTH; x++)
        if (hud[x])
            out[x] = colors[x];
}

static void DrawHud(void)
{
    int hudX, hudY, line, x;

    PortHudSpot(&hudX, &hudY);
    for (line = 0; line < PORT_SCREEN_HEIGHT; line++)
    {
        u16 hud[PORT_TABLE_WIDTH] = {0};
        int by = hudY + line, any = FALSE;

        if (sHudTimerFrom[line] >= 0)
        {
            // The timer, over the table.
            int ty = HUD_TIMER_Y + sHudTimerRow[line], top, bottom;

            if (PortHudFollows(&top, &bottom))
                ty += top;
            for (x = 0; x < HUD_TIMER_W; x++)
            {
                int sx = sHudTimerFrom[line] + x;
                if (sx >= 0 && sx < PORT_SCREEN_WIDTH)
                    hud[HUD_TIMER_X + x] = sHud[line][sx];
            }
            DrawHudLine(line, ty, hud);
            continue;
        }
        if (by < 0 || by >= PORT_TABLE_HEIGHT || PortHudRowHidden())
            continue;
        for (x = 0; x < PORT_SCREEN_WIDTH; x++)
        {
            int bx = hudX + x;
            if (!sHud[line][x])
                continue;
            if (sHudRightFrom[line] >= 0 && x >= sHudBoltFrom[line])
                bx += HUD_BOLT_SHIFT;
            else if (sHudRightFrom[line] >= 0 && x >= sHudRightFrom[line])
                bx += HUD_RIGHT_SHIFT;
            if (bx < 0 || bx >= PORT_TABLE_WIDTH)
                continue;
            hud[bx] = sHud[line][x];
            any = TRUE;
        }
        if (any)
            DrawHudLine(line, by, hud);
    }
}

// One GBA line of the pause panel when it's drawn apart (sPauseSplit), with
// that line's blend registers, into sPauseLines; PortRenderEnd puts it on.
static void PausePanelLine(int line)
{
    static u16 colors[PORT_TABLE_WIDTH], keys[PORT_TABLE_WIDTH];
    struct BlendRegs regs;
    struct Layers l = {0};
    int x;

    ReadBlendRegs(&regs);
    if ((regs.dispcnt & DISPCNT_FORCED_BLANK) || !(regs.dispcnt & DISPCNT_OBJ_ON))
        return;
    sScreenLeft = sPauseX;
    sScreenWide = TRUE;
    l.seen = RenderSprites(PORT_SPRITE_PAUSE, line, PORT_TABLE_WIDTH, colors, keys, FALSE);
    sScreenWide = FALSE;
    if (!l.seen)
        return;
    l.obj = colors;
    l.objKeys = keys;
    Composite(&l, &regs, PORT_TABLE_WIDTH, sPauseLines[line]);
    for (x = 0; x < PORT_TABLE_WIDTH; x++)
        if (!colors[x])
            sPauseLines[line][x] = 0;
}

static void DrawPausePanel(void)
{
    int width = PortCanvasWidth(), line, x;

    for (line = 0; line < PORT_SCREEN_HEIGHT; line++)
    {
        int cy = PORT_TABLE_Y + sPauseY + line;
        if (cy < 0 || cy >= PortCanvasHeight())
            continue;
        for (x = 0; x < PORT_TABLE_WIDTH; x++)
        {
            int cx = PORT_TABLE_X + x;
            if ((sPauseLines[line][x] >> 24) && cx >= 0 && cx < width)
                sCanvas[cy * width + cx] = sPauseLines[line][x];
        }
    }
}

// Draws line `line` of the GBA screen onto the canvas. Runs after
// PortRenderBegin, once per line, so mid-screen register changes (the game's
// VCount handler) still apply.
void PortRenderScanline(int line)
{
    static u16 bg0[PORT_TABLE_WIDTH], obj[PORT_TABLE_WIDTH], keys[PORT_TABLE_WIDTH];
    int width = PortCanvasWidth();
    int cy = sWindowY + line, by = sBoardY + line;
    struct BlendRegs regs;
    struct Layers l = {0};
    uint32_t *out;
    int x, left, seen = 0, bg0On = FALSE;

    RefreshPalette();  // (the VCount handler may have changed it)

    if (!sTableMode && sLayout)
    {
        LayoutScanline(line);
        // Lines below the GBA screen (backgrounds are 256 or more lines
        // tall, sprite y goes to 255), for layouts that show some.
        if (line == PORT_SCREEN_HEIGHT - 1)
        {
            int extra;
            for (extra = PORT_SCREEN_HEIGHT; extra < 256; extra++)
                LayoutScanline(extra);
        }
        return;
    }
    if (sTableMode && sPauseSplit)
        PausePanelLine(line);
    if (cy < 0 || cy >= PortCanvasHeight())
        return;
    out = &sCanvas[cy * width];
    if (!sTableMode)
    {
        RenderGbaLine(line, out + sWindowX);
        return;
    }

    ReadBlendRegs(&regs);
    if (regs.dispcnt & DISPCNT_FORCED_BLANK)
        return;  // PortRenderBegin already filled the canvas
    // The GBA screen is 240 wide and the table 256: banners, panels and
    // scene bands (BG0, screen sprites) are drawn across the whole table
    // width, so they reach both edges: pixel i is table column i, screen
    // x i - left. BG0's map is 256 wide, so it just wraps on.
    left = sBoardX;
    if (regs.dispcnt & DISPCNT_BG0_ON)
    {
        bg0On = TRUE;
        RenderTextBg(0, line, (IO16(REG_OFFSET_BG0HOFS) - left) & 0x1FF, IO16(REG_OFFSET_BG0VOFS) & 0x1FF,
                     PORT_TABLE_WIDTH, bg0);
        if (left >= 0 && left <= PORT_TABLE_WIDTH - PORT_SCREEN_WIDTH && TakeHudPixels(line, bg0 + left, &regs))
        {
            for (x = 0; x < PORT_TABLE_WIDTH; x++)
                if (x < left || x >= left + PORT_SCREEN_WIDTH)
                    bg0[x] = 0;  // the score row's ends aren't screen
        }
    }
    if (regs.dispcnt & DISPCNT_OBJ_ON)
    {
        sScreenLeft = left;
        sScreenWide = TRUE;
        seen = RenderSprites(PORT_SPRITE_SCREEN, line, PORT_TABLE_WIDTH, obj, keys, FALSE);
        sScreenWide = FALSE;
    }

    // Where the GBA left nothing past its edges (the game draws for 240
    // columns), the screen is carried on out to the table's edges: bars,
    // bands and panels (BG0) by repeating their outer 16 columns (two tiles,
    // so patterns go on), banners (sprites) by repeating their edge column
    // (their border), and only once they reach both edges (fully in place).
    if (left >= 0 && left <= PORT_TABLE_WIDTH - PORT_SCREEN_WIDTH)
    {
        int right = left + PORT_SCREEN_WIDTH - 1;
        int both = seen && obj[left] && obj[right];
        for (x = right + 1; x < PORT_TABLE_WIDTH; x++)
        {
            if (bg0On && !bg0[x])
                bg0[x] = bg0[x - 16];
            if (both && !obj[x])
                obj[x] = obj[right], keys[x] = keys[right];
        }
        for (x = left - 1; x >= 0; x--)
        {
            if (bg0On && !bg0[x])
                bg0[x] = bg0[x + 16];
            if (both && !obj[x])
                obj[x] = obj[left], keys[x] = keys[left];
        }
    }

    if (by >= 0 && by < PORT_TABLE_HEIGHT)
    {
        BoardLayers(by, &regs, &l);
        // Screen sprites and table sprites: the front-most one, as on the GBA,
        // while the GBA screen is drawn at the game's camera. Anywhere else
        // (pop-ups in the middle of the table) the table sprites under it
        // aren't the ones the GBA shows with it, so the screen's go on top
        // (Ruby's Sharpedo was over GAME OVER's R).
        if (seen && l.seen)
        {
            for (x = 0; x < PORT_TABLE_WIDTH; x++)
            {
                if (l.obj[x] && (!obj[x] || (sPopupAtCamera && (l.objKeys[x] & KEY_ORDER) < (keys[x] & KEY_ORDER))))
                    obj[x] = l.obj[x], keys[x] = l.objKeys[x];
            }
        }
    }
    if (seen)
    {
        l.seen |= seen;
        l.obj = obj;
        l.objKeys = keys;
    }
    l.bg[0] = bg0On ? bg0 : NULL;
    l.priority[0] = BgPriority(0);
    Composite(&l, &regs, PORT_TABLE_WIDTH, out);
    if (line == PORT_SCREEN_HEIGHT - 1)
        DrawHud();
}

// ---- Positions for the port's text and the mouse ----

// Where GBA screen position (x, y) was drawn on the canvas in the last
// picture: FALSE if that part of the screen isn't shown.
int PortScreenToCanvas(int x, int y, int *cx, int *cy)
{
    int i;

    if (sLayout && !sTableMode)
    {
        for (i = 0; i < sLayout->pieceCount; i++)
        {
            const struct PortLayoutPiece *pc = &sLayout->pieces[i];
            if (x >= pc->sx && x < pc->sx + pc->w && y >= pc->sy && y < pc->sy + pc->h)
            {
                *cx = pc->dx + x - pc->sx;
                *cy = pc->dy + y - pc->sy;
                return TRUE;
            }
        }
        return FALSE;
    }
    *cx = sWindowX + x;
    *cy = sWindowY + y;
    return TRUE;
}

// The GBA screen position shown at canvas position (cx, cy) in the last
// picture: FALSE if none is shown there. With a layout, positions below the
// GBA screen (lines 160-255) can come out too.
int PortCanvasToScreen(int cx, int cy, int *x, int *y)
{
    int i;

    if (sLayout && !sTableMode)
    {
        for (i = sLayout->pieceCount - 1; i >= 0; i--)
        {
            const struct PortLayoutPiece *pc = &sLayout->pieces[i];
            if (cx >= pc->dx && cx < pc->dx + pc->w && cy >= pc->dy && cy < pc->dy + (pc->dh ? pc->dh : pc->h))
            {
                *x = pc->sx + cx - pc->dx;
                *y = pc->sy + (cy - pc->dy) % pc->h;
                return TRUE;
            }
        }
        return FALSE;
    }
    if (sTableMode && sPauseSplit)
    {
        // Paused while the GBA screen is elsewhere (a scene, the center
        // hole's roulette): the pause panel is drawn at its own spot, and
        // that is all a click can hit then (issue #1: SAVE did nothing).
        *x = cx - (PORT_TABLE_X + sPauseX);
        *y = cy - (PORT_TABLE_Y + sPauseY);
    }
    else
    {
        *x = cx - sWindowX;
        *y = cy - sWindowY;
    }
    return *x >= 0 && *x < PORT_SCREEN_WIDTH && *y >= 0 && *y < PORT_SCREEN_HEIGHT;
}

// A color for the port's own text, with the screen's fade applied.
uint32_t PortFadeColor(uint32_t argb)
{
    struct BlendRegs regs;

    ReadBlendRegs(&regs);
    return FadeArgb(argb, &regs);
}
