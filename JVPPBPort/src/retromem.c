// JVPPBPort: a copy of the GBA's memory, for RetroAchievements.
//
// Achievements look at GBA addresses ("the byte at 0x0200B0C4"). Here each
// RAM variable lives somewhere else, so once per frame this puts every one
// at its GBA address in a buffer (gen/ram_map.c has the list, made from the
// same files as the variables themselves). Two big structs hold pointers,
// 8 bytes here and 4 there, and are converted member by member.
//
// rcheevos numbers the GBA's memory its own way (rc_consoleinfo.c):
//   0x00000-0x07FFF  IWRAM  0x03000000
//   0x08000-0x47FFF  EWRAM  0x02000000
//   0x48000-0x57FFF  the cartridge's save memory
//
// Test: JVPPBPORT_RAMDUMP=file:5000,5100 writes the buffer (all but the save
// part) at those frames; soundcheck/gbaref.c's GBAREF_RAMDUMP does the same
// with the real ROM, and tools/cmpram.py compares them.
#include "jvppbport_layout.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "global.h"
#include "main.h"
#include "jvppbport.h"
#include "jvppbport_hw.h"
#include "ram_map.h"

#define IWRAM_SIZE 0x8000
#define EWRAM_SIZE 0x40000
#define SAVE_AT (IWRAM_SIZE + EWRAM_SIZE)
#define SAVE_SIZE 0x10000
#define GAME_STATE_ADDR 0x02000000  // gPinballGameState
#define MAIN_ADDR 0x0200B0C0
#define MAIN_POINTER 0x44           // gMain.fieldSpriteGroups

static uint8_t sRam[IWRAM_SIZE + EWRAM_SIZE];

static uint8_t *At(uint32_t gbaAddr)
{
    return gbaAddr >= 0x03000000 ? &sRam[gbaAddr - 0x03000000] : &sRam[IWRAM_SIZE + gbaAddr - 0x02000000];
}

_Static_assert(offsetof(struct Main, hasSavedGame) == MAIN_POINTER - 4, "struct Main changed");
_Static_assert(sizeof(struct Main) - offsetof(struct Main, rngValue) >= 0x4AD8 - 0x48, "struct Main changed");

void PortRetroMemUpdate(void)
{
    static uint32_t *currentGame;
    int i;

    for (i = 0; i < gPortRamMapCount; i++)
    {
        const struct PortRamVar *v = &gPortRamMap[i];

        if (v->pc == (const void *)&gCurrentPinballGame)
            currentGame = (uint32_t *)At(v->gbaAddr);
        else
            memcpy(At(v->gbaAddr), v->pc, v->size);
    }
    memcpy(At(MAIN_ADDR), &gMain, MAIN_POINTER);
    memcpy(At(MAIN_ADDR + MAIN_POINTER + 4), &gMain.rngValue, 0x4AD8 - 0x48);
    if (gCurrentPinballGame)
        PortPinballGameToGba(At(GAME_STATE_ADDR), gCurrentPinballGame);
    if (currentGame)
        *currentGame = gCurrentPinballGame ? GAME_STATE_ADDR : 0;
}

uint32_t PortRetroMemRead(uint32_t address, uint8_t *buffer, uint32_t count)
{
    if (address < sizeof(sRam) && count <= sizeof(sRam) - address)
        memcpy(buffer, &sRam[address], count);
    else if (address >= SAVE_AT && address < SAVE_AT + SAVE_SIZE && count <= SAVE_AT + SAVE_SIZE - address)
        PortSramPeek(address - SAVE_AT, buffer, count);
    else
        return 0;
    return count;
}

void PortRetroMemTest(uint32_t frame)
{
    static const char *env;
    static FILE *f;
    static int read;
    const char *p;

    if (!read++)
        env = getenv("JVPPBPORT_RAMDUMP");
    if (!env || !(p = strrchr(env, ':')))
        return;
    for (; p && *p; p = strchr(p + 1, ','))
    {
        if (strtoul(p + 1, NULL, 10) != frame)
            continue;
        if (!f)
        {
            char path[512];

            snprintf(path, sizeof(path), "%.*s", (int)(strrchr(env, ':') - env), env);
            f = fopen(path, "wb");
        }
        PortRetroMemUpdate();
        if (f)
        {
            fwrite(sRam, 1, sizeof(sRam), f);
            fflush(f);
        }
    }
}
