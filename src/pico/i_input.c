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
//     SDL implementation of system-specific input interface.
//


//#include "SDL.h"
//#include "SDL_keycode.h"
#include <doom/sounds.h>
#include <doom/s_sound.h>
#include <doom/doomstat.h>
#include "pico.h"
#include "doomkeys.h"
#include "doomtype.h"
#include "d_event.h"
#include "i_input.h"
#include "i_system.h"
#include "i_video.h"
#include "m_argv.h"
#include "m_config.h"
#include "hardware/uart.h"
#include <stdlib.h>
#if PICODOOM_LCD
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "hardware/clocks.h"
#include "lcd_st7796.h"
#if PICODOOM_RGB_LED
#include "ep0172_led.h"
#endif
#if PICODOOM_BT_GAMEPAD
#include "bt_gamepad.h"
#include "doom/m_menu.h"
#endif
#endif
#if USB_SUPPORT
#include "pico/binary_info.h"
#include "tusb.h"
#include "hardware/irq.h"
bi_decl(bi_program_feature("USB keyboard support"));
#endif

static const int scancode_translate_table[] = SCANCODE_TO_KEYS_ARRAY;

// Lookup table for mapping ASCII characters to their equivalent when
// shift is pressed on a US layout keyboard. This is the original table
// as found in the Doom sources, comments and all.
static const char shiftxform[] =
        {
                0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10,
                11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
                21, 22, 23, 24, 25, 26, 27, 28, 29, 30,
                31, ' ', '!', '"', '#', '$', '%', '&',
                '"', // shift-'
                '(', ')', '*', '+',
                '<', // shift-,
                '_', // shift--
                '>', // shift-.
                '?', // shift-/
                ')', // shift-0
                '!', // shift-1
                '@', // shift-2
                '#', // shift-3
                '$', // shift-4
                '%', // shift-5
                '^', // shift-6
                '&', // shift-7
                '*', // shift-8
                '(', // shift-9
                ':',
                ':', // shift-;
                '<',
                '+', // shift-=
                '>', '?', '@',
                'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N',
                'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
                '[', // shift-[
                '!', // shift-backslash - OH MY GOD DOES WATCOM SUCK
                ']', // shift-]
                '"', '_',
                '\'', // shift-`
                'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N',
                'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
                '{', '|', '}', '~', 127
        };

// If true, I_StartTextInput() has been called, and we are populating
// the data3 field of ev_keydown events.
static boolean text_input_enabled = true;

// Bit mask of mouse button state.
static unsigned int mouse_button_state = 0;

// Disallow mouse and joystick movement to cause forward/backward
// motion.  Specified with the '-novert' command line parameter.
// This is an int to allow saving to config file
int novert = 0;

// If true, keyboard mapping is ignored, like in Vanilla Doom.
// The sensible thing to do is to disable this if you have a non-US
// keyboard.

#if !USE_VANILLA_KEYBOARD_MAPPING_ONLY
int vanilla_keyboard_mapping = true;
#endif

// Mouse acceleration
//
// This emulates some of the behavior of DOS mouse drivers by increasing
// the speed when the mouse is moved fast.
//
// The mouse input values are input directly to the game, but when
// the values exceed the value of mouse_threshold, they are multiplied
// by mouse_acceleration to increase the speed.
#if !NO_USE_MOUSE
float mouse_acceleration = 2.0;
int mouse_threshold = 10;
#endif

enum {
    SDL_SCANCODE_SPACE = 44,
    SDL_SCANCODE_LCTRL = 224,
    SDL_SCANCODE_LSHIFT = 225,
    SDL_SCANCODE_LALT = 226, /**< alt, option */
    SDL_SCANCODE_LGUI = 227, /**< windows, command (apple), meta */
    SDL_SCANCODE_RCTRL = 228,
    SDL_SCANCODE_RSHIFT = 229,
    SDL_SCANCODE_RALT = 230, /**< alt gr, option */
    SDL_SCANCODE_RGUI = 231, /**< windows, command (apple), meta */
};

// Translates the SDL key to a value of the type found in doomkeys.h
int TranslateKey(int scancode)
{
    switch (scancode)
    {
        case SDL_SCANCODE_LCTRL:
        case SDL_SCANCODE_RCTRL:
            return KEY_RCTRL;

        case SDL_SCANCODE_LSHIFT:
        case SDL_SCANCODE_RSHIFT:
            return KEY_RSHIFT;

        case SDL_SCANCODE_LALT:
            return KEY_LALT;

        case SDL_SCANCODE_RALT:
            return KEY_RALT;

        default:
            if (scancode >= 0 && scancode < arrlen(scancode_translate_table))
            {
                return scancode_translate_table[scancode];
            }
            else
            {
                return 0;
            }
    }
}

// Get the localized version of the key press. This takes into account the
// keyboard layout, but does not apply any changes due to modifiers, (eg.
// shift-, alt-, etc.)
static int GetLocalizedKey(int scancode)
{
    // When using Vanilla mapping, we just base everything off the scancode
    // and always pretend the user is using a US layout keyboard.
    if (vanilla_keyboard_mapping)
    {
        return TranslateKey(scancode);
    }
    else
    {
        assert(false); return 0;
//        int result = sym->sym;
//
//        if (result < 0 || result >= 128)
//        {
//            result = 0;
//        }
//
//        return sym_<result;
    }
}

// Get the equivalent ASCII (Unicode?) character for a keypress.
int GetTypedChar(int scancode, boolean shiftdown)
{
    // We only return typed characters when entering text, after
    // I_StartTextInput() has been called. Otherwise we return nothing.
    if (!text_input_enabled)
    {
        return 0;
    }

    // If we're strictly emulating Vanilla, we should always act like
    // we're using a US layout keyboard (in ev_keydown, data1=data2).
    // Otherwise we should use the native key mapping.
    if (vanilla_keyboard_mapping)
    {
        int result = TranslateKey(scancode);

        // If shift is held down, apply the original uppercase
        // translation table used under DOS.
        if (shiftdown
            && result >= 0 && result < arrlen(shiftxform))
        {
            result = shiftxform[result];
        }

        return result;
    }
    else
    {
#if 0
        SDL_Event next_event;

        // Special cases, where we always return a fixed value.
        switch (sym->sym)
        {
            case SDLK_BACKSPACE: return KEY_BACKSPACE;
            case SDLK_RETURN:    return KEY_ENTER;
            default:
                break;
        }

        // The following is a gross hack, but I don't see an easier way
        // of doing this within the SDL2 API (in SDL1 it was easier).
        // We want to get the fully transformed input character associated
        // with this keypress - correct keyboard layout, appropriately
        // transformed by any modifier keys, etc. So peek ahead in the SDL
        // event queue and see if the key press is immediately followed by
        // an SDL_TEXTINPUT event. If it is, it's reasonable to assume the
        // key press and the text input are connected. Technically the SDL
        // API does not guarantee anything of the sort, but in practice this
        // is what happens and I've verified it through manual inspect of
        // the SDL source code.
        //
        // In an ideal world we'd split out ev_keydown into a separate
        // ev_textinput event, as SDL2 has done. But this doesn't work
        // (I experimented with the idea), because lots of Doom's code is
        // based around different responders "eating" events to stop them
        // being passed on to another responder. If code is listening for
        // a text input, it cannot block the corresponding keydown events
        // which can affect other responders.
        //
        // So we're stuck with this as a rather fragile alternative.

        if (SDL_PeepEvents(&next_event, 1, SDL_PEEKEVENT,
                           SDL_FIRSTEVENT, SDL_LASTEVENT) == 1
            && next_event.type == SDL_TEXTINPUT)
        {
            // If an SDL_TEXTINPUT event is found, we always assume it
            // matches the key press. The input text must be a single
            // ASCII character - if it isn't, it's possible the input
            // char is a Unicode value instead; better to send a null
            // character than the unshifted key.
            if (strlen(next_event.text.text) == 1
                && (next_event.text.text[0] & 0x80) == 0)
            {
                return next_event.text.text[0];
            }
        }
#else
        assert(false);
#endif

        // Failed to find anything :/
        return 0;
    }
}

void I_StartTextInput(int x1, int y1, int x2, int y2)
{
    text_input_enabled = true;

    if (!vanilla_keyboard_mapping)
    {
#if !USE_VANILLA_KEYBOARD_MAPPING_ONLY
        // SDL2-TODO: SDL_SetTextInputRect(...);
        SDL_StartTextInput();
#endif
    }
}

void I_StopTextInput(void)
{
    text_input_enabled = false;

    if (!vanilla_keyboard_mapping)
    {
#if !USE_VANILLA_KEYBOARD_MAPPING_ONLY
        SDL_StopTextInput();
#endif
    }
}

#if !NO_USE_MOUSE
static void UpdateMouseButtonState(unsigned int button, boolean on)
{
    static event_t event;

    if (button < SDL_BUTTON_LEFT || button > MAX_MOUSE_BUTTONS)
    {
        return;
    }

    // Note: button "0" is left, button "1" is right,
    // button "2" is middle for Doom.  This is different
    // to how SDL sees things.

    switch (button)
    {
        case SDL_BUTTON_LEFT:
            button = 0;
            break;

        case SDL_BUTTON_RIGHT:
            button = 1;
            break;

        case SDL_BUTTON_MIDDLE:
            button = 2;
            break;

        default:
            // SDL buttons are indexed from 1.
            --button;
            break;
    }

    // Turn bit representing this button on or off.

    if (on)
    {
        mouse_button_state |= (1 << button);
    }
    else
    {
        mouse_button_state &= ~(1 << button);
    }

    // Post an event with the new button state.

    event.type = ev_mouse;
    event.data1 = mouse_button_state;
    event.data2 = event.data3 = 0;
    D_PostEvent(&event);
}

static void MapMouseWheelToButtons(SDL_MouseWheelEvent *wheel)
{
    // SDL2 distinguishes button events from mouse wheel events.
    // We want to treat the mouse wheel as two buttons, as per
    // SDL1
    static event_t up, down;
    int button;

    if (wheel->y <= 0)
    {   // scroll down
        button = 4;
    }
    else
    {   // scroll up
        button = 3;
    }

    // post a button down event
    mouse_button_state |= (1 << button);
    down.type = ev_mouse;
    down.data1 = mouse_button_state;
    down.data2 = down.data3 = 0;
    D_PostEvent(&down);

    // post a button up event
    mouse_button_state &= ~(1 << button);
    up.type = ev_mouse;
    up.data1 = mouse_button_state;
    up.data2 = up.data3 = 0;
    D_PostEvent(&up);
}

void I_HandleMouseEvent(SDL_Event *sdlevent)
{
    switch (sdlevent->type)
    {
        case SDL_MOUSEBUTTONDOWN:
            UpdateMouseButtonState(sdlevent->button.button, true);
            break;

        case SDL_MOUSEBUTTONUP:
            UpdateMouseButtonState(sdlevent->button.button, false);
            break;

        case SDL_MOUSEWHEEL:
            MapMouseWheelToButtons(&(sdlevent->wheel));
            break;

        default:
            break;
    }
}

static int AccelerateMouse(int val)
{
    if (val < 0)
        return -AccelerateMouse(-val);

    if (val > mouse_threshold)
    {
        return (int)((val - mouse_threshold) * mouse_acceleration + mouse_threshold);
    }
    else
    {
        return val;
    }
}

//
// Read the change in mouse state to generate mouse motion events
//
// This is to combine all mouse movement for a tic into one mouse
// motion event.
void I_ReadMouse(void)
{
    int x, y;
    event_t ev;

    SDL_GetRelativeMouseState(&x, &y);

    if (x != 0 || y != 0)
    {
        ev.type = ev_mouse;
        ev.data1 = mouse_button_state;
        ev.data2 = AccelerateMouse(x);

        if (!novert)
        {
            ev.data3 = -AccelerateMouse(y);
        }
        else
        {
            ev.data3 = 0;
        }

        // XXX: undefined behaviour since event is scoped to
        // this function
        D_PostEvent(&ev);
    }
}
#endif

// Bind all variables controlling input options.
void I_BindInputVariables(void)
{
#if !NO_USE_MOUSE
    M_BindFloatVariable("mouse_acceleration",      &mouse_acceleration);
    M_BindIntVariable("mouse_threshold",           &mouse_threshold);
#endif
#if !USE_VANILLA_KEYBOARD_MAPPING_ONLY
    M_BindIntVariable("vanilla_keyboard_mapping",  &vanilla_keyboard_mapping);
#endif
    M_BindIntVariable("novert",                    &novert);
}

#if PICO_NO_HARDWARE
#include "pico/scanvideo.h"
#else
#define WITH_SHIFT 0x8000
#endif

static void pico_key_down(int scancode, int keysym, int modifiers) {
    event_t event;
    event.type = ev_keydown;
    event.data1 = TranslateKey(scancode);
    event.data2 = GetLocalizedKey(scancode);
    event.data3 = GetTypedChar(scancode, modifiers & WITH_SHIFT ? 1 : 0);

    if (at_exit_screen) {
        handle_exit_key_down(scancode, modifiers & WITH_SHIFT ? 1 : 0, exit_screen_kb_buffer_80, 80);
        return;
    }
    if (event.data1 != 0)
    {
        D_PostEvent(&event);
    }
}

static void pico_key_up(int scancode, int keysym, int modifiers) {
    event_t event;
    event.type = ev_keyup;
    event.data1 = TranslateKey(scancode);
    // data2/data3 are initialized to zero for ev_keyup.
    // For ev_keydown it's the shifted Unicode character
    // that was typed, but if something wants to detect
    // key releases it should do so based on data1
    // (key ID), not the printable char.
    event.data2 = 0;
    event.data3 = 0;
    if (event.data1 != 0)
    {
        D_PostEvent(&event);
    }
}

#if PICODOOM_LCD
// ---------------------------------------------------------------------------
// 52Pi EP-0172 controls
//
//   joystick   ADC0 / ADC1  (GP26 / GP27) -> movement, turning
//   BTN1       GP15                       -> fire
//   BTN2       GP14                       -> use / open door
//   touch      GT911 on I2C0 GP8 (SDA) / GP9 (SCL), reset GP10, INT GP11
//
// The axes, buttons and touch points are translated into the same key events
// that the UART and USB keyboard paths produce, so the rest of the engine is
// unchanged. There is no menu key on the board, so Escape is generated from a
// two-finger tap and, as a fallback, from pressing both buttons at once.
// ---------------------------------------------------------------------------

#define EP0172_FIRE_PIN 14
#define EP0172_USE_PIN 15
#define EP0172_TOUCH_SDA 8
#define EP0172_TOUCH_SCL 9
#define EP0172_TOUCH_RST 10
#define EP0172_TOUCH_INT 11
#define EP0172_TOUCH_ADDR 0x5D
#define EP0172_JOY_ADC_X 0
#define EP0172_JOY_ADC_Y 1
// ~20% of the full 0..4095 scale either side of the measured centre; raise it
// to make the stick less twitchy, lower it to make it more responsive
#ifndef EP0172_JOY_DEADZONE
#define EP0172_JOY_DEADZONE 800
#endif

// The joystick axes depend on how the stick is wired. On this board the Y axis
// is reversed (pushing up would otherwise walk backwards) while X is not, so
// only Y is inverted by default. EP0172_JOY_SWAP_XY exchanges the two axes
// instead, for a board where the stick is cross-wired.
#ifndef EP0172_JOY_INVERT_X
#define EP0172_JOY_INVERT_X 0
#endif
#ifndef EP0172_JOY_INVERT_Y
#define EP0172_JOY_INVERT_Y 1
#endif
#ifndef EP0172_JOY_SWAP_XY
#define EP0172_JOY_SWAP_XY 0
#endif
#ifndef EP0172_JOY_DEBUG
#define EP0172_JOY_DEBUG 0
#endif

#define GT911_REG_STATUS 0x814E
// an I2C transaction must never be able to hang the game loop
#define EP0172_TOUCH_I2C_TIMEOUT_US 3000

// SDL scancodes that are not in the shared enum above
enum {
    SDL_SCANCODE_N = 17,
    SDL_SCANCODE_Y = 28,
    SDL_SCANCODE_RETURN = 40,
    SDL_SCANCODE_ESCAPE = 41,
    SDL_SCANCODE_BACKSPACE = 42,
    SDL_SCANCODE_RIGHT = 79,
    SDL_SCANCODE_LEFT = 80,
    SDL_SCANCODE_DOWN = 81,
    SDL_SCANCODE_UP = 82,
};

// defined in doom/m_menu.c; true while a yes/no prompt is waiting for an answer
extern boolean messageNeedsInput;

enum {
    EP0172_KEY_UP = 1 << 0,
    EP0172_KEY_DOWN = 1 << 1,
    EP0172_KEY_LEFT = 1 << 2,
    EP0172_KEY_RIGHT = 1 << 3,
    EP0172_KEY_FIRE = 1 << 4,
    EP0172_KEY_USE = 1 << 5,
    EP0172_KEY_ENTER = 1 << 6,
    EP0172_KEY_ESCAPE = 1 << 7,
};

static const struct {
    uint8_t bit;
    uint8_t scancode;
} ep0172_keymap[] = {
        {EP0172_KEY_UP, SDL_SCANCODE_UP},
        {EP0172_KEY_DOWN, SDL_SCANCODE_DOWN},
        {EP0172_KEY_LEFT, SDL_SCANCODE_LEFT},
        {EP0172_KEY_RIGHT, SDL_SCANCODE_RIGHT},
        {EP0172_KEY_ENTER, SDL_SCANCODE_RETURN},
        {EP0172_KEY_ESCAPE, SDL_SCANCODE_ESCAPE},
};

// The two buttons send different keys depending on what is on screen. The set
// is chosen when the button goes down and kept until it is released, so the
// matching key-ups are always sent even if a menu opens or closes in between.
typedef struct {
    uint8_t bit;               // the EP0172_KEY_* this button drives
    uint8_t scancodes[2];      // what was sent when it went down
    uint8_t count;
} ep0172_button_t;

static ep0172_button_t ep0172_buttons[2] = {
        {EP0172_KEY_FIRE, {0, 0}, 0},
        {EP0172_KEY_USE, {0, 0}, 0},
};

// Fire always fires. While a menu is open it also selects, so the same button
// works as "shoot" and as "pick this"; holding it through New Game means you
// start the level firing.
static uint8_t ep0172_fire_scancodes(uint8_t *out) {
    uint8_t n = 0;
    out[n++] = SDL_SCANCODE_LCTRL;
    if (menuactive) {
        out[n++] = messageNeedsInput ? SDL_SCANCODE_Y : SDL_SCANCODE_RETURN;
    }
    return n;
}

// Use opens doors. In a menu it goes back a level instead. A yes/no prompt only
// accepts y, n, space or escape, and space counts as "yes", so answer n there.
static uint8_t ep0172_use_scancodes(uint8_t *out) {
    uint8_t n = 0;
    if (menuactive) {
        out[n++] = messageNeedsInput ? SDL_SCANCODE_N : SDL_SCANCODE_BACKSPACE;
    } else {
        out[n++] = SDL_SCANCODE_SPACE;
    }
    return n;
}

static uint8_t ep0172_button_scancodes(uint8_t bit, uint8_t *out) {
    return (bit == EP0172_KEY_FIRE) ? ep0172_fire_scancodes(out) : ep0172_use_scancodes(out);
}

static uint8_t ep0172_prev_keys;
static bool ep0172_buttons_inited;
static bool ep0172_touch_present;
static uint8_t ep0172_touch_keys;
static int ep0172_touch_failures;
static uint16_t ep0172_joy_rest_x = 2048, ep0172_joy_rest_y = 2048;

static uint16_t ep0172_joy_read(int input) {
    adc_select_input(input);
    return adc_read();
}

#if PICODOOM_LCD && PICODOOM_BT_GAMEPAD
static boolean bt_pair_answer(int answer);
#endif

static void ep0172_controls_init(void) {
    if (ep0172_buttons_inited) return;

    adc_init();
    adc_gpio_init(26);
    adc_gpio_init(27);

    // active-low buttons; the RP2350 pull-down erratum (E9) only affects
    // pull-downs so use the internal pull-ups. GP14 is the "K1" button on the
    // board silkscreen and is used for fire; GP15 ("K2") is use/open.
    gpio_init(EP0172_FIRE_PIN);
    gpio_set_dir(EP0172_FIRE_PIN, GPIO_IN);
    gpio_pull_up(EP0172_FIRE_PIN);
    gpio_init(EP0172_USE_PIN);
    gpio_set_dir(EP0172_USE_PIN, GPIO_IN);
    gpio_pull_up(EP0172_USE_PIN);

    // the stick's electrical centre is not necessarily mid-scale, so measure it
    uint32_t sx = 0, sy = 0;
    for (int i = 0; i < 16; i++) {
        sx += ep0172_joy_read(EP0172_JOY_ADC_X);
        sy += ep0172_joy_read(EP0172_JOY_ADC_Y);
        sleep_us(500);
    }
    ep0172_joy_rest_x = sx / 16;
    ep0172_joy_rest_y = sy / 16;

    ep0172_buttons_inited = true;
}

static bool ep0172_i2c_read(uint16_t reg, uint8_t *buf, size_t len) {
    uint8_t a[2] = {(uint8_t) (reg >> 8), (uint8_t) (reg & 0xff)};
    // Timeouts matter here: this runs in the game loop on core 0, and a stuck
    // I2C bus would otherwise spin forever and freeze the whole game.
    if (i2c_write_timeout_us(i2c0, EP0172_TOUCH_ADDR, a, 2, true, EP0172_TOUCH_I2C_TIMEOUT_US) < 0) return false;
    return i2c_read_timeout_us(i2c0, EP0172_TOUCH_ADDR, buf, len, false, EP0172_TOUCH_I2C_TIMEOUT_US) == (int) len;
}

static void ep0172_touch_init(void) {
    i2c_init(i2c0, 400 * 1000);
    gpio_set_function(EP0172_TOUCH_SDA, GPIO_FUNC_I2C);
    gpio_set_function(EP0172_TOUCH_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(EP0172_TOUCH_SDA);
    gpio_pull_up(EP0172_TOUCH_SCL);

    // With INT held low through the reset release the controller comes up on
    // address 0x5D (holding it high would give 0x14).
    gpio_init(EP0172_TOUCH_INT);
    gpio_set_dir(EP0172_TOUCH_INT, GPIO_OUT);
    gpio_put(EP0172_TOUCH_INT, 0);
    gpio_init(EP0172_TOUCH_RST);
    gpio_set_dir(EP0172_TOUCH_RST, GPIO_OUT);
    gpio_put(EP0172_TOUCH_RST, 0);
    sleep_ms(10);
    gpio_put(EP0172_TOUCH_INT, 0);
    sleep_us(120);
    gpio_put(EP0172_TOUCH_RST, 1); // release reset, INT level latches the address
    sleep_ms(10);
    gpio_put(EP0172_TOUCH_INT, 0);
    sleep_ms(50);
    gpio_set_dir(EP0172_TOUCH_INT, GPIO_IN); // hand INT back to the controller
    sleep_ms(50);

    uint8_t pid[4];
    ep0172_touch_present = ep0172_i2c_read(0x8140, pid, sizeof(pid));
}

// The GT911 sets bit 7 of the status register only when a new sample is ready,
// so "no fresh sample" must not be read as "finger lifted". A two finger tap is
// used for Escape.
static uint8_t ep0172_touch_poll(void) {
    if (!ep0172_touch_present) return ep0172_touch_keys;

    uint8_t status;
    if (!ep0172_i2c_read(GT911_REG_STATUS, &status, 1)) {
        // a few failures in a row means the controller is not there (or the bus
        // is wedged); stop polling it rather than wasting time every tic
        if (++ep0172_touch_failures > 32) ep0172_touch_present = false;
        return ep0172_touch_keys;
    }
    ep0172_touch_failures = 0;
    if (!(status & 0x80)) return ep0172_touch_keys;

    uint8_t points = status & 0x0f;
    // consuming the sample is what lets the controller take the next one
    static const uint8_t clear[3] = {(uint8_t) (GT911_REG_STATUS >> 8), (uint8_t) GT911_REG_STATUS, 0};
    i2c_write_timeout_us(i2c0, EP0172_TOUCH_ADDR, clear, 3, false, EP0172_TOUCH_I2C_TIMEOUT_US);

    if (points == 0) ep0172_touch_keys = 0;
    else if (points == 1) ep0172_touch_keys = EP0172_KEY_ENTER;
    else ep0172_touch_keys = EP0172_KEY_ESCAPE;
    return ep0172_touch_keys;
}

static void ep0172_controls_poll(void) {
    if (!ep0172_buttons_inited) return;

    uint16_t x = ep0172_joy_read(EP0172_JOY_ADC_X);
    uint16_t y = ep0172_joy_read(EP0172_JOY_ADC_Y);

    int dx = (int) x - (int) ep0172_joy_rest_x;
    int dy = (int) y - (int) ep0172_joy_rest_y;
#if EP0172_JOY_SWAP_XY
    {
        int t = dx;
        dx = dy;
        dy = t;
    }
#endif
#if EP0172_JOY_INVERT_X
    dx = -dx;
#endif
#if EP0172_JOY_INVERT_Y
    dy = -dy;
#endif

#if EP0172_JOY_DEBUG
    {
        // print only on a direction change, so this does not slow the game down
        static int last_dir;
        int dir = (dy < -EP0172_JOY_DEADZONE ? 1 : 0) | (dy > EP0172_JOY_DEADZONE ? 2 : 0) |
                  (dx < -EP0172_JOY_DEADZONE ? 4 : 0) | (dx > EP0172_JOY_DEADZONE ? 8 : 0);
        if (dir != last_dir) {
            printf("joy x=%4u y=%4u rest %4u/%4u dir %s%s%s%s fire=%d use=%d\n",
                   x, y, ep0172_joy_rest_x, ep0172_joy_rest_y,
                   (dir & 1) ? "UP " : "", (dir & 2) ? "DOWN " : "",
                   (dir & 4) ? "LEFT " : "", (dir & 8) ? "RIGHT " : "",
                   !gpio_get(EP0172_FIRE_PIN), !gpio_get(EP0172_USE_PIN));
            last_dir = dir;
        }
    }
#endif

    uint8_t keys = ep0172_touch_poll();

#if PICODOOM_BT_GAMEPAD
    // A Bluetooth controller works alongside the onboard controls: the bits are
    // merged, so either can drive the game. Left stick moves and turns, A or the
    // right trigger fires, B opens doors, Start is the menu. The D-pad comes
    // through as the same up/down/left/right buttons.
    {
        bt_gamepad_state_t pad;
        bt_gamepad_get_state(&pad);

        // A controller waiting to be accepted or skipped: ask the player. Only
        // on the rising edge, and only once, so the message is not restarted
        // every tic.
#if PICODOOM_BT_PAIR_PROMPT
        static bool asked;
        bool waiting = bt_gamepad_waiting_for_accept();
        if (waiting && !asked) {
            asked = true;
            M_StartMessage("Controller found.\n\n"
                           "Press FIRE (K1) to pair,\n"
                           "USE (K2) to skip.", bt_pair_answer, true);
        } else if (!waiting) {
            asked = false;
        }
#endif

        if (pad.connected) {
            const int16_t dead = 8000; // of 32767
            if (pad.lx < -dead || (pad.buttons & BT_PAD_LEFT)) keys |= EP0172_KEY_LEFT;
            if (pad.lx > dead || (pad.buttons & BT_PAD_RIGHT)) keys |= EP0172_KEY_RIGHT;
            if (pad.ly < -dead || (pad.buttons & BT_PAD_UP)) keys |= EP0172_KEY_UP;
            if (pad.ly > dead || (pad.buttons & BT_PAD_DOWN)) keys |= EP0172_KEY_DOWN;
            if ((pad.buttons & BT_PAD_A) || pad.rt > 128) keys |= EP0172_KEY_FIRE;
            if (pad.buttons & BT_PAD_B) keys |= EP0172_KEY_USE;
            // This pad sends no HID report descriptor, so the library decodes
            // its reports as DualShock 4 ones and its face buttons arrive as the
            // shoulders. Accept those as fire and use too, so A and B work; on a
            // pad whose shoulders really are shoulders they simply fire as well.
            if (pad.buttons & (BT_PAD_L1 | BT_PAD_L2)) keys |= EP0172_KEY_FIRE;
            if (pad.buttons & (BT_PAD_R1 | BT_PAD_R2)) keys |= EP0172_KEY_USE;
            if (pad.buttons & BT_PAD_START) keys |= EP0172_KEY_ESCAPE;
        }
    }
#endif
    if (dy < -EP0172_JOY_DEADZONE) keys |= EP0172_KEY_UP;
    if (dy > EP0172_JOY_DEADZONE) keys |= EP0172_KEY_DOWN;
    if (dx < -EP0172_JOY_DEADZONE) keys |= EP0172_KEY_LEFT;
    if (dx > EP0172_JOY_DEADZONE) keys |= EP0172_KEY_RIGHT;
    if (!gpio_get(EP0172_FIRE_PIN)) keys |= EP0172_KEY_FIRE;
    if (!gpio_get(EP0172_USE_PIN)) keys |= EP0172_KEY_USE;
    // both buttons together also opens/closes the menu, and holding them for
    // about two seconds re-initialises the panel, which is the way back if it
    // glitched. At roughly 35 calls a second, 70 is two seconds.
    static int both_held;
    if ((keys & (EP0172_KEY_FIRE | EP0172_KEY_USE)) == (EP0172_KEY_FIRE | EP0172_KEY_USE)) {
        keys |= EP0172_KEY_ESCAPE;
        if (++both_held == 70) lcd_reinit();
    } else {
        both_held = 0;
    }

    uint8_t changed = keys ^ ep0172_prev_keys;
    if (!changed) return;
    ep0172_prev_keys = keys;

    for (uint i = 0; i < count_of(ep0172_keymap); i++) {
        if (changed & ep0172_keymap[i].bit) {
            if (keys & ep0172_keymap[i].bit)
                pico_key_down(ep0172_keymap[i].scancode, 0, 0);
            else
                pico_key_up(ep0172_keymap[i].scancode, 0, 0);
        }
    }

    for (uint b = 0; b < count_of(ep0172_buttons); b++) {
        ep0172_button_t *btn = &ep0172_buttons[b];
        if (!(changed & btn->bit)) continue;
        if (keys & btn->bit) {
            btn->count = ep0172_button_scancodes(btn->bit, btn->scancodes);
            for (uint j = 0; j < btn->count; j++) pico_key_down(btn->scancodes[j], 0, 0);
        } else {
            for (uint j = 0; j < btn->count; j++) pico_key_up(btn->scancodes[j], 0, 0);
            btn->count = 0;
        }
    }
}
#endif // PICODOOM_LCD

#if PICO_NO_HARDWARE
static void pico_quit(void) {
    exit(0);
}
#endif

#if PICODOOM_LCD && PICODOOM_BT_GAMEPAD && PICODOOM_BT_PAIR_PROMPT
// Doom's own message box: it pauses the game, draws the text over the view, and
// waits for an answer. M_StartMessage sets menuactive, and our key mapping sends
// y for K1 and n for K2 while a message needs input, so accept/skip needs no new
// input code.
static boolean bt_pair_answer(int answer) {
    printf("bt: pair %s\n", answer ? "accepted" : "skipped");
    if (answer) bt_gamepad_accept();
    else        bt_gamepad_reject();
    return true;
}
#endif

void I_InputInit(void) {
#if PICODOOM_LCD && PICODOOM_RGB_LED
    ep0172_led_init();
#endif
#if PICO_NO_HARDWARE
    platform_key_down = pico_key_down;
    platform_key_up = pico_key_up;
    platform_quit = pico_quit;
#elif PICODOOM_LCD
    ep0172_controls_init();
    ep0172_touch_init();
#elif USB_SUPPORT
    tusb_init();
    irq_set_priority(USBCTRL_IRQ, 0xc0);
#endif
}

#if PICODOOM_LCD && PICODOOM_BT_GAMEPAD
// Set once the wireless stack has been started, so the poll below is never
// called before bt_gamepad_init().
static bool bt_gamepad_started;

// How often the idle path may poll the wireless stack. 100 Hz is far more than
// the drain needs and costs about a hundredth of the CPU; without the limit the
// game visibly slowed down with a controller connected.
#ifndef PICODOOM_BT_POLL_US
#define PICODOOM_BT_POLL_US 10000
#endif

// The stack runs in poll mode, so it only makes progress when we call it. The
// game loop calls it about 35 times a second, which is enough to drain the
// chip's 4K host-bound buffer against a pad that sends a few KB a second, but
// the idle path below polls it as well so that the scan and the connection
// handshake are not starved while the game waits for the next tic. That is rate
// limited: every poll costs real SPI time, and polling from every I_Sleep was
// measurably slowing the game down.
void I_InputPollWireless(void) {
    if (!bt_gamepad_started) return;

    static uint32_t last_us;
    uint32_t now = time_us_32();
    if (now - last_us < PICODOOM_BT_POLL_US) return;
    last_us = now;

    bt_gamepad_poll();
}

// Starting the wireless stack is done from I_InitGraphics rather than here,
// for two reasons:
//  - it allocates its buffers with malloc, and it has to run after Z_Init so
//    that Doom's zone, the first allocation from the SDK heap, stays at the
//    bottom of RAM inside the window its 16-bit short pointers can reach;
//  - it has to run before the LCD is set up, because starting the chip
//    reconfigures the system clocks and the display has to pick up the
//    corrected ones.
void I_InputInitWireless(void) {
    static const bt_gamepad_config_t bt_cfg = {
            .auto_connect = true,
#if PICODOOM_BT_PAIR_PROMPT
            // Stop at the first controller found and ask the player. For several
            // boards powered at once in one room; the prompt pauses the game
            // until it is answered, so it is off by default and a single board
            // just connects. Pairing this pad takes two attempts (the first one
            // is refused while the pad is still finishing its own pairing), and
            // with the prompt off the retry happens by itself.
            .manual_accept = true,
#else
            .manual_accept = false,
#endif
            .address = NULL,
            .inquiry_seconds = 10,
            // Pair as soon as the link is up, before the HID channels are
            // opened. The GameSir Nova Lite insists on Secure Simple Pairing and
            // starts it itself; if that collides with L2CAP opening the HID
            // channels the channel setup times out (0x69), the pad drops the
            // link (0x08) and the CYW43 driver panics on the next read of its
            // host-bound buffer, which freezes the whole game. Asking for the
            // pairing ourselves first takes the collision out.
            .pair_on_connect = true,
            // Off: any printing from inside the wireless call chain costs time
            // in the game loop and pushes a stack that is already too small,
            // and with it on core 0's own console output comes out garbled.
            .verbose = false,
    };
    bool started = bt_gamepad_init(&bt_cfg);
    printf("bt: init %s\n", started ? "ok" : "failed");
    bt_gamepad_started = started;
    if (started) {
        // Starting the wireless chip reconfigures the system clocks, which
        // would undo the overclock and leave the console's baud rate wrong.
        // Put both back and reopen the console.
        set_sys_clock_khz(270000, true);
        clock_configure(clk_peri, 0,
                        CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLKSRC_PLL_SYS,
                        270000000, 135000000);
        stdio_init_all();
    }
}
#endif

void I_GetEvent() {
#if USB_SUPPORT
    tuh_task();
#endif
    return I_GetEventTimeout(50);
}

void I_GetEventTimeout(int key_timeout) {
#if PICODOOM_LCD && PICODOOM_BT_GAMEPAD
    // poll mode: the wireless stack only runs when we ask it to, so it can never
    // run while a save game is writing to flash
    bt_gamepad_poll();
#endif
#if PICODOOM_LCD
    ep0172_controls_poll();
#if PICODOOM_RGB_LED
    ep0172_led_update();
#endif
#endif
#if PICO_ON_DEVICE && !NO_USE_UART
    if (uart_is_readable(uart_default)) {
        char c = uart_getc(uart_default);
        if (c == 26 && uart_is_readable_within_us(uart_default, key_timeout)) {
            c = uart_getc(uart_default);
            static int modifiers = 0;
            switch (c) {
                case 0:
                    if (uart_is_readable_within_us(uart_default, key_timeout)) {
                        uint scancode = (uint8_t) uart_getc(uart_default);
                        if (scancode == SDL_SCANCODE_LSHIFT || scancode == SDL_SCANCODE_RSHIFT) {
                            modifiers |= WITH_SHIFT;
                        }
                        pico_key_down(scancode, 0, modifiers);
                    }
                    return;
                case 1:
                    if (uart_is_readable_within_us(uart_default, key_timeout)) {
                        uint scancode = (uint8_t) uart_getc(uart_default);
                        if (scancode == SDL_SCANCODE_LSHIFT || scancode == SDL_SCANCODE_RSHIFT) {
                            modifiers &= ~WITH_SHIFT;
                        }
                        pico_key_up(scancode, 0, modifiers);
                    }
                    return;
                case 2:
                case 3:
                case 5:
                    if (uart_is_readable_within_us(uart_default, key_timeout)) {
                        uint __unused scancode = (uint8_t) uart_getc(uart_default);
                    }
                    return;
                case 4:
                    if (uart_is_readable_within_us(uart_default, key_timeout)) {
                        uint __unused scancode = (uint8_t) uart_getc(uart_default);
                    }
                    if (uart_is_readable_within_us(uart_default, key_timeout)) {
                        uint __unused scancode = (uint8_t) uart_getc(uart_default);
                    }
                    return;
            }
        }
    }
#endif
}

#if USB_SUPPORT

#define MAX_REPORT  4
#define debug_printf(fmt,...) ((void)0)

// Each HID instance can has multiple reports
static struct
{
    uint8_t report_count;
    tuh_hid_report_info_t report_info[MAX_REPORT];
}hid_info[CFG_TUH_HID];

static void process_kbd_report(hid_keyboard_report_t const *report);
static void process_mouse_report(hid_mouse_report_t const * report);
static void process_generic_report(uint8_t dev_addr, uint8_t instance, uint8_t const* report, uint16_t len);

// Invoked when device with hid interface is mounted
// Report descriptor is also available for use. tuh_hid_parse_report_descriptor()
// can be used to parse common/simple enough descriptor.
// Note: if report descriptor length > CFG_TUH_ENUMERATION_BUFSIZE, it will be skipped
// therefore report_desc = NULL, desc_len = 0
void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t instance, uint8_t const* desc_report, uint16_t desc_len)
{
    debug_printf("HID device address = %d, instance = %d is mounted\r\n", dev_addr, instance);

    // Interface protocol (hid_interface_protocol_enum_t)
    const char* protocol_str[] = { "None", "Keyboard", "Mouse" };
    uint8_t const itf_protocol = tuh_hid_interface_protocol(dev_addr, instance);
    debug_printf("HID Interface Protocol = %s\r\n", protocol_str[itf_protocol]);
//    printf("%d USB: device %d connected, protocol %s\n", time_us_32() - t0 , dev_addr, protocol_str[itf_protocol]);

    // By default host stack will use activate boot protocol on supported interface.
    // Therefore for this simple example, we only need to parse generic report descriptor (with built-in parser)
    if ( itf_protocol == HID_ITF_PROTOCOL_NONE )
    {
        hid_info[instance].report_count = tuh_hid_parse_report_descriptor(hid_info[instance].report_info, MAX_REPORT, desc_report, desc_len);
        debug_printf("HID has %u reports \r\n", hid_info[instance].report_count);
    }

    // request to receive report
    // tuh_hid_report_received_cb() will be invoked when report is available
    if ( !tuh_hid_receive_report(dev_addr, instance) )
    {
        debug_printf("Error: cannot request to receive report\r\n");
    }
}

// Invoked when device with hid interface is un-mounted
void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t instance)
{
    debug_printf("HID device address = %d, instance = %d is unmounted\r\n", dev_addr, instance);
    printf("USB: device %d disconnected\n", dev_addr);
}

// Invoked when received report from device via interrupt endpoint
void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t instance, uint8_t const* report, uint16_t len)
{
    uint8_t const itf_protocol = tuh_hid_interface_protocol(dev_addr, instance);

    switch (itf_protocol)
    {
        case HID_ITF_PROTOCOL_KEYBOARD:
            TU_LOG2("HID receive boot keyboard report\r\n");
            process_kbd_report( (hid_keyboard_report_t const*) report );
            break;

#if !NO_USE_MOUSE
            case HID_ITF_PROTOCOL_MOUSE:
      TU_LOG2("HID receive boot mouse report\r\n");
      process_mouse_report( (hid_mouse_report_t const*) report );
    break;
#endif

        default:
            // Generic report requires matching ReportID and contents with previous parsed report info
            process_generic_report(dev_addr, instance, report, len);
            break;
    }

    // continue to request to receive report
    if ( !tuh_hid_receive_report(dev_addr, instance) )
    {
        debug_printf("Error: cannot request to receive report\r\n");
    }
}

//--------------------------------------------------------------------+
// Keyboard
//--------------------------------------------------------------------+

// look up new key in previous keys
static inline bool find_key_in_report(hid_keyboard_report_t const *report, uint8_t keycode)
{
    for(uint8_t i=0; i<6; i++)
    {
        if (report->keycode[i] == keycode)  return true;
    }

    return false;
}

static void check_mod(int mod, int prev_mod, int mask, int scancode) {
    if ((mod^prev_mod)&mask) {
        if (mod & mask)
            pico_key_down(scancode, 0, 0);
        else
            pico_key_up(scancode, 0, 0);
    }
}

static void process_kbd_report(hid_keyboard_report_t const *report)
{
    static hid_keyboard_report_t prev_report = { 0, 0, {0} }; // previous report to check key released

    //------------- example code ignore control (non-printable) key affects -------------//
    for(uint8_t i=0; i<6; i++)
    {
        if ( report->keycode[i] )
        {
            if ( find_key_in_report(&prev_report, report->keycode[i]) )
            {
                // exist in previous report means the current key is holding
            }else
            {
                // not existed in previous report means the current key is pressed
                bool const is_shift = report->modifier & (KEYBOARD_MODIFIER_LEFTSHIFT | KEYBOARD_MODIFIER_RIGHTSHIFT);
                pico_key_down(report->keycode[i], 0, is_shift ? WITH_SHIFT : 0);
            }
        }
        // Check for key depresses (i.e. was present in prev report but not here)
        if (prev_report.keycode[i]) {
            // If not present in the current report then depressed
            if (!find_key_in_report(report, prev_report.keycode[i]))
            {
                bool const is_shift = report->modifier & (KEYBOARD_MODIFIER_LEFTSHIFT | KEYBOARD_MODIFIER_RIGHTSHIFT);
                pico_key_up(prev_report.keycode[i], 0, is_shift ? WITH_SHIFT : 0);
            }
        }
    }
    // synthesize events for modifier keys
    static const uint8_t mods[] = {
            KEYBOARD_MODIFIER_LEFTCTRL, SDL_SCANCODE_LCTRL,
            KEYBOARD_MODIFIER_RIGHTCTRL, SDL_SCANCODE_RCTRL,
            KEYBOARD_MODIFIER_LEFTALT, SDL_SCANCODE_LALT,
            KEYBOARD_MODIFIER_RIGHTALT, SDL_SCANCODE_RALT,
            KEYBOARD_MODIFIER_LEFTSHIFT, SDL_SCANCODE_LSHIFT,
            KEYBOARD_MODIFIER_RIGHTSHIFT, SDL_SCANCODE_RSHIFT,
    };
    for(int i=0;i<count_of(mods); i+= 2) {
        check_mod(report->modifier, prev_report.modifier, mods[i], mods[i+1]);
    }
    prev_report = *report;
}

//--------------------------------------------------------------------+
// Mouse
//--------------------------------------------------------------------+

#if !NO_USE_MOUSE
static void process_mouse_report(hid_mouse_report_t const * report)
{
    static hid_mouse_report_t prev_report = { 0 };

    uint8_t button_changed_mask = report->buttons ^ prev_report.buttons;
    if ( button_changed_mask & report->buttons)
    {
        debug_printf(" %c%c%c ",
                     report->buttons & MOUSE_BUTTON_LEFT   ? 'L' : '-',
                     report->buttons & MOUSE_BUTTON_MIDDLE ? 'M' : '-',
                     report->buttons & MOUSE_BUTTON_RIGHT  ? 'R' : '-');
    }

//    cursor_movement(report->x, report->y, report->wheel);
}
#endif

//--------------------------------------------------------------------+
// Generic Report
//--------------------------------------------------------------------+
static void process_generic_report(uint8_t dev_addr, uint8_t instance, uint8_t const* report, uint16_t len)
{
    (void) dev_addr;

    uint8_t const rpt_count = hid_info[instance].report_count;
    tuh_hid_report_info_t* rpt_info_arr = hid_info[instance].report_info;
    tuh_hid_report_info_t* rpt_info = NULL;

    if ( rpt_count == 1 && rpt_info_arr[0].report_id == 0)
    {
        // Simple report without report ID as 1st byte
        rpt_info = &rpt_info_arr[0];
    }else
    {
        // Composite report, 1st byte is report ID, data starts from 2nd byte
        uint8_t const rpt_id = report[0];

        // Find report id in the arrray
        for(uint8_t i=0; i<rpt_count; i++)
        {
            if (rpt_id == rpt_info_arr[i].report_id )
            {
                rpt_info = &rpt_info_arr[i];
                break;
            }
        }

        report++;
        len--;
    }

    if (!rpt_info)
    {
        debug_printf("Couldn't find the report info for this report !\r\n");
        return;
    }

    // For complete list of Usage Page & Usage checkout src/class/hid/hid.h. For examples:
    // - Keyboard                     : Desktop, Keyboard
    // - Mouse                        : Desktop, Mouse
    // - Gamepad                      : Desktop, Gamepad
    // - Consumer Control (Media Key) : Consumer, Consumer Control
    // - System Control (Power key)   : Desktop, System Control
    // - Generic (vendor)             : 0xFFxx, xx
    if ( rpt_info->usage_page == HID_USAGE_PAGE_DESKTOP )
    {
        switch (rpt_info->usage)
        {
            case HID_USAGE_DESKTOP_KEYBOARD:
                TU_LOG1("HID receive keyboard report\r\n");
                // Assume keyboard follow boot report layout
                process_kbd_report( (hid_keyboard_report_t const*) report );
                break;

#if !NO_USE_MOUSE
                case HID_USAGE_DESKTOP_MOUSE:
        TU_LOG1("HID receive mouse report\r\n");
        // Assume mouse follow boot report layout
        process_mouse_report( (hid_mouse_report_t const*) report );
      break;
#endif

            default: break;
        }
    }
}

#endif