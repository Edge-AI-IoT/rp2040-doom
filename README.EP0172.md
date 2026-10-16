# Doom on the 52Pi EP-0172 (Pico 2 W)

This is the stock RP2040/RP2350 Doom port with an extra build target that drives
the 3.5" SPI panel on a [52Pi EP-0172 "Pico Breadboard Kit Plus"][wiki] fitted
with a Raspberry Pi Pico 2 W, instead of VGA.

[wiki]: https://wiki.52pi.com/index.php?title=EP-0172

> **Status: builds cleanly, not yet tested on hardware.** The display init
> sequence and the touch controller reset sequence are taken from working
> EP-0172 test firmware, but the video integration and the control mapping below
> have only been verified by inspection. See [Bring-up](#bring-up).

## Hardware

| Part | Detail |
|---|---|
| MCU | Raspberry Pi Pico 2 W (RP2350, 520K SRAM, 4M flash) |
| Display | 480x320 ST7796S over SPI0, RGB565, backlight hard wired on |
| Touch | GT911 capacitive, I2C0 |
| Controls | analog joystick, two buttons |
| Sound | piezo buzzer on GP13 (not used yet) |

| Signal | GPIO |
|---|---|
| LCD CLK (SPI0 SCK) | GP2 |
| LCD DIN (SPI0 TX) | GP3 |
| LCD CS | GP5 |
| LCD DC | GP6 |
| LCD RST | GP7 |
| Touch SDA / SCL | GP8 / GP9 |
| Touch RST / INT | GP10 / GP11 |
| Button 1 (fire) | GP15 |
| Button 2 (use) | GP14 |
| Joystick X / Y | ADC0 (GP26) / ADC1 (GP27) |
| Buzzer | GP13 |

## Build

Requires `pico-sdk`, `pico-extras` and an Arm toolchain:

```sh
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=MinSizeRel \
      -DPICO_BOARD=pico2_w \
      -DPICO_SDK_PATH=/path/to/pico-sdk \
      -DPICO_EXTRAS_PATH=/path/to/pico-extras ..
make doom_tiny_ep0172_flash_uf2 -j$(nproc)
```

`doom_tiny_ep0172_flash_uf2` produces `src/doom_tiny_ep0172_full.uf2`, which is
the firmware **and** the compressed shareware WAD in one file.

If you only want the firmware, `make doom_tiny_ep0172` produces
`src/doom_tiny_ep0172.uf2`.

## Flash

One step:

```sh
# hold BOOTSEL, plug in the Pico 2 W, then
picotool load -v -x build/src/doom_tiny_ep0172_full.uf2
```

Or two steps, if you prefer to keep the WAD separate:

```sh
picotool load -v -t bin doom1.whx -o 0x10040000
picotool load -v -x build/src/doom_tiny_ep0172.uf2
```

The WAD address is fixed at `0x10040000`; the firmware itself ends well before
it. Do not use the `vgaboard` UF2s from the upstream releases, and do not use a
`PICO_BOARD` other than `pico2_w` (or `pico2`, if you drop the wireless).

## Controls

| Input | Action |
|---|---|
| Joystick up / down | walk forward / back |
| Joystick left / right | turn |
| Button 1 | fire |
| Button 2 | use / open door |
| Tap the screen | Enter (menu select) |
| Two-finger tap | Escape (menu) |
| Button 1 + Button 2 together | Escape (menu) — fallback if touch is unavailable |

The board has no keyboard, so Escape and Enter are mapped onto the touch panel.
If touch does not work, the button chord still opens the menu; joystick up/down
then navigates and left/right changes settings, but you will not be able to
confirm a selection until touch is working.

A USB keyboard is not supported in this build. A keyboard *can* be tunnelled
over the UART (GP0/GP1) using [sdl_event_forwarder][fwd], which is very useful
while bringing the board up.

[fwd]: https://github.com/kilograham/sdl_event_forwarder

## Configuration

Pass these to `cmake`:

| Option | Default | Meaning |
|---|---|---|
| `PICODOOM_LCD_SCALE` | `1` | `1` = centred 320x200; `15` = upscaled to 480x300 |
| `PICODOOM_LCD_MADCTL` | `0x68` | panel MADCTL byte, for fixing mirroring/rotation |
| `PICODOOM_LCD_SPI_MHZ` | `62` | requested SPI clock; the granted rate is printed at boot |
| `PICODOOM_LCD_TEST_PATTERN` | `0` | `1` draws colour bars for two seconds before Doom starts |

## Bring-up

1. **Serial console.** The build leaves UART0 (GP0/GP1) at 115200 baud. On boot
   it prints the SPI clock it was actually granted:
   `lcd: SPI0 requested 62000000 Hz, got ...`.
2. **Nothing on screen.** Check the SPI clock first, then lower it
   (`-DPICODOOM_LCD_SPI_MHZ=40`). Also confirm the EP-0172 jumper/0R links for
   the display are fitted.
3. **Image mirrored, rotated or the wrong way up.** Try the other landscape
   MADCTL values: `0x28`, `0x68`, `0xA8`, `0xE8`.
4. **Red and blue swapped.** Clear the BGR bit: subtract `0x08` from the MADCTL
   value above.
5. **Frame rate.** The game renders 320x200 and pushes 200 lines per frame over
   SPI. At a 62MHz clock the pixels alone take about 17ms per frame, so the
   display is not the limit at 1x; at `PICODOOM_LCD_SCALE=15` it costs about
   2.25x that and is the limit. Compare the two.
6. **Joystick or buttons behave backwards.** The joystick centre is assumed to
   be 2048 with a dead zone of 384, "up" is assumed to lower the ADC reading,
   and the buttons are assumed to pull their pins low. All three are easy to
   flip in `ep0172_controls_poll()` in `src/pico/i_input.c`.
7. **Touch does nothing.** The GT911 is reset to address `0x5D` by holding INT
   low through the reset release; if it does not answer, the button chord still
   opens the menu.

## How it works

The engine is unchanged: it still renders into an 8-bit 320x200 double buffer
and core 1 still converts each scanline to RGB565 through the palette. Only the
output stage differs from the VGA build:

* `src/pico/lcd_st7796.c` resets and configures the panel, then streams RGB565
  pixels from a buffer with a 16-bit SPI DMA transfer.
* `src/pico/i_video.c` gains a `PICODOOM_LCD` path. Each scanline is rendered
  into one of two line buffers and pushed with DMA; the completion of that
  transfer raises an interrupt which renders and starts the next line. This
  replaces scanvideo's per-scanline interrupt, so the core-to-core frame
  handshake, the status bar, menus, screen melt and text mode all keep working.
* `src/pico/i_input.c` polls the joystick, buttons and touch controller and
  synthesises the same key events the UART and USB keyboard paths produce.

The panel's address counter wraps inside its window, so the window is programmed
once and frames stream back to back with no per-frame command traffic.

## Known limitations

* No sound. The buzzer is on GP13 and the I2S audio path (which would claim
  GP26/GP27, the joystick pins) is disabled in this build.
* No tearing control. The panel's sync/tearing pin is not wired, so a frame
  being pushed may be torn if the game's frame rate and the push rate differ.
* Touch only reports taps; there is no pointer, so the menu is driven with the
  joystick.
* Saving to flash is not implemented upstream either (`picoflash_sector_program`
  is never called), so the save-game path is untested.

## Next steps

1. Verify the panel and controls on hardware; adjust MADCTL and the SPI clock.
2. Measure the real frame rate at 1x and 1.5x and pick a default.
3. Add sound through the GP13 buzzer (`pico_audio_pwm` in pico-extras).
4. Use touch coordinates for weapon selection once the axis mapping is
   calibrated against the chosen MADCTL value.
