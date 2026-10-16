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

// MADCTL for landscape. Default 0x68 = MX|MV|BGR, which continues the panel's
// verified portrait setting of 0x48 (MX|BGR) from the EP-0172 test firmware.
//
// If the image is mirrored or rotated wrongly, try the other landscape values
// 0x28 (MV|BGR), 0xA8 (MY|MV|BGR) or 0xE8 (MX|MY|MV|BGR); clear the BGR bit
// (0x08) if red and blue come out swapped. Both can be overridden from CMake
// with -DPICODOOM_LCD_MADCTL=0x...
#ifndef LCD_MADCTL
#define LCD_MADCTL 0x68
#endif

// Requested SPI clock in MHz. The SPI block rounds this down to the nearest
// achievable rate, which lcd_init() reports over the serial console. If the
// panel misbehaves at the default, try 40 or lower.
// Override from CMake with -DPICODOOM_LCD_SPI_MHZ=40
#ifndef LCD_MHZ
#define LCD_MHZ 62
#endif

// Bring up SPI0, reset and configure the panel and claim a DMA channel.
// `baud` is the requested SPI clock; 0 selects a default. Returns false if the
// panel could not be initialised (no free DMA channel).
bool lcd_init(uint32_t baud);

// The SPI clock actually in use (the SPI block may round the request).
uint32_t lcd_get_baudrate(void);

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
