/* Virtual devices on the control side: the cellular automaton, the Lorenz attractor and the step sequencer.
   Each device exposes registers (read and write functions here, called from the register file in regs.c) and can
   fire pulsers (fez_pulse); the next tick runs whatever is aimed at those pulsers. */
#include "fez.h"
#include "scales.h"
#include "tables.h"
#include <math.h>

/* ---------------------------------------------------------------- cellular automaton
   A row of 16 cells in a ring. Each generation, a cell's new state comes from itself and its two neighbours:
   the three bits (left, me, right) form a number 0..7, and bit n of the RULE register says what that pattern
   becomes. RULE 30 is the classic chaotic one; RULE 90 draws triangles. */

static int popcount16(int x) { int n = 0; x &= 0xffff; while (x) { n += x & 1; x >>= 1; } return n; }

/* Registers hold signed 16-bit values; a 16-bit row with bit 15 set reads back negative. */

int fez_ca_read(const FezSynth *s, int addr) {
  switch (addr) {
    case REG_CARULE: return s->ca.rule;
    case REG_CAROW: return fez_i16(s->ca.row);
    case REG_CACOUNT: return popcount16(s->ca.row);                                   /* live cells */
    case REG_CADENS: { int d = popcount16(s->ca.row) * 2048; return d > 32767 ? 32767 : d; }   /* density: a matrix source */
    case REG_CATAP: return s->ca.tap;
    case REG_CABIT: return (s->ca.row >> s->ca.tap) & 1;                            /* state of the watched cell */
    case REG_CATRIG: return s->ca.trig;
    default:  return 0;                                                       /* CASTEP reads as 0 */
  }
}

static void ca_step(FezSynth *s, int generations) {
  for (int g = 0; g < generations; g++) {
    int r = s->ca.row, next = 0;
    for (int i = 0; i < 16; i++) {
      int left = (r >> ((i + 15) % 16)) & 1, mid = (r >> i) & 1, right = (r >> ((i + 1) % 16)) & 1;
      if ((s->ca.rule >> (left * 4 + mid * 2 + right)) & 1) next |= 1 << i;
    }
    int before = (r >> s->ca.tap) & 1, after = (next >> s->ca.tap) & 1;
    if (before == 0 && after == 1 && s->ca.trig < 4)                          /* a "birth" at the watched cell */
      fez_pulse(s, s->ca.trig);
    s->ca.row = next; s->ca.hist[s->ca.gen % FEZ_RING] = next; s->ca.gen++;
  }
}

void fez_ca_write(FezSynth *s, int addr, int v, unsigned *fault) {
  switch (addr) {
    case REG_CARULE: s->ca.rule = fez_clamp(v, 0, 255); break;
    case REG_CAROW: s->ca.row = v & 0xffff; break;
    case REG_CASTEP: ca_step(s, fez_clamp(v, 0, 16)); break;
    case REG_CATAP: s->ca.tap = fez_clamp(v, 0, 15); break;
    case REG_CATRIG: s->ca.trig = fez_clamp(v, 0, 4); break;
    default:  *fault |= FAULT_ADDR;                                           /* CACOUNT, CADENS, CABIT are read-only */
  }
}

/* ---------------------------------------------------------------- Lorenz attractor
   Three coupled equations that never repeat:  dx = sigma (y - x),  dy = x (rho - z) - y,  dz = x y - beta z.
   We integrate with the midpoint method (RK2): take half a step to see where the slope is heading, then use
   that slope for the whole step. It is cheap, and accurate enough for a modulation source. */

#define LZ_SIGMA 10.0
#define LZ_BETA  (8.0 / 3.0)

static int lz_out(double v, double scale, double offset) {
  int r = fez_round((v - offset) * scale);
  return fez_clamp(r, -32768, 32767);
}

int fez_lz_read(const FezSynth *s, int addr) {
  switch (addr) {
    case REG_LZRATE: return s->mem[REG_LZRATE];
    case REG_LZRHO: return s->lz.rho;
    case REG_LZX: return lz_out(s->lz.x, 1600.0, 0.0);
    case REG_LZY: return lz_out(s->lz.y, 1200.0, 0.0);
    case REG_LZZ: return lz_out(s->lz.z, 1300.0, 25.0);
    case REG_LZTRIG: return s->lz.trig;
    default:  return 0;                                                       /* LZSEED reads as 0 */
  }
}

void fez_lz_write(FezSynth *s, int addr, int v, unsigned *fault) {
  switch (addr) {
    case REG_LZRATE: s->mem[REG_LZRATE] = (int16_t)fez_clamp(v, 0, 32767); break;
    case REG_LZRHO: s->lz.rho = fez_clamp(v, 0, 32767); break;
    case REG_LZTRIG: s->lz.trig = fez_clamp(v, 0, 4); break;
    case REG_LZSEED: s->lz.x = 0.1 + (v & 0x7fff) / 3277.0; s->lz.y = 1; s->lz.z = 1; break;   /* restart from a new point */
    default:  *fault |= FAULT_ADDR;                                           /* X, Y, Z are read-only */
  }
}

void fez_lz_advance(FezSynth *s, double dt_ms) {
  double rho = lz_rho(s->lz.rho);
  double sim_t = (dt_ms / 1000.0) * lz_units_per_sec(s->eff[REG_LZRATE]);             /* simulated time this tick */
  int n = (int)ceil(sim_t / 0.005);                                           /* sub-steps of at most 0.005 */
  if (n < 1) n = 1;
  if (n > 400) n = 400;
  double h = sim_t / n;
  double x0 = s->lz.x;
  for (int i = 0; i < n; i++) {
    double x = s->lz.x, y = s->lz.y, z = s->lz.z;
    /* slope at the start (k1), then at the midpoint (k2). Written out one term at a time in a fixed order,
       so every machine gives identical results (floating point is not associative: a reordering would change them). */
    double k1x = LZ_SIGMA * (y - x), k1y = x * (rho - z) - y, k1z = x * y - LZ_BETA * z;
    double mx = x + 0.5 * h * k1x, my = y + 0.5 * h * k1y, mz = z + 0.5 * h * k1z;
    double k2x = LZ_SIGMA * (my - mx), k2y = mx * (rho - mz) - my, k2z = mx * my - LZ_BETA * mz;
    s->lz.x = fez_clampd(x + h * k2x, -100, 100);
    s->lz.y = fez_clampd(y + h * k2y, -100, 100);
    s->lz.z = fez_clampd(z + h * k2z, -100, 200);
  }
  /* X crossing zero fires the chosen pulser */
  if (s->lz.trig < 4 && ((x0 < 0) != (s->lz.x < 0)) && x0 != 0) fez_pulse(s, s->lz.trig);
}

/* ---------------------------------------------------------------- quantiser
   Snaps a pitch to the nearest allowed note of a scale. A scale is a 12-bit mask: bit k set means "k semitones above
   the root is allowed". We walk down from the pitch to the nearest allowed semitone and up to the nearest one above;
   the closer wins and a tie goes down. Integers only, so every machine agrees exactly. */

/* A scale number is two hex digits: the upper one picks a group, the lower one a scale in it, so 0x00 is ionian and
   0x13 the blues. A number past the end of its group wraps round inside the group (0x07 is ionian again), and a group
   past the last wraps to the first (0x20 is 0x00), so every number names some scale.
   Group 0 is the seven modes of the major scale: each starts the major scale on a different note.
   Group 1 is everything else: chromatic, pentatonics, blues, whole tone, then scales from further afield. */
typedef struct { const char *name; int mask; } Scale;
static const Scale MODES[] = {
  { "ionian", 0xAB5 }, { "dorian", 0x6AD }, { "phrygian", 0x5AB }, { "lydian", 0xAD5 },
  { "mixolydian", 0x6B5 }, { "aeolian", 0x5AD }, { "locrian", 0x56B } };
static const Scale OTHERS[] = {
  { "chromatic", 0xFFF }, { "pent major", 0x295 }, { "pent minor", 0x4A9 }, { "blues", 0x4E9 },
  { "whole tone", 0x555 }, { "harm minor", 0x9AD }, { "mel minor", 0xAAD }, { "phryg dom", 0x5B3 },
  { "double harm", 0x9B3 }, { "hungarian", 0x9CD }, { "hirajoshi", 0x18D }, { "in sen", 0x4A3 },
  { "diminished", 0xB6D }, { "augmented", 0x999 }, { "iwato", 0x463 }, { "prometheus", 0x655 } };
static const struct { const Scale *s; int n; } SCALE_GROUPS[] = {
  { MODES, (int)(sizeof MODES / sizeof MODES[0]) }, { OTHERS, (int)(sizeof OTHERS / sizeof OTHERS[0]) } };
#define NUM_GROUPS ((int)(sizeof SCALE_GROUPS / sizeof SCALE_GROUPS[0]))

/* The one place a scale number is read: the group g and the place i in it that the number stands for, after wrapping. */
static void scale_place(int scale, int *g, int *i) {
  *g = fez_floor_div(scale, 16); *i = scale - *g * 16;               /* i: the lower hex digit, 0..15 even when scale < 0 */
  *g -= fez_floor_div(*g, NUM_GROUPS) * NUM_GROUPS;                    /* wrap the group into 0..NUM_GROUPS-1 */
  *i %= SCALE_GROUPS[*g].n;                                           /* and the place into the group */
}
static const Scale *scale_of(int scale) { int g, i; scale_place(scale, &g, &i); return &SCALE_GROUPS[g].s[i]; }

/* The scale number after a step of dir (+1 or -1) from scale, skipping the numbers that only wrap: 0x06 up goes to
   0x10, 0x10 down to 0x06. Holds at the first and last scales. Used by the screens' left and right keys. */
int fez_scale_step(int scale, int dir) {
  int g, i;
  scale_place(scale, &g, &i);
  i += dir;
  if (i < 0) { if (g == 0) return 0; g--; i = SCALE_GROUPS[g].n - 1; }
  if (i >= SCALE_GROUPS[g].n) { if (g == NUM_GROUPS - 1) return g * 16 + i - 1; g++; i = 0; }
  return g * 16 + i;
}

int fez_scale_mask(int scale) { return scale_of(scale)->mask; }
/* Degree k of a scale, as a pitch above the root in 8.8 semitones. The mask has one bit per allowed semitone, so
   "degree k" means "the k-th set bit". The degrees repeat every octave: k walks past the last set bit into the next
   octave (and below 0 into the one beneath). Used by the word SCALE and by the handheld's stick. */
int fez_scale_degree(int scale, int k) {                           /* scale: any number (see scale_of) */
  int mask = fez_scale_mask(scale), n = 0;
  for (int b = 0; b < 12; b++) n += (mask >> b) & 1;                 /* notes per octave (never 0: every mask has bits) */
  int oct = fez_floor_div(k, n), i = k - oct * n, semi = 0;          /* i: the degree inside its octave, 0..n-1 */
  for (int b = 0; b < 12; b++) if ((mask >> b) & 1) { if (i-- == 0) { semi = b; break; } }
  return (oct * 12 + semi) * 256;
}

/* Degree k of colour col (0 to 15), as a pitch above the root in 8.8 semitones: a five-note scale in just intonation.
   Notes 0, 2 and 3 are fixed (root, fourth, fifth); bits 2 and 3 of col pick the second note from four, bits 0 and 1
   the top note from four (JUST88 in tables.c holds the intervals). Used by the word COLOUR and by the handheld's stick. */
int fez_colour_degree(int col, int k) {
  int oct = fez_floor_div(k, 5), n = k - oct * 5;
  int j = n == 0 ? 0 : n == 1 ? (col >> 2) + 1 : n == 2 ? 5 : n == 3 ? 7 : (col & 3) + 8;
  return oct * 3072 + JUST88[j];
}

const char *fez_scale_name(int scale) { return scale_of(scale)->name; }

int fez_quantise(int p, int scale, int root) {
  int mask = fez_scale_mask(scale);
  int root_pc = fez_floor_div(root + 128, 256) % 12;
  int lo = fez_floor_div(p, 256), hi = -fez_floor_div(-p, 256);                     /* hi = ceil(p / 256) */
  for (int k = 0; k < 12 && !((mask >> (((lo - root_pc) % 12 + 12) % 12)) & 1); k++) lo--;
  for (int k = 0; k < 12 && !((mask >> (((hi - root_pc) % 12 + 12) % 12)) & 1); k++) hi++;
  int m = (p - lo * 256 <= hi * 256 - p) ? lo : hi;
  return fez_clamp(m * 256, 0, 127 * 256);
}

/* ---------------------------------------------------------------- Turing machine
   A ring of TMLEN bits. A step takes the oldest bit, flips it with probability TMCHANCE / 32768, and pushes it in as
   the newest. Chance 0 repeats the pattern forever; 16384 makes it random. One random number is used per step, always,
   so the random numbers the rest of the synth draws never depend on TMCHANCE. */

void fez_tm_step(FezSynth *s) {
  int len = fez_clamp(s->mem[REG_TMLEN], 2, 16), mask = (1 << len) - 1, bits = s->tm.bits & mask;
  int nb = (bits >> (len - 1)) & 1;
  double r = s->vm.host.rnd(s->vm.host.ctx);
  if (r * 32768 < s->mem[REG_TMCHANCE]) nb ^= 1;
  s->tm.bits = ((bits << 1) | nb) & mask; s->tm.hist[s->tm.steps % FEZ_RING] = s->tm.bits; s->tm.steps++;
}

/* The output: the newest 8 bits (all of them if the loop is shorter), scaled to 0..32767. */
int fez_tm_out(const FezSynth *s) {
  int len = fez_clamp(s->mem[REG_TMLEN], 2, 16), m = len < 8 ? len : 8, top = (1 << m) - 1;
  return fez_round(((double)(s->tm.bits & top) * 32767) / top);
}

/* ---------------------------------------------------------------- step sequencer
   Eight steps, each holding a pitch. A clock moves to the next enabled step inside the loop length, then (by the
   SQDRV bits) writes that pitch to PITCH and/or fires the envelope. */
void fez_seq_clock(FezSynth *s) {
  int len = fez_clamp(s->mem[REG_SQLEN], 1, 8), en = s->mem[REG_SQEN] & 255;
  int n = s->sq_cur, found = 0;
  for (int k = 0; k < len; k++) {
    n = (n + 1 >= len) ? 0 : n + 1;
    if ((en >> n) & 1) { found = 1; break; }
  }
  if (!found) return;                                                         /* every step disabled: stay put */
  s->sq_cur = n; s->sq_count++;
  int drv = s->mem[REG_SQDRV];
  if (drv & 1) s->mem[REG_PITCH] = (int16_t)fez_clamp(s->mem[REG_SQ0 + n], 0, 32767);   /* bit 0: write the step's pitch */
  if (drv & 2) fez_fire_gate(s);                                              /* bit 1: fire the envelope */
}
