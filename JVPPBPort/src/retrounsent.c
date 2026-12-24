// JVPPBPort: achievements earned while RetroAchievements couldn't be reached.
//
// Their library keeps trying to send an earned achievement, but only as long
// as the program runs. So each one is also written to jvppbport.unsent (next
// to jvppbport.ini) before it's sent, and taken out once the server has
// answered; what's still there is sent the next time the player is logged in
// (retro.c), with how long ago it was earned. One line each:
//   user name, achievement number, when (seconds since 1970)
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <SDL3/SDL.h>
#include "jvppbport.h"

#define MAX_UNSENT 256

static struct Unsent
{
    char user[64];
    unsigned id;
    long long when;
} sUnsent[MAX_UNSENT];
static int sCount, sLoaded;

static void Load(void)
{
    char path[1100], line[160];
    FILE *f;

    if (sLoaded)
        return;
    sLoaded = 1;
    f = fopen(PortDataPath(path, sizeof(path), "jvppbport.unsent"), "r");
    if (!f)
        return;
    while (sCount < MAX_UNSENT && fgets(line, sizeof(line), f))
    {
        struct Unsent *u = &sUnsent[sCount];

        if (sscanf(line, "%63s %u %lld", u->user, &u->id, &u->when) == 3 && u->id != 0)
            sCount++;
    }
    fclose(f);
}

static void Save(void)
{
    char path[1100], tmp[1110];
    FILE *f;
    int i, ok;

    PortDataPath(path, sizeof(path), "jvppbport.unsent");
    if (sCount == 0)
    {
        remove(path);
        return;
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = fopen(tmp, "w");
    ok = f != NULL;
    for (i = 0; ok && i < sCount; i++)
        ok = fprintf(f, "%s %u %lld\n", sUnsent[i].user, sUnsent[i].id, sUnsent[i].when) > 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || !PortReplaceFile(tmp, path))
        fprintf(stderr, "JVPPBPort: could not write %s\n", path);
}

static int Find(const char *user, unsigned id)
{
    int i;

    Load();
    for (i = 0; i < sCount; i++)
        if (sUnsent[i].id == id && SDL_strcasecmp(sUnsent[i].user, user) == 0)
            return i;
    return -1;
}

// Earned now (nothing changes if it's already there: that time counts).
void PortUnsentAdd(const char *user, unsigned id)
{
    if (!user || !user[0] || id == 0 || Find(user, id) >= 0 || sCount == MAX_UNSENT)
        return;
    snprintf(sUnsent[sCount].user, sizeof(sUnsent[sCount].user), "%s", user);
    sUnsent[sCount].id = id;
    sUnsent[sCount].when = (long long)time(NULL);
    sCount++;
    Save();
}

// The server has it.
void PortUnsentRemove(const char *user, unsigned id)
{
    int i = user ? Find(user, id) : -1;

    if (i < 0)
        return;
    sCount--;
    memmove(&sUnsent[i], &sUnsent[i + 1], (sCount - i) * sizeof(sUnsent[0]));
    Save();
}

// The user's nth (from 0) that isn't sent: its number, 0 if there's none, and
// how many seconds ago it was earned.
unsigned PortUnsentGet(const char *user, int n, unsigned *ago)
{
    long long now = (long long)time(NULL);
    int i;

    Load();
    for (i = 0; user && i < sCount; i++)
    {
        if (SDL_strcasecmp(sUnsent[i].user, user) != 0 || n-- > 0)
            continue;
        // (At most the 14 days the server takes; a clock set back: just now.)
        *ago = (unsigned)SDL_clamp(now - sUnsent[i].when, 0, 14 * 24 * 60 * 60);
        return sUnsent[i].id;
    }
    return 0;
}
