//
// The EP-0172's RGB LED (a WS2812 on GP12) used as a game feedback light.
//
// The game gives us three numbers that already decay on their own, so the LED
// fades by itself without any extra timing:
//   damagecount  set when the player is hit, counts down over about half a second
//   bonuscount   set when something is picked up
//   the muzzle flash sprite, which is present for a few tics after firing
//
// SPDX-License-Identifier: GPL-2.0-or-later
//

// Compiled in for every RP2xxx build, but only does anything when a target asks
// for it. Off by default: it is a nice extra, not part of the port.
#include "pico.h"
#ifndef PICODOOM_RGB_LED
#define PICODOOM_RGB_LED 0
#endif
#if PICODOOM_LCD && PICODOOM_RGB_LED

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/pio.h"

#include "doom/d_player.h"
#include "doom/doomstat.h"
#include "doom/p_pspr.h"

#include "ep0172_led.h"
#include "ws2812.pio.h"

#define LED_PIN 12

// muzzle flash: how dim, and how long in microseconds. The weapon's flash
// sprite lasts about two tics (57ms); this is shorter and can be tuned freely.
#ifndef LED_FLASH_LEVEL
#define LED_FLASH_LEVEL 25
#endif
#ifndef LED_FLASH_US
#define LED_FLASH_US 25000
#endif

// pickup pulse, same treatment
#ifndef LED_BONUS_LEVEL
#define LED_BONUS_LEVEL 30
#endif
#ifndef LED_BONUS_US
#define LED_BONUS_US 120000
#endif

static PIO led_pio;
static uint led_sm = 0;
static bool led_ready;
static uint32_t led_last;

static inline uint32_t led_grb(uint8_t r, uint8_t g, uint8_t b) {
    // WS2812 wants green, then red, then blue, most significant byte first
    return ((uint32_t) g << 16) | ((uint32_t) r << 8) | (uint32_t) b;
}

static void led_write(uint32_t grb) {
    if (!led_ready || grb == led_last) return;
    led_last = grb;
    // the PIO program takes the top 24 bits
    pio_sm_put_blocking(led_pio, led_sm, grb << 8u);
}

void ep0172_led_init(void) {
    if (led_ready) return;

    // claim whatever PIO and state machine are free, so this cannot clash with
    // the wireless driver (which also needs a PIO)
    uint offset;
    if (!pio_claim_free_sm_and_add_program(&ws2812_program, &led_pio, &led_sm, &offset)) {
        printf("led: no free PIO state machine for the WS2812 program\n");
        return;
    }

    pio_sm_config c = ws2812_program_get_default_config(offset);
    sm_config_set_sideset_pins(&c, LED_PIN);
    // shift left, autopull, 24 bits per pixel
    sm_config_set_out_shift(&c, false, true, 24);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    // T1 + T2 + T3 is 10 state machine cycles per bit, and a bit is 1.25us, so
    // the state machine needs an 8MHz clock whatever the system clock is
    uint32_t sys = clock_get_hz(clk_sys);
    sm_config_set_clkdiv_int_frac(&c, sys / 8000000u, (uint8_t) (((sys % 8000000u) * 256u) / 8000000u));

    pio_gpio_init(led_pio, LED_PIN);
    pio_sm_set_consecutive_pindirs(led_pio, led_sm, LED_PIN, 1, true);
    pio_sm_init(led_pio, led_sm, offset, &c);
    pio_sm_set_enabled(led_pio, led_sm, true);

    led_ready = true;
    led_write(0);
}

// A 0..255 level for one colour channel. Linear, and reaching full brightness
// quickly, so a hit is obvious straight away and then falls away over the next
// few tics rather than creeping up.
static uint8_t level(int value, int full_at) {
    if (value <= 0) return 0;
    if (value >= full_at) return 255;
    return (uint8_t) ((uint32_t) value * 255u / (uint32_t) full_at);
}

void ep0172_led_update(void) {
    if (!led_ready) return;

    player_t *p = &players[consoleplayer];

    // firing: a short white flash, deliberately not at full brightness
    bool firing = p->psprites[ps_flash].state != NULL;

    // being hit: red. It saturates almost immediately (4 rather than 8) and
    // never drops below 140 while damagecount is still running, so a hit is a
    // solid red flash rather than a quick blink that fades to nothing.
    uint8_t r = level(p->damagecount, 4);
    if (p->damagecount > 0 && r < 140) r = 140;

    // picking something up: green, treated like the muzzle flash. Dim, and a
    // short pulse timed in real time rather than following bonuscount, so it is
    // a blink rather than a glow. A little longer than the flash because
    // pickups are further apart.
    static bool was_bonus;
    static uint32_t bonus_start;
    bool bonus = p->bonuscount > 0;
    if (bonus && !was_bonus) bonus_start = time_us_32();
    was_bonus = bonus;
    uint8_t g = 0;
    if (bonus && (uint32_t) (time_us_32() - bonus_start) < LED_BONUS_US) {
        g = LED_BONUS_LEVEL;
    }

    // muzzle flash: white, and it wins over the other two. Kept very dim (the
    // LED points at the player) and timed in real time rather than by the
    // weapon's flash sprite, so it is a brief flick rather than lasting the
    // sprite's couple of tics.
    static bool was_firing;
    static uint32_t flash_start;
    if (firing && !was_firing) flash_start = time_us_32();
    was_firing = firing;
    uint8_t w = 0;
    if (firing && (uint32_t) (time_us_32() - flash_start) < LED_FLASH_US) {
        w = LED_FLASH_LEVEL;
    }

    if (w) {
        led_write(led_grb(w, w, w));
    } else {
        // off when nothing is happening
        led_write(led_grb(r, g, 0));
    }
}

#endif // PICODOOM_LCD && PICODOOM_RGB_LED
