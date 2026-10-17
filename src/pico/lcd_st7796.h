//
// ST7796S SPI LCD driver for the 52Pi EP-0172 "Pico Breadboard Kit Plus"
//
// 480x320 panel, SPI0 on GP2 (CLK) / GP3 (DIN), CS GP5, DC GP6, RST GP7.
// The panel is the only device on the bus, so CS is asserted once and left low.
//
// SPDX-License-Identifier: BSD-3-Clause
//

#ifndef _LCD_ST7796_H
#define _LCD_ST7796_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "pico.h"

// native panel resolution (portrait)
#define LCD_PANEL_W 480
#define LCD_PANEL_H 320

// MADCTL for landscape. 0x28 = MV|BGR is the vendor's landscape value for this
// panel and was confirmed by eye on the board (see tools/ep0172_lcd_probe).
// Note the panel also needs the INVON command (see lcd_init): without it the
// colours come out inverted (red reads as cyan).
//
// If a different panel lot is mirrored or rotated wrongly, try 0x68
// (MX|MV|BGR), 0xA8 (MY|MV|BGR) or 0xE8 (MX|MY|MV|BGR); clear the BGR bit
// (0x08) if red and blue come out swapped. Override from CMake with
// -DPICODOOM_LCD_MADCTL=0x...
#ifndef LCD_MADCTL
#define LCD_MADCTL 0x28
#endif

// Requested SPI clock in MHz. clk_peri is 135MHz (see i_main.c) and the SPI
// block needs an even prescaler, so the achievable rates are 67.5, 33.75, 22.5
// MHz and so on. 68 is deliberately just above 67.5 so the SDK picks the 67.5MHz
// setting rather than doubling the divider; lcd_init() prints the rate it got.
// If the panel misbehaves at the default, try 34 (33.75MHz) or lower.
// Override from CMake with -DPICODOOM_LCD_SPI_MHZ=34
#ifndef LCD_MHZ
#define LCD_MHZ 68
#endif

// Drive the panel's pins at 12mA instead of the default 4mA. Off by default: the
// faster edges upset the panel at 67.5MHz. Only useful at a lower SPI clock.
#ifndef LCD_DRIVE_12MA
#define LCD_DRIVE_12MA 0
#endif

// Re-send the panel's essential registers at every frame start, in the hope that
// a glitched panel repairs itself on the next frame. Off by default: on hardware
// it left the screen white and garbled.
#ifndef LCD_PANEL_REARM
#define LCD_PANEL_REARM 0
#endif

// Bring up SPI0, reset and configure the panel and claim a DMA channel.
// `baud` is the requested SPI clock; 0 selects a default. Returns false if the
// panel could not be initialised (no free DMA channel).
bool lcd_init(uint32_t baud);

// The SPI clock actually in use (the SPI block may round the request).
uint32_t lcd_get_baudrate(void);

// Re-run the panel's reset and initialisation. Recovers a panel that has
// glitched or reset itself (the panel is wired write-only, so this cannot be
// detected automatically).
void lcd_reinit(void);

// Point the panel at a wxh region at (x,y) and leave it expecting a continuous
// stream of 16bpp pixels. This only needs calling once, when playback starts:
// the controller wraps its address counter inside the window, so the game can
// stream frames back to back without re-issuing commands.
void lcd_stream_begin(int x, int y, int w, int h);

// Queue `count` pixels for transfer and return immediately. Safe to call from
// an interrupt: it only touches registers.
void lcd_dma_pixels(const uint16_t *pixels, uint32_t count);

bool lcd_dma_busy(void);
void lcd_dma_wait(void);

// The DMA channel used for pixel data (for interrupt hookup).
int lcd_dma_channel(void);

// Blocking helpers, only for panel setup and test patterns.
void lcd_set_window(int x, int y, int w, int h);
void lcd_fill_rect(int x, int y, int w, int h, uint16_t colour);
void lcd_fill_screen(uint16_t colour);

#endif
