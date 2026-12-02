# Q*bert

This plugin plays Gottlieb's 1982 Q*bert arcade game on the ColecoVision. It needs the game's ROMs from MAME, which you supply.

## Setup

1. Copy `QBERT.CVP` into the `/PLUGINS` folder on the card.
2. Put MAME's `qbert.zip` anywhere on the card, as it is, or its 11 files loose. The cart looks for `/ARCADE/qbert.zip` first. If it isn't there, the cart asks you to pick it the first time and remembers where it is. For loose files, pick any one of them. Cart firmware older than 1.11 looks only in `/ARCADE`, `/QBERT` and `/QBERT.ZIP`.
3. For Q*bert's voice, add `sc01a.bin` from MAME's `votrsc01a` set to the same folder, loose or as `votrsc01a.zip`, or put the zip in the top folder as `/VOTRSC01A.ZIP`. Without it the game plays with no speech.
4. Start Q*bert from the Plugins page in the menu.

The files can have any names, because the plugin knows each ROM by its size and contents. If a ROM is missing, the screen names it.

## Controls

Q*bert hops on the diagonals. Hold the stick between two directions, such as up and right for up-right.

On the ColecoVision controller:

- The joystick hops.
- Keypad * or # adds a coin.
- Keypad 1 starts a one-player game, and so does either fire button.
- Keypad 2 starts a two-player game.
- Keypad 3 opens the game's settings: lives, bonus lives, difficulty, demo sounds, free play and coins. The stick picks one and changes it, fire or 3 goes back, and 0 puts back the factory's settings. A change starts the game again.
- Press RESET on the console to go back to the menu, or hold both fire buttons and \* for 2 seconds (Select and Start on a USB pad).

On a USB pad, through a powered hub:

- The D-pad or the left stick hops.
- Minus adds a coin, and plus starts a one-player game.
- Home opens the settings.

A straight up, down, left or right does nothing by itself. If you roll from one diagonal to the next through a straight direction, the first diagonal holds until you reach the next one.

## Saves

High scores and the game's settings are saved as `qbert.nv` in the same folder as the set when you press RESET. Press RESET before you turn the console off, or new high scores are lost. Versions before 0.1.13 kept them in `/QBERT/QBERT.NV`, which is the same file while the set is in `/QBERT`. If you move the set, move that file with it as `qbert.nv`.

`qbert.nv` holds the same bytes as MAME's `nvram/qbert/nvram` file, so you can copy it between the two.

The settings are kept in `qbert.dip` next to the set, made the first time you change one. Lives, bonus lives, difficulty and coins are also kept in `qbert.nv`, as the game keeps them. Without a `qbert.dip`, the settings page starts from the ones in `qbert.nv`, so a `qbert.nv` from MAME brings its settings with it.

## Picture and sound

The arcade screen stands on its side and is 240 by 256 pixels. The ColecoVision shows 256 by 192, so the plugin scales the picture to three quarters of its size, 180 by 192, in the middle of the screen. Colors are the nearest of the ColecoVision's 15, with the cubes' faces always kept apart.

The sound board's DAC and speech chip play through the ColecoVision's sound chip as 5,962 samples a second.

## Credits

The arcade emulation is a port of MAME 0.288's code, under the BSD-3-Clause license. Its authors are:

- Fabrice Frances, Nicola Salmoria and Aaron Giles, for the Gottlieb driver.
- Aaron Giles, for the Gottlieb sound board, MAME's scheduler and the watchdog.
- Carl, for the 8088 CPU.
- Olivier Galibert, for the 6502 CPU and the Votrax SC-01-A speech chip.
- Curt Coder, for the 6532 RIOT chip.
- smf, for the DAC.
- Dirk Best and Vas Crabb, for the input merger.
- Couriersud, for the resistor network colors.

You can find MAME at https://www.mamedev.org. The zip reader follows Mark Adler's puff, from zlib. USB support comes from TinyUSB by Ha Thach, under the MIT license. The Xbox pad support is ported from OGX-Mini by wiredOpposite, OpenStickCommunity, Jason Skuby and Ryan Wendland, under the MIT license.

The plugin itself is by Parrot Cart, and it's free. Its source is in this repository, https://github.com/plasticbugs/parrot-plugin-qbert.

Q*bert is a trademark of its owner. This plugin isn't made or approved by them. It doesn't include any game ROMs.

## Build it yourself

You need the Raspberry Pi Pico SDK 2.1.1, an Arm GNU toolchain, CMake,
Ninja, Python 3, sjasmplus and picotool. Releases are built with the Arm
GNU Toolchain 9-2019-q4 (GCC 9.2.1) and picotool 2.3.1. With those you get
the same file, byte for byte.

```sh
cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
ninja -C build
```

This makes `build/QBERT.CVP`. Copy it into the `/PLUGINS` folder on the card.

On Ubuntu, `tools/ci/setup.sh` installs the same tools that GitHub uses to
build each release.

`CART-README.md` is the text the cart shows on the plugin's page. This
README starts with the same text.

## Tests

`test/run.sh` runs the plugin on the starter kit's model of the console
(https://github.com/plasticbugs/parrot-plugin-template, with `lib/dips`),
then plays the lists it sent on the real frame kernel in headless MAME. The
ones that play the game take your own MAME set, which never goes in the
repository. `VOTRAX_ZIP` adds the speech, and `MAME_ROMPATH` is a folder
with the ColecoVision's BIOS for the MAME step.

```sh
PARROTCART_KIT=path/to/kit QBERT_ZIP=path/to/qbert.zip MAME_ROMPATH=path/to/bios test/run.sh
```

- `test/run.sh qbert`: no card, then a game from the set.
- `test/run.sh qbert-dips`: the settings page. 5 lives set, kept in `qbert.dip` and in `qbert.nv`, and a game started again with them. Then the same card with the page left shut, a card whose page was never opened, the menu's empty `qbert.dip`, a `qbert.nv` with settings of its own and no `qbert.dip`, and a `qbert.nv` with a bad checksum next to a `qbert.dip`. Last, a coin and the page closed with fire, which must not start a game.

## License

The plugin is under the BSD 3-Clause license (`LICENSE`). `THIRD-PARTY.md`
lists the parts that came from elsewhere, and their licenses.
