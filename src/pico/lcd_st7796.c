//
// ST7796S SPI LCD driver for the 52Pi EP-0172 "Pico Breadboard Kit Plus"
//
// Pinout from the 52Pi EP-0172 wiki:
//   GP2  -> LCD CLK  (SPI0 SCK)
//   GP3  -> LCD DIN  (SPI0 TX)
//   GP5  -> LCD CS
//   GP6  -> LCD DC
//   GP7  -> LCD RST
// The backlight is hard wired on, so there is no backlight pin.
//
// The initialisation sequence matches the one used by the EP-0172 "L4 display
// and DMA" test firmware, which is known to work on this panel.
//
// Command traffic is 8-bit SPI; pixel traffic is 16-bit SPI so that each RGB565
// value goes out most-significant byte first (which is what the panel wants).
//
// SPDX-License-Identifier: BSD-3-Clause
//

// This file is part of common_pico for every RP2xxx build, but the driver only
// exists when a target asks for the LCD video output.
#if PICODOOM_LCD

#include <string.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/binary_info.h"
#include "hardware/spi.h"
#include "hardware/gpio.h"
#include "hardware/dma.h"
#include "lcd_st7796.h"

#define LCD_SPI         spi0
#define LCD_PIN_CLK     2
#define LCD_PIN_DIN     3
#define LCD_PIN_CS      5
#define LCD_PIN_DC      6
#define LCD_PIN_RST     7

// The panel tolerates roughly 62-80MHz; keep the request at the low end.
#define LCD_DEFAULT_BAUD (LCD_MHZ * 1000u * 1000u)

bi_decl(bi_4pins_with_names(LCD_PIN_CLK, "LCD CLK", LCD_PIN_DIN, "LCD DIN",
                            LCD_PIN_CS, "LCD CS", LCD_PIN_DC, "LCD DC"));
bi_decl(bi_1pin_with_name(LCD_PIN_RST, "LCD RST"));

static int dma_chan = -1;
static uint32_t actual_baud;

static void lcd_reset_and_init_panel(void);

static inline void wait_spi(void) { while (spi_is_busy(LCD_SPI)) tight_loop_contents(); }

// send one command byte (DC low), then leave DC high for any data that follows
static void lcd_cmd(uint8_t c) {
    wait_spi();
    gpio_put(LCD_PIN_DC, 0);
    spi_write_blocking(LCD_SPI, &c, 1);
    wait_spi();
    gpio_put(LCD_PIN_DC, 1);
}

static void lcd_data(const uint8_t *d, size_t n) { spi_write_blocking(LCD_SPI, d, n); }
static void lcd_data1(uint8_t d) { spi_write_blocking(LCD_SPI, &d, 1); }

uint32_t lcd_get_baudrate(void) {
    return actual_baud;
}

int lcd_dma_channel(void) {
    return dma_chan;
}

// Re-run the reset and initialisation without touching the SPI, GPIO or DMA
// setup. Recovers a panel that has glitched or reset itself.
void lcd_reinit(void) {
    if (dma_chan < 0) return;
    lcd_reset_and_init_panel();
}

void lcd_set_window(int x, int y, int w, int h) {
    spi_set_format(LCD_SPI, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    lcd_cmd(0x2A);
    uint8_t cax[4] = {(uint8_t) (x >> 8), (uint8_t) x, (uint8_t) ((x + w - 1) >> 8), (uint8_t) (x + w - 1)};
    lcd_data(cax, 4);
    lcd_cmd(0x2B);
    uint8_t ray[4] = {(uint8_t) (y >> 8), (uint8_t) y, (uint8_t) ((y + h - 1) >> 8), (uint8_t) (y + h - 1)};
    lcd_data(ray, 4);
    lcd_cmd(0x2C); // memory write: pixel data follows, DC is already high
}

// Point the panel at a wxh region and leave it expecting a stream of 16bpp
// pixels. Called at the start of every frame: the essential registers are
// re-sent each time (about 25us of SPI against a 41ms frame) so that if a glitch
// resets the panel or corrupts one of them, the next frame puts it right. A
// reset would otherwise leave the panel inverted and then asleep, which is
// exactly what was seen on hardware.
void lcd_stream_begin(int x, int y, int w, int h) {
    while (spi_is_busy(LCD_SPI)) tight_loop_contents();
#if LCD_PANEL_REARM
    // Re-sending the panel's registers every frame was meant to make a glitched
    // panel recover by itself, but on hardware it left the screen white and
    // garbled, so it is off by default.
    lcd_cmd(0x3A);
    lcd_data1(0x55);            // 16bpp
    lcd_cmd(0x36);
    lcd_data1(LCD_MADCTL);      // orientation
    lcd_cmd(0x21);              // inversion on (this panel needs it)
    // NOTE: no 0x11 (sleep out) here. The datasheet wants a 120ms settle after
    // it, and sending it every frame left the panel refusing pixels entirely
    // (a black screen). It is only sent once, with the delay, by lcd_init.
    lcd_cmd(0x29);              // display on
#endif
    lcd_set_window(x, y, w, h); // also issues 0x2C to restart the pixel stream
    spi_set_format(LCD_SPI, 16, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
}

// Must stay in RAM: called from the video DMA interrupt.
void __not_in_flash_func(lcd_dma_pixels)(const uint16_t *pixels, uint32_t count) {
    dma_channel_config c = dma_channel_get_default_config(dma_chan);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_dreq(&c, spi_get_dreq(LCD_SPI, true));
    dma_channel_configure(dma_chan, &c, &spi_get_hw(LCD_SPI)->dr, pixels, count, true);
}

bool lcd_dma_busy(void) {
    return dma_channel_is_busy(dma_chan);
}

void lcd_dma_wait(void) {
    dma_channel_wait_for_finish_blocking(dma_chan);
}

void lcd_fill_rect(int x, int y, int w, int h, uint16_t colour) {
    static uint16_t line[LCD_PANEL_W];
    if (w <= 0 || h <= 0) return;
    if (w > LCD_PANEL_W) w = LCD_PANEL_W;
    for (int i = 0; i < w; i++) line[i] = colour;
    lcd_set_window(x, y, w, h);
    spi_set_format(LCD_SPI, 16, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    for (int i = 0; i < h; i++) {
        lcd_dma_wait();
        lcd_dma_pixels(line, w);
    }
    lcd_dma_wait();
    wait_spi();
}

void lcd_fill_screen(uint16_t colour) {
    lcd_fill_rect(0, 0, LCD_PANEL_W, LCD_PANEL_H, colour);
}

// Reset the panel and send the whole initialisation sequence. Split out of
// lcd_init so it can be repeated at runtime: the panel is wired write-only,
// so the firmware cannot tell that it has reset itself, and this is the only
// way back without rebooting.
static void lcd_reset_and_init_panel(void) {
    // hardware reset pulse
    gpio_put(LCD_PIN_RST, 1);
    sleep_ms(10);
    gpio_put(LCD_PIN_RST, 0);
    sleep_ms(20);
    gpio_put(LCD_PIN_RST, 1);
    sleep_ms(120);

    // the panel is the only device on the bus: assert CS for good
    gpio_put(LCD_PIN_CS, 0);

    lcd_cmd(0x01);
    sleep_ms(120);              // software reset
    lcd_cmd(0x11);
    sleep_ms(120);              // sleep out
    lcd_cmd(0xF0);
    lcd_data1(0xC3);            // command set control (unlock)
    lcd_cmd(0xF0);
    lcd_data1(0x96);
    lcd_cmd(0x36);
    lcd_data1(LCD_MADCTL);      // memory access control (landscape, BGR)
    lcd_cmd(0x3A);
    lcd_data1(0x55);            // pixel format = 16bpp RGB565
    lcd_cmd(0xB4);
    lcd_data1(0x01);            // column inversion
    {
        uint8_t d[] = {0x80, 0x02, 0x3B};
        lcd_cmd(0xB6);
        lcd_data(d, sizeof d);
    }
    {
        uint8_t d[] = {0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33};
        lcd_cmd(0xE8);
        lcd_data(d, sizeof d);
    }
    lcd_cmd(0xC1);
    lcd_data1(0x06);
    lcd_cmd(0xC2);
    lcd_data1(0xA7);
    lcd_cmd(0xC5);
    lcd_data1(0x18);
    sleep_ms(120);
    {
        uint8_t d[] = {0xF0, 0x09, 0x0B, 0x06, 0x04, 0x15, 0x2F, 0x54, 0x42, 0x3C, 0x17, 0x14, 0x18, 0x1B};
        lcd_cmd(0xE0);
        lcd_data(d, sizeof d);  // positive gamma
    }
    {
        uint8_t d[] = {0xE0, 0x09, 0x0B, 0x06, 0x04, 0x03, 0x2B, 0x43, 0x42, 0x3B, 0x16, 0x14, 0x17, 0x1B};
        lcd_cmd(0xE1);
        lcd_data(d, sizeof d);  // negative gamma
    }
    sleep_ms(120);
    lcd_cmd(0xF0);
    lcd_data1(0x3C);            // command set control (lock)
    lcd_cmd(0xF0);
    lcd_data1(0x69);
    sleep_ms(120);
    lcd_cmd(0x29);              // display on
    // This panel comes up with the pixel data inverted (red reads as cyan and
    // white as black); INVON restores normal colours. The vendor driver for
    // this board does the same.
    lcd_cmd(0x21);
    wait_spi();

}

bool lcd_init(uint32_t baud) {
    if (!baud) baud = LCD_DEFAULT_BAUD;

    actual_baud = spi_init(LCD_SPI, baud);
    printf("lcd: SPI0 requested %u Hz, got %u Hz\n", (unsigned) baud, (unsigned) actual_baud);
    gpio_set_function(LCD_PIN_CLK, GPIO_FUNC_SPI);
    gpio_set_function(LCD_PIN_DIN, GPIO_FUNC_SPI);
#if LCD_DRIVE_12MA
    // 12mA gives faster edges, which at 67.5MHz overshot enough that the panel
    // showed nothing at all. Off by default; see lcd_st7796.h.
    gpio_set_drive_strength(LCD_PIN_CLK, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_drive_strength(LCD_PIN_DIN, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_drive_strength(LCD_PIN_CS, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_drive_strength(LCD_PIN_DC, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_drive_strength(LCD_PIN_RST, GPIO_DRIVE_STRENGTH_12MA);
#endif
    gpio_init(LCD_PIN_CS);
    gpio_set_dir(LCD_PIN_CS, GPIO_OUT);
    gpio_put(LCD_PIN_CS, 1);
    gpio_init(LCD_PIN_DC);
    gpio_set_dir(LCD_PIN_DC, GPIO_OUT);
    gpio_put(LCD_PIN_DC, 1);
    gpio_init(LCD_PIN_RST);
    gpio_set_dir(LCD_PIN_RST, GPIO_OUT);
    gpio_put(LCD_PIN_RST, 1);

    // The panel's control lines run alongside the SPI clock on this board, and a
    // glitch on RST resets the panel (which shows up as inverted colours and
    // then a black screen because a reset leaves it inverted and asleep). The
    // internal pull-ups add a little resistance to a glitch in the dangerous
    // direction, a low pulse, for free.
    gpio_pull_up(LCD_PIN_RST);
    gpio_pull_up(LCD_PIN_DC);
    gpio_pull_up(LCD_PIN_CS);

    dma_chan = dma_claim_unused_channel(false);
    if (dma_chan < 0) return false;

    lcd_reset_and_init_panel();

    return true;
}

#endif // PICODOOM_LCD
