/* Playing the synth by hand: see play.h. */
#include "play.h"
#include <math.h>
#include <string.h>

/* ---------------------------------------------------------------- the keyboard device's keys */

void play_keys_init(PlayKeys *k) { memset(k, 0, sizeof *k); }

int play_key_held(const PlayKeys *k, int key) { return key >= 0 && key < 128 && k->key_note[key] != 0; }

int play_key(PlayKeys *k, FezSynth *s, int key, int semitone, int down) {
  if (key < 0 || key >= 128) return 0;
  if (!down) {                                                  /* a key up is always honoured, or the note would hang */
    int n = k->key_note[key];
    if (!n) return 0;
    if (n > 0 && n != PLAY_PITCH_ONLY) fez_note_off(s, n - 1);   /* a swell key (negative) only stops holding the swell open; a pitch-only key has no note to let go of */
    k->key_note[key] = 0;
    return 1;
  }
  if (k->key_note[key]) return 1;                               /* key repeat: the key is already down */
  if (semitone < 0) return 0;

  /* 1) the pitch (8.8) this key plays */
  int base = (fez_reg_read(s, REG_KBOCT) + 1) * 12;            /* KBOCT 3: the bottom key is MIDI 48, C3 */
  int pitch;
  if (fez_reg_read(s, REG_KBTYPE)) {
    /* Colour mode: the white keys are steps of the colour, in order up the keyboard (the bottom octave's white keys are
       degrees 0 to 6, the next octave's go on from 7), above KBROOT (any note; KBOCT is for chromatic mode only). The black
       keys are silent. A colour is just-intoned, so its notes fall between the keys: step 3 presses the nearest whole note,
       then sets PITCH exactly, as the stick does. */
    static const int WHITE_INDEX[12] = { 0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6 };   /* semitone in the octave -> white key 0..6 */
    int w = WHITE_INDEX[semitone % 12];
    if (w < 0) return 1;                                         /* a black key: taken (it is not typing), but silent */
    pitch = fez_reg_read(s, REG_KBROOT) + fez_colour_degree(fez_reg_read(s, REG_KBCOL), (semitone / 12) * 7 + w);
  } else pitch = (base + semitone) * 256;
  pitch = fez_clamp(pitch, 0, 127 * 256);
  int note = (pitch + 128) / 256;

  /* 2) swell mode: the key only moves PITCH, with no attack; play_keys_tick opens LPG while any such key is held.
        The key is remembered as a negative number, so its key up knows there is no note to let go of. */
  int mode = fez_reg_read(s, REG_KBMODE);
  if (mode == 1) {
    fez_reg_write(s, REG_PITCH, pitch);
    k->key_note[key] = -(note + 1);
    return 1;
  }
  /* 2b) pitch-only mode: the same, but nothing else moves, so a pot or a block can shape the sound (a swell on a knob, say).
         The key is marked PLAY_PITCH_ONLY: held (it lights on the piano) but with no note to let go of and no swell to hold open. */
  if (mode == 2) {
    fez_reg_write(s, REG_PITCH, pitch);
    k->key_note[key] = PLAY_PITCH_ONLY;
    return 1;
  }

  /* 3) play mode: a note through the keyboard device (the attack, KBNOTE, KBPUL), then the exact pitch */
  fez_note_on(s, note);
  fez_reg_write(s, REG_PITCH, pitch);
  k->key_note[key] = note + 1;                                  /* remembered, so the key up lets go of this note even if KBOCT changes meanwhile */
  return 1;
}

/* Swell mode: LPG opens over KBSWELL ms while any swell key is held, and closes over the same time once none is. The
   caller runs it every frame, whatever is on screen: key ups always arrive (or play_keys_off lets go of them all), so a
   swell left open closes by itself. */
void play_keys_tick(PlayKeys *k, FezSynth *s, double dt_ms) {
  int held = 0;
  for (int i = 0; i < 128 && !held; i++) held = k->key_note[i] < 0;
  if (!held && k->swell <= 0) return;                           /* closed and nothing held: leave LPG alone */
  double step = dt_ms / fez_reg_read(s, REG_KBSWELL);
  k->swell += held ? step : -step;
  k->swell = k->swell < 0 ? 0 : k->swell > 1 ? 1 : k->swell;
  fez_reg_write(s, REG_LPG, (int)lround(k->swell * 32767));
}

void play_keys_off(PlayKeys *k, FezSynth *s) {
  fez_all_notes_off(s);
  memset(k->key_note, 0, sizeof k->key_note);
}
