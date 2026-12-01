# What in this repository came from elsewhere

The plugin's own code, in `src/`, is under the BSD 3-Clause license
(`LICENSE`). The copy of the cart's SDK in `sdk/` is under the MIT license
(`sdk/LICENSE`). These parts came from elsewhere and keep their own terms.

| Where | What | License |
|---|---|---|
| `sdk/firmware/revc/sdk/tinyusb/` | [TinyUSB](https://github.com/hathach/tinyusb) (Ha Thach and contributors), with the cart's fixes, listed in its `VENDORED.md` | MIT (`sdk/firmware/revc/sdk/tinyusb/LICENSE`) |
| `sdk/firmware/revc/sdk/xinput.c`, `xinput.h` and the Xbox pads' driver in `cvpad.c` | ported from [OGX-Mini](https://github.com/wiredopposite/OGX-Mini)'s wired host drivers (Copyright (c) 2024 wiredOpposite, (c) 2024 OpenStickCommunity, (c) 2021 Jason Skuby, (c) 2020 Ryan Wendland), in C | MIT (in `xinput.c`) |
| `cmake/pico_sdk_import.cmake` | from the [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk) | BSD 3-Clause |

The built plugin also contains the Raspberry Pi Pico SDK's runtime (BSD
3-Clause) and TinyUSB (MIT).

## MAME

Parts of the code in `src/` are ports of MAME's code, or were written with
MAME's code as the reference. That code is under the BSD 3-Clause license
(`LICENSE`). It comes from MAME (<https://github.com/mamedev/mame>, tag
`mame0288`), and its copyright holders are these.

| Here | From MAME | Copyright holders |
|---|---|---|
| `src/qbert/qb.c`: the memory map, inputs, palette, background, sprites | `src/mame/gottlieb/gottlieb.cpp` | Fabrice Frances, Nicola Salmoria, Aaron Giles |
| `src/qbert/qb.c`: the sound board, the DAC and Votrax mix | `src/mame/shared/gottlieb_a.cpp` | Aaron Giles |
| `src/qbert/qb.c`: the 6532 RIOT | `src/devices/machine/mos6530.cpp` | Curt Coder |
| `src/qbert/qb.c`: the DAC | `src/devices/sound/dac.cpp` | smf |
| `src/qbert/qb.c`: the NMI input merger | `src/devices/machine/input_merger.cpp` | Dirk Best, Vas Crabb |
| `src/qbert/qb.c`: the palette's resistor weights | `src/emu/video/resnet.cpp` | Couriersud |
| `src/qbert/qb.c`: timers, timeslices, VBLANK, the watchdog | `src/emu/schedule.cpp`, `diexec.cpp`, `screen.cpp`, `src/devices/machine/watchdog.cpp` | Aaron Giles |
| `src/qbert/i8088_core.h` | `src/devices/cpu/i86` | Carl |
| `src/qbert/m6502.c`, `src/qbert/m6502_ops.h`, `src/qbert/tools/m6502gen.py` | `src/devices/cpu/m6502` (`om6502.lst`, `dm6502.lst`, `m6502make.py`) | Olivier Galibert |
| `src/qbert/votrax.c` | `src/devices/sound/votrax.cpp` | Olivier Galibert |

The zip reader in `src/starwars/swzip.c` follows RFC 1951 and the method of
zlib's `contrib/puff` by Mark Adler (zlib license). It was written afresh,
for the cart's Star Wars plugin.

Q*bert is a trademark of its owner. This plugin isn't made or approved by
them. It doesn't include any game ROMs.

The 8x8 screen font's letter shapes come from the 1982 arcade game Mr. Do!
