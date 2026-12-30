# FEZ developer's guide

This guide is for people who want to change FEZ by hand: fix a bug, add a register or a word, or keep the code base in
order. It explains how the pieces fit, gives step-by-step recipes for the common changes, and describes every source file.

`CLAUDE.md` at the top of the repo is the short list of rules. This guide explains why they are there and how to follow
them. When the two disagree, the code is right; fix whichever text is wrong.

## Contents

1. [Ground rules](#1-ground-rules)
2. [Build, test, check](#2-build-test-check)
3. [The big picture](#3-the-big-picture)
4. [Core concepts](#4-core-concepts)
5. [The user interface](#5-the-user-interface)
6. [Recipes](#6-recipes)
7. [Testing](#7-testing)
8. [File-by-file reference](#8-file-by-file-reference)
9. [Glossary](#9-glossary)

---

## 1. Ground rules

- **Plain C99.** No compiler extensions, no clever macros, no tricks you would have to explain at 3am. Boring code is the
  goal.
- **libc, libm and SDL2 only.** The core (`core/`) uses libc and libm alone. SDL2 appears only in the four files that
  talk to the operating system (section 3). No other libraries, ever.
- **No `malloc` in the core.** The caller owns one `FezSynth` struct, and everything the synth needs lives inside it. That
  is what lets the same core run on a desktop, a Raspberry Pi and a microcontroller (the Daisy fork, `~/git/fez-h7`).
- **No OS calls in the core, and nothing that draws.** No files, no clocks, no threads, no printing. A screenless build
  must be able to use `core/` as it is.
- **One definition of each thing.** A register's address is written once (`core/reg_names.h`); its name, default and
  help line are written once (`core/tables.c`); a word's description is written once (`core/words.c`). Screens, the
  manual and the tests all read the same tables.
- **Comments teach.** Write them for a programmer who is new to C and to sound processing: say why, not only what. A long
  function gets numbered steps (`/* 1) ... */`, `/* 2) ... */`) so it reads as a roadmap.
- **Deterministic.** Given the same patch, the same random seed and the same sequence of calls, a run repeats exactly. A
  change that alters a run for the same inputs is a change in behaviour, even if it "only" moves a rounding. Look at such
  a change twice.

---

## 2. Build, test, check

You need a C compiler, `make` and SDL2 (`brew install sdl2` on a Mac, `libsdl2-dev` on Debian). With Nix,
`nix develop` gives a shell that has all three. Everything built goes into `build/`, which git ignores.

| Command | What it does |
|---|---|
| `make` | Builds the app, `build/fez`. |
| `build/fez [--brick \| --tablet \| --dap] [--fullscreen] [file.fez]` | Runs it: desktop, handheld, tablet or DAP face. |
| `build/fez --uitest` | Shows the UI toolkit's test page instead of the tabs. |
| `make test` | Builds and runs `build/test_core`. Must end `all tests ok`. |
| `make check` | The tests, a render of every example patch, a stress render, then both again built with the undefined-behaviour checker. Must end `check ok`. **Run it before you call any work done.** |
| `make render && build/render all` | Renders every example and prints peak, RMS, NaN and silence for each. |
| `build/render 3 10 out.wav` | Renders example 3 for 10 seconds to a WAV file you can listen to. |
| `make deskshot` / `padshot` / `tabshot` | Draws the desktop, handheld or tablet screens to `.ppm` pictures, with no window. |
| `make uishot` | Draws the UI toolkit's test page at every scale and in every theme, to `.ppm` pictures. |
| `tools/shots.sh` | Remakes the manual's screenshots in `docs/shots/` (converts with `sips`, ImageMagick, `pnmtopng` or Python's Pillow, whichever it finds). |
| `tools/clips.sh` | Remakes the manual's sound clips in `docs/audio/` by playing the code in the chapters. Needs `ffmpeg`. |
| `make manual` | Rebuilds `docs/manual.html`, `docs/quickstart.html` and `docs/cheatsheet.html`. |
| `make lib` | Builds `build/libfez.a`: the core and the screens, without SDL, for another program to embed. |
| `brick/build.sh` | Cross-builds for the TrimUI Brick inside Docker. |
| `tools/release.sh VERSION` | Makes a release (section 6.12). |

Two compiler settings matter:

- **`-ffp-contract=off`.** Compilers on ARM fuse `a*b+c` into one instruction by default. A fused multiply-add rounds
  differently, so the Lorenz attractor and the filters would give different numbers on a Mac and on a PC. Turning it off
  keeps every machine bit-for-bit the same, which is what makes the tests and the determinism rule work.
- **UBSan, not ASan, on the Mac.** `make check` builds `build/ubsan_test` and `build/ubsan_render` with
  `-fsanitize=undefined`, which stops at the first signed overflow, bad shift or out-of-range index. AddressSanitizer hangs
  on macOS here; use it on a Linux box if you need it.

What the checks cannot tell you: whether it sounds good. `render` catches silence, clipping, NaN (a "not a number" value
that spreads through every filter it touches) and runaway feedback. Everything else needs ears.

Before you commit on a Linux target, it is worth building once with gcc 14 in Docker: gcc warns about `snprintf` buffers
that might truncate, and clang on the Mac does not. Size such buffers for the worst case.

---

### Packaging

**Handheld**

Run `brick/build.sh` with Docker or Colima. It writes `dist/FEZ.pak`, `dist/knulli/ports/` and `dist/trimui/Apps/FEZ`.

**macOS**

    make mac-dmg VERSION=0.1.0     # dist/FEZ-mac-v0.1.0.dmg (or mac-zip for a zip)

**Windows**

    brew install mingw-w64         # once, on the Mac
    make win-sdl                   # once: SDL2's MinGW package, into ~/sdk
    make win-zip VERSION=0.1.0     # dist/FEZ-win-v0.1.0.zip, holding one FEZ.exe

**Library**

`make lib` builds `libfez.a`, the core and the screens without FEZ's own window, sound or MIDI, for a
program that brings its own. `make install-lib` (with `PREFIX=` like `make install`) puts it, the headers and `fez.pc`
in place, so that program builds with `pkg-config --cflags --libs fez`.

## 3. The big picture

```
                          ┌───────────────────────────── desk/ (screens: draw into a pixel array, no SDL) ──────┐
  keyboard, gamepad,      │  desk.c  tiles, tabs, global keys     tab_*.c  one screen each                     │
  touch, MIDI, OSC  ──►   │  pad.c   handheld buttons → desk keys touch.c  tablet deck → pad.c                 │
        │                 │  wordpick.c  word palette, trigpick.c trigger pop-up; setup.c F2 page, MIDI, OSC   │
        │                 └─────────────┬───────────────────────────────────────────────▲────────────────────┘
        │                     writes (under audio_lock)                         reads snapshot
        ▼                               ▼                                               │
  ┌──────────── PLATFORM (only these touch SDL / the OS) ─┐      ┌──────────── core/ (portable C, no malloc) ─────────┐
  │ main.c        window, events, main loop               │      │  FezSynth (fez.h): one struct, all the state        │
  │ host_devices.c setup, device changes, input polling   │      │                                                       │
  │ host_audio.c  audio device, callback, recording ring  │─────►│  control side: regs.c, vm.c, synth.c, devices.c    │
  │ midi.c        MIDI bytes in                           │ calls│     ticks every 5 ms                                │
  │ osc.c         UDP packets in and out                  │      │  audio side: audio.c, buf.c, filters.h              │
  └───────────────────────────────────────────────────────┘      │     one sample at a time, in chunks of 16           │
                                                                 └─────────────────────────────────────────────────────┘
```

### Two threads

FEZ runs on two threads, and almost every rule about where code may go follows from that.

1. **The audio thread.** SDL calls `audio_cb` (`desk/host_audio.c`) whenever the sound card wants more samples. It calls
   `fez_render_stereo`, which makes the sound **and also runs the control side**: every 5 ms of audio it calls
   `fez_tick`, which fires pulsers and runs blocks. So the code in your blocks runs on the audio thread. This thread must
   never wait: no disk, no `malloc`, no locks of its own. A stall is heard as a click or a gap.
2. **The main thread.** `main.c` reads events, updates the screens and draws a frame about 30 times a second. When it
   needs to **change** the synth (a key press, a patch load, a MIDI CC), it holds `audio_lock()`, which pauses the audio
   callback for that moment, so the callback never sees a change half made. Before releasing the lock, it copies the
   control state, meters and scope history for drawing. The delay and buffer views use `desk_wave` to read live samples
   in short batches under the lock. Pixel drawing runs outside the lock.

Recording to disk shows the pattern for anything slow: the audio thread copies samples into a ring buffer
(`rec_ring` in `host_audio.c`), and the main loop empties the ring into the file (`rec_tick`, `wavrec.c`). The OSC output
queue (`osc_out` in `FezSynth`) works the same way.

### Control side and audio side

Inside the core there are two halves, both in the one `FezSynth` struct.

- **The control side** runs in *ticks* of 5 ms (`TICK_CHUNKS` chunks of `CHUNK` samples, `core/audio.h`). Each tick,
  `fez_tick` (`core/synth.c`):
  1. works out which pulsers fire (timers that ran out, plus any `TRIG`ged last tick);
  2. runs every triggered block once: those in `s->trig` (set since the last tick by `fez_trigger`: RUN, a pad, a key,
     the automaton, Lorenz, MIDI) plus those in each firing pulser's set (`PBLK0`..`PBLK3`); then clocks the sequencer,
     Turing machine and grains if they listen to a firing pulser;
  3. moves time forward for the Lorenz attractor, the LFO, the slew generators, the pitch's glide and the control envelope (`advance`);
  4. recomputes `eff`, the effective value of every parameter (section 4.3).
- **The audio side** (`core/audio.c`) makes sound one sample at a time, but changes its parameters only once per chunk of
  16 samples (`begin_chunk`): it smooths each parameter towards `eff`, converts it to real units (Hz, seconds), and ramps
  gains across the chunk so a change never clicks. Per-sample work happens in `render_sample`.

The control side hands events to the audio side through two small queues in `FezSynth`: `buf_q` (buffer device events:
clear, trigger a grain, stop, record, change mode) and `gate_q` (envelope fired). They are ring buffers; when one is full
the new event is dropped, which is a bug guard, not a normal path.

### Where things may live

| Kind of code | Goes in | May use |
|---|---|---|
| Anything musical, any table | `core/` | libc, libm |
| Anything drawn or any key handling | `desk/` (not the platform files) | the core, `gfx.c` |
| Windows, sound devices, MIDI, sockets | `desk/main.c`, `host_devices.c`, `host_audio.c`, `midi.c`, `osc.c` | SDL2, OS calls |
| Patch files on disk | `desk/userpatch.c` only | stdio, `opendir` |
| Recordings on disk | `desk/wavrec.c` only | exclusive creation, then stdio |

The Makefile names the four platform files in `PLATFORM`. The tests and the picture tools build everything else, so a
screen that accidentally calls SDL fails to link in `make test`.

---

## 4. Core concepts

### 4.1 Registers

Every setting in FEZ is a numbered **register**: a 16-bit cell in `FezSynth.mem`, addresses 0 to `NUM_REGS - 1`. Code,
the CTRL screen, MIDI and the tests all go through two functions in `core/regs.c`:

- `fez_read(s, addr, block, &fault)` returns a register's value.
- `fez_write(s, addr, value, block, &fault)` sets it, clamped to its legal range.

Most registers are plain stored numbers. Some have side effects (`GATE` fires the envelope, `SQCLK` clocks the sequencer,
`CASTEP` steps the cellular automaton), some are read-only (`BWPOS`), and some read state that lives elsewhere (`CTR` is
the running block's run count). `fez_read` and `fez_write` are long `if` chains that sort these cases out, address range by
address range. A bad address sets `FAULT_ADDR` and reads as 0.

UIs and tests that do not care about faults use the wrappers `fez_reg_read` and `fez_reg_write`.

Registers hold 0..32767 unless they are signed (CV0..CV3, the scratch registers S0..S15, P0..P15, the OSC outputs and
a few device outputs). Three exceptions live outside `mem`:

- **LEVEL** (the master volume) lives in `master_level`, so blocks cannot write it; only the CTRL screen and the volume
  keys do.
- **TMBITS** (the Turing machine's shift register) lives in `tm.bits`.
- **MP0..MP15** (the modulation pots) are in `mem`, but only the host sets them, through `fez_set_pot`. A patch load
  leaves them alone, because they mirror knobs in the real world.

### 4.2 The register map and the tables

The **register map**, `core/reg_names.h`, is one `enum` of `REG_` constants: `REG_DLYTIME` is the address of `DLYTIME`.
It is grouped: each device owns one unbroken run of addresses (voice, mod voice, delay and spring, cellular, Lorenz,
sequencer, buffer, grains, pulsers, quantiser, Turing, keyboard ...). Numbered families are contiguous, so `REG_PBLK0 + n`
is the set of blocks pulser n triggers. Code never writes a bare number for an address.

The **tables** in `core/tables.c` say everything else about a register. Each is an array of small structs (the types are
in `core/tables.h`), and each count is worked out by the compiler (`sizeof TABLE / sizeof TABLE[0]`), so adding a row
can never leave a count stale.

| Table | One row says | Who reads it |
|---|---|---|
| `NAME_TABLE` | name ↔ address, for every register | the compiler (a word like `CUTOFF`), patch files, the CTRL list |
| `REG_LIMITS` | a run of addresses, the lowest and highest value, read-only or write-only or signed | `fez_read` and `fez_write`, and every bar and typed value on the screens |
| `PARAM_TABLE` | name, address, default, smoothing time | registers the audio side smooths, and every matrix destination |
| `HELP_TABLE` | a help line, 49 characters at most | the CTRL footer, the editor's help line, the manual |
| `SRC_TABLE` | a matrix source: name, register, group, help | the matrix, the MATRIX screen, patch files |

`HELP_TABLE` rows may use `#` for a family: `SQ#` covers SQ0..SQ7. The 49-character limit is the width of the Brick's
screen, and a test enforces it.

Patches store register and source **names**, not numbers. That is why moving a register to a new address breaks no saved
patch.

`REG_GROUPS` in `core/regview.c` gives the headings the CTRL list, the matrix and the manual show (VOICE, DELAY, ...):
each heading starts at a register address.

### 4.3 The modulation matrix and `eff`

The matrix holds up to `MAX_ROUTES` routes. A route says "add `weight / 32768` times SOURCE to DESTINATION". Sources are
the rows of `SRC_TABLE` (LFO, ENV, CV0..CV3, MP0..MP15, the Lorenz outputs, ...). A destination is any register in
`PARAM_TABLE` except `GATE`.

Once a tick, `fez_compute_eff` (`core/synth.c`) works out every parameter's **effective value**: the register plus every
route aimed at it, clamped to the register's range. The result goes into `eff[addr]`. If the quantiser is on, it snaps
`eff[REG_PITCH]` to the scale here, so the voice hears the snapped pitch while the register keeps the raw one.

The rule: **the voice, the effects and the devices read `eff`, never the raw register.** If you read `mem[REG_X]` where
you meant `eff[REG_X]`, modulating X will do nothing and nobody will notice until a user does. The audio side reads
`eff` through its smoothed copies: `P(s, REG_X)` in `audio.c` is `audio.sm[param_index[REG_X]]`.

PITCH has one step more: the matrix adds to `s->glide`, which follows the register over the time in `GLIDE`, not to the
register itself (`advance_glide`). So a vibrato is not slowed by the glide. A patch load calls `fez_settle`, which puts the
glide on PITCH before working out `eff`, so nothing slides in from the last patch.

One subtlety: `eff` is up to a tick old. When a block writes `ATK` and fires `GATE` in the same run, the envelope must
see the new attack at once, so `fez_fire_gate` asks `fez_modulated_now` instead.

### 4.4 The VM and the language

The language is a small Forth: words act on a stack of 16-bit numbers. The machine is in `core/vm.c` and knows nothing
about the synth; everything it needs comes through four callbacks in `VmHost` (read, write, route, random). That is what
lets `test_vm.c` test it on its own.

- A **block** is a program of at most `BLOCK_SLOTS` (128) **slots**. A slot is one number or one operation. There are
  `NUM_BLOCKS` (16) blocks. There are no user-defined words.
- `vm_compile` turns source text into slots. **Every token is exactly one slot.** That is why a typed `-5` is a compile
  error (it would need two slots, 5 and NEG): you write `5 NEG`. Literals are 15-bit and unsigned. Note names (`C4`,
  `F#3`) and register names compile to a single number.
- `vm_run_block` runs a block to the end, or until `YIELD`, or until `STEP_CAP` slots have run (which stops endless
  loops and sets `FAULT_CAP`). A fault such as stack underflow stops the block until its source is set again.
- Arithmetic **saturates**: `+`, `*`, `INC` and `DEC` stick at -32768 and 32767 instead of wrapping round. A wrapped
  value in a sound parameter is a loud jump; a stuck one is just a limit. `F*` multiplies fractions (32768 is 1.0).

Each operation appears in four places, in the same order:

1. the `OP_` enum in `core/vm.h`;
2. `OP_NAMES` in `core/vm.c` (the spelling the compiler matches);
3. a `case` in `exec` in `core/vm.c` (what it does);
4. a row of `WORD_TABLE` in `core/words.c` (its stack picture and description, for the manual, the palette and the
   editor's help line).

A test checks that `WORD_TABLE` and `OP_NAMES` agree, row by row.

### 4.5 Numbers

- **Pitch** is 8.8 fixed point: semitones times 256, so MIDI note 60 (C4) is 15360. Fractions of a semitone are the low
  8 bits. `pitch_hz` in `core/scales.c` turns it into Hz.
- **Curves.** A register is 0..32767; `core/scales.c` turns that into a real quantity with one function per curve
  (`atk_sec`, `cut_hz`, `dly_sec` ...). Most are exponential, so equal steps of the knob sound like equal steps. One
  definition per curve: if two places need the same conversion, they call the same function.
- **Rounding.** `fez_round` rounds halves up (C's `round` rounds -0.5 to -1, which makes negative values land one step
  lower than positive ones). `fez_floor_div` divides rounding towards minus infinity for the same reason.
- **Fast maths.** `core/fastmath.h` has cheap stand-ins for `sin` and `tanh` in the per-sample code, where the C
  library's exact versions cost too much. Use them only in the audio path; elsewhere the exact ones are fine.

### 4.6 Patches and patch files

A **patch** is the whole setup: block code, register values, routes, pulsers, device settings. There are two kinds.

- **Example patches** are C data in `core/examples.c`, one `PatchDef` each (type in `core/tables.h`). `fez_load_patch`
  loads one.
- **Patch files** are plain text, written and read by `core/patchfile.c`. The format is at the top of
  `core/patchfile.h`. A file stores only registers that differ from the defaults, by name.

Because a file leaves out anything at its default, **changing a default changes the sound of every old file that relied
on it.** So a changed default or meaning needs a version bump (`PATCH_FILE_VERSION`) and a conversion in
`old_defaults` (`core/patchfile.c`) that puts the old value back for older files. The version history is in the comment beside
`PATCH_FILE_VERSION`; read it before you add a step. Section 6.6 has the recipe.

---

## 5. The user interface

### 5.1 One code base, four faces

There is one UI. The handheld, the tablet and the DAP are the desktop screens shown in a different way, not separate programs.

- **Desktop** (`desk.c`): the window is split into tiles (up to `MAX_TILES`), each showing one tab. `Ctrl+Tab` cycles
  `DESK_LAYOUTS` layouts. It is built for a keyboard.
- **Handheld** (`fez --brick`, `pad.c`): one full-screen tile at 256x192 or more. The Brick has buttons, not a keyboard,
  so `pad.c` turns each button into a key the desktop tab already understands and calls `desk_key` or `desk_text`. A fix
  to a desktop tab is therefore a fix to the handheld too.
- **Tablet** (`fez --tablet`, `touch.c`): the handheld's screens on top of a deck of touch controls. A finger on the deck
  becomes the same call a button makes, through `pad.c`. The tablet has no tab bar; the PAGE control changes screen.
- **DAP** (`fez --dap`, `touch.c` too): for music players with only a touch screen. The handheld's screens, tab bar and
  menu, over a drawing of the handheld's own buttons (`DAP_PAGE`). `Desk.dap` is set, not `Desk.tablet`. The D-pad
  follows a thumb that rolls from arrow to arrow (`roll_dpad`), and the STICKS circle is played with a finger.

The rule that keeps this working: **never write a second version of a `pad.c` behaviour in `touch.c`; ask `pad.c`.**
Functions like `pad_caption`, `pad_deck_actions` and `pad_menu_choose` exist so the deck can do exactly what the buttons
do.

### 5.2 Drawing

Every screen draws into a `Canvas`, a plain array of 32-bit pixels (`desk/gfx.h`). `gfx.c` has a handful of
primitives: fill, frame, line, and text in the 5x8 pixel font `FONT5` (in `core/tables.c`, so the manual can draw
headings with it). Tabs mostly use the `view_*` helpers in `desk.c`, which work in character cells inside a tile.

Every screen is built from the UI toolkit in `desk/ui.c` (`ui.h` explains it): one ink on black, shaded panels behind
moving pictures, and a set of controls that all share one style. A page is laid out with a `UiPage`: `ui_begin` (or
`ui_begin_view` for a tile, or `ui_begin_on` for another canvas at its own scale, which the tablet's deck uses) starts it,
`ui_columns` and `ui_fit_labels` set the columns, `ui_group` adds a heading with a dotted rule, `ui_row` gives a label and
value and hands back the place for the control, `ui_take` reserves a block of rows for a picture, and `ui_gap` and
`ui_rule` space and divide. The controls draw into the place a row gives: `ui_bar`, `ui_span_bar` (a bar with a start and
an end), `ui_meter`, `ui_selector`, `ui_blocks` (the 16 block cells; `ui_block_set` and `ui_block_dots` are the small
forms), `ui_checkbox`, `ui_button`, `ui_vslider`, `ui_chip`, `ui_text`, `ui_item` and `ui_lines`, `ui_glyphs` (code
shades), `ui_panel` and `ui_panel_round` (the shade behind a picture, square or a disc), `ui_scrollbar`, `ui_box` and
`ui_underline` (marks), `ui_sub_tabs` and `ui_tab_bar`, `ui_hints` and `ui_help_line` (the status line), and the pop-ups
`ui_popup_frame`, `ui_popup_groups`, `ui_popup`, `ui_popup_note` and `ui_alert`. The toolkit only draws; a tab still
records where things went for a finger (`Desk.list`, `Desk.drag`; the drag's `curve` says how a finger maps to a value, 3
being the cube curve of a route weight). A control a page needs that the toolkit lacks goes into `ui.c` first, never
into the page. A page also gives its selected row's help to the status line with `desk_page_help`, and never draws help
text itself. `build/fez --uitest` shows every control in every state on one page, and `make uishot && build/uishot` draws
that page at every scale and in every theme; look at those after any change to `ui.c`.

The screen is one ink on black: white, amber or green (the setting `Setup.mono`). Screens draw with colour indexes,
and `gfx_colour` turns each straight into its shade of the ink: a level from one table, `FEZ_MONO_LEVEL` (`desk/palette.c`,
beside the inks `FEZ_INK` and their names). Nothing recolours the picture afterwards. For a shade between the six (the
scope's halo, the Lorenz trail) use `gfx_shade(level)`. There are six:

| Index | Brightness | Job |
|---|---|---|
| `COL_FG` | 1 | the ink: text, outlines, fills, selection (by inverting) |
| `COL_MID` | 0.72 | code only: number literals and note names in the editor (`UI_T_MID`, `UI_MIDTEXT`) |
| `COL_DIM` | 0.56 | help, comments, disabled rows |
| `COL_LINE` | 0.42 | dotted rules, dead cells, axes |
| `COL_PNL` | 0.06 | the shade behind a moving picture |
| `COL_BG` | 0 | the ground, and text on an inverted shape |

Nothing is told apart by hue. Selection and "on" are inverted shapes, and errors are marked by shape (a box, an alert).
`gfx.c` also has `gfx_dots` and `gfx_checker` for the dotted rules and the shade patterns; there is no `gfx_panel` (use
`ui_popup_frame`) and no `view_scrollbar` (use `ui_scrollbar`).

`main.c` uploads a frame only when the picture changed (it compares the pixels with the last frame). So anything that
animates must change the picture; a blinking cursor that redraws the same pixels will not blink.

### 5.3 How a key reaches a tab

1. SDL reports a key. `main.c` turns it into a `KEY_` code and modifier bits (`desk/desk.h`), takes `audio_lock`, and
   calls `desk_key` (or `desk_text` for a printable character). On the handheld it calls `pad_button` instead, which
   calls `desk_key` in turn.
2. `desk_key` (`desk.c`) handles the keys that work everywhere: Ctrl+arrows between tiles, Ctrl+`[` `]` between tabs,
   help, setup, quit. Overlays (F1 help, F2 setup, the word palette) take keys first while they are open.
3. Anything else goes to the focused tile's tab through the `TABS` table in `desk.c`: one row per tab with its name,
   draw function, key function, text function and the hint line shown at the bottom.

Plain `[` `]` change page inside a tab; Ctrl+`[` `]` change tab. **F1 help lists every key** (`desk/help.c`), so a new
key needs a line there too.

### 5.4 The handheld's buttons

`pad.c` has one row per screen in `SCREEN_RULES`. A row gives, for each of A, B, X and Y, the caption shown on screen, a
one-word hint, and the action (`DO_KEY` sends a key, `DO_TEXT` sends a character, `DO_HELD` acts as a modifier while
held, and so on). Anything a screen can do that no button reaches goes in that screen's menu actions, the `A_*` tables
near the top of `pad.c` (`A_EDITOR`, `A_BUFFER` ...). The tablet's deck reads both.

### 5.5 The word palette

`wordpick.c` is the editor's palette of words and the number dial. The handheld and tablet build programs by picking
words instead of typing them; the desktop opens the same palette with F3. Its lists (`P_MTH`, `P_FLW`, ...) near the top
of the file name the words in each group. A new VM word should be added to the right list, or users of the handheld
cannot reach it.

### 5.6 Settings

Per-machine settings (screen colour, text size, audio device, MIDI input, which CC moves which pot) live in
`~/FEZ/setup.txt`, written and read by `setup.c`. They are never stored in patches. There is no autosave: a patch
changes on disk only when the user saves it.

---

## 6. Recipes

Each recipe lists the steps in order. After any of them, run `make check`. If the change shows in the manual, run
`make manual` too.

### 6.1 Add a register

The model is commit `a94916a` (BWKP). Read its diff: it is ten files and 41 lines.

1. **Address.** In `core/reg_names.h`, give it the next free address in its device's group. Do not open a gap or borrow
   another group's address.
2. **Name.** Add a row to `NAME_TABLE` in `core/tables.c`. Without it the compiler, patch files and the CTRL list cannot
   see the register.
3. **Limits.** Add a row to `REG_LIMITS` in `core/tables.c`, in address order, or widen the row of its neighbours if it
   has the same range. Writes are clamped to it and every screen draws its bar over it. A test fails if a named register
   has no row.
4. **Parameter?** If the audio side should smooth it, or it should be a matrix destination, add a row to `PARAM_TABLE`
   with its default and smoothing time in seconds (0 for a switch). Check that `PARAM_COUNT` is still at most
   `PARAM_MAX` in `core/audio.h`; a test says so if not.
5. **Help.** Add a row to `HELP_TABLE`: 49 characters at most.
6. **Behaviour.**
   - A register that only holds a value needs nothing in `regs.c`: `fez_write` clamps it to its limits and stores it.
   - A register with a side effect, or whose value is worked out when it is read, needs its own line in `fez_write` or
     `fez_read` (`core/regs.c`).
   - Read it where it acts, through `eff` (control side) or `P()` (audio side). For the buffer device, `service_events`
     in `audio.c` copies values into `BufCfg`.
7. **Screen.** If it belongs on a device screen, add a row to that tab's settings list (`TAPE[]` in `tab_buffer.c`, for
   example). Every register appears on CTRL without any work.
8. **Manual.** Describe it in the right chapter in `docs/chapters/`. The register reference and the list of
   modulation sources are generated from the tables.
9. **Test.** Add a check to the test file for its area. If it is a matrix destination of a new kind, route to it in a
   test and check the route has an effect.
10. **Default.** Choose a default that leaves old patches sounding as they did (BWKP's 0 means "plain overwrite", which is
   what happened before it existed). If you cannot, see 6.6.

### 6.2 Add a word to the language

The model is commit `1743815` (DJNZ).

1. Add `OP_NAME` to the enum in `core/vm.h`, just before `OP_COUNT`.
2. Add its spelling to the end of `OP_NAMES` in `core/vm.c`.
3. Add a `case` to `exec` in `core/vm.c`. Use the `POP` and `HALT` macros there; saturate results with `sat`; read and
   write registers only through `vm->host`.
4. Add a row to `WORD_TABLE` in `core/words.c`, in the same position: name, stack picture, a sentence or two. Write the
   stack picture carefully: fault messages ("! needs 2, stack had 1") count its items through `takes()` in `vm.c`.
5. Add it to the right list in `desk/wordpick.c` so the palette offers it.
6. Add tests to `test/test_vm.c`, including the edge cases (empty stack, a value at the limits).
7. Explain it in `docs/chapters/12_language.html`, and in the glossary if it brings a new term. Update the word count in
   `README.md`.

### 6.3 Add a matrix source

1. Add a row to `SRC_TABLE` in `core/tables.c`: name, the register it reads, its group and a help line. Add it at the end
   unless the group order matters; patch files store source names, so the row number is free to change.
2. Raise `NUM_SOURCES` in `core/fez.h` (a test checks it against `SRC_COUNT`).
3. If the value is not simply `mem[addr]`, add a line to `source_value` in `core/synth.c` that scales it to
   -32768..32767, with "around the middle" at 0.
4. Update the tests in `test_core.c` that check source positions, if you moved any.

### 6.4 Make a new register a matrix destination

A register becomes a destination by having a `PARAM_TABLE` row. Then make sure the code that acts on it reads `eff` (or
`P()`), not `mem`. Add a test that routes a source to it and checks the effect; this is the test the rule "a test routes
to each new kind" in `CLAUDE.md` asks for.

### 6.5 Add an example patch

1. Add a `PatchDef` to `PATCH_TABLE` in `core/examples.c`. Name registers with `REG_` constants and route sources by
   their `SRC_TABLE` names. Keep `presets` under `PATCH_MAX_PRESETS`.
2. Update the count check in `test_tables` (`test/test_core.c`).
3. `make check`: `test_patchfile` writes every example to a file and reads it back, and `render all` checks it is not
   silent, clipped or NaN.
4. Listen to it: `build/render N 30 out.wav`.
5. Add its walkthrough to `docs/chapters/11_examples.html`.

### 6.6 Change a default or a meaning

1. Change the default in `PARAM_TABLE` (or the meaning in code).
2. Raise `PATCH_FILE_VERSION` in `core/patchfile.h`, and add to the history in its comment: the version, what changed,
   the date.
3. In `old_defaults` (`core/patchfile.c`), add a line like
   `if (version < 7) fez_reg_write(s, REG_X, OLD_DEFAULT);`. It runs **before** the file's own `reg` lines are applied, so
   an old file that left X out gets the value it was made with. A changed meaning (a renumbered switch) needs a mapping
   after the lines are read: add a step to `convert_old`; see the BWSRC conversion there for the model.
4. Check the example patches still sound as intended: they set registers directly, not through a file.
5. Add a test to `test/test_patchfile.c` that reads an old-version file and checks the converted value.

### 6.7 Add a heading to the CTRL list

Add one row to `REG_GROUPS` in `core/regview.c`: the heading's name and the first register under it. The CTRL list, the
matrix's destination list, the editor's palette and the manual all read it.

### 6.8 Add a key to a desktop tab

1. Handle it in the tab's `tab_X_key` (or `tab_X_text` for a character).
2. Add it to the tab's hint in the `TABS` table in `desk.c` if it fits, and to F1 help in `desk/help.c`.
3. Give the handheld a way to it: a button in that screen's `SCREEN_RULES` row, or a menu action in its `A_*` table in
   `pad.c`. The tablet's deck then gets it too.
4. Add a test to `test/test_pad.c` that presses the button and checks the result.

### 6.9 Add a button or menu action on the handheld

Change the screen's row in `SCREEN_RULES` (or its `A_*` table) in `pad.c`. Never add the behaviour in `touch.c`: the
deck reads these tables. Run `make padshot tabshot` and look at the pictures; captions must fit.

### 6.10 Add a screen (a tab)

This is rare and touches many files; read how SEQ (`tab_seq.c`) is wired first.

1. Add `TAB_X` to the enum in `desk/desk.h`, and a row to `TABS` in `desk.c`.
2. Write `tab_x.c` with draw, key and text functions, declared in `desk.h`. Build the page from the toolkit (section 5.2): a
   `UiPage`, `ui_group` and `ui_row`, the controls, and `desk_page_help` for the selected row's help. Record each row's
   place in `Desk.list` (and bars in `Desk.drag`) and write a `tab_x_tap` so fingers work.
3. Add a `SCREEN_RULES` row and an `A_*` table in `pad.c`.
4. Check the tablet's deck (`touch_layout`) and `desk_tab_shown`.
5. Add a picture in `tools/padshot.c` and `tools/shots.sh`, a section in the manual, and an entry for the new file in
   the file list of this guide (`make check` fails without it).

### 6.10a Add a control to the toolkit

1. Write the control in `desk/ui.c` and declare it in `ui.h`, drawing only with the palette in section 5.2 and showing
   "selected" and "on" by inverting. Take a `UiPage` and the place a row gave; give back any rectangle a finger needs.
2. Show it in each state (plain, selected, off, on) on the test page, `desk/uitest.c`.
3. `make uishot && build/uishot`, and look at every scale and theme, including the handheld.
4. Use it from a page, and add the tap in the page's `tab_X_tap` using the rectangle it returned.

### 6.11 Edit the manual

The printable guides share `docs/quickstart_template.html`. Edit `quickstart_body.html` or `cheatsheet_body.html` and check the print preview on Letter and A4. Keep section IDs stable for bookmarks and search. Use decimal constants in examples so readers can enter them on the handheld dial.

1. Edit the hand-written chapter in `docs/chapters/`. Follow the explaining style: whole sentences, jargon defined on
   first use, code in `<code>`, stack contents in `<span class="stack">`, and a line of code taken apart as an `<ol>`
   with "Stack: ..." after each step. The walkthroughs in `11_examples.html` are the model.
2. Code in `<pre class="fez">` is compiled when the manual builds; a block that does not compile stops the build. Keep
   each chapter's "Try it" result true.
3. Handheld-only notes go in `<div class="handheld">` or `20_handheld.html`. Tablet controls live in `21_tablet.html`. Element ids must be unique across the whole page.
4. The lessons (chapters 3 to 9) build one patch, Harbour. If its code changes, change every lesson that shows it, `docs/harbour.fez` and the
   listing in `23_patches.html`, then run `tools/shots.sh`: the lessons' pictures are drawn from that file.
5. If you changed code in a lesson or a recipe, run `tools/clips.sh`, which plays the chapters' own code to make the sound clips. A new
   recipe needs a few lines in `docs/audio/clips.txt` and an `<audio>` in the chapter.
6. `make manual`. Never edit `docs/manual.html` or either printable page by hand: they are generated.

### 6.12 Make a release

Use `--skip mac`, `--skip win` or `--skip brick` to omit a build. See `tools/release.sh` for options.

1. Write release notes that cover **every commit since the last tag** (`git log $(git describe --tags --abbrev=0)..`),
   not only the work you remember.
2. Run `tools/release.sh VERSION --notes notes.md`. It bumps `VERSION`, runs the tests, rebuilds the manual, builds the
   Mac, Windows and Brick downloads, then asks once before it commits, tags, pushes and publishes. `--dry-run` shows what
   it would do. If a build fails, it puts `VERSION` and the manual back.
3. To build on two machines, run step 2 on Linux: the Mac app is left out automatically. Then on the Mac run
   `tools/release.sh VERSION --attach`. It checks out the tag, builds the downloads the release lacks (the Mac app),
   uploads them to the existing GitHub release, and returns to your branch. A file already on the release is never
   rebuilt; delete it from the release first to replace it.

### 6.13 Add a trigger source

1. Give it a register in its device's group in `core/reg_names.h` (a set of blocks, named `...BLK`), and rows in
   `NAME_TABLE` and `HELP_TABLE`. A set is not in `PARAM_TABLE`: it holds all 16 bits, so it is signed.
2. Add a row to `TRIG_SOURCE_TABLE` (`core/tables.c`): its short name, the register, what it waits for, and which row of
   the block pop-up it sits on. `fez_read`/`fez_write`, `fez_block_sources`, the pop-up and the editor's source list all
   read that table.
3. Where the event happens in the core, call `fez_trigger(s, s->mem[REG_X])`. The blocks run at the next tick.
4. Give its settings page a `BLOCKS` row (see the CELLULAR page in `tab_devices.c`), so Enter opens its pop-up.
5. Add a test in `test/test_vm.c` that the event triggers the set, and a line to the table in the manual's
   chapter 5 (`#triggers`).

---

## 7. Testing

There is no test framework. `test/test.h` defines a counter and a `CHECK(cond, msg)` macro that prints `FAIL: msg` and
counts. `test/test_core.c` holds `main`, which calls one `test_*` function per file and ends `all tests ok` or
`N test(s) failed`. Tests run from the repo root.

| File | What it covers |
|---|---|
| `test_core.c` | The tables agree with each other: no two parameters share an address, help lines fit, every name has help, `WORD_TABLE` matches `OP_NAMES`, every example route names a real source. |
| `test_vm.c` | The compiler and interpreter: what compiles, one token per slot, every word's behaviour and edge cases. |
| `test_patchfile.c` | Every example survives a write and read unchanged; old file versions convert. |
| `test_audio.c` | Things a machine can hear wrong: a mono spring, loops that grow without bound, the buffer device's modes. |
| `test_play.c` | Keys and sticks in, notes out; a long random run of gestures checking what must always hold. |
| `test_pad.c` | Handheld buttons do the right thing in the desktop UI behind them. |
| `test_touch.c` | The tablet's layouts and labels fit; fingers do what they should. |
| `test_setup.c` | Settings survive a write and read; MIDI bytes move the pots in each mode. |

To add a test, put a `CHECK` in the file for its area. A new file needs its function declared in `test.h` and called
from `main`; the Makefile picks up every `test/*.c` on its own.

For screens, the picture tools are the test: `make padshot && build/padshot 1 /tmp/x` writes one picture per handheld
screen, which you open and look at. For sound, `build/render` and your ears.

---

## 8. File-by-file reference

Each file starts with a comment that explains it; read that first. The entries here say what the file owns, what you
are likely to touch, and what to watch for.

### core/: the synth

**`fez.h`** The one public header. Defines `FezSynth`, the single struct that holds all of a synth's state, and
declares every public function. Read its opening comment and the struct's field comments before anything else. The
large sound buffers are in `FezRings`, which a small machine can place in slow external memory (`FEZ_EXTERNAL_RINGS`).

**`rate.h`** `FEZ_SAMPLE_RATE`, 48 kHz. Every time constant derives from it.

**`reg_names.h`** The register map: one `REG_` constant per register, grouped by device (section 4.2). Edited by hand.

**`tables.c`, `tables.h`** `PARAM_TABLE`, `NAME_TABLE`, `REG_LIMITS`, `HELP_TABLE`, `SRC_TABLE`, the `HZ_TAB` and `JUST88` pitch
tables, and the pixel font `FONT5`. `tables.h` holds the struct types, including `PatchDef`.

**`examples.c`** The example patches, `PATCH_TABLE`, as C data. Keep `docs/chapters/11_examples.html` in step.

**`regs.c`** The register file: `fez_read`, `fez_write`, `fez_reg_limits`, `fez_reg_clamp` and `fez_reg_name`, the matrix's
`fez_set_route` and `fez_remove_route`, `fez_source_index`, `fez_set_pot`, the OSC output queue, and the small number
helpers `fez_clamp`, `fez_round`, `fez_floor_div` and `fez_i16`. When a register misbehaves, start here.

**`synth.c`** The control side. `fez_init`, `fez_load_patch`, `fez_load_blank`; the keyboard device (`fez_note_on`,
`fez_note_off`); the matrix (`source_value`, `fez_compute_eff`); and the clock, `fez_tick` with its helper `advance`.
The VM's host callbacks (`host_read` and the rest) connect the VM to the register file here.

**`vm.c`, `vm.h`** The language: `vm_compile` (text to slots), `exec` (the interpreter, one `case` per word),
`vm_run_block`, fault messages (`vm_fault_text`), note-name parsing and `hz_to_pitch`. `vm.h` holds the `OP_` enum, which
must match `OP_NAMES` in order. Knows nothing about the synth.

**`words.c`, `words.h`** `WORD_TABLE`: each word's stack picture and description, in `OP_NAMES` order. The interpreter is
the authority; if a description disagrees with `exec`, the description is wrong.

**`devices.c`** The cellular automaton (`fez_ca_*`), the Lorenz attractor (`fez_lz_*`), the step sequencer
(`fez_seq_clock`), the quantiser and scales (`fez_quantise`, `fez_scale_degree`, `fez_colour_degree`), and the Turing
machine (`fez_tm_step`, `fez_tm_out`). Control side only.

**`audio.c`, `audio.h`** The audio side: oscillators, wavefolder, mixer, lowpass gate, mod voice with its ladder filter and gate (both gates are one `Vactrol`, run twice),
tape delay, spring and Fezverb, compressor and master level. The signal-flow diagram is at the top of `audio.c`.
`begin_chunk` runs once per 16 samples (and calls `fez_tick` every `TICK_CHUNKS`); `render_sample` runs once per
sample; `fez_render_stereo` and `fez_render` are the entry points. `audio.h` holds the `Audio` struct and its size
constants. Only `audio.c` touches `Audio`'s fields. A NaN in the output silences it and empties the effects at the next
tick, so one bad sample cannot ring forever.

**`buf.c`, `buf.h`** The buffer device: one circular tape, one write head, eight read voices (taps or grains).
`buf_process` is called once per sample from `audio.c`; `BufCfg` is the settings it reads, filled by `service_events`.

**`filters.c`, `filters.h`** The one-pole lowpass, the state-variable filter and the Moog-style ladder. The per-sample
steps are `static inline` functions in the header (a function call per sample would cost more than the filter); the
coefficient functions, run once a chunk, are in the `.c` file.

**`fastmath.h`** Cheap `sin` and `tanh` for the per-sample path, and why the library versions are too slow there.

**`scales.c`, `scales.h`** One function per curve from a register value (0..32767) to real units: `pitch_hz`, `cut_hz`,
`atk_sec`, `dly_sec` and the rest. Used by both sides.

**`play.c`, `play.h`** What a key or a stick plays: the keyboard device's computer keys (`play_key`, with swell) and the
gamepad stick and D-pad as a scale (`play_stick`, `play_dpad`). Pure core code, no screen, so `test_play.c` can test it.

**`regview.c`, `regview.h`** Listing, formatting and editing registers for every screen: `regview_list`,
`regview_fmt_param` (a value in units: "440Hz", "1.2s"), `regview_step` (how big a Left/Right step is), `regview_help`
(a register's help line), `regview_token_kind` (how the editor shades a token), `REG_GROUPS`, the CTRL headings, and the typing
and weight functions: `regview_has_units` and `regview_parse_param` (the inverse of `regview_fmt_param`: a typed number
in the units shown), `regview_has_setting_units` and `regview_parse_setting` (the same for a device page's settings),
`regview_is_pitch`, and `regview_fmt_weight`, `regview_parse_weight` and `regview_step_weight` (a matrix route's weight in
its destination's units, and how far Left/Right steps it).

**`patchfile.c`, `patchfile.h`** A patch as text and back: `patchfile_write`, `patchfile_read` (with every old-version
conversion), `patchfile_info`. The file format and version history are in the header. Pure functions on memory; the
caller holds the audio lock.

### desk/: the screens and the platform

**`main.c`** *(platform)* The SDL front end: command-line flags, the window, the event loop, key and button mapping
(`key_to_button` for the handheld), and the frame upload that skips unchanged frames. Owns the
global `synth` and `desk`. Its opening comment explains the threads.

**`host_devices.c`** *(platform)* Loads and saves setup, scans devices, applies all pending device changes and polls
MIDI and OSC with a per-pass limit. The setup page releases the audio lock for device discovery.

**`host_audio.c`, `host.h`** *(platform)* The audio device (`open_audio`), the callback `audio_cb` that renders the
synth, the mute fade, the scope ring and meters, the recording ring (`rec_tick`, `rec_stop`) and the speed test
(`run_bench`). `audio_lock` and `audio_unlock` are here. `host.h` connects the main loop, audio and device setup.

**`midi.c`, `midi.h`** *(platform)* MIDI input, one version per OS (CoreMIDI, Linux device files, winmm). Only lists
inputs and passes on raw bytes; `desk_midi_bytes` in `setup.c` decides what they mean.

**`osc.c`, `osc.h`** *(platform)* OSC over UDP: a socket on 127.0.0.1 for input, one for output. Passes whole packets;
`desk_osc_packet` and `desk_osc_encode` in `setup.c` handle their contents.

**`desk.c`, `desk.h`** The desktop frame: layouts and tiles, focus, the `TABS` table, the status bar, the keys that work
everywhere (`desk_key`), and the `view_*` drawing helpers every tab uses. `desk.h` is the big shared header: the `Desk`
struct, the `KEY_` and `TAB_` enums, and every tab's function declarations. Every function must be called with the audio
callback locked out.

**`gfx.c`, `gfx.h`** The canvas and drawing primitives, the ink and its shades (`gfx_colour`, `gfx_shade`, `gfx_mono`) and the phosphor
glow (`gfx_phosphor`). Knows nothing about SDL.

**`palette.c`, `palette.h`** The `COL_` names; the three inks (`FEZ_INK`, `FEZ_INK_NAMES`),
the glass grey they are blended from and each entry's level of the ink (`FEZ_MONO_LEVEL`). The manual's dark
page takes its shades from here too (`palette_css` in `tools/manual.c`); its light page's are in `docs/style.css`.

**`ui.c`, `ui.h`** The UI toolkit: every control in the one style, and the `UiPage` that lays a page out in rows (section 5.2).
Sizes are written at text scale 1 and multiplied by the scale. Only draws; knows nothing about tabs.

**`uitest.c`** The toolkit's test page (`fez --uitest`, `build/uishot`): each control in each state, nothing working.

**`help.c`** The F1 help page: two tables of keys, `LEFT` and `RIGHT`. Keep it in step with every key.

**`setup.c`** The F2 setup page and `~/FEZ/setup.txt` (`setup_read`, `setup_write`); MIDI bytes to pots
(`desk_midi_bytes`); OSC packets in and out; the speed test's request.

**`tab_editor.c`** The EDITOR tab: a text editor for the 16 blocks, with undo, completion, a help line for the word
under the cursor, and the chip view the handheld and tablet use. Text reaches the synth only when applied
(Ctrl+Enter), so a half-typed program never changes the sound. The largest screen file.

**`tab_patches.c`** The PATCHES tab: the user's patches and the examples, load, save, delete, a new blank patch, and the
confirm questions.

**`tab_values.c`** The CTRL tab: every register in one scrolling list under `REG_GROUPS` headings, with fine, held and
coarse steps and typed values.

**`tab_devices.c`** The DEVICES tab (Lorenz, cellular, Turing, quantiser pages), plus the KEYS and STICKS tabs,
which are single pages drawn by the same code (`page_draw`, `page_key`). Each page's settings are a `Setting` list.

**`tab_fx.c`** The FX tab: three pages (DELAY with the tape picture, SPRING, LEVEL with the master level and three
meters), each a table of `FxItem` rows drawn with the toolkit; `tab_fx_tap` finds a row from where it was last drawn.

**`tab_play.c`** The playing pages' drawing (the piano on KEYS, the circle on STICKS) and the gamepad's sticks and
buttons everywhere (`desk_gamepad_axis`, `desk_gamepad_button`). What a gesture plays is in `core/play.c`.

**`tab_buffer.c`** The BUFFER tab: the tape page (`TAPE[]` settings) and the eight voices.

**`tab_pulsers.c`** The PULSERS tab: a table of the four clocks (on/off, rate, and the `SQPUL`, `TMPUL` and `GRPUL` bits), then a grid of the blocks each triggers (`PBLK0`..`PBLK3`).

**`tab_seq.c`** The SEQ tab: eight steps, each a pitch and an on/off.

**`tab_matrix.c`** The MATRIX tab: the routes, source and destination pickers, weights.

**`tab_scope.c`** The SCOPE tab: the output waveform (from the scope ring) and a list of registers that changed lately.
Display only.

**`pad.c`, `pad.h`** The handheld's buttons: `SCREEN_RULES` (one row per screen), the menu and its `A_*` action tables,
key repeat, and the functions the tablet's deck asks (`pad_caption`, `pad_deck_actions`, `pad_menu_choose`). The button
map is in `pad.h`'s opening comment.

**`touch.c`, `touch.h`** The tablet's touch deck and the DAP's: `touch_layout` (the one source of every control's rectangle),
`touch_down` / `touch_move` / `touch_up`, and `touch_draw`. Taps on the screen part go through `desk_tap` and
`desk_drag`, using where things were last drawn.

**`trigpick.c`** The trigger pop-up, every UI's: one source's set of blocks (`trigpick_open_source`: a pulser, CA, LZ,
KB or a pad) or one block's sources (`trigpick_open_block`, the editor's Ctrl+B). It reads `TRIG_SOURCE_TABLE`
(`core/tables.c`), so a new source appears in it by itself. While it is open, `desk_key`, `desk_text` and the handheld's
buttons go to it first. The tablet does not draw the box: `touch.c` shows the same cells as a row of boxes on its deck
(`trigpick_cells`, `trigpick_cell_name`, `trigpick_cell_on`, `trigpick_toggle`), and a finger on the screen closes it.

**`wordpick.c`, `wordpick.h`** The word palette and number dial (F3 on the desktop, A in the handheld editor, the
tablet's editor deck). Its word lists are near the top. It never edits text itself; it calls the editor.

**`userpatch.c`, `userpatch.h`** The only code that reads or writes patch files on disk: list, read, write, import,
delete in `~/FEZ/patches/`. Checks names (`userpatch_name_char_ok`).

**`wavrec.c`, `wavrec.h`** The only code that writes recordings: a 24-bit stereo WAV writer. Called from the main
thread, never the audio thread.

**`icon_pixels.h`** *Generated* by `mac/make_icon.py`: the window icon as bytes. Do not edit.

### tools/: programs that are not the app

**`render.c`** Offline render and level check, with no sound card. `build/render all` checks every example;
`build/render N SECONDS out.wav [stress]` renders one. `make check` runs it.

**`dump.c`** Runs a patch silently and writes what the synth did as a Lua table, for plotting.

**`manual.c`** Builds `docs/manual.html`, `docs/quickstart.html` and `docs/cheatsheet.html` from `docs/template.html`, `docs/style.css`, the
chapters, and the tables in the core (words, registers, matrix sources, palette). Compiles every `<pre class="fez">`.

**`clips.c`** Renders the manual's sound clips to WAV by playing the code printed in the chapters, following the cue list
`docs/audio/clips.txt`. `tools/clips.sh` runs it and encodes the results.

**`uishot.c`** Draws the UI toolkit's test page (`desk/uitest.c`) at text scales 1, 2 and 3 and on the handheld, in white,
amber and green, to `.ppm` files (`build/uishot [PREFIX]`).

**`drawbench.c`** Times the drawing of every handheld screen and every desktop layout, and the phosphor glow, in
microseconds a frame (`make drawbench && build/drawbench [FRAMES]`). `brick/build.sh` builds it for the Brick too and puts
it beside `fez`, to run over ssh. Run it before and after a change to drawing code.

**`deskshot.c`**, **`padshot.c`**, **`tabshot.c`** Draw the desktop, handheld or tablet (and DAP: `tabshot 1 out 360 640 dap`) screens to `.ppm` files, pressing
keys or buttons to reach each screen. `tools/shots.sh` runs them and converts the pictures the manual uses.

**`demo.c`** Makes the 30-second portrait demo video (`demo OUT_DIR randomtone` for the Random Tone reel): plays a scripted performance on the real synth and UI, offline,
frame by frame. Needs `ffmpeg`.

**`release.sh`** The release script (section 6.12). **`shots.sh`** Remakes `docs/shots/*.png`. **`clips.sh`** Remakes
`docs/audio/*.mp3`.

### test/

**`test.h`**, **`test_core.c`**, **`test_vm.c`**, **`test_patchfile.c`**, **`test_audio.c`**, **`test_play.c`**,
**`test_pad.c`**, **`test_touch.c`**, **`test_setup.c`**: see section 7.

### Everything else

**`Makefile`** Every build. `CORE`, `DESK`, `PLATFORM` and `UI` (desk minus platform) are the file lists; the targets
are in section 2. Release builds: `mac-app`, `mac-dmg`, `win-zip` (cross-built with MinGW), `brick-zip`.

**`brick/`** The TrimUI Brick build: `build.sh` runs the cross-compiler in Docker; the `*.sh` launchers start FEZ under
NextUI, KNULLI or the stock firmware; `probe.c` is a small program that reports what the device's SDL2 supports.

**`mac/`** The app icon (`make_icon.py` makes `FEZ.icns`, `FEZ.ico` and `desk/icon_pixels.h`), `Info.plist`, and
`fez.rc` for the Windows icon.

**`linux/`** Desktop menu entries for `make install`.

**`flake.nix`** A Nix shell with the compiler, make and SDL2. The Makefile stays the build.

**`docs/`** The manual's sources (`chapters/`, `template.html`, `style.css`, `quickstart_*.html`, `cheatsheet_body.html`), its screenshots
(`shots/`), its sound clips (`audio/`), the generated pages, and this guide.

**`VERSION`** One line: the version. Bump it for a release (the release script does).

---

## 9. Glossary

**Block.** One of 16 short programs, each at most 128 slots, run at the tick after something triggers it.

**Trigger source.** A pulser, the automaton, Lorenz, the keyboard or a pad: each holds a set of blocks (a signed
register, bit n = block n, so block 15 is the sign bit) that it triggers. They are listed in `TRIG_SOURCE_TABLE`.

**Chunk.** 16 samples. The audio side updates its parameters once per chunk.

**`eff`.** A parameter's effective value: its register plus the matrix's routes, worked out once a tick.

**Fault.** An error in a running block (stack underflow, a bad address). It stops the block and shows in the editor.

**Grain.** A short piece of the buffer device's tape, played with a smooth window so it starts and ends without a click.

**Ladder filter.** A lowpass filter built from four one-pole stages in a row with feedback, the design of the Moog
synthesisers. Used by the mod voice.

**Lock (audio lock).** A pause of the audio callback while the main thread changes the synth, so the callback never sees
a change half made.

**LPG (lowpass gate).** A filter and amplifier in one, opened by the envelope: louder means brighter, as with a plucked
string. FEZ models the vactrol (a light and a light-sensitive resistor) that real ones use.

**One-pole.** The simplest lowpass filter: each step moves a fixed fraction of the way towards the input. Used for
smoothing and damping.

**Pulser.** A clock. Each time it fires, it runs every block aimed at it.

**Register.** A numbered 16-bit setting. Everything FEZ can do is reached through registers.

**Ring buffer.** An array used as a queue that wraps round: a writer adds at the head, a reader takes from the tail, and
neither ever moves the data. Safe between two threads when each side owns one end.

**Saturate.** Stick at the limit instead of wrapping round. 32767 + 1 is 32767, not -32768.

**Slot.** One cell of a compiled block: a number or an operation. Every token in the source is one slot.

**Tick.** One step of the control side, every 5 ms of audio.

**UBSan.** The compiler's undefined-behaviour checker. It stops a program at the first signed overflow, bad shift or
out-of-range index, which in plain C would silently give a wrong answer.
