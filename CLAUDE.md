# FEZ: Personal Sound Computer (C, SDL2)

"A forth programmable virtual analog synth engine." F is for Forth. This file holds the rules; the history of how things
came to be is kept outside the repo (Jon has it).

**The code must be easily maintainable by humans, not just by agents.** Plain, boring, well-commented C99; one definition
of each thing; no clever tricks. Comments teach a junior developer new to DSP and C (the why and how; numbered steps in long
functions). No libraries beyond libc, libm and SDL2 (the apps only). No iOS code in this repo.

## Layout

    core/    portable C, no malloc, no OS calls, no screen. fez.h is the one public header.
             vm.c (the Forth-like VM), words.c (one row per VM word; a test keeps it in step with OP_NAMES),
             regs.c, synth.c, devices.c, buf.c, audio.c, filters.c, scales.c, play.c (what keys and sticks play),
             tables.c (names, parameters, help, sources), examples.c (the example patches), reg_names.h (the register map),
             regview.c (formatting and editing registers) and patchfile.c (a patch as text and back), shared by every UI
    desk/    every UI's screens and controls (desktop, handheld --brick, tablet --tablet, touch-screen music player --dap). Only main.c, host_audio.c,
             midi.c and osc.c touch SDL or the OS (PLATFORM in the Makefile); tests and tools build the rest.
             host.h shares main.c's and host_audio.c's globals. userpatch.c is the only patch disk code, wavrec.c the only
             recording disk code. palette.c is the one colour table. ui.c is the UI toolkit (every control, one style;
             uitest.c shows them all: fez --uitest, make uishot). pad.c is the handheld's buttons (SCREEN_RULES: one row
             per screen), touch.c the tablet's deck and the DAP's, wordpick.c the word palette and number dial (every UI's),
             tab_*.c one screen each (tab_play.c: KEYS and STICKS).
    test/    test_*.c, one binary (build/test_core)
    tools/   render.c (offline render, level check), deskshot.c, padshot.c, tabshot, manual.c, demo.c, shots.sh,
             clips.c and clips.sh (the manual's sound clips)
    docs/    the manual: chapters/*.html are hand-written; manual.html and quickstart.html are GENERATED (make manual).
             DEVELOPING.md is the guide for human developers: a new or renamed source file gets an entry there (make check
             fails otherwise), and a change to a recipe's steps changes the recipe.
    brick/   TrimUI Brick builds (NextUI, KNULLI, stock), via Docker: brick/build.sh
    build/   everything built goes here (git-ignored)

## Build and test

    make test        # must end "all tests ok"
    make check       # tests, render of every example, a stress render, and both again under UBSan; must end "check ok".
                     # Run it before calling work done.
    make && build/fez [--brick | --tablet | --dap] [--fullscreen] [file.fez]
    make render && build/render all
    make deskshot / padshot / tabshot      # screens to .ppm, no window
    make manual                            # rebuild docs/manual.html after changing chapters, words or tables

Compile with `-ffp-contract=off` (the Makefile does). Use UBSan on this Mac, not ASan (it hangs). The sound can only be
judged by ear: render catches silence, clipping, NaN and runaway feedback, nothing more. Commit only when the user asks.

## Rules

**Registers and tables**
- Code never writes a bare register address. Addresses are written once, in `core/reg_names.h`, grouped: each device owns
  one unbroken run. A new register takes the next free address in its group, then a row in `NAME_TABLE`, `REG_LIMITS` (its
  range: nothing else says it), `PARAM_TABLE` and `HELP_TABLE` in tables.c. Patches store names, so moving a register breaks nothing.
- The tables are the single source of truth: names, ranges, defaults, help (49 characters at most; tested), matrix sources
  (`SRC_TABLE`). The manual's references are generated from them and from words.c.
- A new CTRL group heading is one line in `REG_GROUPS` in core/regview.c.
- Patch files store route sources by name. A change to a default or a meaning needs a patch file version bump and a
  conversion in `patchfile_read` so old files sound as they did. Every example patch must survive write and read (tested).
- Every matrix destination is read through `eff`; a test routes to each new kind.
- LEVEL lives in `master_level`, not the register file; blocks cannot write it. TMBITS lives in `tm.bits`. Pots
  MP0..MP15 are signed and set only by the host (`fez_set_pot`); a patch load leaves them alone.

**Numbers and the language**
- Pitch is 8.8 semitones (MIDI note x 256). Registers hold 0..32767 unless signed. Literals are 15-bit and unsigned: a
  negative is `5 NEG`, and a typed `-5` is a compile error, so every token is one slot.
- `+`, `*`, INC and DEC saturate; no arithmetic word wraps. `F*` multiplies fractions (32768 is 1.0). CTR is the clock divider.
- `fez_round` rounds halves up. Block size is 128 slots. No user words.

**Audio**
- The audio thread never touches the disk or allocates. Recording goes through a ring that the main loop empties.
- Changes to the synth happen under the audio lock (`audio_lock`); drawing runs without it and only reads.
- The effects chain is in series: delay, then spring or Fezverb (SPRTYPE), then compressor. The spring is the only
  stereo part. A NaN silences the output and empties the effects at the next tick.
- Keep the core free of anything a screenless build does not need.

**UI**
- One UI code base. The handheld is the desktop UI on a small screen, and the tablet is the handheld's screens plus a deck:
  a fix to a desktop tab is a fix to both. Never write a second version of a pad.c behaviour in touch.c; ask pad.c.
- Each button's caption, hint and action on a screen live in one row of `SCREEN_RULES` (pad.c); anything a key does that no
  button reaches goes in that screen's menu actions (`A_*` tables in pad.c).
- The tablet has no tab bar (PAGE changes screen). Fingers on the screen go through `desk_tap` / `desk_drag`, using where
  things were last drawn (`Desk.list`, `Desk.drag`). `touch_layout` is the one source of the deck's rectangles.
- Pages are built from the toolkit in desk/ui.c. A control a page needs that it lacks is added to ui.c first, never drawn
  by the page itself. The toolkit only draws; taps still use `Desk.list` / `Desk.drag`.
- The screen is one ink on black (white, amber or green; `gfx_colour` draws each shade in the ink directly). The palette is COL_BG, COL_FG (ink), COL_MID,
  COL_DIM, COL_PNL (the panel shade), COL_LINE and COL_POP (a pop-up box's ground); pages draw nothing else. COL_MID is for code only (numbers and notes in
  the editor). Selection and "on" are shown by inverting, errors by shape (a box), never by colour.
- Frames are only uploaded when the picture changed (main.c; macOS uploads every frame), so anything that animates must change the picture.
- Keys: plain `[` `]` change page, Ctrl+`[` `]` change tab; F1 help lists every key, so keep it in step.
- No autosave. MIDI notes play nothing for now (only CCs act). Settings live in `~/FEZ/setup.txt`, never in patches.

**The manual**
- Explaining style: whole sentences; signpost walkthroughs; code you type in `<code>`, stack contents in
  `<span class="stack">`; a line of code taken apart is an `<ol>`, one step each with "Stack: ..." after it; define jargon
  in plain words on first use. The walkthroughs in docs/chapters/11_examples.html are the model.
- Every `<pre class="fez">` is compiled when the manual builds. Keep each chapter's "Try it" result true.
- The parts: Start, Learn (one patch, Harbour, grows), Cookbook, How it works (no key presses), Your machine (every control,
  screen by screen), Reference. Handheld-only notes go in `<div class="handheld">` or 20_handheld.html; 21_tablet.html
  follows the tablet code. Element ids are unique across the page. Pictures come from `tools/shots.sh`,
  sound clips from `tools/clips.sh` (rerun it when code in a lesson or recipe changes).

**Releases**
- The version is one line in `VERSION`; bump it for a release. Release notes cover every commit since the last tag.
