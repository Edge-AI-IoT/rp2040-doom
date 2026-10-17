//
// PC speaker sound effects on the EP-0172's buzzer (GP13).
//
// The 1993 DOS Doom shipped a second set of sound effects for machines with
// only a PC speaker: a list of tone numbers, one per 1/140 second, where 0 is
// silence. A passive piezo buzzer is the same kind of device, so this plays
// those lists on a PWM slice. Tone numbers index the same PIT divisor table
// the DOS code used, and a 140Hz timer interrupt steps to the next tone.
//
// One effect plays at a time and a new one replaces it, as on DOS.
//
// Everything the interrupt touches lives in RAM, so a sound cannot fault while
// a save game is writing to flash.
//
// SPDX-License-Identifier: GPL-2.0-or-later
//

// This file is compiled into every RP2xxx build, but only does anything for
// the EP-0172 build with PC speaker sound selected.
#include "pico.h"
// for the PICODOOM_SOUND default
#include "i_picosound.h"
#if PICODOOM_LCD && PICODOOM_SOUND == 1

#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/irq.h"
#include "hardware/pwm.h"
#include "hardware/timer.h"
#include "i_pcspeaker.h"
#include "pcspeaker_sfx.h"

// The buzzer on the EP-0172 is GP13. Override with -DPICODOOM_BUZZER_PIN=<n> to
// send the same tone stream somewhere harmless (GP16 is LED D1 on the board),
// which is how we tell a hardware problem with the buzzer from a firmware one.
#ifndef PCSPEAKER_PIN
#define PCSPEAKER_PIN 13
#endif
// Maximum PWM duty, as a percentage of the period (50% is a plain square wave,
// the loudest and the worst for the supply). Driving the buzzer disturbs the
// panel on this board: a lower duty cuts the average current and gives the coil
// less time to ramp up before switching off, so the spike is smaller too. The
// effects volume still works below this ceiling. Override from CMake with
// -DPICODOOM_BUZZER_MAX_DUTY=<0..50>.
#ifndef PICODOOM_BUZZER_MAX_DUTY
#define PICODOOM_BUZZER_MAX_DUTY 25
#endif

// the DOS code ticked at 140Hz
#define PCSPEAKER_TICK_US (1000000 / 140)
// longest effect in DOOM1.WAD is 146 tones; leave room to spare
#define PCSPEAKER_TONE_MAX 256
// the PC speaker counter ran at 1.193181MHz; divide the system clock to
// something similar so the tone periods fit the 16 bit counter with one
// divider setting (4.21875MHz at 270MHz gives 175Hz..7kHz comfortably)
#define PCSPEAKER_CLKDIV 64
#define PCSPEAKER_TIMER_FREQ 1193181u
#define PCSPEAKER_ALARM 0
// RP2350 gives each timer alarm its own interrupt (PCSPEAKER_IRQ_0..3)
#define PCSPEAKER_IRQ TIMER0_IRQ_0

// tone number -> PIT divisor; 0 is silence. Same table as the original game.
static const uint16_t __not_in_flash("pcspeaker") pcspeaker_divisors[] = {
    0,
    6818, 6628, 6449, 6279, 6087, 5906, 5736, 5575,
    5423, 5279, 5120, 4971, 4830, 4697, 4554, 4435,
    4307, 4186, 4058, 3950, 3836, 3728, 3615, 3519,
    3418, 3323, 3224, 3131, 3043, 2960, 2875, 2794,
    2711, 2633, 2560, 2485, 2415, 2348, 2281, 2213,
    2153, 2089, 2032, 1975, 1918, 1864, 1810, 1757,
    1709, 1659, 1612, 1565, 1521, 1478, 1435, 1395,
    1355, 1316, 1280, 1242, 1207, 1173, 1140, 1107,
    1075, 1045, 1015,  986,  959,  931,  905,  879,
     854,  829,  806,  783,  760,  739,  718,  697,
     677,  658,  640,  621,  604,  586,  570,  553,
     538,  522,  507,  493,  479,  465,  452,  439,
     427,  415,  403,  391,  380,  369,  359,  348,
     339,  329,  319,  310,  302,  293,  285,  276,
     269,  261,  253,  246,  239,  232,  226,  219,
     213,  207,  201,  195,  190,  184,  179,
};

static uint pcspeaker_slice;
static uint pcspeaker_chan;
static uint32_t pcspeaker_counter_hz; // clk_sys / PCSPEAKER_CLKDIV

// the playing effect, copied out of flash so the interrupt never reads it
static uint8_t pcspeaker_tones[PCSPEAKER_TONE_MAX];
static volatile uint16_t pcspeaker_pos;
static volatile uint16_t pcspeaker_len;
static volatile uint8_t pcspeaker_volume = 127;
static bool pcspeaker_inited;

static void __not_in_flash_func(pcspeaker_set_tone)(uint16_t divisor) {
    if (divisor == 0) {
        pwm_set_chan_level(pcspeaker_slice, pcspeaker_chan, 0);
        return;
    }
    uint32_t freq = PCSPEAKER_TIMER_FREQ / divisor;
    uint32_t top = pcspeaker_counter_hz / freq;
    if (top < 2) top = 2;
    if (top > 65535) top = 65535;
    pwm_set_wrap(pcspeaker_slice, (uint16_t) (top - 1));
    // Volume sets the duty directly, scaled by the ceiling rather than clipped
    // by it, so even a quiet setting is a fraction of the ceiling. That matters
    // here because the buzzer disturbs the panel: the lower the duty, the
    // smaller the current spike and the less the coil ramps before switch-off.
    uint32_t duty = (uint32_t) top * PICODOOM_BUZZER_MAX_DUTY * pcspeaker_volume / (100u * 127u);
    pwm_set_chan_level(pcspeaker_slice, pcspeaker_chan, (uint16_t) duty);
}

static void __not_in_flash_func(pcspeaker_tick)(void) {
    timer_hw->intr = 1u << PCSPEAKER_ALARM;
    if (pcspeaker_pos < pcspeaker_len) {
        uint8_t tone = pcspeaker_tones[pcspeaker_pos++];
        if (tone >= count_of(pcspeaker_divisors)) tone = 0;
        pcspeaker_set_tone(pcspeaker_divisors[tone]);
        // stop ticking once the effect has finished
        timer_hw->alarm[PCSPEAKER_ALARM] = timer_hw->timerawl + PCSPEAKER_TICK_US;
    } else {
        pcspeaker_set_tone(0);
    }
}

void pcspeaker_init(void) {
    if (pcspeaker_inited) return;

    gpio_set_function(PCSPEAKER_PIN, GPIO_FUNC_PWM);
    // Driving the buzzer disturbs the panel on this board: the same tone stream
    // sent to GP16 (an LED) is harmless, so it is the buzzer itself. Soften the
    // edges as much as the pads allow, which reduces both the current spike and
    // what radiates.
    gpio_set_slew_rate(PCSPEAKER_PIN, GPIO_SLEW_RATE_SLOW);
    gpio_set_drive_strength(PCSPEAKER_PIN, GPIO_DRIVE_STRENGTH_2MA);
    pcspeaker_slice = pwm_gpio_to_slice_num(PCSPEAKER_PIN);
    pcspeaker_chan = pwm_gpio_to_channel(PCSPEAKER_PIN);
    pcspeaker_counter_hz = clock_get_hz(clk_sys) / PCSPEAKER_CLKDIV;

    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_clkdiv_int(&cfg, PCSPEAKER_CLKDIV);
    pwm_config_set_wrap(&cfg, 1000);
    pwm_init(pcspeaker_slice, &cfg, true);
    pwm_set_chan_level(pcspeaker_slice, pcspeaker_chan, 0); // silent

    irq_set_exclusive_handler(PCSPEAKER_IRQ, pcspeaker_tick);
    irq_set_enabled(PCSPEAKER_IRQ, true);
    // Using a raw alarm rather than the SDK's alarm pool means enabling the
    // interrupt in the timer itself as well as in the NVIC, otherwise the alarm
    // fires but nothing ever runs.
    timer_hw->intr = 1u << PCSPEAKER_ALARM; // clear any stale flag
    hw_set_bits(&timer_hw->inte, 1u << PCSPEAKER_ALARM);

    pcspeaker_inited = true;
}

void pcspeaker_start(const char *name, int volume) {
    if (!pcspeaker_inited) return;

    const pcspeaker_sfx_t *e = NULL;
    for (uint i = 0; i < PCSPEAKER_SFX_COUNT; i++) {
        if (strcmp(name, pcspeaker_sfx[i].name) == 0) {
            e = &pcspeaker_sfx[i];
            break;
        }
    }
    if (!e) return;

    uint32_t len = e->length;
    if (len > PCSPEAKER_TONE_MAX) len = PCSPEAKER_TONE_MAX;

    irq_set_enabled(PCSPEAKER_IRQ, false);
    memcpy(pcspeaker_tones, pcspeaker_data + e->offset, len);
    pcspeaker_len = len;
    pcspeaker_pos = 0;
    pcspeaker_volume = volume < 0 ? 0 : (volume > 127 ? 127 : (uint8_t) volume);
    timer_hw->alarm[PCSPEAKER_ALARM] = timer_hw->timerawl + PCSPEAKER_TICK_US;
    irq_set_enabled(PCSPEAKER_IRQ, true);
}

void pcspeaker_stop(void) {
    if (!pcspeaker_inited) return;
    irq_set_enabled(PCSPEAKER_IRQ, false);
    pcspeaker_len = 0;
    pcspeaker_pos = 0;
    pcspeaker_set_tone(0);
    irq_set_enabled(PCSPEAKER_IRQ, true);
}

bool pcspeaker_playing(void) {
    return pcspeaker_pos < pcspeaker_len;
}

void pcspeaker_set_volume(int volume) {
    pcspeaker_volume = volume < 0 ? 0 : (volume > 127 ? 127 : (uint8_t) volume);
}

#endif // PICODOOM_LCD && PICODOOM_SOUND == 1
