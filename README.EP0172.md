# Doom on the 52Pi EP-0172 (Pico 2 W)

This is [Graham Sanderson's RP2040/RP2350 Doom port][upstream] with an extra
build target for a [52Pi EP-0172 "Pico Breadboard Kit Plus"][wiki] fitted with a
Raspberry Pi Pico 2 W. The board has no VGA output, so the game is drawn on its
3.5" SPI panel instead.

[upstream]: https://github.com/kilograham/rp2040-doom
[wiki]: https://wiki.52pi.com/index.php?title=EP-0172

> **Status: work in progress.** The game runs on a real board: display
> orientation, colour order, buttons, joystick, touch, the frame pipeline and
> PC speaker sound on the buzzer have all been verified. There are still
> stability issues being investigated, and a final round of hardware testing
> (with photos of the board) is still to come. See [Bring-up](#bring-up) for
> what was measured.

## Hardware

| Part | Detail |
|---|---|
| MCU | Raspberry Pi Pico 2 W (RP2350, 520K SRAM, 4M flash) |
| Display | 480x320 ST7796S over SPI0, RGB565, backlight hard wired on |
| Touch | GT911 capacitive, I2C0 |
| Controls | analog joystick, two buttons |
| Sound | piezo buzzer on GP13 |

| Signal | GPIO |
|---|---|
| LCD CLK (SPI0 SCK) | GP2 |
| LCD DIN (SPI0 TX) | GP3 |
| LCD CS | GP5 |
| LCD DC | GP6 |
| LCD RST | GP7 |
| Touch SDA / SCL | GP8 / GP9 |
| Touch RST / INT | GP10 / GP11 |
| Fire button ("K1") | GP14 |
| Use button ("K2") | GP15 |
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

The **PicoGremlin** is a small SWD debug probe with a UART bridge, soldered to the
underside of the Pico 2 W, so it is part of this build's hardware rather than a
separate bench probe. It gives you the debugger and the serial console, but you do
not need it to build, flash or play - the UF2 over USB is the normal path, and this
section is only for when you are flashing over SWD or want the console.

Flashing over SWD uses OpenOCD **0.12.0+dev**, the version bundled with the Pico
SDK (`~/.pico-sdk/openocd/0.12.0+dev/`), and needs `-c "cmsis-dap quirk enable"`
for the PicoGremlin:

```sh
OCD=~/.pico-sdk/openocd/0.12.0+dev
$OCD/openocd -s $OCD/scripts -f interface/cmsis-dap.cfg -f target/rp2350.cfg \
  -c "adapter speed 1000" -c init -c "cmsis-dap quirk enable" \
  -c "program build-rp2350/src/doom_tiny_ep0172.elf verify" \
  -c "program doom1.whx 0x10100000 verify" -c "reset run" -c shutdown
```

End with `reset run`: tools that finish with `reset exit` leave the chip halted,
which looks like a frozen board and a silent console.


One step:

```sh
# hold BOOTSEL, plug in the Pico 2 W, then
picotool load -v -x build/src/doom_tiny_ep0172_full.uf2
```

Or two steps, if you prefer to keep the WAD separate:

```sh
picotool load -v -t bin doom1.whx -o 0x10100000
picotool load -v -x build/src/doom_tiny_ep0172.uf2
```

**The WAD is not optional.** Flashing only the firmware gives a black screen: the
game panics with `No WXD at 0x10100000` before it ever reaches the display setup.

The WAD address is `0x10100000` (1M in) rather than upstream's `0x10040000`,
because the LCD build is bigger and leaves room for the optional wireless stack.
The build runs `tools/check_flash_fit.sh` after linking and **fails** if the
firmware ever grows into that address.

## Controls

| Input | Action |
|---|---|
| Joystick up / down | walk forward / back |
| Joystick left / right | turn |
| Button K1 (GP14) | fire; in a menu it also selects (Enter) |
| Button K2 (GP15) | use / open door; in a menu it goes back (Backspace) |
| Tap the screen | Enter (menu select) |
| Two-finger tap | Escape (menu) |
| K1 + K2 together | Escape (menu) — fallback if touch is unavailable |

A USB keyboard is not supported in this build. A keyboard *can* be tunnelled
over the UART (GP0/GP1) using [sdl_event_forwarder][fwd], which is very useful
while bringing the board up.

[fwd]: https://github.com/kilograham/sdl_event_forwarder

## Configuration

Pass these to `cmake`:

| Option | Default | Meaning |
|---|---|---|
| `PICODOOM_LCD_SCALE` | `15` | `15` = 480x300 (fills the panel); `1` = centred 320x200 |
| `PICODOOM_LCD_MADCTL` | `0x28` | panel MADCTL byte |
| `PICODOOM_LCD_SPI_MHZ` | `68` | requested SPI clock; see the note below |
| `PICODOOM_LCD_TEST_PATTERN` | `0` | `1` draws colour bars for two seconds at boot |
| `PICODOOM_JOY_DEADZONE` | `800` | how far the stick must move before it registers |
| `PICODOOM_JOY_INVERT_X` / `_Y` | `1` / `1` | reverse an axis |
| `PICODOOM_JOY_SWAP_XY` | `0` | exchange the two axes (if the stick is cross-wired) |
| `PICODOOM_JOY_DEBUG` | `0` | print joystick/button changes on the serial console |
| `PICODOOM_SOUND` | `1` | `1` PC speaker effects on the buzzer, `2` sampled audio on GP22, `0` silent |
| `PICODOOM_MUSIC` | `0` | OPL music, only used when `PICODOOM_SOUND=2` |
| `PICODOOM_BT_GAMEPAD` | `0` | `1` builds in the Bluetooth gamepad input (see below) |
| `PICODOOM_BT_PAIR_PROMPT` | `0` | `1` asks before connecting to a controller found (pauses the game) |
| `PICO_BT_GAMEPAD_PATH` | `~/Work/pico/libs/pico-bt-gamepad` | where the Bluetooth library lives |
| `PICODOOM_LCD_HEARTBEAT` | `0` | `1` prints frame timings and the zone's free memory |
| `DOOM1_WAD` | `~/.local/share/chocolate-doom/doom1.wad` | where to read the PC speaker effects from |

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
  At `LCD_SCALE=15` each source line is drawn once and reused for the duplicated
  output rows, because the scanline renderers are stateful.
* `src/pico/i_input.c` polls the joystick, buttons and touch controller and
  synthesises the same key events the UART and USB keyboard paths produce.

The panel's address counter wraps inside its window, so the window is programmed
once and frames stream back to back with no per-frame command traffic.

### Memory: where the zone and the wireless stack live

Doom allocates everything from a single zone and stores 16-bit short pointers
into it, so the zone has to sit in the first 256K of RAM (`SHORTPTR_BASE +
0x40000`, ending at `0x20070000`). On its own the LCD build simply places the
zone at `__end__` and runs it up to that limit, with `malloc` redirected into it
by `USE_ZONE_FOR_MALLOC=1`, which is what upstream does.

The wireless stack cannot use the zone. The CYW43 driver allocates its firmware
download buffers with plain `malloc`, and those calls deadlocked inside
`Z_MallocNoUser` while the driver was brought up. The Bluetooth build therefore
gives `malloc` a real heap and keeps the zone as one allocation inside it:

| | with the wireless linked |
|---|---|
| `__end__` (end of `.bss`) | `0x2004CEB0` |
| heap | `__end__` .. `0x20080000` (209232 bytes) |
| zone | 142672 bytes from `0x2004CEB8`, ending at `0x2006FC08` |
| left above the zone for the wireless | 66552 bytes |

`PICO_HEAP_SIZE=0x30000` reserves that heap in the linker layout, and the zone
size is worked out at runtime as "everything below the short pointer window, less
1K", so the game keeps the largest zone its pointers allow. Two ordering rules
come with this:

* the zone has to be the first allocation, or it would not start at the bottom
  of RAM and could not be reached by the short pointers. That is why the
  wireless is started from `I_InitGraphics` (after `Z_Init`) rather than from
  `I_InputInit`;
* the panel has to be set up after the wireless chip has finished reconfiguring
  the system clocks, which `I_InitGraphics` also guarantees.

`Z_FreeMemory()` is printed alongside the frame timings when
`PICODOOM_LCD_HEARTBEAT=1`; that is how the headroom above was measured: 118360
bytes free during play, low water 116960. What costs the zone the 66K it does not
have on its own is the wireless's static pools, lwIP's in particular (about 42K,
because the library uses `pico_cyw43_arch_lwip_poll`).

### Bluetooth gamepad (parked)

**Status: parked, off by default.** The onboard joystick, K1/K2 and touch work,
and getting the pad usable was costing more than it was worth. `PICODOOM_BT_GAMEPAD=1`
brings it back; what is written below is where it got to, so it can be resumed.

Fixed along the way: the wireless stack allocating into Doom's zone (it now gets a
real heap), the CYW43 driver panicking when the chip flushes its buffer (patched in
the SDK, see below), pairing failing with `0x05` (fixed with `pair_on_connect`), and
the axis scaling that made only "down" register. The console garbling was core 0 and
core 1 interleaving characters in the unlocked stdio driver.

Still open, in the order they block each other:

1. **the HID interrupt channel times out with `0x69`** after authentication and
   encryption both succeed - the pad answers no SDP at all, so report protocol
   cannot find its HID service, and the boot-protocol experiment made the report
   decode wrongly enough to blank the screen via the K1+K2 chord;
2. **the buttons are unmapped**, because the pad sends no HID report descriptor
   and the library's DualShock 4 fallback does not match it. Needs one session with
   the library's button-change dump to read the real bits rather than guessing;
3. **nothing stores the pairing key**, so the pad must be paired again after every
   reboot. BTstack's link key database needs wiring to the SDK's flash bank;
4. core 0's stack is too small for the wireless call chain, and cannot grow: 1680
   of the 4096 bytes of scratch Y belong to the OPL music renderer's tables.

Original notes follow.


With `PICODOOM_BT_GAMEPAD=1` the board also accepts a Bluetooth controller,
alongside the onboard controls. The input layer maps the pad onto the same key
events as the joystick and buttons, so both work at the same time.

The stack runs in poll mode (`bt_gamepad_poll()`), so it only makes progress when
the game asks it to. It is polled from the event loop *and* from `I_Sleep`, which
is where the game waits for the next tic: that path runs hundreds of times a
second against the event loop's 35, and without it a controller's HID channel is
not serviced quickly enough and the pad drops the link. Polling from `I_Sleep` is
safe because it is never called from the event path, so the two cannot nest, and
a save game writing to flash cannot be interrupted by it either.

When a controller is found it is connected straight away. There is also an
optional prompt (`PICODOOM_BT_PAIR_PROMPT=1`) that asks first, for several boards
powered at once in one room: it uses Doom's own message box, which pauses the
game, draws the text and takes `y`/`n` from the buttons (the input mapping already
sends those while a message needs input). It names them - **FIRE (K1)** pairs,
**USE (K2)** skips - and skipping adds the pad to the library's rejected list, so
it is not offered again. It is off by default because pausing the game until it is
answered is a poor trade for a single board, and because the first connection
attempt is often refused while the pad finishes pairing itself: with the prompt
off the retry happens by itself, a few seconds later.

Tested with a **GameSir Nova Lite**. It has no HID report descriptor, so the
library falls back to the DualShock 4 report layout, and it insists on Secure
Simple Pairing: `pair_on_connect = true` is set so that the pairing happens before
the HID channels are opened, which is what stops the channel setup from timing out
(`0x69`). It takes two attempts the first time - the pad drops the first link
while its own pairing finishes - and one afterwards.

The WAD sits at `0x10100000` because the wireless firmware and BTstack make the
firmware about 350K bigger; `check_flash_fit.sh` fails the build if it ever grows
into the WAD.

#### One patch to the SDK

`tools/pico-sdk-cybt-shared-bus.patch` is applied to `pico-sdk`. Without it the
machine stops dead the first time a controller pairs: the CYW43 Bluetooth driver
keeps a function-static `available` (what it still expects to be in the chip's
4 KB host-bound buffer) which is *never* reset, so when the chip empties that
buffer on its own - which dropping the link and turning encryption on both do -
the next read finds less than expected and calls `panic("cyw43 buffer overflow")`.
`panic()` goes to `_exit`, so the screen freezes and the pad disconnects. The
patch resyncs to the count instead of panicking; the packet is already lost
either way, and `available` is recalculated at the end of every read.

### Sound

There are three sound modes, chosen with `PICODOOM_SOUND`:

| `PICODOOM_SOUND` | What it does | Needs |
|---|---|---|
| `1` (default) | **Doom's PC speaker effects on the GP13 buzzer.** One tone at a time, exactly the kind of sound a beeper was made for. No music | nothing |
| `2` | Sampled audio (effects, and music if `PICODOOM_MUSIC=1`) through a PWM output | the RC filter below and a real speaker |
| `0` | Silent | nothing |

**Why not sampled audio on the buzzer?** A small passive piezo is loud only near
its resonance, usually 2-4kHz, and almost deaf below about 800Hz. Doom's sampled
sounds and all of its music have most of their energy below that, so what comes
out is the transients and hiss: a squeak. Filtering cannot add back the low
frequencies the buzzer cannot produce. The PC speaker effects were written for
exactly this kind of output, so they sound right on it.

#### Mode 1: PC speaker effects

The 1993 DOS Doom shipped a second set of effects for machines with only a PC
speaker. Each is a list of tone numbers, one per 1/140 second, where 0 is
silence. They live in the WAD as `DP<name>` lumps next to the sampled
`DS<name>` ones.

The WAD that is flashed to the board (`doom1.whx`) has them stripped out by
`whd_gen`, so they are read from the original shareware `DOOM1.WAD` **at build
time** and compiled into the firmware as a small table (about 2.4KB of tones).

- Get the shareware WAD (freely redistributable) and put it at
  `~/.local/share/chocolate-doom/doom1.wad`, or point the build at it with
  `-DDOOM1_WAD=<path>`.
- `tools/extract_pcspeaker.py` reads it and writes `pcspeaker_sfx.h` into the
  build directory. The build prints what it found, for example:
  `49 PC speaker effects, 2433 tone bytes`.
- If the WAD is missing the build still works and prints a warning, but the
  buzzer stays silent.
- Tone numbers index the same PIT divisor table the DOS code used, and a 140Hz
  timer interrupt steps to the next tone. Everything the interrupt touches is in
  RAM, so a sound cannot fault while a save game is writing to flash.
- One effect plays at a time and a new one replaces it, as on DOS.
- The effects volume in Options changes the PWM duty, so it is not just on or
  off.

Only the tone table is generated; nothing extra is flashed to the board, and
`doom1.whx` is unchanged.

#### Mode 2: sampled audio through an RC filter

For a real speaker, the PWM output goes on **GP22** (PWM slice 3, deliberately
different from the buzzer's slice 6 so the two cannot interfere). Build the
filter:

```
GP22 ─ 1k ─┬─ 10k ─┬─ 1µF ─┬─ 10k ─┬──► line in (tip)
         10nF     1nF     10k    4.7k
           │       │    (to GND)  │
          GND     GND             GND
```

- Two RC stages, each cutting off at about 16kHz, remove the 264kHz PWM carrier.
- The 1µF capacitor blocks the DC (the signal sits at half of 3.3V).
- The 10k/4.7k divider brings it down to roughly line level. Drop the divider and
  turn the speaker down instead if you prefer.
- `PICODOOM_MUSIC=1` also plays the OPL music, which costs real processing time;
  watch the frame rate.

The mixer is unchanged. The output downmixes to mono, converts each sample to a
10-bit PWM duty value and writes them into a ring buffer. One DMA channel
streams the ring into the PWM slice's compare register, paced by DMA timer 0 at
49.7kHz, and the read address wraps inside the ring so the stream never stops.

### A hardware quirk: the buzzer disturbs the panel

On hardware the display was seen going inverted and then black after a while.
The heartbeats showed our side still running perfectly (24 fps, 15us per line
handler, clocks correct, no faults), so the panel itself was being reset: a
reset leaves it with inversion off (inverted colours) and asleep (black).

It only happened **once sound was enabled**, and only while the buzzer was
actually driven. Driving the buzzer couples into the panel's control lines, and
a glitch on RST resets it. **Internal pull-ups on RST, DC and CS fix it** (see
`lcd_init`): they add resistance to a glitch in the dangerous direction, a low
pulse, and the display now runs with sound on.

If it ever comes back, the next things to try are driving the buzzer's pin at
2mA instead of 4mA (slower edges, less current) or a 100nF capacitor from the
panel's 3.3V to GND and from GP7 to GND, at the panel end.

Re-sending the panel's registers at every frame start sounds like a good way to
make this self-healing, but it does not work on this panel: it left the screen
white and garbled. That is why `LCD_PANEL_REARM` defaults to off, as does
`LCD_DRIVE_12MA` (12mA edges upset the panel at 67.5MHz).

### Three things that are easy to get wrong

1. **`pico_scanvideo_dpi` must not be linked into the LCD build.** It defines the
   `DMA_IRQ_0` handler symbol (`isr_dma_0`), and on RP2350 `DMA_IRQ_0` is IRQ 10,
   which the LCD build needs for its own pixel DMA. Linking both makes
   `irq_set_exclusive_handler(DMA_IRQ_0, ...)` fail its assertion and core 1
   never gets past the first line. This is why `add_doom_tiny` links scanvideo
   only into the VGA targets.
2. **`clk_peri` is parked on the 48MHz USB clock** whenever the system PLL is
   reconfigured (`PICO_CLOCK_ADJUST_PERI_CLOCK_WITH_SYS_CLOCK` defaults to 0),
   which would hold the SPI at 24MHz. `i_main.c` puts it back on PLL_SYS / 2 =
   135MHz for the LCD build.
3. **The SPI prescaler must be even**, and the SDK also uses the post-divider, so
   from 135MHz the only useful rates are 67.5, 33.75 and 22.5MHz. Requesting
   "67" gives 33.75MHz; the default asks for 68 to land on 67.5MHz.

## Bring-up

1. **Serial console.** UART0 (GP0/GP1) at 115200 baud. At boot it prints
   `lcd: SPI0 requested ... got ...` — the second number is what the SPI block
   actually granted.
2. **Nothing on screen.** Check that the WAD is present (see *Flash*), then the
   SPI clock, then lower it (`-DPICODOOM_LCD_SPI_MHZ=34`).
3. **Image mirrored, rotated or the wrong way up.** Use
   `tools/ep0172_lcd_probe`: it cycles every landscape MADCTL value with a
   pattern of N white squares plus four coloured quadrants, so the correct value
   can be identified by eye in one flash. It also reports joystick and button
   activity over the serial console.
4. **Red and blue swapped.** Clear the BGR bit (0x08) in the MADCTL value.
5. **Colours inverted (red looks cyan, white looks black).** The panel needs the
   `0x21` (INVON) command; `lcd_init()` sends it. Without it this panel comes up
   as a photographic negative.
6. **Joystick backwards or too twitchy.** See `PICODOOM_JOY_INVERT_X/_Y`,
   `PICODOOM_JOY_SWAP_XY` and `PICODOOM_JOY_DEADZONE` above, and use
   `PICODOOM_JOY_DEBUG=1` to see the raw values.

### Measured on hardware

* SPI runs at 67.5MHz. At `LCD_SCALE=15` a frame is 480x300x2 = 288000 bytes,
  about 34ms of SPI time, which is close to the engine's own frame time.
* The joystick rests at about 1863/1816 rather than mid-scale, and swings roughly
  10..3700 on X and 10..4093 on Y, so the centre is measured at startup rather
  than assumed to be 2048.
* Both joystick axes are reversed relative to the board's silkscreen.

## Known limitations

* No music in PC speaker mode. The buzzer plays one tone at a time, so effects
  and music cannot sound together. A single-note beeper arrangement of the music
  would be possible later.
* Sound effects in PC speaker mode are monophonic, as they were on DOS.
* No tearing control. The panel's sync/tearing pin is not wired, so a frame may
  be torn when the push rate and the game's frame rate differ.
* Touch only reports taps; there is no pointer, so the menu is driven with the
  joystick. A two-finger tap is reported by the controller but was not reliable
  in testing, hence the button chord.
* Saving to flash is not implemented upstream either (`picoflash_sector_program`
  is never called), so the save-game path is untested.
* 3:2 scaling is nearest-neighbour, so the image is slightly uneven horizontally.
* Bluetooth buttons are not mapped for the GameSir Nova Lite yet. It sends no
  HID report descriptor, so the library decodes its reports as DualShock 4 ones,
  and the face buttons land in the byte that layout uses for the shoulders: A and
  B arrive as `L1` and `R1`, which the game does not use, so the face buttons do
  nothing. The left stick, D-pad and triggers should work. Fixing it needs one
  session pressing each button while the verbose log records which bit it sets.
* Bluetooth pairing takes two attempts the first time, as described above. The
  first link is dropped while the pad finishes its own pairing; with the prompt
  off the library retries by itself, so it just takes a few seconds.

## Next steps

1. Track down the remaining stability issues, then a final hardware test and
   photos of the board for this README.
2. Use touch coordinates for weapon selection once the axis mapping is
   calibrated against the chosen MADCTL value.
3. Consider transferring more than one scanline per DMA to cut per-line overhead.
4. Bluetooth: retest with a controller, and check the pad's buttons against the
   verbose dump (the library guesses the usual button order; the dump prints the
   usage of every field in the first few reports, which is what it is for). The
   library links `pico_cyw43_arch_lwip_poll`, so its lwIP pools cost the zone
   about 42K; the non-lwIP poll variant would give that back, at the price of
   adding lwIP again when Wi-Fi multiplayer needs it.
5. Wi-Fi multiplayer: soft-AP rooms, started only when Host or Join is chosen,
   with a UDP transport in place of `piconet.c`'s I2C one.

## Credits and license

* **[rp2040-doom](https://github.com/kilograham/rp2040-doom)** by Graham
  Sanderson (kilograham): the RP2040/RP2350 port this builds on, including the
  WAD compression, the renderer and everything that makes Doom fit on a Pico.
  The [blog post](https://kilograham.github.io/rp2040-doom/) explains how.
* **[Chocolate Doom](https://github.com/chocolate-doom/chocolate-doom)** by Simon
  Howard and contributors, which rp2040-doom is derived from; see
  [AUTHORS](AUTHORS).
* **Doom** by id Software, whose source release made all of this possible.
* The shareware `DOOM1.WAD` is © id Software and freely redistributable in its
  unmodified form.

The EP-0172 additions are released under the same license as the rest of the
project, the GNU GPL v2; see [COPYING.md](COPYING.md).
