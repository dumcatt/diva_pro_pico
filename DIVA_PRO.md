# Diva Pico firmware on a ZhouSensor DIVA Pro

This fork of [whowechina/diva_pico](https://github.com/whowechina/diva_pico) runs on a Raspberry Pi Pico that **replaces the DIVA Pro's main board**. The DIVA Pro's own button (IO) board, slider board and LEDs stay as they are. You get everything diva_pico has:
- Switch, Steam, Arcade and PS4 modes.
- The slider sent the way the official HORI controller sends it.
- The serial command line and lighting effects.

> **Status:** buttons, slider, dedicated buttons and analog IR face buttons are confirmed working on hardware. The lighting options (`glow`, `smooth`, `fade`) build cleanly against Pico SDK 2.2.0 but are still being tested.

Licence: diva_pico is CC BY-NC 4.0 (repo root) and GPLv3 (`firmware/`). Personal use only; don't sell it.

## Wiring

The pin names on the DIVA Pro side are the stock STM32 pins at each connector, as traced from the main board.

| DIVA Pro connector pin | Stock STM32 pin | Pico pin | Pico GPIO |
| --- | --- | --- | --- |
| Connector C: TX (board → sub-board) | PA2 | 1 | **GP0** (UART0 TX) |
| Connector C: RX (sub-board → board) | PA3 | 2 | **GP1** (UART0 RX) |
| Connector B: TX | PB10 | 6 | **GP4** (UART1 TX) |
| Connector B: RX | PB11 | 7 | **GP5** (UART1 RX) |
| Slider LED connector: data | PA1 | 4 | **GP2** |
| Button LED connector: data | PB7 | 5 | **GP3** |
| All connectors: 5 V | 5 V | 40 | **VBUS** |
| All connectors: GND | GND | 3/8/13/… | **GND** |
| Main-board TEST/SERVICE/COIN buttons (optional) | PB4/PB5/PB6 | 9/10/11 | GP6/GP7/GP8 (to GND when pressed) |
<img width="512" alt="image" src="https://github.com/user-attachments/assets/81c1caa3-6123-43c6-b9d4-2efe5b4f4b13" />

- **Connector B or C, either way round.** At boot the firmware works out which port has the IO board and which has the slider: the port that answers the slider's read command is the slider. The stock firmware and your connector labels disagree about which board sits on which connector, and with auto-detection it doesn't matter.

All pins can be changed in the `BOARD_DIVA_PRO` section of `firmware/src/board_defs.h`.

## Flashing

1. Hold **BOOTSEL** on the Pico and plug it in. A drive called `RPI-RP2` appears.
2. Copy `firmware/diva_pro.uf2` onto it.

For later updates, hold **PLUS + MINUS** while plugging in, or type `update` in the command line. Either way the Pico goes back to the `RPI-RP2` drive without opening the case.

## Modes (diva_pico boot combos)

Hold one of these while plugging in. The mode is saved.

| Hold | Mode |
| --- | --- |
| Triangle | Switch |
| Square | Steam |
| Cross | Arcade |
| Circle | PS4 |
| Cross + Circle | PS4 arcade |

The DIVA Pro's dedicated buttons are passed straight through in every mode: D-pad, L/R/ZL/ZR, −/+, Home, Capture and the stick clicks. diva_pico's L1 "shift" combinations aren't needed on this hardware.

## Command line

The Pico also shows up as a USB serial port. Connect with any terminal, for example the Chrome web serial terminal linked in diva_pico's README, and type `?` for help. Useful commands:

| Command | Purpose |
| --- | --- |
| `zios` | DIVA Pro status: which port is which, link counters, raw button bits, all 32 pad values (`*` = touched) |
| `zios reverse on\|off` | flip the slider direction |
| `zios settle <ms>` | slider measurement wait (stock 12) |
| `zios monitor on\|off` | print every button-byte change and any unusual IO-board frame. With analog mode on, also prints live IR values about 10 times a second |
| `zios analog on\|off` | **IR analog face buttons**, saved (see below) |
| `zios glow on\|off` | **analog slider glow** (on by default): while the slider is touched, each pad's LED blends from the dim rainbow toward white as its reading rises, and any pad past the touch threshold (one that registers as touched) is solid white. The glow fades in when a touch starts and out shortly after the last pad is released, and the idle slider shows the plain rainbow. `off` restores diva_pico's plain white-on-touch |
| `zios fade on\|off` | face-button LEDs fade with IR press depth (default on). `off` gives plain idle/pressed colours |
| `zios brook auto\|on\|off` | send slides to the Brook PS4 board as button presses, as stock does (see below). `auto` (default) only does it while the Pico has no USB host |
| `zios brook swap on\|off` | swap left and right slides for the Brook |
| `zios smooth <0..9>` | glow smoothing against flicker (default 4). Each step adds about 12 ms to the fade-down and 4 ms to the fade-up; 0 turns smoothing off. Tiny readings from resting pads are ignored |
| `zios glow auto` / `zios glow <4..255>` | reading that counts as full brightness. `auto` (default) uses each pad's strongest recent reading, never below 3× the touch threshold. A number fixes it for all pads; `zios` shows the per-pad peaks to help choose one |

## PS4 through the built-in Brook board

The DIVA Pro has a Brook PS4 fighting board mounted on its IO board. With the console plugged into the Brook, the Brook handles the PS4 itself, so no PS4 key file is needed. The IO board presses the Brook's buttons for you, which is why every button works there with the Pico too.

The Brook can't take slider positions, so stock turns slides into button presses on the Brook: it sets bits in the IO board's poll outputs, and the IO board holds the matching Brook button. The Pico does the same:

| Slide | Poll output bits |
| --- | --- |
| Left, one finger | `o0` bit 4 |
| Left, two fingers | `o0` bits 4 and 5 |
| Right, one finger | `o0` bit 7 |
| Right, two fingers | `o0` bit 7 and `o1` bit 0 |

- **Auto mode (default):** slides are only forwarded while the Pico isn't connected to a USB host. The IO board also echoes these presses back to the Pico, so forwarding them while the Pico itself is the controller would add stray presses.
- **If slides come out reversed** on the Brook, run `zios brook swap on`.
- **Checking it:** `zios` shows a "Brook slides" line with the current slide directions and output bytes.

## Analog infrared face buttons

The four main buttons are IR sensors. Left alone, the IO board turns them into on/off presses using its own fixed threshold. This firmware instead keeps the board in its stock calibration mode, which streams the raw IR value of each button. The Pico then does the thresholding with diva_pico's hall-key settings.

- **Analog mode is on by default.** Settings saved by an older build are switched on once, automatically.
- **`zios analog off`** goes back to the board's own thresholds.
- **The R3 lamp stays off.** Stock lights it in calibration mode, which makes R3 read as held. If the board won't stream IR values without the lamp, the firmware falls back to stock's behaviour, and `zios` then shows "R3 lamp workaround ON (R3 unusable)".
- **The face-button LEDs follow the press depth:** each fades from grey toward its button colour as you push down, and shows the full colour once the press registers.

The hall-key commands:

| Command | Purpose |
| --- | --- |
| `calibrate` | measures rest and fully-pressed values for all four buttons (keep off, then press each one fully within 10 s) |
| `trigger <all\|1-4> <ON> <OFF>` | actuation and release depth, 1–36. Lower ON = shallower press. Keys 1–4 are Triangle, Square, Cross, Circle |
| `display` | shows calibration and trigger points under `[Hall Button]` |

- **Default** trigger: ON 8 (about 22% of travel), close to where the IO board triggers by itself. Calibration defaults to rest 195 and pressed 35, as measured on hardware.
- **Fallback:** if the live IR stream stops for more than 50 ms, the face buttons fall back to the IO board's own digital presses automatically.
- **`zios analog off`** returns to the board's thresholds. It sends the stock menu-exit command `F0`, which may also save state on the IO board.
- **`zios`** shows the live frame rate (`frames/s`). If it's well below a few hundred, analog mode adds input lag, and the board's own thresholds are the better choice for play.
| `sense` | slider sensitivity, global and per pad. Default matches stock (touch above 13, release below 3); higher = more sensitive |
| `debounce` | number of slider scans before a touch or release counts |
| `level` | LED brightness |
| `keymap` | switch mode without a boot combo |
| `display`, `raw`, `stat`, `save`, `factory` | as in diva_pico |

The `filter` command belongs to diva_pico's own sensor hardware and does nothing here.

## First power-up checklist

1. Run `zios`. Both boards should show **online** and their counters should rise. The "Ports" line says how detection went.
2. Press each button and run `zios` again. The raw bits should match the table in `PROTOCOLS.md` §3.4. The face-button names are inferred, so check them.
3. Slide a finger left to right and run `zios` again. The pads should light up as `*` in order. In Mega39's, if slides register backwards, run `zios reverse on`.
4. Check that the LEDs light: a rainbow on the slider, and the colours on the four buttons.

## Building

These are the tools used for this build:
- Arm GNU Toolchain 14.2
- CMake
- Ninja
- Pico SDK **2.2.0**, with the `tinyusb` and `mbedtls` submodules
- prebuilt `pioasm` and `picotool` from [pico-sdk-tools v2.2.0-4](https://github.com/raspberrypi/pico-sdk-tools/releases)

```powershell
cd firmware
$env:PICO_SDK_PATH = "C:\Users\papha\pico-sdk"
cmake -G Ninja -B build -DPICO_BOARD=pico -Dpioasm_DIR=C:/Users/papha/pico-tools/pico-sdk-tools-2.2.0-x64-win/pioasm -Dpicotool_DIR=C:/Users/papha/pico-tools/picotool-2.2.0-a4-x64-win/picotool
cmake --build build
```

The output is `firmware/diva_pro.uf2`. Add `-DBUILD_DIVA_PICO=ON` to build the original diva_pico target as well.

## What changed from diva_pico

| File | Change |
| --- | --- |
| `links.c` (new) | interrupt-driven UART0/UART1 at 921600 |
| `zios.c` (new) | port auto-detection, IO-board framed protocol, slider protocol, `zios` command |
| `button_zios.c` (new) | replaces `button.c`: face buttons as B1–B4, dedicated buttons passed through |
| `slider_zios.c` (new) | replaces `slider.c`: 32 zones, thresholds from `sense` |
| `hebtn_ir.c` (new) | diva_pico's hall-key API driven by the IR analog values |
| `board_defs.h` | `BOARD_DIVA_PRO` pin map |
| `rgb.c` | two LED chains, no start LED, current limiter |
| `hid.c` | dedicated buttons added to the report |
| `main.c` | PLUS+MINUS update combo, banner, `zios` command |
| `config.h`, `config.c` | `zios` settings |
| `commands.c` | loop bound fix for GCC 14 |
| `CMakeLists.txt` | `diva_pro` target; portable `touch`/`copy` steps |
