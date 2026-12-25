/* How registers and parameters are listed, formatted and edited, shared by every screen (handheld and desktop).
   Pure functions on a FezSynth: no drawing, no platform code. */
#ifndef FEZ_REGVIEW_H
#define FEZ_REGVIEW_H

#include <stddef.h>
#include "fez.h"

typedef struct {
  const char *name;
  int addr;
  int ro, wo, is_signed;
} RegEntry;

/* Every register a person can see (address 100 up, no per-block P0..P15), sorted by address. Returns the count. */
int regview_list(RegEntry *out, int max);
/* The register map's groups, for headings in lists and in the manual. Each starts at the first register of its run (the map
   keeps every device's registers in one unbroken run, so a heading is just "from here on"). The starts are register constants,
   so if a group moves the heading moves with it; only a register added in front of a group's first one needs this table
   touched. */
typedef struct {
  const char *name;
  int first;
} RegGroup;
extern const RegGroup REG_GROUPS[];
extern const int REG_GROUP_COUNT;

/* Addresses of the parameter registers in table order, without GATE. Returns the count. */
int regview_params(int *out, int max);
const char *regview_param_name(const FezSynth *s, int addr);

/* A parameter's value in its own units: hertz, seconds, percent, a wave name, a note. */
void regview_fmt_param(char *out, size_t n, int addr, int value);
void regview_fmt_pct(char *out, size_t n, int value);
void regview_fmt_note(char *out, size_t n, int pitch);
int regview_fmt_device(char *out, size_t n, const FezSynth *s, int addr, int value);
/* (regview_fmt_device: a buffer voice or slew time register in friendly units: 1, or 0 if not one) */
void regview_fmt_blocks(char *out, size_t n, int set); /* a set of blocks (bit n = block n) as four hex digits, "0x0012" */
void regview_fmt_interval(char *out, size_t n, int pitch); /* MDPITCH with MDTRACK on: semitones from C4 (+7st) */

/* Typing a value in the units the value column shows ("50" on a percent row is 50%; "1.5s", "200ms", "2k" and note names like
   c#3 are accepted too; a bare number is in the unit the row shows now). Returns 1 and sets *raw, or 0 if the text is not
   understood or the register has no units (regview_has_units is 0: a switch or a plain number, typed raw). The inverse of
   regview_fmt_param / regview_fmt_device, to the nearest raw value. */
int regview_has_units(const FezSynth *s, int addr);
int regview_parse_param(const FezSynth *s, int addr, const char *text, int *raw);
/* The same for a device page's rows (DEVICES, KEYS, STICKS), which show a few registers in units of their own: a Lorenz speed,
   rho, a root note, the Turing chance as "% random". */
int regview_has_setting_units(const FezSynth *s, int addr);
int regview_parse_setting(const FezSynth *s, int addr, const char *text, int *raw);
/* A matrix route's weight, in its destination's units: semitones of depth at a full-scale source for pitch, else percent
   (a decimal below 10%). Typing takes the same units; a step is an eighth of the weight (4 to 2048 raw), x8 for coarse. */
int regview_is_pitch(int addr);
void regview_fmt_weight(char *out, size_t n, int addr, int w);
int regview_parse_weight(int addr, const char *text, int *w);
int regview_step_weight(int w, int dir, int size);

/* One line of help (49 characters at most) for a register name; handles families such as CV# for CV0..CV3. */
const char *regview_help(const char *name);
const char *regview_addr_help(int addr); /* the same for an address; "" if the register has no name */

/* Raw register access as a screen wants it: LEVEL is the panel pot, and writes skip the VM's fault rules. */
int regview_read(FezSynth *s, int addr);
void regview_write(FezSynth *s, int addr, int value);
/* How big a Left/Right step is. A single tap takes a small step, so a value can be set exactly; holding the key (its
   repeats) moves faster; Shift (Y on the handheld) jumps. regview_step gives the size for a knob whose table lists a
   normal and a coarse step: a tap is normal / 8, held is normal / 2, coarse is coarse. A normal step under 64 is a count
   (a length, a pulser mask, a switch) and every press moves it by that step. */
enum { STEP_TAP, STEP_HELD, STEP_COARSE };
int regview_step(int normal, int coarse, int size);
/* Parameters hold 0..32767. regview_pstep steps one: for PITCH and MDPITCH a tap is about 3 cents (for detuning), held
   walks whole semitones (the first repeat snaps to one), coarse is an octave;
   for PRATE 1 (10 coarse) pulse a minute; otherwise as regview_step with 512 and 4096: a tap 64, held 256, coarse 4096. */
int regview_pget(FezSynth *s, int addr);
void regview_pset(FezSynth *s, int addr, int value);
/* Switch registers (waves, on/off, spring type, freeze): how many choices, their names, which one a value is, and set one. */
int regview_choices(int addr, const char *const **names); /* the count (0: not a switch) */
int regview_choice_of(int addr, int value);
void regview_choose(FezSynth *s, int addr, int choice);
void regview_pstep(FezSynth *s, int addr, int dir, int size); /* size: STEP_TAP, STEP_HELD or STEP_COARSE */

/* The range of a register whose values are few or odd (an octave 0..8, a colour 0..15, a scale number 0..255, a length 2..16),
   from REG_LIMITS: 0 if it has no special range (the bar then spans 0..32767). A bar for it spans lo..hi, so it fills when the register is full. */
int regview_range(int addr, int *lo, int *hi);
double regview_bar(int addr, double value); /* where a value sits in its register's range, 0..1: how full a bar is */

/* What a word in block source is, for colouring and completion. */
enum { TOK_OTHER, TOK_OP, TOK_REG, TOK_NOTE, TOK_NUM };
int regview_token_kind(const char *token);

#endif
