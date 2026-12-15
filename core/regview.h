/* How registers and parameters are listed, formatted and edited, shared by every screen (handheld and desktop).
   Pure functions on a FezSynth: no drawing, no platform code. */
#ifndef FEZ_REGVIEW_H
#define FEZ_REGVIEW_H

#include <stddef.h>
#include "fez.h"

typedef struct { const char *name; int addr; int ro, wo, is_signed; } RegEntry;

/* Every register a person can see (address 100 up, no per-block P0..P15), sorted by address. Returns the count. */
int regview_list(RegEntry *out, int max);
/* The register map's groups, for headings in lists and in the manual. Each starts at the first register of its run (the map
   keeps every device's registers in one unbroken run, so a heading is just "from here on"). The starts are register constants,
   so if a group moves the heading moves with it; only a register added in front of a group's first one needs this table
   touched. */
typedef struct { const char *name; int first; } RegGroup;
extern const RegGroup REG_GROUPS[];
extern const int REG_GROUP_COUNT;

/* Addresses of the parameter registers in table order, without GATE. Returns the count. */
int regview_params(int *out, int max);
const char *regview_param_name(const FezSynth *s, int addr);

/* A parameter's value in its own units: hertz, seconds, percent, a wave name, a note. */
void regview_fmt_param(char *out, size_t n, int addr, int value);
void regview_fmt_pct(char *out, size_t n, int value);
void regview_fmt_note(char *out, size_t n, int pitch);
int  regview_fmt_device(char *out, size_t n, const FezSynth *s, int addr, int value);
void regview_fmt_blocks(char *out, size_t n, int set);   /* a set of blocks (bit n = block n) as four hex digits, "0x0012" */   /* a buffer voice or slew time register in friendly units: 1, or 0 if not one */
void regview_fmt_interval(char *out, size_t n, int pitch);   /* MDPITCH with MDTRACK on: semitones from C4 (+7st) */

/* One line of help (49 characters at most) for a register name; handles families such as CV# for CV0..CV3. */
const char *regview_help(const char *name);

/* Raw register access as a screen wants it: LEVEL is the panel pot, and writes skip the VM's fault rules. */
int  regview_read(FezSynth *s, int addr);
void regview_write(FezSynth *s, int addr, int value);
/* How big a Left/Right step is. A single tap takes a small step, so a value can be set exactly; holding the key (its
   repeats) moves faster; Shift (Y on the handheld) jumps. regview_step gives the size for a knob whose table lists a
   normal and a coarse step: a tap is normal / 8, held is normal / 2, coarse is coarse. A normal step under 64 is a count
   (a length, a pulser mask, a switch) and every press moves it by that step. */
enum { STEP_TAP, STEP_HELD, STEP_COARSE };
int  regview_step(int normal, int coarse, int size);
/* Parameters hold 0..32767. regview_pstep steps one: for PITCH and MDPITCH a tap is about 3 cents (for detuning), held
   walks whole semitones (the first repeat snaps to one), coarse is an octave;
   for PRATE 1 (10 coarse) pulse a minute; otherwise as regview_step with 512 and 4096: a tap 64, held 256, coarse 4096. */
int  regview_pget(FezSynth *s, int addr);
void regview_pset(FezSynth *s, int addr, int value);
void regview_pstep(FezSynth *s, int addr, int dir, int size);  /* size: STEP_TAP, STEP_HELD or STEP_COARSE */

/* What a word in block source is, for colouring and completion. */
enum { TOK_OTHER, TOK_OP, TOK_REG, TOK_NOTE, TOK_NUM };
int regview_token_kind(const char *token);

#endif
