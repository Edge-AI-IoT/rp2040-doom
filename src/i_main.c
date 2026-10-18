//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2005-2014 Simon Howard
// Copyright(C) 2021-2022 Graham Sanderson
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//	Main program, simply calls D_DoomMain high level loop.
//

#include "config.h"

#include <stdlib.h>
#include <stdio.h>

#if !LIB_PICO_STDLIB
#include "SDL.h"
#else
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "pico/sem.h"
#include "pico/multicore.h"
#if PICO_ON_DEVICE
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#endif
#endif
#if USE_PICO_NET
#include "piconet.h"
#endif
#include "doomtype.h"
#include "i_system.h"
#include "m_argv.h"
#if PICO_RP2350
#include "hardware/structs/qmi.h"
#include "hardware/regs/powman.h"
#include "hardware/structs/watchdog.h"
#endif
//
// D_DoomMain()
// Not a globally visible function, just included for source reference,
// calls all startup code, parses command line options.
//

void D_DoomMain (void);


#if PICO_ON_DEVICE
#include "pico/binary_info.h"
#if defined(PICO_AUDIO_I2S_DATA_PIN) && defined(PICO_AUDIO_I2S_CLOCK_PIN_BASE)
bi_decl(bi_3pins_with_names(PICO_AUDIO_I2S_DATA_PIN, "I2S DIN", PICO_AUDIO_I2S_CLOCK_PIN_BASE, "I2S BCK", PICO_AUDIO_I2S_CLOCK_PIN_BASE+1, "I2S LRCK"));
#endif
#endif

int main(int argc, char **argv)
{
    // save arguments
#if !NO_USE_ARGS
    myargc = argc;
    myargv = argv;
#endif
#if PICO_ON_DEVICE
#if PICO_RP2350
    uint clkdiv = 3;
    uint rxdelay = 2;
    hw_write_masked(
            &qmi_hw->m[0].timing,
            ((clkdiv << QMI_M0_TIMING_CLKDIV_LSB) & QMI_M0_TIMING_CLKDIV_BITS) |
            ((rxdelay << QMI_M0_TIMING_RXDELAY_LSB) & QMI_M0_TIMING_RXDELAY_BITS),
            QMI_M0_TIMING_CLKDIV_BITS | QMI_M0_TIMING_RXDELAY_BITS
    );
#endif
    vreg_set_voltage(VREG_VOLTAGE_1_30);
    busy_wait_us(1000);
    // todo pause? is this the cause of the cold start issue?
    set_sys_clock_khz(270000, true);
#if PICODOOM_LCD
    // Reconfiguring the system PLL makes the SDK park clk_peri on the 48MHz USB
    // clock (see PICO_CLOCK_ADJUST_PERI_CLOCK_WITH_SYS_CLOCK in clocks.c), which
    // would hold the LCD's SPI down to 24MHz and make the panel the frame rate
    // bottleneck. Put it back on PLL_SYS divided by two: 135MHz, the fastest
    // value for clk_peri that is still within the RP2350's 150MHz limit.
    clock_configure(clk_peri, 0,
                    CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLKSRC_PLL_SYS,
                    270000000, 135000000);
#endif
#if !USE_PICO_NET
    // debug ?
//    gpio_debug_pins_init();
#endif
#ifdef PICO_SMPS_MODE_PIN
    gpio_init(PICO_SMPS_MODE_PIN);
    gpio_set_dir(PICO_SMPS_MODE_PIN, GPIO_OUT);
    gpio_put(PICO_SMPS_MODE_PIN, 1);
#endif
#endif
#if LIB_PICO_STDIO
    stdio_init_all();
#endif
#if PICODOOM_LCD
    {
        // Why did the chip last reset? The panel coming back with the wrong
        // registers (inverted colours, then black) would be explained by the
        // board resetting, for example on a brown-out, so report it.
        uint32_t cr = *(volatile uint32_t *) (POWMAN_BASE + POWMAN_CHIP_RESET_OFFSET);
        // The watchdog scratch registers live in the always-on domain and
        // survive a reset, so they make a reliable boot counter.
        if (watchdog_hw->scratch[7] == 0xffffffffu) watchdog_hw->scratch[7] = 0;
        printf("boot #%u\n", (unsigned) ++watchdog_hw->scratch[7]);
        printf("reset reason: 0x%08x%s%s%s%s%s%s%s\n", (unsigned) cr,
               (cr & POWMAN_CHIP_RESET_HAD_POR_BITS) ? " POR" : "",
               (cr & POWMAN_CHIP_RESET_HAD_BOR_BITS) ? " BROWNOUT" : "",
               (cr & POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS) ? " RUN_LOW" : "",
               (cr & POWMAN_CHIP_RESET_HAD_GLITCH_DETECT_BITS) ? " GLITCH" : "",
               (cr & POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_SWCORE_BITS) ? " WATCHDOG" : "",
               (cr & POWMAN_CHIP_RESET_HAD_DP_RESET_REQ_BITS) ? " DEBUGGER" : "",
               (cr & POWMAN_CHIP_RESET_HAD_RESCUE_BITS) ? " RESCUE" : "");
        // and whether the previous run died in a fault handler, which the
        // scratch registers keep across the reset
        {
            extern void fault_report_print_stored(void);
            fault_report_print_stored();
        }
    }
#endif
#if PICO_BUILD
    I_Init();
#endif
#if USE_PICO_NET
    // do init early to set pulls
    piconet_init();
#endif
//!
    // Print the program version and exit.
    //
    if (M_ParmExists("-version") || M_ParmExists("--version")) {
        puts(PACKAGE_STRING);
        exit(0);
    }

#if !NO_USE_ARGS
    M_FindResponseFile();
#endif

    #ifdef SDL_HINT_NO_SIGNAL_HANDLERS
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    #endif

    // start doom

    D_DoomMain ();

    return 0;
}

