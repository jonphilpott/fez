/* The players in core/play.c: keys and a stick in, notes, PITCH and LPG out. No Desk here: what a gesture plays does not
   depend on any screen. Then a long run of random gestures, checking what must always hold: when every key is up and the
   stick let go, no note hangs and the gate is shut. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "play.h"
#include "test.h"

static FezSynth s;
static PlayKeys keys;
static PlayStick stick;

#define C3 (48 * 256)
#define C4 (60 * 256)

static void fresh(void) {
  fez_init(&s, 1);
  fez_load_blank(&s);
  play_keys_init(&keys);
  play_stick_init(&stick);
}
static int reg(int addr) { return fez_reg_read(&s, addr); }
static void keys_ticks(int n, double ms) {
  for (int i = 0; i < n; i++) play_keys_tick(&keys, &s, ms);
}
static void stick_ticks(int n, double ms) {
  for (int i = 0; i < n; i++) play_stick_tick(&stick, &s, ms);
}
/* the stick pushed `amount` (of 32767) at `deg` degrees clockwise from straight up */
static void push(double deg, double amount) {
  double a = deg * 3.14159265358979323846 / 180;
  play_stick(&stick, &s, (int)lround(amount * sin(a)), (int)lround(amount * cos(a)));
}

/* In every KBMODE a key press triggers the KBBLK blocks, once, after PITCH has moved */
static void test_key_blocks(void) {
  for (int mode = 0; mode <= 2; mode++) {
    fresh();
    fez_reg_write(&s, REG_KBMODE, mode);
    play_key(&keys, &s, 'z', 0, 1);
    CHECK(s.trig == 0, "with no blocks in KBBLK a key triggers none");
    play_key(&keys, &s, 'z', 0, 0);

    fez_reg_write(&s, REG_KBBLK, 1 << 3);
    play_key(&keys, &s, 'x', 2, 1);
    CHECK(s.trig == 1u << 3 && reg(REG_PITCH) == C3 + 2 * 256, "a key moves PITCH and triggers KBBLK's block");
    s.trig = 0;
    play_key(&keys, &s, 'x', 2, 1);
    play_key(&keys, &s, 'x', 2, 0);
    CHECK(s.trig == 0, "key repeat and the key up trigger nothing");

    fez_reg_write(&s, REG_KBTYPE, 1);
    play_key(&keys, &s, 's', 1, 1);
    CHECK(s.trig == 0, "nor does a silent black key in colour mode");
  }
}

/* In every STKMODE a new direction, of the stick or the D-pad, triggers the KBBLK blocks once */
static void test_stick_blocks(void) {
  for (int mode = 0; mode <= 2; mode++) {
    fresh();
    fez_reg_write(&s, REG_STKMODE, mode);
    fez_reg_write(&s, REG_KBBLK, 1 << 3);
    push(90, 32767);
    CHECK(s.trig == 1u << 3 && reg(REG_PITCH) == play_stick_pitch(&s, 2), "a push moves PITCH and triggers the block");
    s.trig = 0;
    push(92, 30000);
    CHECK(s.trig == 0, "the same direction again triggers nothing");
    push(180, 32767);
    CHECK(s.trig == 1u << 3, "moving round to another direction does");
    s.trig = 0;
    push(0, 0);
    CHECK(s.trig == 0, "and the centre does not");
    play_dpad_bit(&stick, DPAD_RIGHT, 1);
    play_dpad(&stick, &s);
    CHECK(s.trig == 1u << 3 && reg(REG_PITCH) == play_stick_pitch(&s, 2), "so does the D-pad");
    s.trig = 0;
    play_dpad(&stick, &s);
    CHECK(s.trig == 0, "once");
  }

  /* code mode moves nothing but PITCH, and only on a new direction, so a block may change it meanwhile */
  fresh();
  fez_reg_write(&s, REG_STKMODE, 2);
  push(90, 32767);
  CHECK(reg(REG_KBGATE) == 0 && reg(REG_LPG) == 0 && s.kb_n == 0, "code: no note and no swell");
  fez_reg_write(&s, REG_PITCH, C3);
  push(92, 30000);
  CHECK(reg(REG_PITCH) == C3, "code: a held direction leaves PITCH to the blocks");
}

static void test_keys(void) {
  /* 1) play mode: a key is a note, held until its key up */
  fresh();
  CHECK(reg(REG_KBMODE) == 0 && reg(REG_KBTYPE) == 0 && reg(REG_KBOCT) == 3, "a blank patch plays chromatic notes from C3");
  CHECK(play_key(&keys, &s, 'z', 0, 1) == 1, "a key down is taken");
  CHECK(reg(REG_KBNOTE) == C3 && reg(REG_KBGATE) == 1 && reg(REG_PITCH) == C3, "the bottom key plays C3");
  CHECK(play_key_held(&keys, 'z'), "and shows as held");
  CHECK(play_key(&keys, &s, 'z', 0, 1) == 1 && s.kb_n == 1, "key repeat is taken and plays nothing more");
  play_key(&keys, &s, 'e', 16, 1);
  CHECK(reg(REG_KBNOTE) == (48 + 16) * 256, "the newest key sounds");
  play_key(&keys, &s, 'e', 16, 0);
  CHECK(reg(REG_KBNOTE) == C3 && reg(REG_KBGATE) == 1, "letting go of it returns to the key before");
  fez_reg_write(&s, REG_KBOCT, 5);
  CHECK(play_key(&keys, &s, 'z', 0, 0) == 1 && reg(REG_KBGATE) == 0 && s.kb_n == 0,
        "a key up finds its note even after KBOCT changed");
  CHECK(play_key(&keys, &s, 'z', 0, 0) == 0, "a key up for a key that is not down is not taken");
  CHECK(play_key(&keys, &s, 'a', -1, 1) == 0, "a key that is not on the keyboard is not taken");

  /* 2) code: PITCH moves, with no note and no swell (the blocks are test_key_blocks) */
  fresh();
  fez_reg_write(&s, REG_KBMODE, 2);
  play_key(&keys, &s, 'x', 2, 1);
  CHECK(reg(REG_PITCH) == C3 + 2 * 256 && reg(REG_KBGATE) == 0 && s.kb_n == 0, "code: PITCH, but no note");
  keys_ticks(10, 100);
  CHECK(reg(REG_LPG) == 0, "code: no swell either");
  CHECK(play_key(&keys, &s, 'x', 2, 0) == 1 && !play_key_held(&keys, 'x'), "its key up is taken and lets go of nothing");

  /* 3) swell: PITCH with no attack, and LPG opens over KBSWELL ms while held */
  fresh();
  fez_reg_write(&s, REG_KBMODE, 1);
  fez_reg_write(&s, REG_KBSWELL, 1000);
  play_key(&keys, &s, 'c', 4, 1);
  CHECK(reg(REG_PITCH) == C3 + 4 * 256 && reg(REG_KBGATE) == 0 && reg(REG_LPG) == 0,
        "swell: PITCH moves, no note, the gate still shut");
  keys_ticks(25, 20);
  CHECK(abs(reg(REG_LPG) - 16384) < 400, "half the swell time: half open");
  keys_ticks(30, 20);
  CHECK(reg(REG_LPG) == 32767, "past the swell time: fully open");
  play_key(&keys, &s, 'c', 4, 0);
  keys_ticks(25, 20);
  CHECK(abs(reg(REG_LPG) - 16384) < 400, "let go: it closes over the same time");
  keys_ticks(30, 20);
  CHECK(reg(REG_LPG) == 0 && keys.swell == 0, "and ends shut");
  fez_reg_write(&s, REG_LPG, 5000);
  keys_ticks(3, 20);
  CHECK(reg(REG_LPG) == 5000, "a shut swell with no key held leaves LPG alone");

  /* 4) colour: the white keys are the colour's degrees above KBROOT, the black keys are silent */
  fresh();
  fez_reg_write(&s, REG_KBTYPE, 1);
  CHECK(play_key(&keys, &s, 's', 1, 1) == 1 && s.kb_n == 0 && reg(REG_PITCH) == C4,
        "a black key is taken but plays nothing");
  play_key(&keys, &s, 'z', 0, 1);
  CHECK(reg(REG_PITCH) == reg(REG_KBROOT) && reg(REG_KBGATE) == 1, "the bottom white key is the root");
  play_key(&keys, &s, 'x', 2, 1);
  CHECK(reg(REG_PITCH) == reg(REG_KBROOT) + fez_colour_degree(reg(REG_KBCOL), 1),
        "the next white key is the next degree, exactly");

  /* 5) all off */
  play_keys_off(&keys, &s);
  CHECK(s.kb_n == 0 && reg(REG_KBGATE) == 0 && !play_key_held(&keys, 'z') && !play_key_held(&keys, 'x'),
        "all off lets go of every key");
}

static void test_stick(void) {
  /* 1) play mode: a push plays degree 0 up, and the centre lets go; a band stops chatter at the edge */
  fresh();
  CHECK(reg(REG_STKMODE) == 0 && reg(REG_STKROOT) == C4, "a blank patch: the stick plays notes from C4");
  push(0, 10000);
  CHECK(stick.dir == -1 && s.kb_n == 0, "a small push (inside 12000) plays nothing");
  push(0, 20000);
  CHECK(stick.dir == 0 && reg(REG_KBNOTE) == C4 && reg(REG_KBGATE) == 1, "pushed up: the root");
  push(0, 9000);
  CHECK(stick.dir == 0 && reg(REG_KBGATE) == 1, "eased back above 8000: still held");
  push(0, 7000);
  CHECK(stick.dir == -1 && reg(REG_KBGATE) == 0, "back inside 8000: let go");

  /* 2) direction: 45 degree slices, and a direction changes only well past the border */
  push(0, 32767);
  push(25, 32767);
  CHECK(stick.dir == 0, "just past the border (25 degrees): still the first slice");
  push(35, 32767);
  CHECK(stick.dir == 1 && reg(REG_PITCH) == play_stick_pitch(&s, 1), "clearly past it: the next degree");
  CHECK(s.kb_n == 1, "moving round lets go of the old note");
  push(90, 32767);
  CHECK(stick.dir == 2, "right is degree 2");
  play_stick_release(&stick, &s);
  CHECK(s.kb_n == 0 && stick.dir == -1 && stick.note == -1 && !play_stick_active(&stick), "release lets go of everything");

  /* 3) swell: the direction is PITCH, the distance is LPG */
  fez_reg_write(&s, REG_STKMODE, 1);
  push(90, 32767);
  CHECK(reg(REG_PITCH) == play_stick_pitch(&s, 2) && reg(REG_LPG) == 32767 && reg(REG_KBGATE) == 0,
        "swell: full push, gate open, no note");
  push(90, 4096 + (32767 - 4096) / 2);
  CHECK(abs(reg(REG_LPG) - 16384) < 4, "half way past the dead zone: half open");
  play_stick_release(&stick, &s);
  CHECK(reg(REG_LPG) == 0, "release shuts the gate it opened");

  /* 4) a change of mode lets go of what the other mode held */
  fez_reg_write(&s, REG_STKMODE, 0);
  push(0, 32767);
  fez_reg_write(&s, REG_STKMODE, 1);
  push(0, 32767);
  CHECK(reg(REG_KBGATE) == 0 && stick.note == -1, "play to swell lets go of the note");
  fez_reg_write(&s, REG_STKMODE, 0);
  push(0, 32767);
  CHECK(reg(REG_LPG) == 0 && stick.swell == 0 && reg(REG_KBGATE) == 1, "swell to play shuts the gate");
  play_stick_release(&stick, &s);

  /* 5) the D-pad: a full push each way; in swell mode the time held opens the gate */
  play_dpad_bit(&stick, DPAD_RIGHT, 1);
  play_dpad(&stick, &s);
  CHECK(stick.dir == 2 && reg(REG_KBGATE) == 1, "D-pad right plays degree 2");
  play_dpad_bit(&stick, DPAD_UP, 1);
  play_dpad(&stick, &s);
  CHECK(stick.dir == 1, "up and right together: the diagonal, degree 1");
  play_stick_release(&stick, &s);
  fez_reg_write(&s, REG_STKMODE, 1);
  fez_reg_write(&s, REG_STKSWELL, 1000);
  play_dpad_bit(&stick, DPAD_DOWN, 1);
  play_dpad(&stick, &s);
  CHECK(reg(REG_PITCH) == play_stick_pitch(&s, 4) && reg(REG_LPG) == 0, "D-pad swell: the note at once, the gate shut");
  stick_ticks(50, 20);
  CHECK(reg(REG_LPG) == 32767, "held for the swell time: open");
  play_dpad_bit(&stick, DPAD_DOWN, 0);
  play_dpad(&stick, &s);
  stick_ticks(50, 20);
  CHECK(reg(REG_LPG) == 0, "let go for the same time: shut");
  play_stick_release(&stick, &s);

  /* 6) colours: the degrees of a just-intoned colour */
  fez_reg_write(&s, REG_STKTYPE, 1);
  CHECK(play_stick_pitch(&s, 3) == reg(REG_STKROOT) + fez_colour_degree(reg(REG_STKSCALE), 3),
        "STKTYPE 1: the colour's degrees");
}

/* A long run of random gestures and mode changes on both players. After each, LPG must be in range and the keyboard device
   tidy (KBGATE set exactly while a key is down). Every so often everything is let go: each key up, and the stick either
   back to the centre first or released where it is (as leaving the STICKS tab does). Then nothing may hang: no key down, KBGATE 0, and once any swell
   has had time to close, LPG 0. */
static uint32_t rng = 2026;
static int rnd(int n) {
  rng ^= rng << 13;
  rng ^= rng >> 17;
  rng ^= rng << 5;
  return (int)(rng % (unsigned)n);
}

static void test_play_random(void) {
  fresh();
  int bad_state = 0, hung = 0, open_gate = 0;
  for (int step = 0; step < 20000; step++) {
    int op = rnd(100);
    if (op < 35) {
      int k = rnd(26);
      play_key(&keys, &s, 'a' + k, k < 24 ? k : -1, rnd(2));
    } else if (op < 55) push(rnd(360), rnd(32768));
    else if (op < 65) {
      play_dpad_bit(&stick, 1 << rnd(4), rnd(2));
      play_dpad(&stick, &s);
    } else if (op < 85) {
      double ms = 1 + rnd(40);
      play_keys_tick(&keys, &s, ms);
      play_stick_tick(&stick, &s, ms);
    } else if (op < 89) fez_reg_write(&s, REG_KBMODE, rnd(3));
    else if (op < 91) {
      fez_reg_write(&s, REG_KBTYPE, rnd(2));
      fez_reg_write(&s, REG_KBCOL, rnd(16));
    } else if (op < 94) fez_reg_write(&s, REG_STKMODE, rnd(3));
    else if (op < 96) {
      fez_reg_write(&s, REG_STKTYPE, rnd(2));
      fez_reg_write(&s, REG_STKSCALE, rnd(16));
    } else if (op < 98) {
      fez_reg_write(&s, REG_KBSWELL, 50 + rnd(400));
      fez_reg_write(&s, REG_STKSWELL, 50 + rnd(400));
    } else fez_reg_write(&s, REG_KBOCT, rnd(8));
    if (reg(REG_LPG) < 0 || reg(REG_LPG) > 32767 || reg(REG_KBGATE) != (s.kb_n > 0)) bad_state++;

    if (step % 250 == 249) { /* let go of everything */
      for (int k = 0; k < 26; k++) play_key(&keys, &s, 'a' + k, 0, 0);
      if (rnd(2)) {
        push(0, 0);
        play_dpad_bit(&stick, 15, 0);
        play_dpad(&stick, &s);
      } /* the stick back to the centre first, */
      play_stick_release(&stick, &s); /* or let go mid-gesture, as leaving the STICKS tab does */
      if (s.kb_n != 0 || reg(REG_KBGATE) != 0) hung++;
      for (int t = 0; t < 30; t++) {
        play_keys_tick(&keys, &s, 20);
        play_stick_tick(&stick, &s, 20);
      } /* 600 ms: longer than any swell here */
      if (reg(REG_LPG) != 0 || keys.swell != 0) open_gate++;
    }
  }
  CHECK(bad_state == 0, "random playing: LPG stays in range and KBGATE shows exactly whether a key is down");
  CHECK(hung == 0, "random playing: once every key is up and the stick let go, no note hangs");
  CHECK(open_gate == 0, "random playing: and once the swells have had time, the gate is shut");
}

/* GLIDE: the heard pitch, eff[REG_PITCH], slides to the PITCH register, whatever wrote it */
static int heard_after(int ticks) {
  for (int i = 0; i < ticks; i++) fez_tick(&s, 5);
  return s.eff[REG_PITCH];
}
static void test_glide(void) {
  /* 1) off by default: a new note is heard at the next tick */
  fresh();
  play_key(&keys, &s, 'z', 0, 1);
  CHECK(reg(REG_GLIDE) == 0 && heard_after(1) == C3, "GLIDE is off in a blank patch: the pitch jumps");

  /* 2) on: PITCH is the new note at once, the heard pitch is on its way, and then arrives exactly */
  fez_reg_write(&s, REG_GLIDE, 16000);
  play_key(&keys, &s, 'm', 12, 1);
  int early = heard_after(2);
  CHECK(reg(REG_PITCH) == C4 && early > C3 && early < C4, "a key glides up from the note before");
  CHECK(heard_after(400) == C4, "and arrives exactly");

  /* 3) letting go of the newer key glides back to the one still held */
  play_key(&keys, &s, 'm', 0, 0);
  early = heard_after(2);
  CHECK(reg(REG_PITCH) == C3 && early < C4 && early > C3, "back to the held key: a glide too");
  CHECK(heard_after(400) == C3, "which also arrives");
  play_keys_off(&keys, &s);

  /* 4) the ways to play that only move PITCH: keys in swell and code modes, the stick in swell mode */
  for (int mode = 1; mode <= 2; mode++) {
    fez_reg_write(&s, REG_KBMODE, mode);
    play_key(&keys, &s, 'm', 12, 1);
    early = heard_after(2);
    CHECK(early > C3 && early < C4 && heard_after(400) == C4, "keys in swell and code modes glide");
    play_keys_off(&keys, &s);
    fez_reg_write(&s, REG_PITCH, C3);
    heard_after(400);
  }
  fez_reg_write(&s, REG_STKMODE, 1);
  push(0, 32767); /* straight up: the root, C4 */
  early = heard_after(2);
  CHECK(early > C3 && early < C4 && heard_after(400) == C4, "the stick in swell mode glides");
  play_stick_release(&stick, &s);

  /* 5) a route to PITCH is added after the glide, so it is not slowed */
  unsigned fault = 0;
  fez_set_pot(&s, 0, 32767);
  fez_set_route(&s, REG_MP0, REG_PITCH, 512, &fault);
  CHECK(!fault && abs(heard_after(1) - (C4 + 512)) <= 1, "a pitch route is heard in full at once");
  s.nroutes = 0;

  /* 6) a route to GLIDE sets the time, and a block that writes GLIDE then PITCH gets the new time for that note */
  fez_reg_write(&s, REG_GLIDE, 0);
  heard_after(1);
  fez_set_route(&s, REG_MP0, REG_GLIDE, 16000, &fault);
  fez_reg_write(&s, REG_PITCH, C3);
  early = heard_after(1);
  CHECK(!fault && early > C3 && early < C4, "a route to GLIDE turns the glide on");
  s.nroutes = 0;
  fez_set_pot(&s, 0, 0);
  heard_after(1);
  vm_set_block(&s.vm, 0, "16000 GLIDE ! C4 PITCH !");
  fez_reg_write(&s, REG_RUN, 0);
  early = heard_after(1);
  CHECK(early > C3 && early < C4, "a block's new GLIDE applies to the note it plays next");

  /* 7) with the quantiser on, a glide is heard as a run of whole notes */
  heard_after(400);
  fez_reg_write(&s, REG_QON, 1);
  fez_reg_write(&s, REG_PITCH, C3);
  int whole = 1;
  for (int i = 0; i < 400; i++) whole &= heard_after(1) % 256 == 0;
  CHECK(whole && s.eff[REG_PITCH] == C3, "the quantiser turns a glide into steps");

  /* 8) a patch load starts on its own pitch: nothing glides in from the last patch */
  fez_reg_write(&s, REG_PITCH, 0);
  heard_after(400);
  fez_load_blank(&s);
  CHECK(s.eff[REG_PITCH] == C4 && s.glide == C4, "a load does not glide in from the patch before");
}

void test_play(void) {
  test_glide();
  test_keys();
  test_key_blocks();
  test_stick_blocks();
  test_stick();
  test_play_random();
}
