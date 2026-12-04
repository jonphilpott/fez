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
static void keys_ticks(int n, double ms) { for (int i = 0; i < n; i++) play_keys_tick(&keys, &s, ms); }
static void stick_ticks(int n, double ms) { for (int i = 0; i < n; i++) play_stick_tick(&stick, &s, ms); }
/* the stick pushed `amount` (of 32767) at `deg` degrees clockwise from straight up */
static void push(double deg, double amount) {
  double a = deg * FEZ_PI / 180;
  play_stick(&stick, &s, (int)lround(amount * sin(a)), (int)lround(amount * cos(a)));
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
  CHECK(play_key(&keys, &s, 'z', 0, 0) == 1 && reg(REG_KBGATE) == 0 && s.kb_n == 0, "a key up finds its note even after KBOCT changed");
  CHECK(play_key(&keys, &s, 'z', 0, 0) == 0, "a key up for a key that is not down is not taken");
  CHECK(play_key(&keys, &s, 'a', -1, 1) == 0, "a key that is not on the keyboard is not taken");

  /* 2) pitch only: PITCH moves, nothing else */
  fresh();
  fez_reg_write(&s, REG_KBMODE, 2);
  play_key(&keys, &s, 'x', 2, 1);
  CHECK(reg(REG_PITCH) == C3 + 2 * 256 && reg(REG_KBGATE) == 0 && s.kb_n == 0, "pitch only: PITCH, but no note");
  keys_ticks(10, 100);
  CHECK(reg(REG_LPG) == 0, "pitch only: no swell either");
  CHECK(play_key(&keys, &s, 'x', 2, 0) == 1 && !play_key_held(&keys, 'x'), "its key up is taken and lets go of nothing");

  /* 3) swell: PITCH with no attack, and LPG opens over KBSWELL ms while held */
  fresh();
  fez_reg_write(&s, REG_KBMODE, 1);
  fez_reg_write(&s, REG_KBSWELL, 1000);
  play_key(&keys, &s, 'c', 4, 1);
  CHECK(reg(REG_PITCH) == C3 + 4 * 256 && reg(REG_KBGATE) == 0 && reg(REG_LPG) == 0, "swell: PITCH moves, no note, the gate still shut");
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
  CHECK(play_key(&keys, &s, 's', 1, 1) == 1 && s.kb_n == 0 && reg(REG_PITCH) == C4, "a black key is taken but plays nothing");
  play_key(&keys, &s, 'z', 0, 1);
  CHECK(reg(REG_PITCH) == reg(REG_KBROOT) && reg(REG_KBGATE) == 1, "the bottom white key is the root");
  play_key(&keys, &s, 'x', 2, 1);
  CHECK(reg(REG_PITCH) == reg(REG_KBROOT) + fez_colour_degree(reg(REG_KBCOL), 1), "the next white key is the next degree, exactly");

  /* 5) all off */
  play_keys_off(&keys, &s);
  CHECK(s.kb_n == 0 && reg(REG_KBGATE) == 0 && !play_key_held(&keys, 'z') && !play_key_held(&keys, 'x'), "all off lets go of every key");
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
  CHECK(reg(REG_PITCH) == play_stick_pitch(&s, 2) && reg(REG_LPG) == 32767 && reg(REG_KBGATE) == 0, "swell: full push, gate open, no note");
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
  play_dpad_bit(&stick, DPAD_RIGHT, 1); play_dpad(&stick, &s);
  CHECK(stick.dir == 2 && reg(REG_KBGATE) == 1, "D-pad right plays degree 2");
  play_dpad_bit(&stick, DPAD_UP, 1); play_dpad(&stick, &s);
  CHECK(stick.dir == 1, "up and right together: the diagonal, degree 1");
  play_stick_release(&stick, &s);
  fez_reg_write(&s, REG_STKMODE, 1);
  fez_reg_write(&s, REG_STKSWELL, 1000);
  play_dpad_bit(&stick, DPAD_DOWN, 1); play_dpad(&stick, &s);
  CHECK(reg(REG_PITCH) == play_stick_pitch(&s, 4) && reg(REG_LPG) == 0, "D-pad swell: the note at once, the gate shut");
  stick_ticks(50, 20);
  CHECK(reg(REG_LPG) == 32767, "held for the swell time: open");
  play_dpad_bit(&stick, DPAD_DOWN, 0); play_dpad(&stick, &s);
  stick_ticks(50, 20);
  CHECK(reg(REG_LPG) == 0, "let go for the same time: shut");
  play_stick_release(&stick, &s);

  /* 6) colours: the degrees of a just-intoned colour */
  fez_reg_write(&s, REG_STKTYPE, 1);
  CHECK(play_stick_pitch(&s, 3) == reg(REG_STKROOT) + fez_colour_degree(reg(REG_STKSCALE), 3), "STKTYPE 1: the colour's degrees");
}

static void test_glide(void) {
  PlayGlide g;
  fresh();
  play_glide_init(&g);
  int root = reg(REG_STKROOT);
  /* 1) with no snap, any pitch exactly, and the level is the gate */
  play_glide(&g, &s, 3.5, 0.5, 0);
  CHECK(reg(REG_PITCH) == root + 3 * 256 + 128 && abs(reg(REG_LPG) - 16384) <= 1 && s.kb_n == 0, "glide: any pitch, LPG from the level, no note");
  play_glide(&g, &s, -2, 2, 0);
  CHECK(reg(REG_PITCH) == root - 512 && reg(REG_LPG) == 32767, "below the root too, and the level stops at full");
  /* 2) snap pulls toward the scale's degrees (a blank patch: major, so degrees 0 2 4 5 7 9 11 12 ...) */
  CHECK(fez_scale_degree(reg(REG_STKSCALE), 1) == 512, "the test assumes the second degree is two semitones up");
  play_glide(&g, &s, 0.4, 1, 1);
  CHECK(abs(reg(REG_PITCH) - root) < 8, "full snap: near a degree the pitch sits on it");
  play_glide(&g, &s, 1.0, 1, 1);
  CHECK(reg(REG_PITCH) == root + 256, "half way between two degrees it is half way, at any snap");
  play_glide(&g, &s, 0.4, 1, 0.5);
  int half = reg(REG_PITCH);
  CHECK(half > root && half < root + (int)lround(0.4 * 256), "some snap: part of the way to the degree");
  /* 3) a slide never jumps: sweep two octaves in small steps at full snap */
  int last = -1, biggest = 0;
  for (int i = 0; i <= 2400; i++) {
    play_glide(&g, &s, i / 100.0, 1, 1);
    if (last >= 0 && abs(reg(REG_PITCH) - last) > biggest) biggest = abs(reg(REG_PITCH) - last);
    last = reg(REG_PITCH);
  }
  CHECK(biggest < 64, "full snap still slides: no step of a hundredth of a semitone moves it a quarter semitone");
  CHECK(last == root + 24 * 256, "and two octaves up lands on the octave");
  /* 4) far outside any sensible range: still a real pitch (clamped), never garbage */
  {                                                              /* (each snap makes a different curve: 0.5 an even power, 0.3 a fractional one) */
    static const double SNAPS[] = { 0, 0.3, 0.5, 1 };
    int ok = 1;
    for (int i = 0; i < 4; i++) {
      play_glide(&g, &s, 1000, 1, SNAPS[i]);  if (reg(REG_PITCH) != 32767) ok = 0;
      play_glide(&g, &s, 300, 1, SNAPS[i]);   if (reg(REG_PITCH) != 32767) ok = 0;
      play_glide(&g, &s, -1000, 1, SNAPS[i]); if (reg(REG_PITCH) != 0) ok = 0;
    }
    CHECK(ok, "a glide far outside the range is clamped to the top or the bottom, at any pull");
  }
  /* 5) release shuts the gate it opened, and only that */
  play_glide_release(&g, &s);
  CHECK(reg(REG_LPG) == 0 && !g.on, "release shuts the gate");
  fez_reg_write(&s, REG_LPG, 7000);
  play_glide_release(&g, &s);
  CHECK(reg(REG_LPG) == 7000, "a second release leaves LPG alone");
}

/* A long run of random gestures and mode changes on both players. After each, LPG must be in range and the keyboard device
   tidy (KBGATE set exactly while a key is down). Every so often everything is let go: each key up, and the stick either
   back to the centre first or released where it is (as leaving the STICKS tab does). Then nothing may hang: no key down, KBGATE 0, and once any swell
   has had time to close, LPG 0. */
static uint32_t rng = 2026;
static int rnd(int n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (int)(rng % (unsigned)n); }

static void test_play_random(void) {
  fresh();
  int bad_state = 0, hung = 0, open_gate = 0;
  for (int step = 0; step < 20000; step++) {
    int op = rnd(100);
    if (op < 35) { int k = rnd(26); play_key(&keys, &s, 'a' + k, k < 24 ? k : -1, rnd(2)); }
    else if (op < 55) push(rnd(360), rnd(32768));
    else if (op < 65) { play_dpad_bit(&stick, 1 << rnd(4), rnd(2)); play_dpad(&stick, &s); }
    else if (op < 85) { double ms = 1 + rnd(40); play_keys_tick(&keys, &s, ms); play_stick_tick(&stick, &s, ms); }
    else if (op < 89) fez_reg_write(&s, REG_KBMODE, rnd(3));
    else if (op < 91) { fez_reg_write(&s, REG_KBTYPE, rnd(2)); fez_reg_write(&s, REG_KBCOL, rnd(16)); }
    else if (op < 94) fez_reg_write(&s, REG_STKMODE, rnd(2));
    else if (op < 96) { fez_reg_write(&s, REG_STKTYPE, rnd(2)); fez_reg_write(&s, REG_STKSCALE, rnd(16)); }
    else if (op < 98) { fez_reg_write(&s, REG_KBSWELL, 50 + rnd(400)); fez_reg_write(&s, REG_STKSWELL, 50 + rnd(400)); }
    else fez_reg_write(&s, REG_KBOCT, rnd(8));
    if (reg(REG_LPG) < 0 || reg(REG_LPG) > 32767 || reg(REG_KBGATE) != (s.kb_n > 0)) bad_state++;

    if (step % 250 == 249) {                                          /* let go of everything */
      for (int k = 0; k < 26; k++) play_key(&keys, &s, 'a' + k, 0, 0);
      if (rnd(2)) { push(0, 0); play_dpad_bit(&stick, 15, 0); play_dpad(&stick, &s); }   /* the stick back to the centre first, */
      play_stick_release(&stick, &s);                                 /* or let go mid-gesture, as leaving the STICKS tab does */
      if (s.kb_n != 0 || reg(REG_KBGATE) != 0) hung++;
      for (int t = 0; t < 30; t++) { play_keys_tick(&keys, &s, 20); play_stick_tick(&stick, &s, 20); }   /* 600 ms: longer than any swell here */
      if (reg(REG_LPG) != 0 || keys.swell != 0) open_gate++;
    }
  }
  CHECK(bad_state == 0, "random playing: LPG stays in range and KBGATE shows exactly whether a key is down");
  CHECK(hung == 0, "random playing: once every key is up and the stick let go, no note hangs");
  CHECK(open_gate == 0, "random playing: and once the swells have had time, the gate is shut");
}

void test_play(void) {
  test_keys();
  test_stick();
  test_glide();
  test_play_random();
}
