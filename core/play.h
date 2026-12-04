/* Playing the synth by hand: what a gesture plays. Three players live here: the keyboard device's computer keys, a
   gamepad's stick (with its D-pad) and a glide for a hand moving freely (a theremin), each as a small struct the caller owns, and functions that turn a key going down or
   a stick moving into notes, PITCH and LPG.

   There are no screens and no platform code here. A UI decides WHEN a gesture counts (which tab is in front, whether
   a dialog is open, which physical key is which); this file decides WHAT it plays. So the desktop, the handheld and any
   other front end play the same way.

   Call these with the audio callback locked out, like any other write to the synth.

   Known overlap: the keys' swell, the stick's swell and the glide all write LPG, so if two are open at once the last
   writer wins. Reaching it takes two of them played in the same moment (a held key and a pushed gamepad stick on
   different tiles, or a key held while a VR hand plays the glide), and each rewrites LPG every frame, so it was left
   alone. */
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
/* Key `key` (0..127) went down or up. semitone is its place on the keyboard, in semitones above the bottom key (the
   desktop's layout gives 0..23, two octaves). It is not range-checked: a larger value plays higher, and the pitch is
   clamped to the MIDI range (in colour mode it climbs on up the degrees). A key up ignores it.
   Returns 1 if the key was taken: every key down is (a silent black key in colour mode too), and a key up only if that
   key was down. */
int  play_key(PlayKeys *k, FezSynth *s, int key, int semitone, int down);
void play_keys_off(PlayKeys *k, FezSynth *s);              /* let go of every key (and every note the synth holds) */
void play_keys_tick(PlayKeys *k, FezSynth *s, double dt_ms);   /* every frame: move a swell on by dt_ms */
int  play_key_held(const PlayKeys *k, int key);            /* 1 while that key is down (to draw it lit) */

/* ---- a stick that plays a scale ----
   The stick's direction picks a degree: up is degree 0 and each 45 degrees clockwise is the next, so the eight directions
   are degrees 0 to 7 of the scale (or colour) STKTYPE and STKSCALE pick, above STKROOT. STKMODE picks how it sounds:
     play   pushing out plays the note (through fez_note_on, like a key: the envelope fires and holds; KBPUL pulsers fire);
            moving round to another direction plays the next, and letting the stick go back to the centre lets go.
     swell  the direction sets PITCH without a new attack, and how far the stick is pushed sets LPG (the gate held
            open by hand), so a note swells in and fades as the stick returns.
   A D-pad plays too: its eight directions (diagonals included) are the stick pushed all the way that way. It cannot say
   how far it is pushed, so for a swell the time held stands in for the distance (STKSWELL ms to open, the same to close). */
enum { DPAD_UP = 1, DPAD_RIGHT = 2, DPAD_DOWN = 4, DPAD_LEFT = 8 };   /* the D-pad's directions, as bits */
typedef struct {
  int x, y;               /* where the stick is, -32767..32767 each, up and right positive (also what a D-pad stands for) */
  int dir;                /* the direction held (0 up, clockwise to 7) or -1 */
  int note;               /* the key (MIDI note) held down, or -1 */
  int pitch;              /* the exact pitch sounding (8.8; a colour's just notes fall between keys) */
  int swell;              /* 1 when LPG is ours: letting go puts it back to 0 */
  int dpad;               /* the D-pad directions held (DPAD_UP ...) */
  double dpad_level;      /* how far a D-pad swell has opened LPG, 0..1 */
} PlayStick;

void play_stick_init(PlayStick *p);
void play_stick(PlayStick *p, FezSynth *s, int x, int y);   /* the stick moved: x right, y up, -32767..32767 */
void play_dpad_bit(PlayStick *p, int bit, int down);        /* a D-pad direction went down or up: only noted (see play_dpad) */
void play_dpad(PlayStick *p, FezSynth *s);                  /* play the D-pad directions held now */
void play_stick_tick(PlayStick *p, FezSynth *s, double dt_ms);   /* every frame while the stick plays: move a D-pad swell on */
void play_stick_release(PlayStick *p, FezSynth *s);         /* let go of the stick's note and LPG, and forget the D-pad */
int  play_stick_active(const PlayStick *p);                 /* 1 if anything is held or ours (a release would do something) */
int  play_stick_pitch(FezSynth *s, int dir);                /* the pitch (8.8) of direction dir: STKROOT plus that degree */

/* ---- a glide: any pitch, any loudness ----
   For a hand that moves continuously, like a theremin's: each call sets PITCH to any pitch (not only whole notes) and LPG to
   any opening, with no attack, so the sound follows the hand. It shares the stick's settings: the pitch is in semitones
   above STKROOT, and the scale it is pulled toward is the stick's (STKTYPE, STKSCALE), so changing those changes both.
     above   semitones over STKROOT, fractions welcome, below it too. Not range-checked: the pitch is clamped to PITCH's
             range, and a pitch farther than 200 degrees from the root is played as asked, with no pull.
     level   how far the gate opens, 0..1 (clamped).
     snap    the pull toward the nearest degree, 0..1 (above 1 counts as 1): 0 plays exactly what is asked, 1 all but steps
             from degree to degree, and anything between still slides without jumping. */
typedef struct {
  int on;                 /* 1 while LPG is ours: release puts it back to 0 */
  int pitch;              /* the pitch last played (8.8) */
} PlayGlide;

void play_glide_init(PlayGlide *g);
void play_glide(PlayGlide *g, FezSynth *s, double above, double level, double snap);   /* above: semitones over STKROOT; level 0..1 */
void play_glide_release(PlayGlide *g, FezSynth *s);         /* shut the gate it opened */

#endif
