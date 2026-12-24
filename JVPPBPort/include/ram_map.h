// JVPPBPort: where the GBA keeps each RAM variable (gen/ram_map.c, made by
// tools/syms2s.py; used by src/retro.c).
#ifndef GUARD_RAM_MAP_H
#define GUARD_RAM_MAP_H

struct PortRamVar
{
    unsigned int gbaAddr, size;
    const void *pc;
};

extern const struct PortRamVar gPortRamMap[];
extern const int gPortRamMapCount;

#endif
