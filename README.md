# Diva Pro Pico: a Raspberry Pi Pico brain for the ZhouSensor DIVA Pro

This project replaces the main board of a **ZhouSensor DIVA Pro** (Project DIVA) controller with a **Raspberry Pi Pico**. The DIVA Pro's own button board, slider board and LEDs are kept; only the STM32 main board is swapped out.

The firmware is a fork of [whowechina/diva_pico](https://github.com/whowechina/diva_pico), so it gets all of Diva Pico's features, plus support for the DIVA Pro's hardware.

> **Status:** buttons, slider, the dedicated buttons and the analog IR face buttons are confirmed working on hardware. The newest lighting options (slider glow, smoothing, button fade) build cleanly but are still being tested.

## Why replace the board?

The stock firmware can't be changed: the DIVA Pro's bootloader rejects any modified image. Replacing the main board with a Pico gets around that and makes the controller fully open.

## Features

From Diva Pico:
- **Modes:** Nintendo Switch, Steam PC, Arcade, PS4 and PS4 arcade.
- **Slider:** reported the way the official HORI controller reports it.
- **HID lights:** the Arcade mode supports them.
- **Command line:** configuration over USB serial.

New for the DIVA Pro:
- **Auto-detected boards:** the button (IO) board and the 32-pad slider board are found on their serial ports automatically, so it doesn't matter which connector goes where.
- **Analog IR face buttons:** the four main buttons are read as raw IR values, with adjustable actuation and release points (`trigger`, `calibrate`). It's on by default and falls back to the board's own presses if the stream stops.
- **Dedicated buttons pass straight through:** D-pad, L/R/ZL/ZR, −/+, Home, Capture and the stick clicks.
- **Button lights follow press depth:** each face-button LED fades toward its colour as you press down. This can be switched off.
- **Analog slider glow:** while you touch the slider, each pad brightens with its reading, and pads past the touch threshold go solid white. Smoothing is adjustable to stop flicker.
- **No LED current limit:** the DIVA Pro powers its LEDs separately, so the Pico doesn't limit them.
- **Update without opening the case:** hold **PLUS + MINUS** while plugging in.

## Documentation

- **[DIVA_PRO.md](DIVA_PRO.md):** wiring, flashing, modes, every command, analog setup, a first power-up checklist and build instructions.
- **[PROTOCOLS.md](PROTOCOLS.md):** reverse-engineered protocols for the DIVA Pro's button board, slider board and LEDs, plus the stock STM32 pinout.

## Quick start

1. **Wire the Pico.** Connect it to the DIVA Pro's connectors as described in [DIVA_PRO.md](DIVA_PRO.md#wiring). **Check the RX line voltages first**: RP2040 pins are not 5 V tolerant.
2. **Flash the firmware.** Hold **BOOTSEL** on the Pico and plug it in, then copy `firmware/diva_pro.uf2` onto the `RPI-RP2` drive.
3. **Check it works.** Open the USB serial port with a terminal, for example the [Web Serial Terminal](https://googlechromelabs.github.io/serial-terminal/). Type `zios` to see both boards' status and `?` for help.

## Building

You need:
- Pico SDK 2.2.0
- Arm GNU Toolchain
- CMake and Ninja

The exact commands are in [DIVA_PRO.md](DIVA_PRO.md#building). The output is `firmware/diva_pro.uf2`.

## Credits

- **Diva Pico** by [whowechina](https://github.com/whowechina): this firmware's base, and the original controller project. Go check out [Diva Pico](https://github.com/whowechina/diva_pico) and whowechina's other Pico projects.
- **Libraries and references used by Diva Pico:** [GP2040-CE](https://gp2040-ce.info/) for PS4 support, and CrazyRedMachine for inspiration.
- **ZhouSensor** made the DIVA Pro hardware. This project isn't affiliated with ZhouSensor, SEGA or HORI.

## Disclaimer

This is an unofficial hobby project. Replacing the main board means opening your controller and soldering to it. It voids any warranty and could damage the hardware if it's wired wrong. Keep the original board if you might want to go back to stock. Use it at your own risk.

## License

The licences are inherited from Diva Pico:
- **Project (repository root):** CC BY-NC 4.0. Build it for yourself and your friends, but don't sell it, and credit the original author.
- **Firmware (`firmware/`):** GPLv3.

See [LICENSE.txt](LICENSE.txt).
