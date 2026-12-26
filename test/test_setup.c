/* The F2 setup page's two jobs that need no hardware: the settings survive a write and read back, and MIDI bytes do the
   right thing (notes play nothing for now, CCs move the pots in each of the three modes). The device code itself
   (midi.c) talks to the operating system and is not built into the tests. */
#include <math.h>
#include "patchfile.h"
#include <stdio.h>
#include <string.h>
#include "desk.h"
#include "test.h"
#include "wavrec.h"
#include <stdlib.h>

static FezSynth s;
static Desk d;

static void send(const unsigned char *b, int n) { desk_midi_bytes(&d, b, n); }

void test_setup(void) {
  fez_init(&s, 1);
  desk_init(&d, &s);

  /* 1) the settings as text, and back */
  Setup a;
  setup_defaults(&a);
  snprintf(a.audio, SETUP_NAME, "MacBook Pro Speakers");
  snprintf(a.midi, SETUP_NAME, "Arturia BeatStep");
  a.chan = 3;
  a.pad_swap = 0;
  a.switch_p3 = 1;
  a.mono = 2;
  a.backdrop = 1;
  a.osc_port = 0;
  snprintf(a.osc_out_host, sizeof a.osc_out_host, "10.0.0.7");
  a.osc_out_port = 1234;
  a.audio_buf = 2048;
  a.pot[0].cc = 74;
  a.pot[0].mode = CC_ABS;
  a.pot[15].cc = 10;
  a.pot[15].mode = CC_REL2C;
  char text[2048];
  setup_write(&a, text, sizeof text);
  Setup b;
  setup_read(&b, text);
  CHECK(!memcmp(&a, &b, sizeof a), "the setup survives a write and read back (names with spaces too)");
  setup_read(&b, "FEZ SETUP 1\npot 99 5 abs\npot 2 off rel64\nchannel 40\nnonsense\n");
  CHECK(b.pot[2].cc == -1 && b.pot[2].mode == CC_REL64 && b.chan == 16, "bad lines are skipped and numbers kept in range");
  CHECK(b.switch_p3 == 0, "a setup file with no switchp3 line leaves the slide switch alone");
  CHECK(b.backdrop == 0, "the scope backdrop starts off");
  CHECK(b.pad_swap == 1, "a setup file with no padswap line swaps A/B and X/Y, as the Brick needs");
  CHECK(b.osc_port == OSC_PORT, "a setup file with no osc line listens on the usual port");
  CHECK(b.block_cc[0] == 20 && b.block_cc[11] == 31 && b.block_cc[12] == 32 && b.block_cc[15] == 35,
        "the blocks start on CCs 20 to 35");
  setup_read(&b, "FEZ SETUP 1\npulse 2 50\nblock 9 off\n");
  CHECK(b.block_cc[2] == 50 && b.block_cc[9] == -1, "an old file's \"pulse n\" line sets block n; \"off\" unmaps a block");
  CHECK(b.audio_buf == AUDIO_BUF_DEFAULT, "a setup file with no buffer line uses 512 frames");
  setup_read(&b, "FEZ SETUP 1\nbuffer 1000\n");
  CHECK(b.audio_buf == AUDIO_BUF_DEFAULT, "a buffer that is not a power of two is ignored");
  CHECK(!strcmp(b.osc_out_host, "127.0.0.1") && b.osc_out_port == OSC_OUT_PORT,
        "with no oscout line it sends to this computer");

  /* 2) notes play nothing for now, but are shown; running status (the second note has no status byte) and a clock tick in the
        middle of a message are still read right */
  unsigned char on[] = {0x90, 60, 100, 64, 100};
  send(on, 3);
  CHECK(s.mem[REG_KBGATE] == 0 && !s.gate_hold && strstr(d.midi_last, "NOTE C4 on") && strstr(d.midi_last, "not used"),
        "a note on is shown and plays nothing");
  send(on + 3, 2);
  CHECK(strstr(d.midi_last, "NOTE E4 on") != NULL, "running status: data bytes alone reuse the last status");
  unsigned char off[] = {0x80, 64, 0, 0x90, 0xF8, 60, 0};
  send(off, 7);
  CHECK(strstr(d.midi_last, "NOTE C4 off") != NULL,
        "note on with velocity 0 reads as off (a clock byte mid-message is skipped)");

  /* 3) the channel: set to 2, a CC on channel 1 is shown but does nothing */
  d.setup.chan = 2;
  d.setup.pot[3].cc = 7;
  d.setup.pot[3].mode = CC_ABS;
  fez_set_pot(&s, 3, 0);
  unsigned char vol[] = {0xB0, 7, 127};
  send(vol, 3);
  CHECK(fez_reg_read(&s, REG_MP3) == 0 && strstr(d.midi_last, "not heard"),
        "another channel is ignored, and the page says so");
  d.setup.chan = 0;
  d.setup.pot[3].cc = -1;

  /* 4) CCs move pots: absolute, and the two kinds of encoder */
  d.setup.pot[0].cc = 74;
  d.setup.pot[0].mode = CC_ABS;
  d.setup.pot[1].cc = 30;
  d.setup.pot[1].mode = CC_REL64;
  d.setup.pot[2].cc = 31;
  d.setup.pot[2].mode = CC_REL2C;
  unsigned char cc[] = {0xB0, 74, 127, 74, 0};
  send(cc, 3);
  CHECK(fez_reg_read(&s, REG_MP0) == 32767, "ABS: 127 is the top");
  send(cc + 3, 2);
  CHECK(fez_reg_read(&s, REG_MP0) == 0, "ABS: 0 is the bottom");
  fez_set_pot(&s, 1, 16384);
  fez_set_pot(&s, 2, 16384);
  unsigned char rel[] = {0xB0, 30, 66, 30, 63, 31, 3, 31, 127};
  send(rel, 3);
  CHECK(fez_reg_read(&s, REG_MP1) == 16384 + 2 * 256, "REL64: 66 is two clicks up");
  send(rel + 3, 2);
  CHECK(fez_reg_read(&s, REG_MP1) == 16384 + 256, "REL64: 63 is one click down");
  send(rel + 5, 2);
  CHECK(fez_reg_read(&s, REG_MP2) == 16384 + 3 * 256, "REL2C: 3 is three clicks up");
  send(rel + 7, 2);
  CHECK(fez_reg_read(&s, REG_MP2) == 16384 + 2 * 256, "REL2C: 127 is one click down");
  CHECK(!strcmp(d.midi_last, "CC 31 = 127  ch 1"), "the page shows the last message");

  /* 4a) CCs trigger blocks: 20..35 by default; a value above 0 triggers, 0 (a release) does not; a changed
         number follows. No pulser fires. */
  s.trig = 0;
  s.vm.pending = 0;
  unsigned char ccp[] = {0xB0, 21, 127, 21, 0, 33, 1};
  send(ccp, 3);
  CHECK(s.trig == 2 && s.vm.pending == 0, "CC 21 triggers block 1");
  s.trig = 0;
  send(ccp + 3, 2);
  CHECK(s.trig == 0, "a value of 0 (the release) is ignored");
  send(ccp + 5, 2);
  CHECK(s.trig == 1u << 13, "CC 33 triggers block 13");
  d.setup.block_cc[3] = 99;
  d.setup.block_cc[1] = -1;
  unsigned char ccp2[] = {0xB0, 99, 1, 21, 127};
  s.trig = 0;
  send(ccp2, 3);
  CHECK(s.trig == 8, "block 3 moved to CC 99");
  s.trig = 0;
  send(ccp2 + 3, 2);
  CHECK(s.trig == 0, "a block set to off hears nothing");
  d.setup.pot[5].cc = 24;
  d.setup.pot[5].mode = CC_ABS;
  unsigned char knob[] = {0xB0, 24, 90};
  s.trig = 0;
  send(knob, 3);
  CHECK(s.trig == 0 && fez_reg_read(&s, REG_MP5) > 0,
        "a CC a pot is mapped to moves the pot and triggers no block (block 4's default is 24)");
  d.setup.pot[5].cc = -1;
  s.trig = 0;

  /* 4b) OSC: /fez/pot with a float and with an int, /fez/block, /fez/pulse pressed and let go, and the same inside a bundle.
     Each packet is written out byte by byte: padded strings, then big-endian arguments (0x3F000000 is the float 0.5). */
  static const unsigned char pot_f[] = {'/', 'f', 'e', 'z', '/', 'p', 'o', 't', 0,    0, 0, 0,
                                        ',', 'i', 'f', 0,   0,   0,   0,   3,   0x3F, 0, 0, 0};
  desk_osc_packet(&d, pot_f, sizeof pot_f);
  CHECK(fez_reg_read(&s, REG_MP3) == 16384, "OSC: a float 0.5 is half way up");
  static const unsigned char pot_i[] = {'/', 'f', 'e', 'z', '/', 'p', 'o', 't', 0,    0,    0,    0,
                                        ',', 'i', 'i', 0,   0,   0,   0,   3,   0xFF, 0xFF, 0xF0, 0};
  desk_osc_packet(&d, pot_i, sizeof pot_i);
  CHECK(fez_reg_read(&s, REG_MP3) == -4096, "OSC: an int is taken as it is, sign and all");
  static const unsigned char blk[] = {'/', 'f', 'e', 'z', '/', 'b', 'l', 'o', 'c', 'k', 0, 0, ',', 'i', 0, 0, 0, 0, 0, 13};
  s.trig = 0;
  s.vm.pending = 0;
  desk_osc_packet(&d, blk, sizeof blk);
  CHECK(s.trig == 1u << 13 && s.vm.pending == 0, "OSC: /fez/block 13 triggers block 13");
  s.trig = 0;
  static const unsigned char pul[] = {'/', 'f', 'e', 'z', '/',  'p', 'u', 'l', 's', 'e', 0, 0,
                                      ',', 'f', 'f', 0,   0x40, 0,   0,   0,   0,   0,   0, 0};
  s.vm.pending = 0;
  desk_osc_packet(&d, pul, sizeof pul);
  CHECK(s.vm.pending == 0, "OSC: a button let go (second argument 0) fires nothing");
  unsigned char bun[16 + 4 + sizeof pul] = {'#', 'b', 'u', 'n', 'd', 'l', 'e', 0};
  bun[19] = sizeof pul;
  memcpy(bun + 20, pul, sizeof pul);
  bun[20 + 23] = 0;
  bun[20 + 20] = 0x3F;
  bun[20 + 21] = 0x80; /* second argument 1.0 */
  desk_osc_packet(&d, bun, sizeof bun);
  CHECK(s.vm.pending == 4, "OSC: /fez/pulse 2 in a bundle fires P2");
  desk_osc_packet(&d, pot_f, 10);
  CHECK(fez_reg_read(&s, REG_MP3) == -4096, "OSC: a cut-off packet is ignored");
  CHECK(!strcmp(d.midi_last, "OSC /fez/pulse 2 1"), "the page shows the last OSC message as well");
  static const unsigned char pot_big[] = {'/', 'f', 'e', 'z', '/',  'p',  'o',  't',  0,    0, 0, 0,
                                          ',', 'f', 'f', 0,   0x71, 0x49, 0xF2, 0xCA, 0x3F, 0, 0, 0}; /* pot 1e30 */
  fez_set_pot(&s, 0, 0);
  desk_osc_packet(&d, pot_big, sizeof pot_big);
  CHECK(fez_reg_read(&s, REG_MP0) == 0,
        "OSC: a pot number too big for an int is refused (it is checked before the conversion)");
  s.vm.pending = 0;

  /* 5) a gamepad on the desktop: STICKS shows only while one is plugged in; there its left stick plays and A B X Y press the pads */
  CHECK(!desk_tab_shown(&d, TAB_STICKS), "no gamepad: no STICKS tab on the desktop");
  d.gamepads = 1;
  CHECK(desk_tab_shown(&d, TAB_STICKS), "a gamepad plugged in shows it");
  desk_gamepad_axis(&d, 0, 32767);
  CHECK(fez_reg_read(&s, REG_MP0) == 32767, "elsewhere the left stick is a pair of pots");
  desk_gamepad_axis(&d, 0, 0);
  d.layouts[d.layout].tab[d.focus] = TAB_STICKS;
  desk_gamepad_axis(&d, 1, -32767);
  CHECK(s.mem[REG_KBGATE] == 1 && s.mem[REG_KBNOTE] == 60 * 256, "on STICKS, up plays the root");
  s.trig = 0;
  desk_gamepad_button(&d, 3);
  CHECK(s.trig == 8 && s.vm.pending == 0, "Y presses pad 3: block 3 is triggered");
  d.layouts[d.layout].tab[d.focus] = TAB_EDITOR;
  desk_tick(&d, 16);
  CHECK(s.mem[REG_KBGATE] == 0, "leaving STICKS lets go of the note");
  desk_gamepad_axis(&d, 1, 0);
  s.trig = 0;
  desk_gamepad_button(&d, 3);
  CHECK(s.trig == 0, "elsewhere the buttons do nothing");
  d.gamepads = 0;

  /* 5b) the PLAY tab: 1..8 raise a pot and Q..I lower it, by the CTRL bars' steps; B swaps the bank; K presses pad 0 */
  static uint32_t px[1024 * 600];
  desk_set_canvas(&d, px, 1024, 600);
  CHECK(desk_tab_shown(&d, TAB_PLAY), "the desktop has a PLAY tab");
  fez_set_pot(&s, 0, 1000);
  fez_set_pot(&s, 8, 0);
  CHECK(!desk_pot_key(&d, '1', 0) && fez_reg_read(&s, REG_MP0) == 1000, "PLAY: elsewhere 1 moves no pot");
  d.layouts[d.layout].tab[d.focus] = TAB_PLAY;
  CHECK(desk_pot_key(&d, '1', 0) && fez_reg_read(&s, REG_MP0) == 1064, "PLAY: a tap of 1 raises MP0 by 64");
  desk_pot_key(&d, '1', MOD_REPEAT);
  CHECK(fez_reg_read(&s, REG_MP0) == 1192, "PLAY: a held 1 steps by 128");
  desk_pot_key(&d, '1', MOD_SHIFT);
  CHECK(fez_reg_read(&s, REG_MP0) == 5288, "PLAY: Shift+1 steps by 4096");
  for (int i = 0; i < 10; i++) desk_pot_key(&d, 'q', MOD_SHIFT);
  CHECK(fez_reg_read(&s, REG_MP0) == 0, "PLAY: Q lowers it and stops at 0");
  desk_pot_key(&d, 'i', 0);
  CHECK(fez_reg_read(&s, REG_MP7) == 0, "PLAY: I is MP7's down key");
  d.now_ms += 1000;
  desk_pot_key(&d, '2', 0);
  d.now_ms += 200;
  desk_pot_key(&d, '2', 0);
  CHECK(fez_reg_read(&s, REG_MP1) == 32767, "PLAY: a double tap of 2 sends MP1 to the top");
  d.now_ms += 100;
  desk_pot_key(&d, 'w', 0);
  CHECK(fez_reg_read(&s, REG_MP1) == 32767 - 64, "PLAY: W after it is one tap, not a double");
  d.now_ms += 100;
  desk_pot_key(&d, 'w', 0);
  CHECK(fez_reg_read(&s, REG_MP1) == 0, "PLAY: a double tap of W sends it to the bottom");
  d.now_ms += 1000;
  desk_pot_key(&d, '2', 0);
  desk_pot_key(&d, '2', MOD_REPEAT);
  CHECK(fez_reg_read(&s, REG_MP1) == 64 + 128, "PLAY: a held key's repeats are not a double tap");
  fez_set_pot(&s, 2, 0);
  d.now_ms += 1000;
  desk_pot_key(&d, '3', 0);
  d.now_ms += 500;
  desk_pot_key(&d, '3', 0);
  CHECK(fez_reg_read(&s, REG_MP2) == 128, "PLAY: two taps far apart are two steps");
  desk_text(&d, ' ');
  desk_pot_key(&d, '1', 0);
  CHECK(fez_reg_read(&s, REG_MP8) == 64 && fez_reg_read(&s, REG_MP0) == 0, "PLAY: after Space, 1 moves MP8");
  d.play_bank = 0;
  CHECK(!desk_pot_key(&d, 'o', 0) && !desk_pot_key(&d, 'l', 0), "PLAY: other letters are not taken");
  /* the block keys: the A row triggers blocks 0 to 7, the Z row 8 to 15 (B is block 12 now, the bank is Space) */
  s.trig = 0;
  s.vm.pending = 0;
  CHECK(desk_pot_key(&d, 'a', 0) && desk_pot_key(&d, 'k', 0) && s.trig == (1u | 1u << 7) && s.vm.pending == 0,
        "PLAY: A and K trigger blocks 0 and 7, no pulser");
  s.trig = 0;
  desk_pot_key(&d, 'z', 0);
  desk_pot_key(&d, 'b', 0);
  desk_pot_key(&d, ',', 0);
  CHECK(s.trig == (1u << 8 | 1u << 12 | 1u << 15), "PLAY: Z, B and the comma trigger blocks 8, 12 and 15");
  s.trig = 0;
  desk_pot_key(&d, 's', MOD_REPEAT);
  CHECK(s.trig == 0, "PLAY: a held key's repeats trigger nothing more");
  CHECK(desk_note_key(&d, 'k', 1, 0) == 0 && s.trig == 0, "PLAY: K is not a pad here (the pads are on KEYS)");
  desk_pot_key(&d, 'd', MOD_SHIFT);
  CHECK(s.trig == 0 && d.tp.mode == TP_BLOCK && d.tp.target == 2, "PLAY: Shift+D opens block 2's trigger pop-up instead");
  CHECK(!desk_pot_key(&d, 'f', 0) && s.trig == 0, "PLAY: while it is open, the block keys leave it the keys");
  desk_key(&d, KEY_ESC, 0);
  desk_draw(&d); /* (UBSan watches the drawing) */
  /* KEYS: the top row runs on past U, up to the E two octaves and a third above the bottom C */
  d.layouts[d.layout].tab[d.focus] = TAB_KEYS;
  static const char TOP_KEYS[] = "ui9o0p";
  int bottom = (fez_reg_read(&s, REG_KBOCT) + 1) * 12, in_order = 1;
  for (int i = 0; TOP_KEYS[i]; i++) {
    in_order &= desk_note_key(&d, TOP_KEYS[i], 1, 0) && fez_reg_read(&s, REG_PITCH) == (bottom + 23 + i) * 256;
    desk_note_key(&d, TOP_KEYS[i], 0, 0);
  }
  CHECK(in_order, "KEYS: U I 9 O 0 P play B, C, C#, D, D#, E");
  /* KEYS: K L ; ' press the pads */
  s.trig = 0;
  desk_note_key(&d, 'k', 1, 0);
  desk_note_key(&d, 'k', 1, 0);
  desk_note_key(&d, 'k', 0, 0);
  CHECK(s.trig == 1 && s.vm.pending == 0, "KEYS: K presses pad 0, which triggers block 0 (not a pulser)");
  s.trig = 0;
  s.mem[REG_PADBLK0] = 0x0030;
  desk_note_key(&d, 'k', 1, 0);
  desk_note_key(&d, 'k', 0, 0);
  CHECK(s.trig == 0x0030, "KEYS: a pad triggers every block in its set");
  s.trig = 0;
  desk_note_key(&d, 'l', 1, MOD_SHIFT);
  desk_note_key(&d, 'l', 0, 0);
  CHECK(s.trig == 0 && d.tp.mode == TP_SOURCE && d.tp.target == REG_PADBLK1,
        "KEYS: Shift+L opens pad 1's pop-up instead of pressing it");
  desk_key(&d, KEY_RIGHT, 0);
  desk_key(&d, KEY_RIGHT, 0);
  desk_text(&d, ' ');
  CHECK(s.mem[REG_PADBLK1] == 0x0006, "the pop-up: Right twice then Space adds block 2 to pad 1's set");
  desk_key(&d, KEY_DOWN, 0);
  desk_key(&d, KEY_DOWN, 0);
  desk_key(&d, KEY_DOWN, 0);
  desk_key(&d, KEY_ENTER, 0);
  CHECK((s.mem[REG_PADBLK1] & 0xffff) == 0x4006, "Down three rows and Enter adds block 14 (B14 is under B2)");
  desk_draw(&d); /* (UBSan watches the drawing) */
  desk_key(&d, KEY_ESC, 0);
  CHECK(d.tp.mode == TP_CLOSED, "Esc closes the pop-up");
  s.mem[REG_PADBLK0] = 1;
  s.mem[REG_PADBLK1] = 2;
  s.trig = 0;
  desk_draw(&d); /* (UBSan watches the drawing) */
  d.layouts[d.layout].tab[d.focus] = TAB_EDITOR;

  /* 6) the page: F2 opens it, it draws, Esc closes it */
  desk_key(&d, KEY_F2, 0);
  CHECK(d.setup_open, "F2 opens the setup page");
  desk_draw(&d);
  d.setup_row = 0;
  desk_text(&d, ']');
  CHECK(d.setup_row == 8, "] goes to the MIDI tab's first row (no devices here)");
  desk_text(&d, ']');
  desk_text(&d, ']');
  CHECK(d.setup_row == 13, "and on to OSC, then CONTROLS");
  desk_key(&d, KEY_DOWN, 0);
  desk_key(&d, KEY_UP, 0);
  desk_key(&d, KEY_UP, 0);
  CHECK(d.setup_row == 44, "Up wraps round inside a tab, to its last row");
  desk_text(&d, '[');
  CHECK(d.setup_row == 10, "[ goes back a tab");
  d.setup_row = 10;
  d.setup.osc_port =
      9000; /* no devices in the tests: rows are screen, glow, backdrop, text, layout, speed test, default, buffer, none, channel, OSC */
  desk_key(&d, KEY_LEFT, 0);
  CHECK(d.setup.osc_port == 8999, "Left steps the OSC port down");
  desk_text(&d, '7');
  desk_text(&d, '0');
  desk_key(&d, KEY_ENTER, 0);
  CHECK(d.setup.osc_port == 70, "a typed port is taken on Enter");
  d.setup_open = 1;
  d.setup_row = 11; /* the next two rows: where OSC output goes */
  for (const char *c = "192.168.100.200"; *c; c++) desk_text(&d, *c);
  desk_key(&d, KEY_ENTER, 0);
  CHECK(!strcmp(d.setup.osc_out_host, "192.168.100.200"), "a typed host is taken on Enter, all 15 characters");
  desk_key(&d, KEY_DOWN, 0);
  desk_text(&d, '5');
  desk_text(&d, '7');
  desk_key(&d, KEY_ENTER, 0);
  CHECK(d.setup.osc_out_port == 57, "and a typed output port");
  d.setup_row = 2;
  desk_key(&d, KEY_RIGHT, 0);
  CHECK(d.setup.backdrop == 1, "BACKDROP switches on");
  desk_key(&d, KEY_ENTER, 0);
  CHECK(d.setup.backdrop == 0, "and Enter switches it off");
  d.setup_row = 3;
  desk_key(&d, KEY_RIGHT, 0);
  CHECK(d.setup.scale == 1 && d.scale == 1, "TEXT steps from auto to 1 and applies it");
  desk_key(&d, KEY_DOWN, 0);
  desk_key(&d, KEY_LEFT, 0);
  CHECK(d.setup.layout == DESK_LAYOUTS - 1 && d.layout == DESK_LAYOUTS - 1, "LAYOUT wraps to the last and applies it");
  {
    char t[2048];
    Setup back;
    setup_write(&d.setup, t, sizeof t);
    setup_read(&back, t);
    CHECK(back.scale == 1 && back.layout == DESK_LAYOUTS - 1, "text size and layout survive a save");
  }
  desk_set_scale(&d, 0);
  desk_set_layout(&d, 0);
  desk_draw(&d);
  desk_key(&d, KEY_ESC, 0);
  CHECK(!d.setup_open, "Esc closes it");

  /* the scope backdrop: a sine in the scope ring, the screen drawn without and with it. Only pixels that were the bare
     background may change, and they must (the wave crosses empty space) */
  {
    static float ring[2 * SCOPE_RING];
    static uint32_t before[1024 * 600];
    unsigned head = SCOPE_RING;
    for (int i = 0; i < SCOPE_RING; i++) ring[2 * i] = ring[2 * i + 1] = 0.8f * (float)sin(i * 0.02);
    d.scope = ring;
    d.scope_head = &head;
    desk_draw(&d);
    memcpy(before, px, sizeof before);
    d.setup.backdrop = 1;
    desk_draw(&d);
    int changed = 0, wrong = 0;
    for (int i = 0; i < 1024 * 600; i++)
      if (px[i] != before[i]) {
        changed++;
        if (before[i] != gfx_colour(COL_BG)) wrong++;
      }
    CHECK(changed > 1000 && wrong == 0, "the backdrop draws the wave, and only on the bare background");
    d.setup.backdrop = 0;
    d.scope = NULL;
    d.scope_head = NULL;
  }

  /* An odd edge should look exactly like a repeated last pixel, including the fading trail.
     Changing the size clears the history before each run. */
  {
    int ink = gfx_mono;
    for (gfx_mono = 0; gfx_mono < GFX_MONO_MODES; gfx_mono++) {
      uint32_t odd[9], even[16];
      for (int size = 3; size <= 4; size++) {
        uint32_t *picture = size == 3 ? odd : even;
        Canvas cv = {picture, size, size, 0, 0, size, size};
        for (int y = 0; y < size; y++)
          for (int x = 0; x < size; x++) picture[y * size + x] = x >= 2 && y >= 2 ? 0xffffffffu : 0;
        gfx_phosphor(&cv);
        memset(picture, 0, size * size * sizeof *picture);
        gfx_phosphor(&cv);
      }
      CHECK(odd[8] != odd[0], "a bright corner leaves a trail");
      for (int y = 0; y < 3; y++)
        CHECK(!memcmp(odd + 3 * y, even + 4 * y, 3 * sizeof *odd), "odd glow edges repeat the last row and column");
    }
    gfx_mono = ink;
  }

  /* OSC output: writes to OSC0..OSC15 queue in order, and become "/fez/out/N value" */
  {
    int n = -1, v = 0;
    unsigned f = 0;
    fez_load_blank(&s);
    CHECK(!fez_osc_pop(&s, &n, &v), "a blank patch has nothing to send");
    fez_write(&s, REG_OSC3, -5, 0, &f);
    fez_write(&s, REG_OSC3, -5, 0, &f);
    fez_write(&s, REG_OSC15, 32767, 0, &f);
    CHECK(!f && fez_reg_read(&s, REG_OSC3) == -5, "OSC registers hold signed values and read back");
    CHECK(fez_osc_pop(&s, &n, &v) && n == 3 && v == -5, "the first write comes out first");
    CHECK(fez_osc_pop(&s, &n, &v) && n == 3 && v == -5, "a repeated value is sent again");
    CHECK(fez_osc_pop(&s, &n, &v) && n == 15 && v == 32767 && !fez_osc_pop(&s, &n, &v), "then the last, then none");
    for (int i = 0; i < OSC_QUEUE + 10; i++) fez_write(&s, REG_OSC0, i, 0, &f);
    int count = 0, last = -1;
    while (fez_osc_pop(&s, &n, &v)) {
      count++;
      last = v;
    }
    CHECK(count == OSC_QUEUE && last == OSC_QUEUE - 1, "a full queue keeps the oldest and drops the rest");
    static char text[65536];
    PatchInfo info = {0};
    fez_write(&s, REG_OSC2, 9, 0, &f);
    CHECK(patchfile_write(&s, &info, text, sizeof text) > 0 && !strstr(text, "OSC2"), "patches do not save OSC outputs");
    fez_load_blank(&s);
    CHECK(!fez_osc_pop(&s, &n, &v) && fez_reg_read(&s, REG_OSC2) == 0, "a load drops what was waiting");
    unsigned char b[OSC_MSG];
    static const unsigned char want[OSC_MSG] = {'/', 'f', 'e', 'z', '/', 'o', 'u',  't',  '/',  '3',
                                                0,   0,   ',', 'i', 0,   0,   0xff, 0xff, 0xff, 0xfb};
    CHECK(desk_osc_encode(b, 3, -5) == OSC_MSG && !memcmp(b, want, OSC_MSG), "the bytes of /fez/out/3 -5");
    desk_osc_encode(b, 15, 258);
    CHECK(!strcmp((char *)b, "/fez/out/15") && b[18] == 1 && b[19] == 2, "and of /fez/out/15 258");
  }

  /* 7) Ctrl+7 8 9 0 fire pulsers P0..P3 from any tab */
  s.vm.pending = 0;
  desk_key(&d, '7', MOD_CTRL);
  CHECK(s.vm.pending == 1, "Ctrl+7 fires P0");
  s.vm.pending = 0;
  desk_key(&d, '0', MOD_CTRL);
  CHECK(s.vm.pending == 8, "Ctrl+0 fires P3");
  s.vm.pending = 0;
  desk_key(&d, '8', MOD_CTRL);
  desk_key(&d, '9', MOD_CTRL);
  CHECK(s.vm.pending == 6, "Ctrl+8 and Ctrl+9 fire P1 and P2");

  /* The display must keep the state at the start of the frame, including the audio meters. */
  {
    static FezSynth view;
    s.mem[REG_PITCH] = 15360;
    s.audio.amp_env = 0.5;
    desk_snapshot(&view, &s);
    s.audio.amp_env = 0;
    s.mem[REG_PITCH] = 0;
    CHECK(fez_amp_read(&view) == 16384 && view.mem[REG_PITCH] == 15360, "the snapshot is independent of later ticks");
    CHECK(view.audio.buf.buf == s.audio.buf.buf && view.audio.dly == s.audio.dly, "waveform sampling uses the live rings");
  }
  for (int row = 0; row < d.ncrow; row++) {
    if (d.crow[row] < 0 || d.regs[d.crow[row]].addr != REG_PITCH) continue;
    d.vl.sel = row;
    d.ctl_raw = 0;
    for (const char *ch = "C#-1-12"; *ch; ch++) tab_ctrl_text(&d, *ch);
    tab_ctrl_key(&d, KEY_ENTER, 0);
  }
  CHECK(s.mem[REG_PITCH] == 225, "CTRL accepts a negative octave and negative cents together");

  /* 8) a recording stops at the WAV format's 4 GB rather than wrap its sizes round. The count starts just short of the limit,
        so the test writes a few bytes, not 4 GB. */
  {
    char path[600];
    static float lr[2 * 100];
    WavRec w;
    int result = 1;
    for (int i = 0; result == 1 && i < 100; i++) {
      snprintf(path, sizeof path, "%s/fez_test_limit_%d.wav", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", i);
      result = wavrec_start(&w, path, FEZ_SAMPLE_RATE);
    }
    CHECK(result == 0, "a test recording opens");
    if (result != 0) return;
    WavRec second;
    CHECK(wavrec_start(&second, path, FEZ_SAMPLE_RATE) == 1, "a second take cannot truncate an existing recording");
    w.frames = WAVREC_MAX_FRAMES - 10;
    CHECK(wavrec_write(&w, lr, 100) == 1 && w.frames == WAVREC_MAX_FRAMES,
          "the write that reaches 4 GB says the file is full and stops there");
    CHECK(wavrec_write(&w, lr, 100) == 1 && w.frames == WAVREC_MAX_FRAMES, "and writes nothing more");
    CHECK(36 + w.frames * 6 <= 0xFFFFFFFFul, "the sizes in the header still fit in 32 bits");
    CHECK(wavrec_stop(&w) == 0, "a full recording closes successfully");
    remove(path);
    w.f = tmpfile();
    CHECK(w.f != NULL, "a temporary stream opens");
    if (w.f) {
      w.frames = 0;
      w.failed = 1; /* Simulate a previous failed drain followed by a successful header rewrite. */
      CHECK(wavrec_stop(&w) < 0, "finalization remembers the earlier write failure");
    }
  }
}
