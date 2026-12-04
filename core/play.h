/* Playing the synth by hand: what a gesture plays. The computer keys of the keyboard device live here (more players
   follow), each as a small struct the caller owns, and functions that turn a key going down or up into notes,
   PITCH and LPG.

   There are no screens and no platform code here. A UI decides WHEN a gesture counts (which tab is in front, whether
   a dialog is open, which physical key is which); this file decides WHAT it plays. So the desktop, the handheld and any
   other front end play the same way.

   Call these with the audio callback locked out, like any other write to the synth. */
#ifndef FEZ_PLAY_H
#define FEZ_PLAY_H

#include "fez.h"

/* ---- the keyboard device's keys ----
   Up to 128 keys, each named by a number the caller picks (the desktop uses the key's lower-case ASCII code), so a key up
   always finds the key down it belongs to. What a key plays is set by the registers KBMODE (play, swell, pitch only),
   KBTYPE (chromatic, or the degrees of colour KBCOL above KBROOT), KBOCT and KBSWELL. */
enum { PLAY_PITCH_ONLY = 1000 };   /* key_note for a key down in pitch-only mode: positive (so not a swell key) but above any note + 1 */
typedef struct {
  int key_note[128];      /* the note each key started, plus one (0: the key is up; negative: held in swell mode;
                             PLAY_PITCH_ONLY: held in pitch-only mode, with no note to let go of) */
  double swell;           /* swell mode: how far LPG is open, 0..1 */
} PlayKeys;

void play_keys_init(PlayKeys *k);
/* Key `key` (0..127) went down or up. semitone is its place on the keyboard, 0..23 semitones above the bottom key (two
   octaves); a key up ignores it. Returns 1 if the key was taken: every key down is (a silent black key in colour mode
   too), and a key up only if that key was down. */
int  play_key(PlayKeys *k, FezSynth *s, int key, int semitone, int down);
void play_keys_off(PlayKeys *k, FezSynth *s);              /* let go of every key (and every note the synth holds) */
void play_keys_tick(PlayKeys *k, FezSynth *s, double dt_ms);   /* every frame: move a swell on by dt_ms */
int  play_key_held(const PlayKeys *k, int key);            /* 1 while that key is down (to draw it lit) */

#endif
