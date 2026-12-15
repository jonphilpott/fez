#include "regview.h"
#include "scales.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- lists */

const RegGroup REG_GROUPS[] = {
  { "LFO, ENVELOPE, NOISE", REG_LFO }, { "VOICE", REG_PITCH },      { "CV", REG_CV0 },         { "MIXER", REG_MIXCX },
  { "MOD VOICE", REG_MDPITCH }, { "DELAY", REG_DLYTIME },  { "SLEW", REG_SLT0 },        { "SCRATCH", REG_S0 },
  { "CELLULAR", REG_CARULE },  { "LORENZ", REG_LZRATE },  { "SEQUENCER", REG_SQSTEP }, { "BUFFER", REG_BWMODE },
  { "GRAINS", REG_GPOS0 },     { "PULSERS", REG_PRATE0 },    { "PADS", REG_PADBLK0 },     { "QUANTISER", REG_QON },    { "TURING", REG_TMPUL },
  { "KEYBOARD", REG_KBMODE }, { "STICK", REG_STKTYPE }, { "POTS", REG_MP0 },
  { "OSC OUT", REG_OSC0 } };
const int REG_GROUP_COUNT = (int)(sizeof REG_GROUPS / sizeof REG_GROUPS[0]);

int regview_list(RegEntry *out, int max) {
  /* NAME_TABLE is in no particular order. A stable insertion sort by address keeps equal addresses in order. */
  int n = 0;
  for (int i = 0; i < NAME_COUNT && n < max; i++) {
    int a = NAME_TABLE[i].addr;
    if ((a >= REG_P0 && a <= REG_P15) || a == REG_CTR) continue; /* private to each block: not one value to list */
    RegEntry e;
    e.name = NAME_TABLE[i].name; e.addr = a;
    e.ro = a == REG_LFO || a == REG_ENV || a == REG_NOISE || a == REG_AMP || a == REG_LEVEL || (a >= REG_MP0 && a <= REG_MP15) || (a >= REG_SLO0 && a <= REG_SLO3) || (a >= REG_CACOUNT && a <= REG_CADENS) || a == REG_CABIT || (a >= REG_LZX && a <= REG_LZZ) || a == REG_SQOUT || a == REG_BWPOS || a == REG_BWSTAT || a == REG_TMOUT || a == REG_KBNOTE || a == REG_KBGATE;
    e.is_signed = fez_is_trigger_set(a) || a == REG_LFO || a == REG_NOISE || (a >= REG_CV0 && a <= REG_CV3) || (a >= REG_S0 && a <= REG_S15) || (a >= REG_OSC0 && a <= REG_OSC15);
    e.wo = a == REG_CASTEP || a == REG_LZSEED || a == REG_GATE || a == REG_SQCLK || a == REG_BWTRIG || a == REG_GTRIG || a == REG_GSTOP || a == REG_TMSTEP || a == REG_RUN;
    int k = n++;
    while (k > 0 && out[k - 1].addr > a) { out[k] = out[k - 1]; k--; }
    out[k] = e;
  }
  return n;
}

int regview_params(int *out, int max) {
  int n = 0;
  for (int i = 0; i < PARAM_COUNT && n < max; i++) if (PARAM_TABLE[i].addr != REG_GATE) out[n++] = PARAM_TABLE[i].addr;
  return n;
}

const char *regview_param_name(const FezSynth *s, int addr) { return PARAM_TABLE[s->param_index[addr]].name; }

/* ---------------------------------------------------------------- formatting */

static void fmt_hz(char *o, size_t n, double f) {
  if (f >= 1000) snprintf(o, n, f >= 10000 ? "%.0fk" : "%.1fk", f / 1000);
  else if (f >= 100) snprintf(o, n, "%.0fHz", floor(f + 0.5));
  else if (f < 0.1) snprintf(o, n, "%.2fHz", f);              /* the LFO goes down to 0.01 Hz: one decimal would read 0.0 */
  else snprintf(o, n, "%.1fHz", f);
}
static void fmt_sec(char *o, size_t n, double s) { if (s < 1) snprintf(o, n, "%.0fms", floor(s * 1000 + 0.5)); else snprintf(o, n, "%.1fs", s); }

void regview_fmt_pct(char *o, size_t n, int v) { snprintf(o, n, "%.0f%%", floor(v / 32767.0 * 100 + 0.5)); }

/* A pitch in 8.8 semitones as a note name with cents, e.g. C4 or A4+12. */
void regview_fmt_note(char *o, size_t n, int p) {
  static const char *NN[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
  double m = p / 256.0;
  int note = (int)floor(m + 0.5), cents = (int)floor((m - note) * 100 + 0.5);
  int idx = ((note % 12) + 12) % 12, oct = (int)floor(note / 12.0) - 1;
  if (cents == 0) snprintf(o, n, "%s%d", NN[idx], oct); else snprintf(o, n, "%s%d%s%d", NN[idx], oct, cents > 0 ? "+" : "", cents);
}

/* MDPITCH while MDTRACK is on: an interval above the main voice, C4 (15360) being none. Shown in semitones, e.g. +7st or -12st. */
void regview_fmt_interval(char *o, size_t n, int p) {
  double st = (p - 15360) / 256.0;
  if (fabs(st - floor(st + 0.5)) < 0.005) snprintf(o, n, "%+dst", (int)floor(st + 0.5)); else snprintf(o, n, "%+.2fst", st);
}

void regview_fmt_param(char *o, size_t n, int a, int v) {
  static const char *CX[3] = { "TRI", "SQR", "SAW" }, *MD[4] = { "SIN", "TRI", "SQR", "SAW" };
  switch (a) {
    case REG_PITCH: case REG_MDPITCH: regview_fmt_note(o, n, v); break;
    case REG_CUTOFF: case REG_MDCUT: fmt_hz(o, n, cut_hz(v)); break;
    case REG_ATK: fmt_sec(o, n, atk_sec(v)); break;
    case REG_REL: fmt_sec(o, n, rel_sec(v)); break;
    case REG_LFORATE: fmt_hz(o, n, lfo_hz(v)); break;
    case REG_FMAMT: snprintf(o, n, "%.0fHz", floor(fm_depth_hz(v) + 0.5)); break;
    case REG_NZTONE: fmt_hz(o, n, fmin(nz_hz(v), 20000)); break;
    case REG_CXWAVE: snprintf(o, n, "%s", CX[cx_shape(v)]); break;
    case REG_MDWAVE: case REG_LFOWAVE: snprintf(o, n, "%s", MD[md_shape(v)]); break;
    case REG_DLYTIME: fmt_sec(o, n, dly_sec(v)); break;
    case REG_DLYFB: snprintf(o, n, "%.0f%%", floor(dly_fb(v) * 100 + 0.5)); break;
    case REG_DLYLP: fmt_hz(o, n, dly_lp_hz(v)); break;
    case REG_DLYFRZ: snprintf(o, n, "%s", v >= 16384 ? "FROZEN" : "off"); break;
    case REG_MDTRACK: snprintf(o, n, "%s", v >= 16384 ? "on" : "off"); break;
    case REG_SPRTYPE: snprintf(o, n, "%s", v >= 16384 ? "FEZVERB" : "SPRING"); break;
    case REG_PRATE0: case REG_PRATE1: case REG_PRATE2: case REG_PRATE3: snprintf(o, n, "%d/min", v); break;
    default: regview_fmt_pct(o, n, v);
  }
}

/* A set of blocks as four hex digits, 0x0000 to 0xFFFF: always six characters, so it fits CTRL's value column, and each
   digit is four blocks (the last digit blocks 0 to 3, the first 12 to 15). 0x0012 is blocks 1 and 4. */
void regview_fmt_blocks(char *o, size_t n, int set) {
  snprintf(o, n, "0x%04X", (unsigned)set & 0xffff);
}

/* A device register that is not a tuned parameter, in friendly units. A buffer voice's position, rate, length or level
   (GPOS#, GRATE#, GLEN#, GLVL#) in the units the BUFFER page uses: ms of the tape, a note (C4 is normal speed), ms or
   "cont", a percentage; shared by that page and CTRL, so voice 3 reads the same as voice 0 everywhere. A slew time
   (SLT0..SLT3): "off" at 0, else the time constant, as 1ms to 5.0s. A trigger source's set of blocks: their numbers.
   Returns 1 if it formatted, 0 if a is not one of them. */
int regview_fmt_device(char *o, size_t n, const FezSynth *s, int a, int v) {
  if (fez_is_trigger_set(a))                   regview_fmt_blocks(o, n, v);
  else if (a >= REG_GPOS0 && a <= REG_GPOS7)        snprintf(o, n, "%dms", (int)(v / 32767.0 * s->mem[REG_BUFMS] + 0.5));
  else if (a >= REG_GRATE0 && a <= REG_GRATE7) regview_fmt_note(o, n, v);
  else if (a >= REG_GLEN0 && a <= REG_GLEN7)   { if (v == 0) snprintf(o, n, "cont"); else snprintf(o, n, "%dms", v); }
  else if (a >= REG_GLVL0 && a <= REG_GLVL7)   regview_fmt_pct(o, n, v);
  else if (a >= REG_SLT0 && a <= REG_SLT3)     { if (v == 0) snprintf(o, n, "off"); else fmt_sec(o, n, slew_sec(v)); }
  else return 0;
  return 1;
}

/* The one-line help for a register: an exact match, or a numbered family ("CV#" covers CV0..CV3). */
const char *regview_help(const char *name) {
  for (int i = 0; i < HELP_COUNT; i++) if (strcmp(HELP_TABLE[i].name, name) == 0) return HELP_TABLE[i].text;
  static char family[16], text[64];
  int len = (int)strlen(name), d = len;
  while (d > 0 && name[d - 1] >= '0' && name[d - 1] <= '9') d--;
  if (d == len || d + 1 > 14) return "";
  snprintf(family, sizeof family, "%.*s#", d, name);
  for (int i = 0; i < HELP_COUNT; i++) if (strcmp(HELP_TABLE[i].name, family) == 0) {
    const char *src = HELP_TABLE[i].text; size_t k = 0;
    for (; *src && k < sizeof text - 8; src++) { if (*src == '#') k += (size_t)snprintf(text + k, sizeof text - k, "%s", name + d); else text[k++] = *src; }
    text[k] = '\0';
    return text;
  }
  return "";
}

/* ---------------------------------------------------------------- access */

int regview_read(FezSynth *s, int a) {
  if (a == REG_LEVEL) return s->master_level;
  if (s->param_index[a] >= 0 && a != REG_GATE) return s->mem[a];
  return fez_reg_read(s, a);
}

void regview_write(FezSynth *s, int a, int v) {
  if (a == REG_LEVEL) s->master_level = fez_clamp(v, 0, 32767); else fez_reg_write(s, a, v);
}

int regview_pget(FezSynth *s, int a) { return a == REG_LEVEL ? s->master_level : s->mem[a]; }

void regview_pset(FezSynth *s, int a, int v) {
  v = a >= REG_PRATE0 && a <= REG_PRATE3 ? fez_clamp(v, PRATE_MIN, PRATE_MAX) : fez_clamp(v, 0, 32767);
  if (a == REG_LEVEL) s->master_level = v; else s->mem[a] = (int16_t)v;
}

/* A register that selects one of a few shapes (CXWAVE: 3, MDWAVE and LFOWAVE: 4; MDTRACK: off or on) is a switch, not a knob: the value is cut into equal bands
   (cx_shape and md_shape in scales.c do the cutting). One step moves to the next shape, so a press never lands inside the same band.
   Returns the number of choices, or 0 for an ordinary register. */
static int switch_choices(int a) { return a == REG_CXWAVE ? 3 : a == REG_MDWAVE || a == REG_LFOWAVE ? 4 : a == REG_MDTRACK || a == REG_SPRTYPE ? 2 : 0; }

int regview_step(int normal, int coarse, int size) {
  if (size == STEP_COARSE) return coarse;
  if (normal < 64 || normal >= 32767) return normal;                           /* a count, or a whole-range flip (FREEZE, SPRING TYPE): every press is one step */
  return size == STEP_HELD ? normal / 2 : normal / 8;                          /* 512: held 256, a tap 64 (about 23 ms of DLYTIME) */
}

void regview_pstep(FezSynth *s, int a, int dir, int size) {
  int n = switch_choices(a);
  if (n) {
    int c = fez_clamp(regview_pget(s, a) * n / 32768, 0, n - 1) + dir;        /* the band the value is in now, then one band along */
    c = fez_clamp(c, 0, n - 1);
    regview_pset(s, a, (2 * c + 1) * 32768 / (2 * n));                      /* the middle of the new band */
    return;
  }
  if ((a == REG_PITCH || a == REG_MDPITCH) && size == STEP_HELD) {
    /* held: on to the next whole semitone that way, so holding walks the notes even after a detuning tap
       (8.8: 256 is a semitone; v >= 0, so v / 256 rounds down and v % 256 is how far past that semitone it is) */
    int v = regview_pget(s, a), semis = v / 256, rest = v % 256;
    regview_pset(s, a, dir > 0 ? (semis + 1) * 256 : (rest ? semis : semis - 1) * 256);
    return;
  }
  int step = a == REG_PITCH || a == REG_MDPITCH ? (size == STEP_COARSE ? 256 * 12 : 8)      /* a tap is 8, about 3 cents (to detune); coarse an octave */
           : a >= REG_PRATE0 && a <= REG_PRATE3 ? regview_step(1, 10, size)                 /* pulses per minute */
           : regview_step(512, 4096, size);
  regview_pset(s, a, regview_pget(s, a) + dir * step);
}

/* ---------------------------------------------------------------- source words */

static int streq_nocase(const char *a, const char *b) {
  for (; *a && *b; a++, b++) if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return 0;
  return *a == *b;
}

static int is_number(const char *t) {
  int i = 0, digits = 0;
  for (; t[i]; i++) { if (isdigit((unsigned char)t[i])) digits++; else if (t[i] != '.') return 0; }
  return digits > 0;
}

int regview_token_kind(const char *t) {
  for (int i = 0; i < OP_COUNT; i++) if (streq_nocase(t, OP_NAMES[i])) return TOK_OP;
  for (int i = 0; i < NAME_COUNT; i++) if (streq_nocase(t, NAME_TABLE[i].name)) return TOK_REG;
  { int p; if (vm_parse_note(t, NOTE_NEEDS_OCTAVE, &p) != 0) return TOK_NOTE; }       /* the compiler's own note reader */
  if (is_number(t)) return TOK_NUM;
  return TOK_OTHER;
}
