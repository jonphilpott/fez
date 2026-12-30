<img src="mac/icon.png" alt="FEZ icon" width="128" align="right">

# FEZ · Personal Sound Computer

FEZ is a synthesiser you program in a small Forth-like language. Build a melody from a few lines of code, let it change over time, then layer it with tape loops, long echoes and drifting drones.

[Download FEZ](https://github.com/jonphilpott/fez/releases) · [Quick start](https://jonphilpott.github.io/fez/quickstart.html) · [Cheat sheet](https://jonphilpott.github.io/fez/cheatsheet.html) · [Manual](https://jonphilpott.github.io/fez/)

![FEZ with the editor, scope and controls open](docs/shots/desk-layout1.png)

## Play a note

Open FEZ and type these two lines in the editor.

```forth
C4 PITCH !
1 GATE !
```

Press **Ctrl+R** to hear middle C. Change `C4` to `E4` and run it again. The first line sets the pitch and the second plays the note.

For something that plays itself, open PATCHES with **Ctrl+]**, press **Right** for EXAMPLES, choose **Tide Pools** and press **Enter**. **Shift+Esc** mutes or unmutes.

## Get FEZ

Choose a [release download](https://github.com/jonphilpott/fez/releases) for your device.

| Platform | Getting started |
|---|---|
| macOS (Apple Silicon) | Open the disk image and copy `FEZ.app` to Applications. The app is signed ad hoc. On first launch you may need to right-click and choose Open. |
| Windows (64-bit) | Extract `FEZ.exe`. The build is unsigned. If you trust the download and SmartScreen intervenes, choose More info, then Run anyway. |
| Linux | [Build from source](#build-and-run) with SDL2. |
| TrimUI Brick and KNULLI handhelds | Follow the [installation guide for your firmware](https://jonphilpott.github.io/fez/manual.html#install). |
| Bootable images | Use [fez-usb](https://github.com/jonphilpott/fez-usb) for older PCs or [fez-pi](https://github.com/jonphilpott/fez-pi) for Raspberry Pi 3, 4 and 5. |

## Explore the instrument

- Shape a note with FM, a wavefolder and a lowpass gate. Add a drone or a second percussive line with the independent mod voice.
- Trigger blocks from four clocks, pads or a keyboard. Play loops with the eight-step sequencer. Generate patterns with a cellular automaton, a Lorenz attractor or a Turing machine.
- Connect controls through 16 modulation routes. Move them with code, MIDI controllers or analogue sticks.
- Record up to 30 seconds into the buffer, replay grains and add tape delay and stereo reverb.

Save patches as plain text with **Ctrl+S**. Record a WAV with **Ctrl+T**. Desktop files live in `~/FEZ/patches/` and `~/FEZ/recordings/`.

## Speed

The speed test (F2 setup page on a computer, Menu on the handheld) renders four seconds of Grainkrell, the heaviest example, and reports how many times faster than real time it ran. A score of 1.0 means a patch that heavy only just plays, and 8 means it uses an eighth of the machine. Higher is better. Run it a few times and take the best.

| Machine | Score |
|---|---|
| MacBook Air 2025, Apple M4 (macOS) | 110.8x |
| AMD Ryzen 5 PRO 4650U laptop (Ubuntu 26.04.1 LTS) | 51x |
| Intel N150 mini-PC (Ubuntu 26.04) | 42.4x |
| Panasonic Toughpad FZ-G1, Intel Core i5-7300U, 4 GB (Ubuntu 26.04 LTS) | 35x |
| Lenovo ThinkPad T14, Intel Core i5-10310U (Windows 10) | 35x |
| Raspberry Pi 5, no cooler (Raspberry Pi OS Trixie, 64-bit; 28x to 32x over several runs) | 32x |
| Raspberry Pi 5 with cooler (Raspberry Pi OS Trixie, 64-bit) | 31.5x |
| MacBook Air 2014 (Ubuntu 24.04 LTS) | 24.6x |
| Surface Go, Intel Pentium 4425Y 1.7 GHz (Ubuntu 24.04.4 LTS) | 15x |
| Odroid XU4 (DietPi Trixie, 32-bit, built on the device) | 10x |
| TrimUI Brick (NextUI) | 8.2x |
| Anbernic RG40XX (KNULLI) | 6.3x |
| Anbernic RG40XXV (KNULLI; measured by RapVacation, with thanks) | 6.0x |
| Raspberry Pi 3B (Raspberry Pi OS Trixie, 64-bit) | 4.8x |
| Raspberry Pi Zero W 2 (Raspberry Pi OS Trixie, 64-bit) | 4x |

## Build and run

Install a C compiler, make and SDL2 development files. On Debian or Ubuntu run `sudo apt install build-essential libsdl2-dev`.

```sh
make
build/fez
```

On Linux, `make install PREFIX=~/.local` installs the app and a menu entry for your account. With Nix, use `nix run` to launch FEZ, `nix build` for `./result/bin/fez` or `nix develop` for a build shell.

Run `make test` for tests and `make manual` to rebuild the offline guides in `docs/`. The [developer’s guide](docs/DEVELOPING.md) covers architecture, packaging and releases.
