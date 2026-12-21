#include "regview.h"
#include "scales.h"
#include "vm.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- lists */

const RegGroup REG_GROUPS[] = {
    {"LFO, ENVELOPE, NOISE", REG_LFO    },
    {"VOICE",                REG_PITCH  },
    {"CV",                   REG_CV0    },
    {"MIXER",                REG_MIXCX  },
    {"MOD VOICE",            REG_MDPITCH},
    {"DELAY",                REG_DLYTIME},
    {"SLEW",                 REG_SLT0   },
    {"SCRATCH",              REG_S0     },
    {"CELLULAR",             REG_CARULE },
    {"LORENZ",               REG_LZRATE },
    {"SEQUENCER",            REG_SQSTEP },
    {"BUFFER",               REG_BWMODE },
    {"GRAINS",               REG_GPOS0  },
    {"PULSERS",              REG_PRATE0 },
    {"PADS",                 REG_PADBLK0},
    {"QUANTISER",            REG_QON    },
    {"TURING",               REG_TMPUL  },
    {"KEYBOARD",             REG_KBMODE },
    {"STICK",                REG_STKTYPE},
    {"POTS",                 REG_MP0    },
    {"OSC OUT",              REG_OSC0   }
};
const int REG_GROUP_COUNT = (int)(sizeof REG_GROUPS / sizeof REG_GROUPS[0]);

int regview_list(RegEntry *out, int max) {
  /* NAME_TABLE is in no particular order. A stable insertion sort by address keeps equal addresses in order. */
  int n = 0;
  for (int i = 0; i < NAME_COUNT && n < max; i++) {
    int a = NAME_TABLE[i].addr;
    if ((a >= REG_P0 && a <= REG_P15) || a == REG_CTR) continue; /* private to each block: not one value to list */
    RegEntry e;
    e.name = NAME_TABLE[i].name;
    e.addr = a;
    e.ro = a == REG_LFO || a == REG_ENV || a == REG_NOISE || a == REG_AMP || a == REG_LEVEL ||
           (a >= REG_MP0 && a <= REG_MP15) || (a >= REG_SLO0 && a <= REG_SLO3) || (a >= REG_CACOUNT && a <= REG_CADENS) ||
           a == REG_CABIT || (a >= REG_LZX && a <= REG_LZZ) || a == REG_SQOUT || a == REG_BWPOS || a == REG_BWSTAT ||
           a == REG_TMOUT || a == REG_KBNOTE || a == REG_KBGATE;
    e.is_signed = fez_is_trigger_set(a) || a == REG_LFO || a == REG_NOISE || (a >= REG_CV0 && a <= REG_CV3) ||
                  (a >= REG_S0 && a <= REG_S15) || (a >= REG_OSC0 && a <= REG_OSC15);
    e.wo = a == REG_CASTEP || a == REG_LZSEED || a == REG_GATE || a == REG_SQCLK || a == REG_BWTRIG || a == REG_GTRIG ||
           a == REG_GSTOP || a == REG_TMSTEP || a == REG_RUN;
    int k = n++;
    while (k > 0 && out[k - 1].addr > a) {
      out[k] = out[k - 1];
      k--;
    }
    out[k] = e;
  }
  return n;
}

int regview_params(int *out, int max) {
  int n = 0;
  for (int i = 0; i < PARAM_COUNT && n < max; i++)
    if (PARAM_TABLE[i].addr != REG_GATE) out[n++] = PARAM_TABLE[i].addr;
  return n;
}

const char *regview_param_name(const FezSynth *s, int addr) { return PARAM_TABLE[s->param_index[addr]].name; }

/* ---------------------------------------------------------------- formatting */

static void fmt_hz(char *o, size_t n, double f) {
  if (f >= 1000) snprintf(o, n, f >= 10000 ? "%.0fk" : "%.1fk", f / 1000);
  else if (f >= 100) snprintf(o, n, "%.0fHz", floor(f + 0.5));
  else if (f < 0.1) snprintf(o, n, "%.2fHz", f); /* the LFO goes down to 0.01 Hz: one decimal would read 0.0 */
  else snprintf(o, n, "%.1fHz", f);
}
static void fmt_sec(char *o, size_t n, double s) {
  if (s < 1) snprintf(o, n, "%.0fms", floor(s * 1000 + 0.5));
  else snprintf(o, n, "%.1fs", s);
}

void regview_fmt_pct(char *o, size_t n, int v) { snprintf(o, n, "%.0f%%", floor(v / 32767.0 * 100 + 0.5)); }

/* A pitch in 8.8 semitones as a note name with cents, e.g. C4 or A4+12. */
void regview_fmt_note(char *o, size_t n, int p) {
  static const char *NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  double m = p / 256.0;
  int note = (int)floor(m + 0.5);
  if (note == 128) note = 127; /* Even above G9, keep the base note valid for the MIDI parser. */
  int cents = (int)floor((m - note) * 100 + 0.5);
  int idx = ((note % 12) + 12) % 12, oct = (int)floor(note / 12.0) - 1;
  if (cents == 0) snprintf(o, n, "%s%d", NN[idx], oct);
  else snprintf(o, n, "%s%d%s%d", NN[idx], oct, cents > 0 ? "+" : "", cents);
}

/* MDPITCH while MDTRACK is on: an interval above the main voice, C4 (15360) being none. Shown in semitones, e.g. +7st or -12st. */
void regview_fmt_interval(char *o, size_t n, int p) {
  double st = (p - 15360) / 256.0;
  if (fabs(st - floor(st + 0.5)) < 0.005) snprintf(o, n, "%+dst", (int)floor(st + 0.5));
  else snprintf(o, n, "%+.2fst", st);
}

void regview_fmt_param(char *o, size_t n, int a, int v) {
  static const char *CX[3] = {"TRI", "SQR", "SAW"}, *MD[4] = {"SIN", "TRI", "SQR", "SAW"};
  switch (a) {
  case REG_PITCH:
  case REG_MDPITCH: regview_fmt_note(o, n, v); break;
  case REG_CUTOFF:
  case REG_MDCUT: fmt_hz(o, n, cut_hz(v)); break;
  case REG_ATK: fmt_sec(o, n, atk_sec(v)); break;
  case REG_REL: fmt_sec(o, n, rel_sec(v)); break;
  case REG_LFORATE: fmt_hz(o, n, lfo_hz(v)); break;
  case REG_FMAMT: snprintf(o, n, "%.0fHz", floor(fm_depth_hz(v) + 0.5)); break;
  case REG_NZTONE: fmt_hz(o, n, fmin(nz_hz(v), 20000)); break;
  case REG_CXWAVE: snprintf(o, n, "%s", CX[cx_shape(v)]); break;
  case REG_MDWAVE:
  case REG_LFOWAVE: snprintf(o, n, "%s", MD[md_shape(v)]); break;
  case REG_DLYTIME: fmt_sec(o, n, dly_sec(v)); break;
  case REG_DLYFB: snprintf(o, n, "%.0f%%", floor(dly_fb(v) * 100 + 0.5)); break;
  case REG_DLYLP: fmt_hz(o, n, dly_lp_hz(v)); break;
  case REG_DLYFRZ: snprintf(o, n, "%s", v >= 16384 ? "FROZEN" : "off"); break;
  case REG_MDTRACK: snprintf(o, n, "%s", v >= 16384 ? "on" : "off"); break;
  case REG_SPRTYPE: snprintf(o, n, "%s", v >= 16384 ? "FEZVERB" : "SPRING"); break;
  case REG_PRATE0:
  case REG_PRATE1:
  case REG_PRATE2:
  case REG_PRATE3: snprintf(o, n, "%d/min", v); break;
  default: regview_fmt_pct(o, n, v);
  }
}

/* A set of blocks as four hex digits, 0x0000 to 0xFFFF: always six characters, so it fits CTRL's value column, and each
   digit is four blocks (the last digit blocks 0 to 3, the first 12 to 15). 0x0012 is blocks 1 and 4. */
void regview_fmt_blocks(char *o, size_t n, int set) { snprintf(o, n, "0x%04X", (unsigned)set & 0xffff); }

/* A device register that is not a tuned parameter, in friendly units. A buffer voice's position, rate, length or level
   (GPOS#, GRATE#, GLEN#, GLVL#) in the units the BUFFER page uses: ms of the tape, a note (C4 is normal speed), ms or
   "cont", a percentage; shared by that page and CTRL, so voice 3 reads the same as voice 0 everywhere. A slew time
   (SLT0..SLT3): "off" at 0, else the time constant, as 1ms to 5.0s. A trigger source's set of blocks: their numbers.
   Returns 1 if it formatted, 0 if a is not one of them. */
int regview_fmt_device(char *o, size_t n, const FezSynth *s, int a, int v) {
  if (fez_is_trigger_set(a)) regview_fmt_blocks(o, n, v);
  else if (a >= REG_GPOS0 && a <= REG_GPOS7) snprintf(o, n, "%dms", (int)(v / 32767.0 * s->mem[REG_BUFMS] + 0.5));
  else if (a >= REG_GRATE0 && a <= REG_GRATE7) regview_fmt_note(o, n, v);
  else if (a >= REG_GLEN0 && a <= REG_GLEN7) {
    if (v == 0) snprintf(o, n, "cont");
    else snprintf(o, n, "%dms", v);
  } else if (a >= REG_GLVL0 && a <= REG_GLVL7) regview_fmt_pct(o, n, v);
  else if (a >= REG_SLT0 && a <= REG_SLT3) {
    if (v == 0) snprintf(o, n, "off");
    else fmt_sec(o, n, slew_sec(v));
  } else return 0;
  return 1;
}

/* The one-line help for a register: an exact match, or a numbered family ("CV#" covers CV0..CV3). */
const char *regview_help(const char *name) {
  for (int i = 0; i < HELP_COUNT; i++)
    if (strcmp(HELP_TABLE[i].name, name) == 0) return HELP_TABLE[i].text;
  static char family[16], text[64];
  int len = (int)strlen(name), d = len;
  while (d > 0 && name[d - 1] >= '0' && name[d - 1] <= '9') d--;
  if (d == len || d + 1 > 14) return "";
  snprintf(family, sizeof family, "%.*s#", d, name);
  for (int i = 0; i < HELP_COUNT; i++)
    if (strcmp(HELP_TABLE[i].name, family) == 0) {
      const char *src = HELP_TABLE[i].text;
      size_t k = 0;
      for (; *src && k < sizeof text - 8; src++) {
        if (*src == '#') k += (size_t)snprintf(text + k, sizeof text - k, "%s", name + d);
        else text[k++] = *src;
      }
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
  if (a == REG_LEVEL) s->master_level = fez_clamp(v, 0, 32767);
  else fez_reg_write(s, a, v);
}

int regview_pget(FezSynth *s, int a) { return a == REG_LEVEL ? s->master_level : s->mem[a]; }

void regview_pset(FezSynth *s, int a, int v) {
  v = a >= REG_PRATE0 && a <= REG_PRATE3 ? fez_clamp(v, PRATE_MIN, PRATE_MAX) : fez_clamp(v, 0, 32767);
  if (a == REG_LEVEL) s->master_level = v;
  else s->mem[a] = (int16_t)v;
}

/* A register that selects one of a few shapes (CXWAVE: 3, MDWAVE and LFOWAVE: 4; MDTRACK: off or on) is a switch, not a knob: the value is cut into equal bands
   (cx_shape and md_shape in scales.c do the cutting). One step moves to the next shape, so a press never lands inside the same band.
   Returns the number of choices, or 0 for an ordinary register. */
static int switch_choices(int a) {
  return a == REG_CXWAVE                                           ? 3
         : a == REG_MDWAVE || a == REG_LFOWAVE                     ? 4
         : a == REG_MDTRACK || a == REG_SPRTYPE || a == REG_DLYFRZ ? 2
                                                                   : 0;
}

/* The names of a register's choices, in order (the first is the lowest value), or 0 for an ordinary register. CTRL and the
   device pages draw these as a row of buttons instead of a bar. The names match what regview_fmt_param prints. Two kinds:
   switches among the parameters (cut into bands of the 0..32767 range: switch_choices) and small plain numbers (BWMODE 0..2,
   BWSRC 0..3, QON 0..1), where the choice is the value itself. */
int regview_range(int a, int *lo, int *hi) {
  static const struct {
    int addr, lo, hi;
  } R[] = {{REG_CARULE, 0, 255}, {REG_CATAP, 0, 15},  {REG_KBOCT, 0, 8},    {REG_KBCOL, 0, 15},   {REG_KBSWELL, 50, 4000},
           {REG_STKSCALE, 0, 255}, {REG_STKSWELL, 50, 4000}, {REG_QSCALE, 0, 255}, {REG_TMLEN, 2, 16},
           {REG_SQPUL, 0, 15}, {REG_GRPUL, 0, 15}, {REG_TMPUL, 0, 15}};
  for (size_t i = 0; i < sizeof R / sizeof R[0]; i++)
    if (R[i].addr == a) {
      *lo = R[i].lo;
      *hi = R[i].hi;
      return 1;
    }
  return 0;
}

int regview_choices(int a, const char *const **names) {
  static const char *const CX[3] = {"TRI", "SQR", "SAW"}, *const MD[4] = {"SIN", "TRI", "SQR", "SAW"};
  static const char *const OFFON[2] = {"off", "on"}, *const SPR[2] = {"SPRING", "FEZVERB"},
                           *const FRZ[2] = {"off", "FROZEN"};
  static const char *const MODE[3] = {"HOLD", "RUN", "ONCE"},
                           *const SRC[4] = {
                               "GATE", "OSC", "MOD",
                               "MIX"}; /* BWMODE: frozen, running, one-shot. BWSRC: post-gate, raw osc, raw mod, mixer */
  switch (a) {
  case REG_CXWAVE: *names = CX; return 3;
  case REG_MDWAVE:
  case REG_LFOWAVE: *names = MD; return 4;
  case REG_MDTRACK: *names = OFFON; return 2;
  case REG_SPRTYPE: *names = SPR; return 2;
  case REG_DLYFRZ: *names = FRZ; return 2;
  case REG_QON: *names = OFFON; return 2;
  case REG_BWMODE: *names = MODE; return 3;
  case REG_BWSRC: *names = SRC; return 4;
  default: return 0;
  }
}

/* Which choice a register's value is (0 for an ordinary register). The waves use the same cuts as regview_fmt_param. */
int regview_choice_of(int a, int v) {
  if (a == REG_CXWAVE) return cx_shape(v);
  if (a == REG_MDWAVE || a == REG_LFOWAVE) return md_shape(v);
  if (a == REG_BWMODE) return fez_clamp(v, 0, 2);
  if (a == REG_BWSRC) return fez_clamp(v, 0, 3);
  if (a == REG_QON) return v != 0;
  return switch_choices(a) ? (v >= 16384) : 0;
}

/* Make choice c of a switch register: the middle of its band, as regview_pstep does; or for a plain number, the number. */
void regview_choose(FezSynth *s, int a, int c) {
  int n = switch_choices(a);
  if (n) regview_pset(s, a, (2 * fez_clamp(c, 0, n - 1) + 1) * 32768 / (2 * n));
  else if (a == REG_BWMODE) regview_write(s, a, fez_clamp(c, 0, 2));
  else if (a == REG_BWSRC) regview_write(s, a, fez_clamp(c, 0, 3));
  else if (a == REG_QON) regview_write(s, a, c != 0);
}

int regview_step(int normal, int coarse, int size) {
  if (size == STEP_COARSE) return coarse;
  if (normal < 64 || normal >= 32767)
    return normal; /* a count, or a whole-range flip (FREEZE, SPRING TYPE): every press is one step */
  return size == STEP_HELD ? normal / 4
                           : normal / 8; /* 512: held 128, a tap 64 (about 23 ms of DLYTIME); RATE 256: held 64, a tap 32 */
}

void regview_pstep(FezSynth *s, int a, int dir, int size) {
  int n = switch_choices(a);
  if (n) {
    int c =
        fez_clamp(regview_pget(s, a) * n / 32768, 0, n - 1) + dir; /* the band the value is in now, then one band along */
    c = fez_clamp(c, 0, n - 1);
    regview_pset(s, a, (2 * c + 1) * 32768 / (2 * n)); /* the middle of the new band */
    return;
  }
  if ((a == REG_PITCH || a == REG_MDPITCH) && size == STEP_HELD) {
    /* held: on to the next whole semitone that way, so holding walks the notes even after a detuning tap
       (8.8: 256 is a semitone; v >= 0, so v / 256 rounds down and v % 256 is how far past that semitone it is) */
    int v = regview_pget(s, a), semis = v / 256, rest = v % 256;
    regview_pset(s, a, dir > 0 ? (semis + 1) * 256 : (rest ? semis : semis - 1) * 256);
    return;
  }
  int step = a == REG_PITCH || a == REG_MDPITCH
                 ? (size == STEP_COARSE ? 256 * 12 : 8) /* a tap is 8, about 3 cents (to detune); coarse an octave */
             : a >= REG_PRATE0 && a <= REG_PRATE3 ? regview_step(1, 10, size) /* pulses per minute */
                                                  : regview_step(512, 4096, size);
  regview_pset(s, a, regview_pget(s, a) + dir * step);
}

/* ---------------------------------------------------------------- typing a value in the units shown

   What you type means what the value column shows: "50" on a percent row is 50%, "1.5s" is a second and a half. These are
   the inverses of the formatters above. Every curve (cut_hz, atk_sec ...) only ever rises with the raw value, so the inverse
   is a search: bisect the raw range 0..32767 for the value whose units come closest to the target. A bare number is in the
   unit the row shows NOW (milliseconds while it reads "250ms", seconds while it reads "1.5s", thousands while "2.1k"), so
   typing never needs a suffix; a suffix is accepted whenever it is wanted. */
enum { UN_NONE, UN_NOTE, UN_HZ, UN_SEC, UN_PCT, UN_RATE, UN_LZ };

static int starts_ci(const char *t, const char *word) {
  while (*t == ' ') t++;
  for (; *word; t++, word++)
    if (tolower((unsigned char)*t) != *word) return 0;
  return 1;
}

static int is_param_reg(int a) {
  for (int i = 0; i < PARAM_COUNT; i++)
    if (PARAM_TABLE[i].addr == a) return a != REG_GATE;
  return 0;
}

/* The unit a register's value is shown in (UN_NONE: a switch or a plain number, which is typed raw). */
static int unit_of(const FezSynth *s, int a) {
  (void)s;
  switch (a) {
  case REG_PITCH:
  case REG_MDPITCH: return UN_NOTE;
  case REG_CUTOFF:
  case REG_MDCUT:
  case REG_LFORATE:
  case REG_FMAMT:
  case REG_NZTONE:
  case REG_DLYLP: return UN_HZ;
  case REG_ATK:
  case REG_REL:
  case REG_DLYTIME: return UN_SEC;
  case REG_PRATE0:
  case REG_PRATE1:
  case REG_PRATE2:
  case REG_PRATE3: return UN_RATE;
  case REG_CXWAVE:
  case REG_MDWAVE:
  case REG_LFOWAVE:
  case REG_DLYFRZ:
  case REG_MDTRACK:
  case REG_SPRTYPE: return UN_NONE;
  default: break;
  }
  if (a >= REG_GPOS0 && a <= REG_GPOS7) return UN_SEC; /* ms of the tape (see regview_fmt_device) */
  if (a >= REG_GRATE0 && a <= REG_GRATE7) return UN_NOTE;
  if (a >= REG_GLEN0 && a <= REG_GLEN7) return UN_SEC;
  if (a >= REG_GLVL0 && a <= REG_GLVL7) return UN_PCT;
  if (a >= REG_SLT0 && a <= REG_SLT3) return UN_SEC;
  if (a == REG_DLYFB || a == REG_LEVEL || is_param_reg(a)) return UN_PCT;
  return UN_NONE;
}

int regview_has_units(const FezSynth *s, int a) { return unit_of(s, a) != UN_NONE; }

/* The device pages show a few registers in units CTRL does not (CTRL shows them as a percent or a number): a Lorenz speed, rho, a
   root note, the Turing chance as "% random". */
static int setting_unit(int a) {
  if (a == REG_LZRATE || a == REG_LZRHO) return UN_LZ; /* "0.2/s" and "28.0" */
  if (a == REG_QROOT || a == REG_KBROOT || a == REG_STKROOT) return UN_NOTE;
  if (a == REG_TMCHANCE) return UN_PCT;
  return UN_NONE;
}
int regview_has_setting_units(const FezSynth *s, int a) { return setting_unit(a) != UN_NONE || regview_has_units(s, a); }

/* A register's value in hertz or seconds, from its raw value (the same scale functions regview_fmt_param prints). */
static double in_hz(int a, double v) {
  switch (a) {
  case REG_CUTOFF:
  case REG_MDCUT: return cut_hz(v);
  case REG_LFORATE: return lfo_hz(v);
  case REG_FMAMT: return fm_depth_hz(v);
  case REG_NZTONE: return fmin(nz_hz(v), 20000);
  default: return dly_lp_hz(v);
  }
}
static double in_sec(int a, double v) {
  switch (a) {
  case REG_ATK: return atk_sec(v);
  case REG_REL: return rel_sec(v);
  case REG_DLYTIME: return dly_sec(v);
  default: return slew_sec(v);
  }
}

/* The raw value whose units are nearest the target, for a curve that rises with raw (0..32767). */
static double in_units(int a, int kind, double v) { /* kind: 0 hertz, 1 seconds, 2 a Lorenz number */
  if (kind == 2) return a == REG_LZRATE ? lz_units_per_sec(v) : lz_rho(v);
  return kind == 0 ? in_hz(a, v) : in_sec(a, v);
}
static int bisect(int a, int kind, double target) {
  int lo = 0, hi = 32767;
  while (hi - lo > 1) {
    int mid = (lo + hi) / 2;
    if (in_units(a, kind, mid) < target) lo = mid;
    else hi = mid;
  }
  return fabs(in_units(a, kind, lo) - target) <= fabs(in_units(a, kind, hi) - target) ? lo : hi;
}

/* "12.5ms" -> 12.5 with the rest ("ms", lower case, no spaces) in suffix. Returns 0 if there is no number at the front. */
static int split_number(const char *text, double *num, char *suffix, size_t n) {
  while (*text == ' ') text++;
  char *end;
  double v = strtod(text, &end);
  if (end == text || !isfinite(v)) return 0;
  size_t k = 0;
  for (; *end && k + 1 < n; end++)
    if (*end != ' ') suffix[k++] = (char)tolower((unsigned char)*end);
  suffix[k] = '\0';
  *num = v;
  return 1;
}

/* Clamp while still in floating point. Even eight typed digits can overflow an int after scaling. */
static int rounded(double value, int low, int high) {
  if (value <= low) return low;
  if (value >= high) return high;
  return (int)floor(value + 0.5);
}

/* A note: a name with an optional octave and cents as the display writes them ("c#3", "A4+12"), or a number, a MIDI note
   (60 is C4). Pitch in 8.8 semitones. */
static int parse_note(const char *text, int *pitch) {
  while (*text == ' ') text++;
  if (isalpha((unsigned char)text[0]) && tolower((unsigned char)text[0]) >= 'a' && tolower((unsigned char)text[0]) <= 'g') {
    char name[16];
    int i = 0;
    long cents = 0;
    while (text[i] && !(i >= 2 && (text[i] == '+' || (text[i] == '-' && isdigit((unsigned char)text[i - 1])))) && i < 15) {
      name[i] = text[i];
      i++;
    }
    name[i] = '\0';
    if (text[i]) {
      char *end;
      if (text[i] != '+' && text[i] != '-') return 0;
      cents = strtol(text + i, &end, 10);
      if (*end || end == text + i) return 0;
    }
    int p;
    if (vm_parse_note(name, 4, &p) != 1) return 0;
    *pitch = rounded(p + cents * 2.56, 0, 32767);
    return 1;
  }
  double n;
  char suf[8];
  if (!split_number(text, &n, suf, sizeof suf) || (suf[0] && strcmp(suf, "st"))) return 0;
  *pitch = rounded(n * 256, 0, 32767);
  return 1;
}

static int parse_unit(const FezSynth *s, int a, int unit, const char *text, int *raw) {
  int cur = s ? s->mem[a] : 0;
  double n;
  char suf[8];
  switch (unit) {
  case UN_NOTE: {
    int p;
    if (a == REG_MDPITCH && s && s->mem[REG_MDTRACK] >= 16384) { /* an interval: semitones above the voice, "+7" or "7st" */
      if (!split_number(text, &n, suf, sizeof suf) || (suf[0] && strcmp(suf, "st"))) return 0;
      p = rounded(15360 + n * 256, 0, 32767);
    } else if (!parse_note(text, &p)) return 0;
    *raw = fez_clamp(p, 0, 32767);
    return 1;
  }
  case UN_PCT: {
    if (!split_number(text, &n, suf, sizeof suf) || (suf[0] && strcmp(suf, "%"))) return 0;
    if (a == REG_TMCHANCE) {
      *raw = fez_clamp((int)floor(16384 * (int)fmin(100, fmax(0, n)) / 100.0 + 0.5), 0, 16384);
      return 1;
    } /* "% random": 0 is locked (the bottom), 100 the coin toss in the middle */
    *raw = rounded(n / 100.0 * 32767, 0, 32767);
    return 1;
  }
  case UN_RATE:
    if (!split_number(text, &n, suf, sizeof suf) || (suf[0] && strcmp(suf, "/min"))) return 0; /* "290" or "290/min" */
    *raw = rounded(n, 0, 32767);
    return 1;
  case UN_LZ: /* units per second, or rho: a plain number, "/s" allowed */
    if (!split_number(text, &n, suf, sizeof suf) || (suf[0] && strcmp(suf, "/s"))) return 0;
    *raw = bisect(a, 2, n);
    return 1;
  case UN_HZ: {
    if (!split_number(text, &n, suf, sizeof suf)) return 0;
    double hz;
    if (!strcmp(suf, "k") || !strcmp(suf, "khz")) hz = n * 1000;
    else if (!strcmp(suf, "hz")) hz = n;
    else if (!suf[0]) hz = in_hz(a, cur) >= 1000 ? n * 1000 : n; /* bare: what the row shows now, "2.1k" or "340Hz" */
    else return 0;
    *raw = bisect(a, 0, hz);
    return 1;
  }
  case UN_SEC: {
    if (a >= REG_GPOS0 && a <= REG_GPOS7) { /* ms of the tape: a fraction of BUFMS */
      if (!split_number(text, &n, suf, sizeof suf) || (suf[0] && strcmp(suf, "ms"))) return 0;
      if (!s || s->mem[REG_BUFMS] <= 0) return 0;
      *raw = rounded(n / s->mem[REG_BUFMS] * 32767, 0, 32767);
      return 1;
    }
    if (a >= REG_GLEN0 && a <= REG_GLEN7) { /* a length in ms, or "cont" (0) */
      if (starts_ci(text, "cont")) {
        *raw = 0;
        return 1;
      }
      if (!split_number(text, &n, suf, sizeof suf) || (suf[0] && strcmp(suf, "ms"))) return 0;
      *raw = rounded(n, 0, 32767);
      return 1;
    }
    if (a >= REG_SLT0 && a <= REG_SLT3 && starts_ci(text, "off")) {
      *raw = 0;
      return 1;
    }
    if (!split_number(text, &n, suf, sizeof suf)) return 0;
    double sec;
    if (!strcmp(suf, "ms")) sec = n / 1000;
    else if (!strcmp(suf, "s")) sec = n;
    else if (!suf[0]) sec = in_sec(a, cur) < 1 ? n / 1000 : n; /* bare: what the row shows now, "250ms" or "1.5s" */
    else return 0;
    *raw = bisect(a, 1, sec);
    if (a >= REG_SLT0 && a <= REG_SLT3 && *raw < 1) *raw = 1; /* 0 is "off" for a slew */
    return 1;
  }
  default: return 0;
  }
}

int regview_parse_param(const FezSynth *s, int a, const char *text, int *raw) {
  return parse_unit(s, a, unit_of(s, a), text, raw);
}

int regview_parse_setting(const FezSynth *s, int a, const char *text, int *raw) {
  int unit = setting_unit(a);
  return parse_unit(s, a, unit != UN_NONE ? unit : unit_of(s, a), text, raw);
}

/* ---------------------------------------------------------------- a matrix route's weight

   The stored weight is raw: a route adds w x source / 32768 to its destination, so 32768 is the whole of the destination's
   range. That is 100% for most registers, but for pitch (8.8 semitones) 100% is 128 semitones, and a gentle vibrato is a
   hundredth of that. So a pitch route's weight is shown, typed and stepped as semitones of depth at a full-scale source. */
int regview_is_pitch(int addr) { return addr == REG_PITCH || addr == REG_MDPITCH; }

/* "+0.25st" for a pitch destination, else "40%", or "0.4%" below 10 (one decimal, a trailing ".0" dropped). */
void regview_fmt_weight(char *o, size_t n, int addr, int w) {
  char num[24];
  double v = regview_is_pitch(addr) ? w / 256.0 : w * 100.0 / 32768.0;
  const char *unit = regview_is_pitch(addr) ? "st" : "%";
  double mag = fabs(v);
  if (mag >= 10) snprintf(num, sizeof num, "%.0f", v);
  else {
    snprintf(num, sizeof num, regview_is_pitch(addr) ? "%.2f" : "%.1f", v);
    char *dot = strchr(num, '.'); /* "0.50" -> "0.5", "2.0" -> "2" */
    if (dot) {
      char *e = num + strlen(num);
      while (e > dot + 1 && e[-1] == '0') *--e = '\0';
      if (e == dot + 1) *dot = '\0';
    }
  }
  if (!strcmp(num, "-0")) strcpy(num, "0");
  snprintf(o, n, "%s%s%s", regview_is_pitch(addr) && v > 0 ? "+" : "", num, unit);
}

/* Typed: semitones for a pitch destination ("0.25" or "0.25st"), else percent ("12.5" or "12.5%"). */
int regview_parse_weight(int addr, const char *text, int *w) {
  double n;
  char suf[8];
  int pitch = regview_is_pitch(addr);
  if (!split_number(text, &n, suf, sizeof suf) || (suf[0] && strcmp(suf, pitch ? "st" : "%"))) return 0;
  *w = rounded(pitch ? n * 256 : n * 32768 / 100, -32768, 32767);
  return 1;
}

/* A Left/Right step of a weight, in the weight's own size: an eighth of it, so a small weight moves in small steps and a large
   one in large (at least 4 raw, at most 2048; Shift is eight times that). Stepping toward zero stops at zero, so a weight can
   pass from one sign to the other. */
int regview_step_weight(int w, int dir, int size) {
  int mag = w < 0 ? -w : w, step = fez_clamp(mag / 8, 4, 2048);
  if (size == STEP_COARSE) step *= 8;
  int nw = w + dir * step;
  if ((w > 0 && nw < 0) || (w < 0 && nw > 0)) nw = 0;
  return fez_clamp(nw, -32768, 32767);
}

/* ---------------------------------------------------------------- source words */

static int streq_nocase(const char *a, const char *b) {
  for (; *a && *b; a++, b++)
    if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return 0;
  return *a == *b;
}

static int is_number(const char *t) {
  int i = 0, digits = 0;
  for (; t[i]; i++) {
    if (isdigit((unsigned char)t[i])) digits++;
    else if (t[i] != '.') return 0;
  }
  return digits > 0;
}

int regview_token_kind(const char *t) {
  for (int i = 0; i < OP_COUNT; i++)
    if (streq_nocase(t, OP_NAMES[i])) return TOK_OP;
  for (int i = 0; i < NAME_COUNT; i++)
    if (streq_nocase(t, NAME_TABLE[i].name)) return TOK_REG;
  {
    int p;
    if (vm_parse_note(t, NOTE_NEEDS_OCTAVE, &p) != 0) return TOK_NOTE;
  } /* the compiler's own note reader */
  if (is_number(t)) return TOK_NUM;
  return TOK_OTHER;
}
