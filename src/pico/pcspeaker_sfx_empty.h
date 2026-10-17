// Stand-in for the generated pcspeaker_sfx.h used when the shareware DOOM1.WAD
// is not available at build time. PC speaker sound effects will be silent.
// See tools/extract_pcspeaker.py and README.EP0172.md.

#ifndef PICO_PCSPEAKER_SFX_H
#define PICO_PCSPEAKER_SFX_H

#include <stdint.h>

typedef struct {
    const char *name;
    uint32_t offset;
    uint16_t length;
} pcspeaker_sfx_t;

#define PCSPEAKER_SFX_COUNT 0

static const uint8_t pcspeaker_data[] = { 0 };
static const pcspeaker_sfx_t pcspeaker_sfx[] = { { 0, 0, 0 } };

#endif // PICO_PCSPEAKER_SFX_H
