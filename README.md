<img src="mac/icon.png" alt="FEZ icon" width="128" align="right">

# FEZ: Personal Sound Computer

*a forth programmable virtual analog synth engine*

FEZ is a synthesiser you program. One voice makes the sound; a few lines of a small Forth-like language decide what the voice does and when. It is built for slow, layered, ambient music: tape loops, long delays, drones that drift.

You write a line such as `C4 PITCH !`, press a key, and the note changes. Everything the sound depends on is a named number, called a register, and everything can be reached from code, from a list of knobs, or from a modulation matrix.

![The FEZ desktop app: editor, scope and controls](docs/shots/desk-layout1.png)

## Where it runs

- **macOS** (Apple Silicon): a signed-ad-hoc `FEZ.app` in a dmg.
- **Windows** (64-bit): one `FEZ.exe`.
- **Linux**: build from source (needs SDL2); aimed at a Raspberry Pi with a small screen.
- **TrimUI Brick**: a handheld version with its own button-driven screens.
- **Old PCs (bootable USB stick)**: a live image that starts straight into FEZ, built in its own repository, [fez-usb](https://github.com/jonphilpott/fez-usb).
- **Raspberry Pi (bootable SD card)**: a disk image for the Pi 3, 4 and 5, built in its own repository, [fez-pi](https://github.com/jonphilpott/fez-pi).
- **iPad**: in progress, in a separate wrapper project.

Downloads are on the GitHub releases page.

### Speed

The speed test (F2 setup page on a computer, Menu on the handheld) renders four seconds of the Grainkrell example, the heaviest, and reports how many times faster than real time it ran. 1.0 means a patch that heavy only just plays; 8 means it uses an eighth of the machine. Higher is better. Run it a few times and take the best.

| Machine | Score |
|---|---|
| MacBook Air 2025, Apple M4 (macOS) | 110.8x |
| Intel N150 mini-PC (Ubuntu 26.04) | 42.4x |
| Raspberry Pi 5, no cooler (Raspberry Pi OS Trixie, 64-bit; 28x to 32x over several runs) | 32x |
| Raspberry Pi 5 with cooler (Raspberry Pi OS Trixie, 64-bit) | 31.5x |
| Panasonic Toughpad FZ-G1, Intel Core i5-7300U, 4 GB (Ubuntu 26.04 LTS) | 35x |
| MacBook Air 2014 (Ubuntu 24.04 LTS) | 24.6x |
| Surface Go, Intel Pentium 4425Y 1.7 GHz (Ubuntu 24.04.4 LTS) | 15x |
| Odroid XU4 (DietPi Trixie, 32-bit, built on the device) | 10x |
| TrimUI Brick (NextUI) | 8.2x |
| Anbernic RG40XXV (KNULLI; measured by RapVacation, with thanks) | 6.0x |
| Raspberry Pi 3B (Raspberry Pi OS Trixie, 64-bit) | 4.8x |
| Raspberry Pi Zero W 2 (Raspberry Pi OS Trixie, 64-bit) | 4x |

## What is in it

- **A language of 46 words** with a stack, sixteen blocks of code, sixteen scratch registers and saturating 16-bit arithmetic (numbers stick at the ends instead of wrapping, which is what you want for sound).
- **A voice** in the west-coast tradition: a complex oscillator with FM from a second oscillator, a wavefolder and a vactrol-style lowpass gate. A separate, never-gated mod voice (oscillator or noise through a Moog-style ladder filter) handles drones and sweeps.
- **Space**: a tape delay (up to 12 seconds, with wow, hiss, a feedback lowpass and freeze), a stereo spring, and a fixed compressor.
- **A buffer device** that records and replays up to 30 seconds, with grains.
- **Four pulsers** that fire blocks on their own clocks, and a **modulation matrix** of 16 routes.
- **Devices that make notes and movement**: a cellular automaton, a Lorenz attractor, an 8-step sequencer, a scale quantiser, a Turing machine and a keyboard.
- **Sixteen modulation pots** (`MP0` to `MP15`), ready for knobs and, later, MIDI. On the handheld the two analogue sticks are `MP0` to `MP3`.
- **Fourteen example patches**, and patches saved as plain text files.

The core is portable C with no allocation and no operating system calls. Two front ends sit on top of it: a desktop app (macOS, Windows, Linux) and a handheld version for the TrimUI Brick. Both draw the same screens into a pixel array.

## Build and run

You need a C compiler and SDL2.

    make test           # the tests; must end "all tests ok"
    make && ./fez       # the desktop app
    make manual         # builds docs/manual.html

With Nix, `nix develop` gives a shell with the compiler, make and SDL2 for the commands above, and `nix run` builds and starts the app (`nix build` leaves it in `./result/bin/fez`). The Makefile stays the build; the flake only supplies the tools.

Patches and recordings live in `~/FEZ/` (`patches/` and `recordings/`).

**As a library**: `make lib` builds `libfez.a`, the core and the screens without FEZ's own window, sound or MIDI, for a
program that brings its own. `make install-lib` (with `PREFIX=` like `make install`) puts it, the headers and `fez.pc`
in place, so that program builds with `pkg-config --cflags --libs fez`.

## The TrimUI Brick

Download the zip for your Brick's firmware from the releases page. Each has a different folder layout. The KNULLI one also works on Anbernic handhelds that run KNULLI.

| Firmware | Download | Copy onto the card | FEZ appears under |
|---|---|---|---|
| NextUI or MinUI | `FEZ-nextui-v*.zip` | the `FEZ.pak` folder into `Tools/tg5040/` | Tools |
| KNULLI | `FEZ-knulli-v*.zip` | everything inside its `ports/` folder (`FEZ.sh`, `FEZ Probe.sh`, `Update FEZ.sh` and the hidden `.data/` folder) straight into `roms/ports/` on the SHARE partition (`/userdata/roms/ports/`), not into a subfolder; then update the game lists | Ports |
| TrimUI's own (stock) | `FEZ-trimui-v*.zip` | the `FEZ` folder from its `Apps/` into `Apps/` | Apps |

The KNULLI zip's `.data/` folder is hidden; in the macOS Finder, press Cmd+Shift+. to see it. Copy it too, since `FEZ.sh` runs the program from `.data/FEZ/`. If `roms/ports/.data/` already exists, merge the two folders. FEZ Probe is a button tester that FEZ does not need; you may delete `FEZ Probe.sh` and `.data/FEZ/probe`.

On KNULLI, later versions need no computer: with Wi-Fi on, start **Update FEZ** from Ports. It downloads the newest release from this page and installs it (Update FEZ itself included), keeping the old one as `.data/FEZ.old`; then start FEZ again. When it installs something or fails, it writes what happened to `roms/ports/update.txt`.

To build FEZ yourself:

    brick/build.sh      # needs Docker (Colima is fine); leaves dist/FEZ.pak, dist/knulli/ports/ and dist/trimui/Apps/

The handheld chapter of the manual has the button layout.

## The Mac app

    make mac-dmg VERSION=0.1.0     # dist/FEZ-mac-v0.1.0.dmg (or mac-zip for a zip)

This builds `FEZ.app` with SDL2 linked into the program (so no Homebrew or SDL2 is needed to run it) and the icon from `mac/`. The app is signed ad hoc, not with an Apple Developer ID, so on a Mac that did not build it the first launch needs a right-click, then Open. Or run `xattr -dr com.apple.quarantine FEZ.app` once.

## Linux

    sudo apt install libsdl2-dev   # or your system's SDL2 development package
    make && sudo make install      # or: make install PREFIX=~/.local

`make install` puts `fez` in `bin/`, and a menu entry (`linux/fez.desktop`) with the icon, so FEZ shows in the app launcher and dock with its icon. The window carries the icon too, for title bars and Alt+Tab.

## Windows

    brew install mingw-w64         # once, on the Mac
    make win-sdl                   # once: SDL2's MinGW package, into ~/sdk
    make win-zip VERSION=0.1.0     # dist/FEZ-win-v0.1.0.zip, holding one FEZ.exe

Cross-built on the Mac as one `FEZ.exe` with SDL2 inside. Patches and recordings go in `C:\Users\<you>\FEZ`. The exe is not signed, so Windows SmartScreen shows "Windows protected your PC": choose More info, then Run anyway.

## Releases

`tools/release.sh X.Y.Z` makes a release: it bumps `VERSION`, runs the tests, builds the Mac, Windows, Brick (with Knulli and TrimUI) downloads, asks once, then commits, tags, pushes and publishes the GitHub release with the files attached. `--dry-run` only checks; `--skip mac` (and win, brick) leaves a download out; the header of the script lists the rest.

## Documentation

Read it online at **https://jonphilpott.github.io/fez/**, or open `docs/manual.html` in a browser. It is one page: a first-sound walkthrough, the language, the voice, devices, playing, the handheld, the example patches, and a full word and register reference (generated from the code, so it cannot drift).

`CLAUDE.md` describes the layout of the source and the rules of the code, for anyone (or any agent) who works on it.

## Layout

    core/       the portable core: VM, registers, synth, devices, buffer, effects
    desk/       the desktop app (SDL2) and the shared screen code
    brick/      build script and launch scripts for the Brick
    test/       tests, including golden vectors
    tools/      manual generator, screenshot and rendering tools
    docs/       manual chapters, style, screenshots and the built manual.html
