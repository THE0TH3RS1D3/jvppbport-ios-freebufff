// JVPPBPort: the RetroAchievements log-in window (Options -> TROPHIES ->
// LOG IN; see retro.c). Name and password are typed on a keyboard, or with
// the window's own keys: by finger, mouse or with the D-pad.
//
// Controller: D-pad moves, A presses, B deletes (or closes the window when
// the line is empty), L/R change the letters, START logs in.
// Keyboard: type; Tab or Enter goes on, Esc closes, Ctrl+V pastes.
// src/options.c gives the buttons here while the window is open, and
// input.c its events (so they don't also work the menu).
//
// On Android it's a window of Android's own instead (JVPPBActivity.java), for
// the player's keyboard and password manager; this file only waits for it.
//
// The password is only ever in sText[1]; it is wiped when the window closes.
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "global.h"
#include "jvppbport.h"

#define WIN_W 244
#define WIN_H 206
#define LEFT 12          // the keys' left edge in the window
#define KEY_W 22
#define KEY_H 19
#define KEYS_Y 69
#define COLUMNS 10
#define KEY_ROWS 4
#define MAX_TEXT (PORT_LOGIN_TEXT - 1)
#ifdef __ANDROID__
#define NATIVE 1
#else
#define NATIVE 0
#endif

enum { CLOSED, TYPING, WAITING };
enum { SOUND_NONE, SOUND_MOVE, SOUND_SELECT, SOUND_CANCEL };
enum { ROW_USER, ROW_PASSWORD, ROW_KEYS, ROW_EDIT = ROW_KEYS + KEY_ROWS, ROW_END, ROWS };
enum { EDIT_PAGE, EDIT_DELETE, EDIT_PASTE, EDIT_SHOW, EDIT_COUNT };

static const char *const sPages[][KEY_ROWS] = {
    {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm_.@"},
    {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM_.@"},
    {"!\"#$%&'()*", "+,-./:;<=>", "?@[\\]^_`{|", "}~ "},
};
static const char *const sPageNames[] = {"ABC", "#+=", "abc"};  // where the key leads
#define PAGES 3

static int sMode, sPage, sRow, sColumn, sField, sShow, sSound;
static char sText[2][MAX_TEXT + 1];
static char sMessage[64];
static int sX, sY;  // the window's place on the canvas

int PortRetroLoginOpen(void)
{
    return sMode != CLOSED;
}

static void WipePassword(void)
{
    volatile char *p = sText[1];
    size_t i;

    for (i = 0; i < sizeof(sText[1]); i++)
        p[i] = 0;
}

void PortRetroLoginStart(void)
{
    sMode = TYPING;
    sPage = 0;
    sRow = ROW_KEYS + 1;
    sColumn = 0;
    sField = sText[0][0] ? 1 : 0;
    sShow = 0;
    WipePassword();
    snprintf(sMessage, sizeof(sMessage), PortIsPortable() ? "Portable: your log-in stays next to the .exe"
                                                          : "New? Sign up at retroachievements.org");
#ifdef __ANDROID__
    PortAndroidLogIn(sText[0], sMessage);
#else
    PortTextInput(1);
#endif
}

static void Close(void)
{
    sMode = CLOSED;
    WipePassword();
    PortTextInput(0);
}

void PortRetroLoginDone(const char *error)
{
    if (sMode != WAITING)
        return;
    if (!error)
    {
        Close();
        return;
    }
    sMode = TYPING;
    snprintf(sMessage, sizeof(sMessage), "%s", error);
#ifdef __ANDROID__
    WipePassword();
    PortAndroidLogIn(sText[0], sMessage);
#endif
}

// (One byte; a letter outside ASCII comes as several, UTF-8.)
static void Type(char c)
{
    size_t n = strlen(sText[sField]);

    if ((unsigned char)c >= ' ' && c != 127 && n < MAX_TEXT)
    {
        sText[sField][n] = c;
        sText[sField][n + 1] = '\0';
    }
}

static void Paste(void)
{
    char *text = SDL_GetClipboardText(), *p;

    for (p = text; p && *p && *p != '\n' && *p != '\r'; p++)
        Type(*p);
    SDL_free(text);
}

static void Delete(void)
{
    size_t n = strlen(sText[sField]);

    while (n > 0 && (sText[sField][--n] & 0xC0) == 0x80)
        ;
    sText[sField][n] = '\0';
}

static int Submit(void)
{
    if (!sText[0][0] || !sText[1][0])
    {
        sField = sText[0][0] ? 1 : 0;
        snprintf(sMessage, sizeof(sMessage), "Type your %s.", sField ? "password" : "user name");
        return SOUND_CANCEL;
    }
    sMode = WAITING;
    snprintf(sMessage, sizeof(sMessage), "Logging in...");
    PortRetroLogIn(sText[0], sText[1]);
    return SOUND_SELECT;
}

static int Columns(int row)
{
    return row == ROW_USER || row == ROW_PASSWORD ? 1 : row == ROW_EDIT ? EDIT_COUNT : row == ROW_END ? 2
         : (int)strlen(sPages[sPage][row - ROW_KEYS]);
}

// Key `column` of `row`, in the window.
static void KeyRect(int row, int column, SDL_Rect *r)
{
    int width = KEY_W * COLUMNS;

    if (row == ROW_USER || row == ROW_PASSWORD)
        *r = (SDL_Rect){LEFT, 18 + row * 19, width, 17};
    else if (row == ROW_EDIT)
        *r = (SDL_Rect){LEFT + column * width / EDIT_COUNT, KEYS_Y + KEY_ROWS * KEY_H + 4, width / EDIT_COUNT - 2, 20};
    else if (row == ROW_END)
        *r = (SDL_Rect){LEFT + column * width / 2, KEYS_Y + KEY_ROWS * KEY_H + 28, width / 2 - 2, 26};
    else
        *r = (SDL_Rect){LEFT + column * KEY_W, KEYS_Y + (row - ROW_KEYS) * KEY_H, KEY_W - 2, KEY_H - 2};
}

static int Press(int row, int column)
{
    if (row == ROW_USER || row == ROW_PASSWORD)
        sField = row;
    else if (row == ROW_EDIT)
    {
        if (column == EDIT_PAGE)
            sPage = (sPage + 1) % PAGES;
        else if (column == EDIT_DELETE)
            Delete();
        else if (column == EDIT_PASTE)
            Paste();
        else
            sShow = !sShow;
    }
    else if (row == ROW_END)
    {
        if (column == 1)
            return Submit();
        Close();
        return SOUND_CANCEL;
    }
    else
        Type(sPages[sPage][row - ROW_KEYS][column]);
    return SOUND_SELECT;
}

static void Move(int dx, int dy)
{
    int before = Columns(sRow);

    if (dy)
    {
        sRow = (sRow + ROWS + dy) % ROWS;
        // The same place across in a row with other keys.
        sColumn = (2 * sColumn + 1) * Columns(sRow) / (2 * before);
    }
    sColumn = (sColumn + dx + Columns(sRow)) % Columns(sRow);
}

// One frame's newly pressed GBA buttons (src/options.c). Returns the sound:
// 0 none, 1 move, 2 select, 3 cancel.
int PortRetroLoginInput(int newKeys)
{
    int count, i, sound = sSound;
    const bool *keyboard = SDL_GetKeyboardState(&count);

    sSound = SOUND_NONE;
#ifdef __ANDROID__
    if (sMode == TYPING)
    {
        switch (PortAndroidLogInResult(sText[0], sText[1]))
        {
        case 1:
            return Submit();
        case 2:
            Close();
            return SOUND_CANCEL;
        }
    }
    return sound;
#endif
    // A keyboard types (PortRetroLoginEvent): what its keys mean in menus
    // doesn't count here.
    for (i = 0; i < count; i++)
        if (keyboard[i])
            return sound;
    if (sMode == WAITING || !newKeys)
        return sound;
    if (newKeys & (DPAD_UP | DPAD_DOWN | DPAD_LEFT | DPAD_RIGHT))
    {
        Move(!!(newKeys & DPAD_RIGHT) - !!(newKeys & DPAD_LEFT), !!(newKeys & DPAD_DOWN) - !!(newKeys & DPAD_UP));
        return SOUND_MOVE;
    }
    if (newKeys & A_BUTTON)
        return Press(sRow, sColumn);
    if (newKeys & B_BUTTON)
    {
        if (sText[sField][0])
            Delete();
        else
            Close();
        return SOUND_CANCEL;
    }
    if (newKeys & (L_BUTTON | R_BUTTON))
    {
        sPage = (sPage + (newKeys & L_BUTTON ? PAGES - 1 : 1)) % PAGES;
        if (sColumn >= Columns(sRow))
            sColumn = Columns(sRow) - 1;
        return SOUND_MOVE;
    }
    if (newKeys & START_BUTTON)
        return Submit();
    return sound;
}

int PortRetroLoginEvent(const SDL_Event *event)
{
    int row, column;
    const char *p;

    if (sMode == CLOSED)
        return 0;
    if (NATIVE)  // (Android's window has the keys; the game behind it gets nothing)
        return event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_KEY_UP || event->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    switch (event->type)
    {
    case SDL_EVENT_TEXT_INPUT:
        for (p = event->text.text; sMode == TYPING && *p; p++)
            Type(*p);
        return 1;
    case SDL_EVENT_KEY_DOWN:
        if (event->key.scancode == SDL_SCANCODE_ESCAPE || event->key.scancode == SDL_SCANCODE_AC_BACK)
        {
            Close();
            sSound = SOUND_CANCEL;
        }
        if (sMode != TYPING)
            return 1;
        if (event->key.scancode == SDL_SCANCODE_BACKSPACE)
            Delete();
        else if (event->key.scancode == SDL_SCANCODE_TAB)
            sField = !sField;
        else if (event->key.scancode == SDL_SCANCODE_V && event->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))
            Paste();
        else if ((event->key.scancode == SDL_SCANCODE_RETURN || event->key.scancode == SDL_SCANCODE_KP_ENTER) && !event->key.repeat)
        {
            if (sField == 0)
                sField = 1;
            else
                sSound = Submit();
        }
        return 1;
    case SDL_EVENT_KEY_UP:
        return 1;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event->button.button != SDL_BUTTON_LEFT || sMode != TYPING)
            return 1;
        for (row = 0; row < ROWS; row++)
            for (column = 0; column < Columns(row); column++)
            {
                SDL_Rect r;
                int x = (int)event->button.x - sX, y = (int)event->button.y - sY;

                KeyRect(row, column, &r);
                if (x >= r.x - 1 && x <= r.x + r.w && y >= r.y - 1 && y <= r.y + r.h)
                {
                    sRow = row;
                    sColumn = column;
                    sSound = Press(row, column);
                    return 1;
                }
            }
        return 1;
    case SDL_EVENT_MOUSE_WHEEL:
        return 1;
    }
    return 0;  // (the mouse's moves, controllers)
}

// ---- Drawing ----

static uint32_t *sCanvas;
static int sCanvasW, sCanvasH;

static void Fill(int x, int y, int w, int h, uint32_t c)
{
    int i, j;

    for (j = SDL_max(y, 0); j < SDL_min(y + h, sCanvasH); j++)
        for (i = SDL_max(x, 0); i < SDL_min(x + w, sCanvasW); i++)
            sCanvas[j * sCanvasW + i] = c;
}

static void Text(int x, int y, const char *s, uint32_t c)
{
    PortDrawPlainText(sCanvas, sCanvasW, sCanvasH, sX + x, sY + y, s, c);
}

static void DrawKey(int row, int column, const char *name, uint32_t face)
{
    SDL_Rect r;
    int chosen = sMode == TYPING && row == sRow && column == sColumn;

    KeyRect(row, column, &r);
    Fill(sX + r.x, sY + r.y, r.w, r.h, 0xFF000000);
    Fill(sX + r.x + 1, sY + r.y + 1, r.w - 2, r.h - 2, chosen ? 0xFFFFD800 : face);
    Text(r.x + (r.w - PortPlainTextWidth(name)) / 2, r.y + (r.h - 7) / 2, name, 0xFF202020);
}

void PortRetroLoginDraw(uint32_t *canvas, int w, int h)
{
    static const char *const fields[] = {"USER NAME", "PASSWORD"};
    static int blink;
    int i, row, column;

    if (sMode == CLOSED)
        return;
    sCanvas = canvas;
    sCanvasW = w;
    sCanvasH = h;
    sX = (w - WIN_W) / 2;
    sY = (h - WIN_H) / 2;
    blink++;
    for (i = 0; i < w * h; i++)  // the screen behind, dimmed
        canvas[i] = 0xFF000000 | ((canvas[i] >> 1) & 0x7F7F7F);
    if (NATIVE)
    {
        if (sMode == WAITING)
            Text((WIN_W - PortPlainTextWidth(sMessage)) / 2, WIN_H / 2 - 3, sMessage, 0xFFFFFFFF);
        return;
    }
    Fill(sX, sY, WIN_W, WIN_H, 0xFF000000);
    Fill(sX + 1, sY + 1, WIN_W - 2, WIN_H - 2, 0xFFFFA500);
    Fill(sX + 4, sY + 14, WIN_W - 8, WIN_H - 18, 0xFFFFFFFF);
    Text(8, 4, "LOG IN TO RETROACHIEVEMENTS", 0xFF000000);
    for (i = 0; i < 2; i++)
    {
        SDL_Rect r;
        char shown[MAX_TEXT + 2];
        const char *s = shown;
        int k, n = 0, chosen = sMode == TYPING && sRow == i;

        KeyRect(i, 0, &r);
        Fill(sX + r.x, sY + r.y, r.w, r.h, chosen ? 0xFFFF7300 : 0xFF000000);
        Fill(sX + r.x + 1, sY + r.y + 1, r.w - 2, r.h - 2, sField == i ? 0xFFFFF4B0 : 0xFFE4E4E4);
        Text(r.x + 4, r.y + 5, fields[i], 0xFF808080);
        for (k = 0; sText[i][k]; k++)
            if ((sText[i][k] & 0xC0) != 0x80)  // (the font is ASCII)
                shown[n++] = i == 1 && !sShow ? '*' : (unsigned char)sText[i][k] < 127 ? sText[i][k] : '?';
        shown[n] = sField == i && sMode == TYPING && blink / 20 % 2 ? '_' : '\0';
        shown[n + 1] = '\0';
        while (PortPlainTextWidth(s) > r.w - 70)
            s++;  // the end of a long one
        Text(r.x + 64, r.y + 5, s, 0xFF000000);
        memset(shown, 0, sizeof(shown));
    }
    Text(LEFT, 58, sMessage, 0xFF904000);
    for (row = ROW_KEYS; row < ROW_EDIT; row++)
        for (column = 0; column < Columns(row); column++)
        {
            char name[2] = {sPages[sPage][row - ROW_KEYS][column], '\0'};

            DrawKey(row, column, name[0] == ' ' ? "SP" : name, 0xFFF0F0F0);
        }
    DrawKey(ROW_EDIT, EDIT_PAGE, sPageNames[sPage], 0xFFD0D8E8);
    DrawKey(ROW_EDIT, EDIT_DELETE, "DELETE", 0xFFD0D8E8);
    DrawKey(ROW_EDIT, EDIT_PASTE, "PASTE", 0xFFD0D8E8);
    DrawKey(ROW_EDIT, EDIT_SHOW, sShow ? "HIDE" : "SHOW", 0xFFD0D8E8);
    DrawKey(ROW_END, 0, "CANCEL", 0xFFE8C8C8);
    DrawKey(ROW_END, 1, "LOG IN", 0xFFB8E8B8);
}
