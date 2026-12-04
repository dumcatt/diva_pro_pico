# DIVA Pro main board: interfaces and protocols

This is a reference for replacing the ZhouSensor DIVA Pro main board (STM32F103, "ZIOS") with another microcontroller such as a Raspberry Pi Pico. Everything here comes from disassembling stock firmware V1.02, not from measuring a board.

Confidence markers used below:
- **[code]**: read directly from the firmware's code or data.
- **[inferred]**: a reasoned guess. Verify it on hardware before relying on it.
- **[unknown]**: not determined.

A working C implementation of everything below is in `cfw/src/`: `ioboard.c`, `slider.c`, `leds.c` and `hid.c`. It targets the STM32, but the protocol logic ports directly.

---

## 1. Overview

```
                 USART2 921600 8N1                    USB full speed
 IO board  <───────────────────────>  ┌──────────┐ <───────────────> Host
 (buttons, framed protocol)           │   main   │
                                      │  board   │ ──PA1──> 32 × WS2812 (slider LEDs)
 Slider    <───────────────────────>  │ STM32F103│ ──PB7──>  4 × WS2812 (button LEDs)
 (32 pads, raw bytes)                 └──────────┘
                 USART3 921600 8N1          ▲ PB4/PB5/PB6: 3 local buttons
```

The main board does five jobs:
1. Polls the IO board for buttons.
2. Polls the slider board for 32 capacitance values.
3. Drives two WS2812 LED chains.
4. Reads three buttons wired to the board itself.
5. Presents one of three USB HID personalities to the host.

---

## 2. Electrical interfaces

| Signal | STM32 pin | Direction | Notes |
| --- | --- | --- | --- |
| IO board TX→board | PA2 (USART2_TX) | out | 3.3 V push-pull **[code]** |
| IO board RX←board | PA3 (USART2_RX) | in | internal pull-up **[code]**. PA3 is not 5 V tolerant, so the IO board probably drives 3.3 V **[inferred]** |
| Slider TX→board | PB10 (USART3_TX) | out | 3.3 V push-pull **[code]** |
| Slider RX←board | PB11 (USART3_RX) | in | internal pull-up **[code]**. PB11 **is** 5 V tolerant, so the slider might drive 5 V. **Measure before connecting it to a Pico.** |
| Slider LED data | PA1 (TIM2_CH2) | out | WS2812, 3.3 V push-pull **[code]** |
| Button LED data | PB7 (TIM4_CH2) | out | WS2812, 3.3 V push-pull **[code]** |
| Local button 0 | PB4 | in | pull-up, active low **[code]** |
| Local button 1 | PB5 | in | pull-up, active low **[code]** |
| Local button 2 | PB6 | in | pull-up, active low **[code]** |
| USB D+ pull-up switch | PA13 | out | high = attached **[code]**. Not needed on a Pico, whose USB PHY has a built-in pull-up |
| USB D−/D+ | PA11/PA12 | — | |
| USART1 | PA9/PA10 | — | initialised by stock but never used **[code]**. Possibly an unpopulated header |

**Physical pin numbers (LQFP48 package, STM32F103CBT6 or a GD32 clone, which shares the pinout):**

| Pin | Name | Used for |
| --- | --- | --- |
| 11 | PA1 | Slider LED data (WS2812) |
| 12 | PA2 | TX → IO board |
| 13 | PA3 | RX ← IO board |
| 21 | PB10 | TX → slider |
| 22 | PB11 | RX ← slider |
| 30 | PA9 | USART1 TX (unused) |
| 31 | PA10 | USART1 RX (unused) |
| 32 | PA11 | USB D− |
| 33 | PA12 | USB D+ |
| 34 | PA13 | USB D+ pull-up switch, also SWDIO |
| 37 | PA14 | SWCLK (not used by the app) |
| 40 | PB4 | Local button 0 |
| 41 | PB5 | Local button 1 |
| 42 | PB6 | Local button 2 |
| 43 | PB7 | Button LED data (WS2812) |
| 5, 6 | OSC_IN/OUT | 8 MHz crystal |
| 7 | NRST | reset |
| 44 | BOOT0 | boot mode select |
| 9, 24, 36, 48 / 8, 23, 35, 47 | VDDA, VDD / VSSA, VSS | 3.3 V / GND, useful for checking the chip's orientation |

Stock firmware configures no other GPIOs **[code]**: the only pin set-up calls are for the pins above. Pin 1 is next to the dot on the package; numbering runs anticlockwise viewed from the top.

- **Clock:** 8 MHz crystal × 9 = 72 MHz **[code]**. This only matters for timing comparisons.
- **Connector pinouts are [unknown].** Map them with a multimeter. Use continuity from the STM32 pins above to each harness connector, and find GND and 5 V. Expect each sub-board connector to carry at least 5 V, GND, TX and RX.
- **LED power:** WS2812s normally run from 5 V, fed with 3.3 V data straight from the STM32 **[inferred]**. A Pico can do the same.

The TEST button that enters the bootloader is read by the bootloader, not by the application. It may be one of PB4–PB6, or a separate BOOT0-style circuit **[unknown]**.

---

## 3. IO board protocol (USART2, 921600 8N1)

### 3.1 Framing **[code]**: stock `0x0800826C` (receive) and `0x08008472` (send)

```
E0 | LEN | CMD | DATA[0 .. LEN-3] | SUM
```

| Field | Meaning |
| --- | --- |
| `E0` | Sync byte. Always starts a new frame. It is never escaped and never appears inside a frame. |
| `LEN` | Number of bytes after LEN, excluding SUM: `LEN = 1 (CMD) + len(DATA) + 1`. In other words, `len(DATA) = LEN − 2`. Sent raw, without escaping. |
| `CMD` | Command or reply code. |
| `DATA` | Payload. |
| `SUM` | `(CMD + ΣDATA) & 0xFF`, computed over the unescaped bytes. It does not include LEN. |

**Escaping** applies to CMD, DATA and SUM:
- `E0` is sent as `D0 DF`.
- `D0` is sent as `D0 CF`.

On receive, the byte after `D0` decodes as `E0` if it is `DF`, and as `D0` otherwise.

The receive parser:
1. On `E0`, reset (counter = 0, sum = 0).
2. The first byte after that is LEN.
3. Accumulate LEN−1 bytes (CMD and DATA) into the sum.
4. Compare the next byte with `sum & 0xFF`. On a mismatch, drop the frame.

Example: poll with outputs `00 04 00` is sent as `E0 05 01 00 04 00 05`.

### 3.2 Session sequence **[code]**: stock `0x080062F4`

| Step | Host → IO board | Expected reply | Notes |
| --- | --- | --- | --- |
| 1 | `CMD 00`, no data | `CMD 00` + identification block | Repeat until a reply arrives |
| 2 | `CMD FF`, no data | none awaited | Start/reset **[inferred]** |
| 3 | `CMD E1` `F0 3F 00` | not awaited | Sent once after start. Meaning **[unknown]**; stock always sends these exact bytes |
| 4+ | `CMD 01` `o0 o1 o2` | `CMD 01` + 5 input bytes | Normal poll, repeated continuously |

- Stock sends the next request as soon as its transmit buffer is free, so polling is effectively back to back.
- If no valid frame arrives for **374 ticks × 0.4 ms ≈ 150 ms**, stock resets its state and starts again at step 1.

### 3.3 Reply `00`: identification **[code]** for the layout, **[unknown]** for the content

- Bytes 0–6: a fixed header. Byte 6 = N.
- Bytes 7 to 7+3N−1: a table of N 3-byte entries.
- The remaining bytes go into a second buffer, possibly a version string **[inferred]**.

Stock only stores this block. None of it is needed to operate the board.

### 3.4 Command `01`: poll **[code]**

Request data is three output bytes `o0 o1 o2`. These are **mode flags for the IO board**. What stock sets:
- `00 00 00` when idle.
- `o1` = `02` in its IR calibration menu (§3.6).
- `o1` bit 2 only inside the slide-gesture logic, when a face button is held as a slide begins (`0x080058E0`).
- `o0` bits 4, 5 and 7 and `o1` bit 0 from slide-gesture and settings state.

**[hardware-confirmed]**
- Setting `o1` bit 2 made the board report D-pad Up held (byte 1 bit 4).
- Setting `o1` = `02` lit the physical **R3 lamp**, R3 then read as held (byte 1 bit 2), and real R3 presses no longer registered.

The output bits are **virtual button presses**. The IO board holds the matching button, lights its lamp, reports it as held in its own reply, and presses it on the Brook PS4 board mounted on the IO board. **[inferred]** from the stock code below and from a working slider on PS4 with stock firmware.

**Stock slide forwarding [code]** (`0x080058B8`), for the Brook, whose inputs can't take slider positions:
- A slide tracker at `0x080047D4` follows up to 5 fingers and counts how many are moving each way.
- Sliding left: 1 finger sets `o0` bit 4 (or bit 5 if a right slide started first); 2 or more fingers set bits 4 and 5.
- Sliding right: 1 finger sets `o0` bit 7 (or `o1` bit 0 if a left slide started first); 2 or more fingers set both.
- Which Brook buttons these are is **[unknown]**.

**Send `00 00 00` when the Pico itself is the USB controller.** Otherwise the echoed presses show up in its report.

The reply data is five input bytes, with 1 = pressed:

| Byte | Bit | Input | Switch mapping (stock) |
| --- | --- | --- | --- |
| 0 | 0 | Triangle | X |
| 0 | 1 | Square | Y |
| 0 | 2 | Circle | A |
| 0 | 3 | Cross | B |
| 0 | 4 | L | L |
| 0 | 5 | ZL | ZL |
| 0 | 6 | L-stick click | LS |
| 0 | 7 | — | unused |
| 1 | 0 | R | R |
| 1 | 1 | ZR | ZR |
| 1 | 2 | R-stick click | RS |
| 1 | 3 | — | unused |
| 1 | 4 | D-pad Up | hat |
| 1 | 5 | D-pad Down | hat |
| 1 | 6 | D-pad Left | hat |
| 1 | 7 | D-pad Right | hat |
| 2 | 0 | Minus | − |
| 2 | 1 | Plus (Start) | + |
| 2 | 2 | Capture | Capture |
| 2 | 3 | Home | Home |
| 3–4 | — | — | never read by stock |

The "Input" names follow how stock maps each bit onto the HORI Switch report. Which physical button on the DIVA Pro produces each bit is **[inferred]**. Confirm it by pressing each button and watching the bytes.

**Settings-menu entry [code]:** holding byte 1 bits 4–7 all at once for about 1000 main-loop passes puts stock into its settings menu. That is "all four D-pad bits", so on the DIVA Pro it is presumably a dedicated button combination.

### 3.5 Command `82`: LED table **[code]** for the layout, **[unknown]** for the effect

The request data is 32 bytes: 8 entries of `[index, R, G, B]`, with indices in the order `80 00 81 01 82 02 83 03`. Stock only sends this from its settings menu. It is probably colours the IO board stores, perhaps for its own lighting.

### 3.6 Calibration commands (settings menu only) **[code]** for the layout, **[inferred]** for the meaning

The four main buttons are **analog infrared sensors**. The IO board thresholds them itself and reports digital bits in the `01` reply. Stock's settings menu exposes the analog side **[code]**:

| Step | Stock action |
| --- | --- |
| Enter (`0x080069D4`) | poll outputs = `00 02 00`, then send `FA` |
| While in the menu | the board sends replies `10`, `11` and `12`, 16 bytes each. None of them is explicitly requested |
| Exit (`0x080067F2`) | save settings, send `F0`, poll outputs = `00 00 00`, restart with `FF` |

- **Button → analog channel** (table at `0x080090C0`): Triangle → 3, Square → 2, Cross → 0, Circle → 1.
- **Reply `10`** is shown live for the selected button, so it is the current analog value per channel **[inferred]**.
- **Replies `11` and `12`** are two more per-channel tables, probably calibrated maximum and minimum **[inferred]**.
- **Commands `80` and `81`** send 4 bytes in this use (the length field is the key count), indexed by channel:
  - **Defaults** (`0x0800907C`): `80[i]` = `0xA0` and `81[i]` = `0xA0 − 0x90` = `0x10`.
  - **Auto calibration** (`0x08006114`): `80[i]` = `table11[i]` and `81[i]` = `table11[i] − table12[i]`.
  - **Manual adjustment:** `80` = trigger point, `81` = `80` minus a release offset.
  - These look like per-button press and release thresholds applied by the board **[inferred]**.
- **`F0`** may store the thresholds in the IO board's own memory. Stock always sends it on exit **[inferred]**.

**[hardware-confirmed]** on one unit:
- **Live `10` values** sit at about 188–200 at rest and **fall** to about 21–47 when a button is fully pressed. Channels 4–15 read 0.
- **Channel map** confirmed: Triangle = ch3, Square = ch2, Cross = ch0, Circle = ch1.
- **The `01` reply keeps working** in this mode, with face bits Triangle `01`, Square `02`, Circle `04`, Cross `08`.
- **With stock's `o1` = `02`, byte 1 reads `04` for as long as the mode is on.** That's the lit R3 lamp making R3 read as held (§3.4). Stock uses the lamp as its calibration indicator. Whether `FA` alone starts the IR stream with outputs `00 00 00` is **[to be confirmed]**; the Pico firmware tries that first and falls back to `02`.
- **The board's own trigger** fires near 160 on the way down, consistent with the `0xA0` default.

---

## 4. Slider board protocol (USART3, 921600 8N1) **[code]**: stock `0x08007778`

Commands are single raw bytes, with no framing. **Replies use the same `E0` framing as the IO board (§3.1)** **[hardware-confirmed]**:

```
E0 0A <A0+g> <8 capacitance bytes> SUM      (12 bytes, more if any byte needs escaping)
```

Stock feeds slider replies through the shared frame parser at `0x0800826C` and copies DATA[0..7]. An earlier version of this document wrongly said the replies were 8 raw bytes.

| Step | Host → slider | Reply |
| --- | --- | --- |
| 1 | `BB` | none. Starts a measurement **[inferred]** |
| 2 | wait 30 ticks × 0.4 ms = **12 ms** | — |
| 3 | `A0` | frame, CMD `A0`, 8 data bytes |
| 4 | `A1` | frame, CMD `A1`, 8 data bytes |
| 5 | `A2` | frame, CMD `A2`, 8 data bytes |
| 6 | `A3` | frame, CMD `A3`, 8 data bytes |
| 7 | back to step 1 | |

- Stock sends each `Ax` only after the previous reply arrived. It uses UART IDLE-line detection with DMA.
- A full scan takes about 13 ms, roughly 75 Hz. Whether a shorter wait than 12 ms works is **[unknown]**.
- If a reply doesn't arrive within 12 ms, stock restarts at step 1.

**Pad order [code]:** the reply to `A0+g` lands in slot `S[g]`, where `S = {0, 3, 1, 2}`. Pad number = `slot × 8 + byte_index`, which gives pads 0–31. So:
- `A0` → pads 0–7
- `A1` → pads 24–31
- `A2` → pads 8–15
- `A3` → pads 16–23

Which end of the slider is pad 0 is **[unknown]**.

**Values [code]:** one byte per pad. Higher means more capacitance (touch). Stock thresholds apply per pad with hysteresis:
- Above 13: becomes touched.
- Below 3: becomes released.
- Between the two: keeps its previous state.

The result is a 32-bit mask, with bit p = pad p.

---

## 5. WS2812 LED chains **[code]**: stock `0x08008624`

| Chain | Pin | LEDs | Stock brightness cap |
| --- | --- | --- | --- |
| Slider | PA1 | 32 | `0x50` |
| Buttons | PB7 | 4 | `0xF0` |

- **Timing:** 800 kHz bit rate (period = 90 cycles at 72 MHz). A "1" is high for 60/90 of the period (≈ 0.83 µs) and a "0" for 30/90 (≈ 0.42 µs). This is standard WS2812 timing.
- **Byte order:** G, R, B, MSB first.
- **Reset gap:** stock surrounds each frame with 300 zero slots (about 375 µs low) and refreshes after more than 40 ticks.
- **Brightness cap [code]:** each channel becomes `c × max / 256`. If `R+G+B` is still above `max`, all three are scaled down so the sum equals `max`. This limits the current drawn from USB.
- **Button LED order [code]:**
  - LED 0 lights for input byte 0 bit 0 (Triangle).
  - LED 1 lights for bit 1 (Square).
  - LED 2 lights for bit 3 (Cross).
  - LED 3 lights for bit 2 (Circle).
- **Stock behaviour:**
  - Button LEDs show a host-supplied idle or pressed colour (see the HDD output report in §6.2), and are off until the host sends colours.
  - Slider LEDs run built-in effects. The default colour is `#39C5BB` (Miku teal), from the settings default `0x00C539BB`.

On a Pico, drive each chain with a PIO state machine. The standard `ws2812` PIO example works as-is.

---

## 6. USB personalities **[code]**

The descriptors below are copied byte for byte from stock flash.

- **Common to all three modes:** USB 2.0 full speed, EP0 max packet 64, one HID interface (class 3, subclass 0, protocol 0), EP1 interrupt IN, EP2 interrupt OUT, bus-powered, bMaxPower `0xFA` (500 mA), bcdDevice `0x0100`.
- **Strings:**
  - iManufacturer = 1: "ZHOUSENSOR I/O SYSTEM"
  - iProduct = 2: per mode, below
  - iSerial = 0: none
- **Mode selection:** stock saves the mode in flash and changes it from its settings menu. The default is Switch (`2`).

### 6.1 Device descriptors

| Mode | VID:PID | Product string | EP1 IN | EP2 OUT |
| --- | --- | --- | --- | --- |
| 0 HDD | `1973:8000` | "ZhouSensor HDD" | 7 B, 4 ms | 48 B, 5 ms |
| 1 Keyboard | `1973:1020` | "ZhouSensor Keyboard" | 64 B, 1 ms | 64 B, 5 ms |
| 2 Switch | `0F0D:0092` (HORI) | "ZhouSensor NS" | 64 B, 5 ms | 64 B, 5 ms |

### 6.2 HDD mode (PC / arcade software)

Report descriptor, 33 bytes:
```
05 8C 09 01 A1 01
09 03 15 00 26 00 FF 75 08 95 07 81 02     input:  7 bytes
09 04 15 00 26 00 FF 75 08 95 30 91 02     output: 48 bytes
C0
```

The logical-maximum field holds `0xFF00` (bytes `26 00 FF`). It's a stock quirk; copy it as-is.

**Input report (7 bytes, no report ID):**

| Byte | Content |
| --- | --- |
| 0 | IO byte 0, raw |
| 1 | IO byte 1, raw |
| 2 | IO byte 2, raw, OR (local buttons << 4): PB4 = bit 4, PB5 = bit 5, PB6 = bit 6 |
| 3–6 | slider touch mask, 32-bit little-endian (bit p = pad p) |

**Output report (48 bytes):**

| Bytes | Content |
| --- | --- |
| 0–11 | idle colour, R G B × 4 button LEDs, in chain order |
| 12–23 | pressed colour, R G B × 4 |
| 24–47 | not used by stock |

### 6.3 Keyboard mode

Report descriptor, 26 bytes:
```
05 01 09 06 A1 01 05 07 A1 00
19 04 29 43 15 00 25 01 75 01 95 40 81 02
C0 C0
```

This is a 64-bit bitmap of keyboard usages `0x04` to `0x43`, with no report ID. Bit n means usage `0x04 + n`.

**Input report (8 bytes):**

| Byte | Content | Keys |
| --- | --- | --- |
| 0 | IO byte 0 | usages 0x04–0x0B (A–H) |
| 1 | IO byte 1 | 0x0C–0x13 |
| 2 | IO byte 2, OR (local << 4) | 0x14–0x1B |
| 3 | slider in 8 zones: bit z = any of pads 4z..4z+3 touched | 0x1C–0x23 |
| 4–7 | 0 | — |

### 6.4 Switch mode (HORI-compatible)

Report descriptor, 86 bytes:
```
05 01 09 05 A1 01 15 00 25 01 35 00 45 01 75 01 95 10 05 09 19 01 29 10 81 02
05 01 25 07 46 3B 01 75 04 95 01 65 14 09 39 81 42 65 00 95 01 81 01
26 FF 00 46 FF 00 09 30 09 31 09 32 09 35 75 08 95 04 81 02
06 00 FF 09 20 95 01 81 02 0A 21 26 95 08 91 02 C0
```

**Input report (8 bytes):**

| Byte | Content |
| --- | --- |
| 0 | buttons lo: bit0 Y, 1 B, 2 A, 3 X, 4 L, 5 R, 6 ZL, 7 ZR |
| 1 | buttons hi: bit0 −, 1 +, 2 LS, 3 RS, 4 Home, 5 Capture |
| 2 | hat: 0 = Up, then clockwise to 7 = Up-Left, 8 = neutral |
| 3–6 | LX, LY, RX, RY. Stock always sends `0x80` (centred) |
| 7 | 0 (vendor byte) |

The button mapping from IO bytes follows the table in §3.4. The hat is built from IO byte 1 bits 4–7, and opposite directions resolve with Up and Left winning.

Stock never sends the slider in Switch mode. The `cfw/src/hid.c` "motion" mode is one way to map it onto the sticks: a slide on the left half pushes LX and a slide on the right half pushes RX.

---

## 7. Stock timing summary **[code]**

| Item | Value |
| --- | --- |
| Main tick (TIM3) | 2.5 kHz (0.4 ms) |
| IO board polling | back to back, ~150 ms link timeout |
| Slider scan | `BB`, 12 ms, then 4 reads, about 13 ms per scan |
| LED refresh | >40 ticks (~16 ms) per frame |
| Boot | about 360,000 + 900,000 delay-loop passes of start-up animation before USB attaches |

---

## 8. Porting notes for a Raspberry Pi Pico (RP2040)

| Main-board function | Pico equivalent |
| --- | --- |
| USART2 (IO board) | UART0, e.g. GP0 TX / GP1 RX, at 921600 baud. RP2040 UARTs manage this easily |
| USART3 (slider) | UART1, e.g. GP4 TX / GP5 RX |
| WS2812 × 2 | two PIO state machines (`ws2812.pio`) |
| PB4–PB6 | any three GPIOs with internal pull-ups |
| USB HID | TinyUSB (Pico SDK) using the descriptors in §6. Copy VID/PID and descriptors exactly for compatibility with the Switch and PC software |
| Settings | the last flash sector via `flash_range_erase/program` |

Before connecting anything:
1. **Measure the logic level** on each sub-board's TX line (IO board → PA3, slider → PB11). The Pico is **not** 5 V tolerant; if either idles near 5 V, add a divider or level shifter.
2. **Measure the 5 V and GND pins** on each connector, and power the sub-boards from VBUS.
3. **Check current:** 36 WS2812s at full white draw about 2 A. Keep a brightness cap like stock's.

The most useful way to verify all of the above is to **sniff the stock board** before removing it. Use a logic analyzer, or a 3.3 V USB-serial adapter listening only (RX pin to the TX line under test, plus GND) at 921600 8N1. That confirms the framing, the command sequence and the pad order without risking anything.
