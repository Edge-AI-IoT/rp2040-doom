// Panel orientation and colour-order probe for the 52Pi EP-0172 ST7796S panel.
//
// Cycles the display through every landscape MADCTL combination, drawing an
// asymmetric pattern so the correct setting can be identified by eye:
//
//   * a row of N squares along the top of the image (N = step number, so the
//     step can be identified however the panel is rotated or mirrored)
//   * four quadrants below: the top row is red then green, the bottom row is
//     blue then white
//
// The correct MADCTL is the one where the squares are along the TOP, red is
// top-left, green is top-right, blue is bottom-left and white is bottom-right.
// If red and blue are swapped the BGR bit is wrong; if the colours look like a
// photographic negative the panel needs the inversion command.
//
// SPDX-License-Identifier: BSD-3-Clause

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/adc.h"

#define LCD_SPI spi0
#define PIN_SCK 2
#define PIN_MOSI 3
#define PIN_CS 5
#define PIN_DC 6
#define PIN_RST 7

#define LCD_W 480
#define LCD_H 320

// raw RGB565 values; what they look like depends on the panel's BGR setting
#define C_BLACK 0x0000
#define C_WHITE 0xFFFF
#define C_RED 0xF800
#define C_GREEN 0x07E0
#define C_BLUE 0x001F

// 4 orientations x BGR on/off, starting with the current build's value
static const uint8_t candidates[] = {0x68, 0x28, 0xA8, 0xE8, 0x60, 0x20, 0xA0, 0xE0};

static int dma_chan;
static uint8_t colour2[2] __attribute__((aligned(2)));

// joystick / buttons, so the same flash also settles their polarity
#define JOY_ADC_X 0
#define JOY_ADC_Y 1
#define BTN1_PIN 15
#define BTN2_PIN 14
#define JOY_DEADZONE 384

static uint16_t joy_rest_x, joy_rest_y;

static void inputs_init(void) {
    adc_init();
    adc_gpio_init(26);
    adc_gpio_init(27);
    gpio_init(BTN1_PIN);
    gpio_set_dir(BTN1_PIN, GPIO_IN);
    gpio_pull_up(BTN1_PIN);
    gpio_init(BTN2_PIN);
    gpio_set_dir(BTN2_PIN, GPIO_IN);
    gpio_pull_up(BTN2_PIN);

    uint32_t sx = 0, sy = 0;
    for (int i = 0; i < 16; i++) {
        adc_select_input(JOY_ADC_X);
        sx += adc_read();
        adc_select_input(JOY_ADC_Y);
        sy += adc_read();
        sleep_us(500);
    }
    joy_rest_x = sx / 16;
    joy_rest_y = sy / 16;
}

static void poll_inputs(void) {
    static int last_state = -1;
    adc_select_input(JOY_ADC_X);
    uint16_t x = adc_read();
    adc_select_input(JOY_ADC_Y);
    uint16_t y = adc_read();
    int state = 0;
    if ((int) y < (int) joy_rest_y - JOY_DEADZONE) state |= 1;
    if ((int) y > (int) joy_rest_y + JOY_DEADZONE) state |= 2;
    if ((int) x < (int) joy_rest_x - JOY_DEADZONE) state |= 4;
    if ((int) x > (int) joy_rest_x + JOY_DEADZONE) state |= 8;
    if (!gpio_get(BTN1_PIN)) state |= 16;
    if (!gpio_get(BTN2_PIN)) state |= 32;
    if (state != last_state) {
        printf("  input: x=%4u y=%4u  %s%s%s%s%s%s\n", x, y,
               (state & 1) ? "Y-LOW " : "", (state & 2) ? "Y-HIGH " : "",
               (state & 4) ? "X-LOW " : "", (state & 8) ? "X-HIGH " : "",
               (state & 16) ? "BTN1 " : "", (state & 32) ? "BTN2 " : "");
        last_state = state;
    }
}

static void wait_spi(void) { while (spi_is_busy(LCD_SPI)) tight_loop_contents(); }

static void cmd(uint8_t c) {
    wait_spi();
    gpio_put(PIN_DC, 0);
    spi_write_blocking(LCD_SPI, &c, 1);
    wait_spi();
    gpio_put(PIN_DC, 1);
}
static void dat(const uint8_t *d, size_t n) { spi_write_blocking(LCD_SPI, d, n); }
static void dat1(uint8_t d) { spi_write_blocking(LCD_SPI, &d, 1); }

static void set_window(int x0, int y0, int x1, int y1) {
    cmd(0x2A);
    uint8_t cax[4] = {(uint8_t) (x0 >> 8), (uint8_t) x0, (uint8_t) (x1 >> 8), (uint8_t) x1};
    dat(cax, 4);
    cmd(0x2B);
    uint8_t ray[4] = {(uint8_t) (y0 >> 8), (uint8_t) y0, (uint8_t) (y1 >> 8), (uint8_t) y1};
    dat(ray, 4);
    cmd(0x2C);
}

// one solid rectangle, streamed as a single DMA transfer that re-reads a
// two byte colour over and over (read-address ring)
static void fill_rect(int x, int y, int w, int h, uint16_t colour) {
    if (w <= 0 || h <= 0) return;
    set_window(x, y, x + w - 1, y + h - 1);
    colour2[0] = colour >> 8;
    colour2[1] = colour & 0xff;
    dma_channel_config c = dma_channel_get_default_config(dma_chan);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_dreq(&c, spi_get_dreq(LCD_SPI, true));
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_ring(&c, false, 1); // wrap the read address every 2 bytes
    dma_channel_configure(dma_chan, &c, &spi_get_hw(LCD_SPI)->dr, colour2, (uint32_t) w * h * 2, true);
    dma_channel_wait_for_finish_blocking(dma_chan);
    wait_spi();
}

static void draw_pattern(int squares) {
    // quadrants occupy everything below the index band
    int top = 64;
    int qh = (LCD_H - top) / 2;
    fill_rect(0, top, LCD_W / 2, qh, C_RED);
    fill_rect(LCD_W / 2, top, LCD_W / 2, qh, C_GREEN);
    fill_rect(0, top + qh, LCD_W / 2, LCD_H - top - qh, C_BLUE);
    fill_rect(LCD_W / 2, top + qh, LCD_W / 2, LCD_H - top - qh, C_WHITE);
    // index band: `squares` white blocks, counted from the left of the image
    fill_rect(0, 0, LCD_W, top, C_BLACK);
    for (int i = 0; i < squares; i++) {
        fill_rect(12 + i * 56, 12, 40, 40, C_WHITE);
    }
}

static void lcd_hw_init(void) {
    printf("SPI0 requested 62000000 Hz, got %u Hz\n", (unsigned) spi_init(LCD_SPI, 62 * 1000 * 1000));
    gpio_set_function(PIN_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PIN_MOSI, GPIO_FUNC_SPI);
    gpio_init(PIN_CS);
    gpio_set_dir(PIN_CS, GPIO_OUT);
    gpio_put(PIN_CS, 1);
    gpio_init(PIN_DC);
    gpio_set_dir(PIN_DC, GPIO_OUT);
    gpio_put(PIN_DC, 1);
    gpio_init(PIN_RST);
    gpio_set_dir(PIN_RST, GPIO_OUT);
    gpio_put(PIN_RST, 1);
    dma_chan = dma_claim_unused_channel(true);

    gpio_put(PIN_RST, 1);
    sleep_ms(10);
    gpio_put(PIN_RST, 0);
    sleep_ms(20);
    gpio_put(PIN_RST, 1);
    sleep_ms(120);
    gpio_put(PIN_CS, 0); // single device on the bus

    cmd(0x01);
    sleep_ms(120);
    cmd(0x11);
    sleep_ms(120);
    cmd(0xF0);
    dat1(0xC3);
    cmd(0xF0);
    dat1(0x96);
    cmd(0x36);
    dat1(0x68); // overwritten per step
    cmd(0x3A);
    dat1(0x55);
    cmd(0xB4);
    dat1(0x01);
    {
        uint8_t d[] = {0x80, 0x02, 0x3B};
        cmd(0xB6);
        dat(d, sizeof d);
    }
    {
        uint8_t d[] = {0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33};
        cmd(0xE8);
        dat(d, sizeof d);
    }
    cmd(0xC1);
    dat1(0x06);
    cmd(0xC2);
    dat1(0xA7);
    cmd(0xC5);
    dat1(0x18);
    sleep_ms(120);
    {
        uint8_t d[] = {0xF0, 0x09, 0x0B, 0x06, 0x04, 0x15, 0x2F, 0x54, 0x42, 0x3C, 0x17, 0x14, 0x18, 0x1B};
        cmd(0xE0);
        dat(d, sizeof d);
    }
    {
        uint8_t d[] = {0xE0, 0x09, 0x0B, 0x06, 0x04, 0x03, 0x2B, 0x43, 0x42, 0x3B, 0x16, 0x14, 0x17, 0x1B};
        cmd(0xE1);
        dat(d, sizeof d);
    }
    sleep_ms(120);
    cmd(0xF0);
    dat1(0x3C);
    cmd(0xF0);
    dat1(0x69);
    sleep_ms(120);
    cmd(0x29);
    // this panel comes up with the pixel data inverted (red looks cyan, white
    // looks black); INVON restores normal colours
    cmd(0x21);
    wait_spi();
}

int main(void) {
    stdio_init_all();
    sleep_ms(2000);
    lcd_hw_init();
    inputs_init();

    printf("\n=== EP-0172 LCD orientation probe ===\n");
    printf("A pattern is shown for 4 seconds, then the next one.\n");
    printf("For each step note: where the white squares are, and the colour in\n");
    printf("each corner of the image.\n");
    printf("The correct setting has the squares along the TOP, red top-left,\n");
    printf("green top-right, blue bottom-left, white bottom-right.\n");
    printf("Joystick at rest: x=%u y=%u. Move the stick and press the buttons:\n");
    printf("changes are reported below as 'input:' lines.\n\n", joy_rest_x, joy_rest_y);

    for (int step = 0;; step++) {
        uint8_t m = candidates[step % count_of(candidates)];
        int squares = (step % count_of(candidates)) + 1;
        cmd(0x36);
        dat1(m);
        draw_pattern(squares);
        printf("step %d/%d: MADCTL=0x%02x, %d squares\n",
               squares, (int) count_of(candidates), m, squares);
        for (int t = 0; t < 40; t++) {
            poll_inputs();
            sleep_ms(100);
        }
    }
}
