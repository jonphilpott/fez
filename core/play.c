/* Playing the synth by hand: see play.h. */
#include "play.h"
#include <math.h>
#include <string.h>

/* ---------------------------------------------------------------- shared by the players */

/* Play an exact pitch (8.8) as a note. The keyboard device takes whole notes, so this presses the nearest key (the attack,
   KBNOTE, KBBLK) and then sets PITCH exactly: a colour's just-intoned notes fall between the keys. Returns the key pressed. */
static int pitch_on(FezSynth *s, int pitch) {
  int note = (pitch + 128) / 256;
  fez_note_on(s, note);
  fez_reg_write(s, REG_PITCH, pitch);
  return note;
}

/* The swell and code modes' press, of a key or a stick: it moves PITCH and triggers the KBBLK blocks, but is no note: no
   attack, and KBNOTE and KBGATE stay put. The blocks run on the next tick, so they read the new PITCH. */
static void pitch_and_blocks(FezSynth *s, int pitch) {
  fez_reg_write(s, REG_PITCH, pitch);
  fez_trigger(s, s->mem[REG_KBBLK]);
}

/* A swell: the lowpass gate opened by time held instead of by an envelope. *level (0..1) moves toward open while held and
   toward shut otherwise, taking the ms in register time_reg (KBSWELL, STKSWELL) to cross, and LPG follows it. */
static void swell_move(double *level, FezSynth *s, int held, int time_reg, double dt_ms) {
  double step = dt_ms / fez_reg_read(s, time_reg);
  *level += held ? step : -step;
  *level = *level < 0 ? 0 : *level > 1 ? 1 : *level;
  fez_reg_write(s, REG_LPG, (int)lround(*level * 32767));
}

/* ---------------------------------------------------------------- the keyboard device's keys */

void play_keys_init(PlayKeys *k) { memset(k, 0, sizeof *k); }

int play_key_held(const PlayKeys *k, int key) { return key >= 0 && key < 128 && k->key_note[key] != 0; }

int play_key(PlayKeys *k, FezSynth *s, int key, int semitone, int down) {
  if (key < 0 || key >= 128) return 0;
  if (!down) { /* a key up is always honoured, or the note would hang */
    int n = k->key_note[key];
    if (!n) return 0;
    if (n > 0 && n != PLAY_CODE_KEY)
      fez_note_off(
          s, n - 1); /* a swell key (negative) only stops holding the swell open; a code key has no note to let go of */
    k->key_note[key] = 0;
    return 1;
  }
  if (k->key_note[key]) return 1; /* key repeat: the key is already down */
  if (semitone < 0) return 0;

  /* 1) the pitch (8.8) this key plays */
  int base = (fez_reg_read(s, REG_KBOCT) + 1) * 12; /* KBOCT 3: the bottom key is MIDI 48, C3 */
  int pitch;
  if (fez_reg_read(s, REG_KBTYPE)) {
    /* Colour mode: the white keys are steps of the colour, in order up the keyboard (the bottom octave's white keys are
       degrees 0 to 6, the next octave's go on from 7), above KBROOT (any note; KBOCT is for chromatic mode only). The black
       keys are silent. A colour is just-intoned, so its notes fall between the keys: step 3 presses the nearest whole note,
       then sets PITCH exactly, as the stick does. */
    static const int WHITE_INDEX[12] = {0,  -1, 1,  -1, 2,  3,
                                        -1, 4,  -1, 5,  -1, 6}; /* semitone in the octave -> white key 0..6 */
    int w = WHITE_INDEX[semitone % 12];
    if (w < 0) return 1; /* a black key: taken (it is not typing), but silent */
    pitch = fez_reg_read(s, REG_KBROOT) + fez_colour_degree(fez_reg_read(s, REG_KBCOL), (semitone / 12) * 7 + w);
  } else pitch = (base + semitone) * 256;
  pitch = fez_clamp(pitch, 0, 127 * 256);
  int note = (pitch + 128) / 256;

  /* 2) swell mode: the key moves PITCH and triggers its blocks, with no attack; play_keys_tick opens LPG while any such
        key is held.
        The key is remembered as a negative number, so its key up knows there is no note to let go of. */
  int mode = fez_reg_read(s, REG_KBMODE);
  if (mode == 1) {
    pitch_and_blocks(s, pitch);
    k->key_note[key] = -(note + 1);
    return 1;
  }
  /* 2b) code mode: the same, but LPG is left alone too, so a pot or the key's own blocks can shape the sound (a swell
         on a knob, a grain on each key).
         The key is marked PLAY_CODE_KEY: held (it lights on the piano) but with no note to let go of and no swell to hold open. */
  if (mode == 2) {
    pitch_and_blocks(s, pitch);
    k->key_note[key] = PLAY_CODE_KEY;
    return 1;
  }

  /* 3) play mode: a note through the keyboard device (the attack, KBNOTE, KBBLK), then the exact pitch */
  k->key_note[key] =
      pitch_on(s, pitch) + 1; /* remembered, so the key up lets go of this note even if KBOCT changes meanwhile */
  return 1;
}

/* Swell mode: LPG opens over KBSWELL ms while any swell key is held, and closes over the same time once none is. The
   caller runs it every frame, whatever is on screen: key ups always arrive (or play_keys_off lets go of them all), so a
   swell left open closes by itself. */
void play_keys_tick(PlayKeys *k, FezSynth *s, double dt_ms) {
  int held = 0;
  for (int i = 0; i < 128 && !held; i++) held = k->key_note[i] < 0;
  if (!held && k->swell <= 0) return; /* closed and nothing held: leave LPG alone */
  swell_move(&k->swell, s, held, REG_KBSWELL, dt_ms);
}

void play_keys_off(PlayKeys *k, FezSynth *s) {
  fez_all_notes_off(s);
  memset(k->key_note, 0, sizeof k->key_note);
}

/* ---------------------------------------------------------------- a stick that plays a scale (see play.h) */

#define STK_ON   12000 /* pushed this far (of 32767) the stick picks a direction */
#define STK_OFF  8000  /* and lets go only back inside this: the gap stops a note chattering at the edge */
#define STK_DEAD 4096  /* LPG is 0 inside this (a stick at rest is never exactly at the centre) */
#define STK_HOLD 30.0  /* degrees: the direction changes only this far past the middle of its slice (22.5 + 7.5) */

void play_stick_init(PlayStick *p) {
  memset(p, 0, sizeof *p);
  p->dir = p->note = -1;
}

int play_stick_active(const PlayStick *p) { return p->dir >= 0 || p->note >= 0 || p->swell || p->dpad; }

int play_stick_pitch(FezSynth *s, int dir) {
  int k = fez_reg_read(s, REG_STKSCALE);
  int above = fez_reg_read(s, REG_STKTYPE) ? fez_colour_degree(k & 15, dir) : fez_scale_degree(k, dir);
  return fez_clamp(fez_reg_read(s, REG_STKROOT) + above, 0, 32767);
}

void play_stick_release(PlayStick *p, FezSynth *s) {
  if (p->note >= 0) fez_note_off(s, p->note);
  if (p->swell) fez_reg_write(s, REG_LPG, 0);
  p->note = p->dir = -1;
  p->swell = 0;
  p->dpad = 0;
  p->dpad_level = 0;
}

void play_stick(PlayStick *p, FezSynth *s, int x, int y) {
  int mode = fez_reg_read(s, REG_STKMODE); /* 0 play, 1 swell, 2 code */
  int was = p->dir;                        /* the direction before this move, to see a new one */
  p->x = x;
  p->y = y;
  /* 1) a change of mode lets go of what the other mode held */
  if (mode != 0 && p->note >= 0) {
    fez_note_off(s, p->note);
    p->note = -1;
  }
  if (mode != 1 && p->swell) {
    fez_reg_write(s, REG_LPG, 0);
    p->swell = 0;
  }
  /* 2) how far and which way. atan2(x, y) measures the angle from straight up, clockwise, in -180..180 degrees. */
  double mag = sqrt((double)x * x + (double)y * y), ang = atan2((double)x, (double)y) * 180.0 / FEZ_PI;
  if (ang < 0) ang += 360;
  int out = mag > STK_ON || (p->dir >= 0 && mag > STK_OFF);
  if (!out) p->dir = -1;
  else {
    int dir = (int)floor((ang + 22.5) / 45.0) % 8; /* the 45 degree slice it points into */
    if (p->dir >= 0 && dir != p->dir) {            /* near a border: keep the old slice until clearly past it */
      double off = fabs(ang - p->dir * 45.0);
      if (off > 180) off = 360 - off;
      if (off < STK_HOLD) dir = p->dir;
    }
    p->dir = dir;
  }
  int fresh = p->dir >= 0 && p->dir != was; /* pushed out, or moved round to another direction */
  /* 3) play: a new direction is a new note (pitch_on: the nearest key, then the exact pitch). The new key goes down before
     the old one comes up, so the voice never sees no key held between them. */
  if (mode == 0) {
    int pitch = p->dir >= 0 ? play_stick_pitch(s, p->dir) : -1;
    if (pitch != (p->note >= 0 ? p->pitch : -1)) {
      int old = p->note, note = pitch >= 0 ? pitch_on(s, pitch) : -1;
      if (old >= 0 && old != note) fez_note_off(s, old); /* the same key again was simply pressed again */
      p->note = note;
      p->pitch = pitch;
    }
    return;
  }
  /* 4) swell and code: a new direction moves PITCH and triggers the blocks (no attack). In code mode that is all: PITCH is
     written once, so a block may change it while the stick is held. */
  if (fresh) pitch_and_blocks(s, play_stick_pitch(s, p->dir));
  if (mode == 2) return;
  /* 5) swell: PITCH follows the direction (and a change of root or scale) as the stick moves; the distance past the dead
     zone opens the gate, 0 to full */
  if (p->dir >= 0) fez_reg_write(s, REG_PITCH, play_stick_pitch(s, p->dir));
  double open = (mag > 32767 ? 32767 : mag) - STK_DEAD;
  fez_reg_write(s, REG_LPG, open > 0 ? (int)(open * 32767 / (32767 - STK_DEAD)) : 0);
  p->swell = 1;
}

/* The D-pad. In play and code modes a press goes through play_stick as a full push that way; for a swell, play_stick_tick opens
   LPG over STKSWELL ms while a direction is held and closes it over the same time once none is; changing direction
   meanwhile only changes the note. */
static const signed char DPAD_DIR[16] =
    {/* the bits held (1 up, 2 right, 4 down, 8 left) to a direction, -1 for none or nonsense */
     -1, 0, 2, 1, 4, -1, 3, -1, 6, 7, -1, -1, 5, -1, -1, -1};

void play_dpad_bit(PlayStick *p, int bit, int down) {
  if (down) p->dpad |= bit;
  else p->dpad &= ~bit;
}

void play_dpad(PlayStick *p, FezSynth *s) {
  int dir = DPAD_DIR[p->dpad & 15];
  int x = dir >= 0 ? (int)lround(32767 * sin(dir * 45.0 * FEZ_PI / 180)) : 0,
      y = dir >= 0 ? (int)lround(32767 * cos(dir * 45.0 * FEZ_PI / 180)) : 0;
  if (fez_reg_read(s, REG_STKMODE) != 1) {
    play_stick(p, s, x, y);
    return;
  } /* play or code: a full push that way */
  p->x = x;
  p->y = y; /* swell: the note and its blocks now (no attack), the gate in the tick */
  int fresh = dir != p->dir;
  p->dir = dir;
  /* swell = 1 marks LPG as ours, so play_stick_release (leaving the tab) puts it back to 0. It is set here, on the press,
     because PITCH has moved and the ramp's first LPG write comes on the next tick; play_stick_tick sets it again each time
     it writes LPG. The two overlap; the second is a safeguard and may be redundant. */
  if (dir >= 0) {
    if (fresh) pitch_and_blocks(s, play_stick_pitch(s, dir));
    p->swell = 1;
  }
}

/* Each frame while the stick plays: a D-pad swell opens or closes by the time that passed. */
void play_stick_tick(PlayStick *p, FezSynth *s, double dt_ms) {
  if (fez_reg_read(s, REG_STKMODE) != 1 || (!p->dpad && p->dpad_level <= 0)) return; /* nothing of the D-pad's to move */
  swell_move(&p->dpad_level, s, DPAD_DIR[p->dpad & 15] >= 0, REG_STKSWELL, dt_ms);
  p->swell = 1; /* LPG is ours: letting go puts it back to 0 */
}
