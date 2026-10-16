//
// ST7796S SPI LCD driver for the 52Pi EP-0172 "Pico Breadboard Kit Plus"
//
// Pinout is taken from the 52Pi wiki for the EP-0172:
//   GP2  -> LCD CLK  (SPI0 SCK)
//   GP3  -> LCD DIN  (SPI0 TX)
//   GP5  -> LCD CS
//   GP6  -> LCD DC
//   GP7  -> LCD RST
//
// The panel wiring uses SPI0's SCK/TX functions on GP2/GP3; CS/DC/RST are plain
// SIO outputs. The init sequence mirrors 52Pi's own pico2 branch driver.
//
// SPDX-License-Identifier: BSD-3-Clause
//

// This file is part of common_pico for every RP2xxx build, but the driver only
// exists when a target asks for the LCD video output.
#if PICODOOM_LCD

#include <string.h>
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

// 52Pi's driver runs SPI0 at 62.5MHz on the same wiring; keep that as the default
// target and let the SPI clock divider round it down to something legal.
#define LCD_DEFAULT_BAUD (62u * 1000u * 1000u)

bi_decl(bi_4pins_with_names(LCD_PIN_CLK, "LCD CLK", LCD_PIN_DIN, "LCD DIN",
                            LCD_PIN_CS, "LCD CS", LCD_PIN_DC, "LCD DC"));
bi_decl(bi_1pin_with_name(LCD_PIN_RST, "LCD RST"));

typedef struct {
    uint8_t cmd;
    uint8_t data[16];
    uint8_t databytes; // bit 7 = delay after this command, 0xff = end of table
} lcd_init_cmd_t;

static const lcd_init_cmd_t init_cmds[] = {
        {0xCF, {0x00, 0x83, 0x30}, 3},
        {0xED, {0x64, 0x03, 0x12, 0x81}, 4},
        {0xE8, {0x85, 0x01, 0x79}, 3},
        {0xCB, {0x39, 0x2C, 0x00, 0x34, 0x02}, 5},
        {0xF7, {0x20}, 1},
        {0xEA, {0x00, 0x00}, 2},
        {0xC0, {0x26}, 1},        // Power control
        {0xC1, {0x11}, 1},        // Power control
        {0xC5, {0x35, 0x3E}, 2},  // VCOM control
        {0xC7, {0xBE}, 1},        // VCOM control
        {0x36, {0x28}, 1},        // Memory access control (landscape)
        {0x3A, {0x05}, 1},        // Pixel format = 16bpp RGB565
        {0xB1, {0x00, 0x1B}, 2},
        {0xF2, {0x08}, 1},
        {0x26, {0x01}, 1},
        {0xE0, {0x1F, 0x1A, 0x18, 0x0A, 0x0F, 0x06, 0x45, 0x87, 0x32, 0x0A, 0x07, 0x02, 0x07, 0x05, 0x00}, 15},
        {0xE1, {0x00, 0x25, 0x27, 0x05, 0x10, 0x09, 0x3A, 0x78, 0x4D, 0x05, 0x18, 0x0D, 0x38, 0x3A, 0x1F}, 15},
        {0x2A, {0x00, 0x00, 0x01, 0xDF}, 4}, // column address set: 0..479
        {0x2B, {0x00, 0x00, 0x01, 0x3F}, 4}, // page address set: 0..319
        {0xB7, {0x07}, 1},
        {0xB6, {0x0A, 0x82, 0x27, 0x00}, 4},
        {0x11, {0x00}, 0x80},     // sleep out + 100ms delay
        {0x29, {0x00}, 0x80},     // display on + 100ms delay
};

static int dma_chan = -1;
static uint32_t actual_baud;

static inline void dc_cmd(void) { gpio_put(LCD_PIN_DC, 0); }
static inline void dc_data(void) { gpio_put(LCD_PIN_DC, 1); }
static inline void cs_low(void) { gpio_put(LCD_PIN_CS, 0); }
static inline void cs_high(void) { gpio_put(LCD_PIN_CS, 1); }

static void lcd_write_cmd(uint8_t cmd) {
    dc_cmd();
    cs_low();
    spi_write_blocking(LCD_SPI, &cmd, 1);
    cs_high();
}

static void lcd_write_data(const uint8_t *data, size_t len) {
    if (!len) return;
    dc_data();
    cs_low();
    spi_write_blocking(LCD_SPI, data, len);
    cs_high();
}

uint32_t lcd_get_baudrate(void) {
    return actual_baud;
}

int lcd_dma_channel(void) {
    return dma_chan;
}

void lcd_set_window(int x, int y, int w, int h) {
    uint8_t d[4];
    // commands and their parameters are 8 bit
    spi_set_format(LCD_SPI, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    lcd_write_cmd(0x2A);
    d[0] = (x >> 8) & 0xff;
    d[1] = x & 0xff;
    d[2] = ((x + w - 1) >> 8) & 0xff;
    d[3] = (x + w - 1) & 0xff;
    lcd_write_data(d, 4);
    lcd_write_cmd(0x2B);
    d[0] = (y >> 8) & 0xff;
    d[1] = y & 0xff;
    d[2] = ((y + h - 1) >> 8) & 0xff;
    d[3] = (y + h - 1) & 0xff;
    lcd_write_data(d, 4);
}

void lcd_stream_begin(int x, int y, int w, int h) {
    // the previous line's data may still be shifting out of the SPI block when
    // its DMA transfer completes, so let the peripheral drain first
    while (spi_is_busy(LCD_SPI)) tight_loop_contents();
    lcd_set_window(x, y, w, h);
    // memory write; from here on the panel expects a continuous stream of pixels
    lcd_write_cmd(0x2C);
    spi_set_format(LCD_SPI, 16, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    dc_data();
    cs_low();
}

void lcd_dma_pixels(const uint16_t *pixels, uint32_t count) {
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

void lcd_stream_end(void) {
    lcd_dma_wait();
    while (spi_is_busy(LCD_SPI)) tight_loop_contents();
    cs_high();
}

void lcd_fill_rect(int x, int y, int w, int h, uint16_t colour) {
    static uint16_t line[LCD_PANEL_W];
    if (w <= 0 || h <= 0) return;
    if (w > LCD_PANEL_W) w = LCD_PANEL_W;
    for (int i = 0; i < w; i++) line[i] = colour;
    lcd_stream_begin(x, y, w, h);
    for (int i = 0; i < h; i++) {
        lcd_dma_wait();
        lcd_dma_pixels(line, w);
    }
    lcd_stream_end();
}

void lcd_fill_screen(uint16_t colour) {
    lcd_fill_rect(0, 0, LCD_PANEL_W, LCD_PANEL_H, colour);
}

bool lcd_init(uint32_t baud) {
    if (!baud) baud = LCD_DEFAULT_BAUD;

    gpio_init(LCD_PIN_CS);
    gpio_set_dir(LCD_PIN_CS, GPIO_OUT);
    gpio_put(LCD_PIN_CS, 1);
    gpio_init(LCD_PIN_DC);
    gpio_set_dir(LCD_PIN_DC, GPIO_OUT);
    gpio_put(LCD_PIN_DC, 1);
    gpio_init(LCD_PIN_RST);
    gpio_set_dir(LCD_PIN_RST, GPIO_OUT);
    gpio_put(LCD_PIN_RST, 1);

    gpio_set_function(LCD_PIN_CLK, GPIO_FUNC_SPI);
    gpio_set_function(LCD_PIN_DIN, GPIO_FUNC_SPI);

    spi_init(LCD_SPI, baud);
    spi_set_format(LCD_SPI, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    actual_baud = spi_get_baudrate(LCD_SPI);

    // hardware reset
    gpio_put(LCD_PIN_RST, 1);
    sleep_ms(10);
    gpio_put(LCD_PIN_RST, 0);
    sleep_ms(10);
    gpio_put(LCD_PIN_RST, 1);
    sleep_ms(120);

    for (uint i = 0; i < count_of(init_cmds); i++) {
        lcd_write_cmd(init_cmds[i].cmd);
        lcd_write_data(init_cmds[i].data, init_cmds[i].databytes & 0x1f);
        // bit 7 means "delay after this command"
        if (init_cmds[i].databytes & 0x80) sleep_ms(100);
    }

    // landscape orientation, then inversion on (as 52Pi's driver does)
    lcd_write_cmd(0x36);
    uint8_t madctl = LCD_MADCTL;
    lcd_write_data(&madctl, 1);
    lcd_write_cmd(0x21);

    dma_chan = dma_claim_unused_channel(false);
    return dma_chan >= 0;
}

#endif // PICODOOM_LCD
