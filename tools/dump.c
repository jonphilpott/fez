/* Run a patch with no sound card and write what the synth did as a Lua table, for plotting (luaplot) or any other tool.

     ./dump PATCH [SECONDS [OUT.lua [SNAPSHOTS]]]

   PATCH is a built-in example, 1..PATCH_COUNT (see tables.c), or a saved patch file (name ending in .fez), as for ./render.
   SECONDS defaults to 240, OUT to standard output ("-" means that too), SNAPSHOTS (how many times the scope and the buffer
   are photographed, evenly spread over the run) to 24. A summary goes to standard error.

   The core is deterministic and runs in 5 ms ticks of 240 samples, so this renders one tick at a time and looks inside the
   FezSynth after each. Nothing in the core is changed or hooked: everything here is read from fields the synth already has.
   The same patch and seed give the same file, byte for byte.

   What a headless run cannot have is a person: no keys are played and no modulation pot moves (the pots are only ever set by a
   host, fez_set_pot). What it can show is everything the patch does by itself: pulsers, blocks, devices and the matrix.
   `series` therefore follows the matrix sources the patch routes, which is where its movement really is.

   The file is `return { ... }`, loadable with dofile. Lists are 1-based Lua arrays; things FEZ numbers itself (pulsers 0..3,
   blocks 0..15, grain voices 0..7) are keyed by FEZ's own number, so `blocks[0xA]` is block A. Times are seconds.

     format        2  (2: pulsers carry their blocks, blocks their sources, ca its blocks, in place of the pulser masks)
     name, hash    the patch's name; an 8-digit hex hash (FNV-1a) of its patch-file text, the same for the same patch
     seed, sample_rate, tick_ms, seconds
     pulsers[p]    { on = 0|1, rate = pulses per minute, blocks = the blocks it triggers (bit n = block n) }
     blocks[b]     { count = slots used (of 128), sources = what triggers it (bit i = row i of TRIG_SOURCE_TABLE in
                     core/tables.c: P0 P1 P2 P3 CA LZ KB PAD0 PAD1 PAD2 PAD3), runs = runs during this dump,
                     halted = 0|1, fault = bits, slots = { ... }, labels = { [n] = index in slots of the slot after "n L" } }
                   a slot is a number, or the name of an operation as a string ("JMP", "DUP", ...). A jump's label number is
                   the slot just before the jump (JMP, JZ, JNZ); a SKIP steps over the one slot after it.
                   Only blocks with code are present.
     routes        { { src = "LZX", dst = "CUTOFF", w = weight }, ... }
     pulses        { { t, p }, ... }        pulser p fired at time t
     runs          { { t, b, n }, ... }     block b ran n times in the tick ending at t
     pitch         { { t, v }, ... }        PITCH with the matrix applied, 8.8 semitones (v / 256 = MIDI note), when it changed
     series_hz     10
     series        { { src = "LZX", dst = "CUTOFF", w = weight, v = { ... } }, ... }   one per route, -1..1, series_hz a second
     amp           { ... }                  how loud the output is, 0..1, series_hz a second
     devices.ca    { rule, tap, blocks, t = { ... }, rows = { ... } }   rows[i] is generation i's 16 cells as an integer (bit n = cell n)
     devices.tm    { len, t = { ... }, rows = { ... } }               the Turing machine's low `len` bits after each step
     devices.lz    { every_ms, x = { ... }, y = { ... }, z = { ... } }
     snapshots[i]  { t, scope = { l = { ... }, r = { ... } },
                     buffer = { len = samples, wp = write head, state = 0 frozen | 1 running | 2 recording,
                                lo = { ... }, hi = { ... },          -- BUF_COLS columns of lowest and highest sample
                                voices = { [k] = { awake, grain, rel, on, lvl, pos, ratio } } } }
                   scope is what the SCOPE tab would draw: 1024 samples from a rising zero crossing of the left ear.
                   buffer positions are fractions 0..1 of the loop; voice `lvl` is its smoothed level 0..1; a voice is
                   sounding when awake is true and lvl is above 0 (a grain also needs on). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fez.h"
#include "patchfile.h"

#define SEED         12345                 /* as ./render, so the two see the same run */
#define TICK_FRAMES  (CHUNK * TICK_CHUNKS) /* 240 samples: one control tick */
#define TICK_S       0.005
#define SCOPE_SHOWN  1024 /* as desk/tab_scope.c: samples drawn, and how far back to look for a rising crossing */
#define SCOPE_SEARCH 2048
#define SCOPE_KEEP   4096 /* frames of recent output kept (a power of two); more than SEARCH */
#define BUF_COLS     256  /* columns the buffer's contents are summarised in */
#define SERIES_EVERY 20   /* ticks between series samples: 10 a second */
#define LZ_EVERY     4    /* ticks between Lorenz samples: 50 a second */

static FezSynth synth;

/* ---------------------------------------------------------------- loading (as ./render) */

static int load(const char *arg, PatchInfo *info) {
  fez_init(&synth, SEED);
  memset(info, 0, sizeof *info);
  size_t len = strlen(arg);
  if (len < 4 || strcmp(arg + len - 4, ".fez") != 0) { /* a built-in example */
    int p = atoi(arg) - 1;
    if (p < 0 || p >= PATCH_COUNT) {
      fprintf(stderr, "patch 1-%d, or a .fez file\n", PATCH_COUNT);
      return -1;
    }
    fez_load_patch(&synth, p);
    snprintf(info->name, sizeof info->name, "%s", PATCH_TABLE[p].name);
    return 0;
  }
  static char text[65536]; /* a patch file is a few kilobytes */
  FILE *f = fopen(arg, "rb");
  if (!f) {
    perror(arg);
    return -1;
  }
  size_t n = fread(text, 1, sizeof text - 1, f);
  fclose(f);
  text[n] = '\0';
  char err[160];
  int bad = patchfile_read(&synth, text, info, err, sizeof err);
  if (bad < 0) {
    fprintf(stderr, "%s: not a FEZ patch file\n", arg);
    return -1;
  }
  if (bad > 0) fprintf(stderr, "%s: %d line(s) skipped, first: %s\n", arg, bad, err);
  if (!info->name[0]) { /* no name line: use the file's name */
    const char *base = strrchr(arg, '/');
    base = base ? base + 1 : arg;
    snprintf(info->name, sizeof info->name, "%.*s", (int)(strlen(base) - 4), base);
  }
  return 0;
}

/* ---------------------------------------------------------------- small helpers */

static void *must(void *p) {
  if (!p) {
    fprintf(stderr, "out of memory\n");
    exit(1);
  }
  return p;
}

static uint32_t fnv1a(const char *s) {
  uint32_t h = 2166136261u;
  for (; *s; s++) {
    h ^= (unsigned char)*s;
    h *= 16777619u;
  }
  return h;
}

static const char *param_name(int addr) { /* the register's name, or "?" */
  for (int i = 0; i < PARAM_COUNT; i++)
    if (PARAM_TABLE[i].addr == addr) return PARAM_TABLE[i].name;
  return "?";
}

static void put_str(FILE *f, const char *s) { /* a Lua string literal */
  fputc('"', f);
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') fputc('\\', f);
    if ((unsigned char)*s >= 32) fputc(*s, f);
  }
  fputc('"', f);
}

static void put_floats(FILE *f, const float *x, int n, const char *fmt) {
  fputc('{', f);
  for (int i = 0; i < n; i++) {
    if (i) fputc(',', f);
    if (i % 16 == 15) fputc('\n', f);
    fprintf(f, fmt, (double)x[i]);
  }
  fputc('}', f);
}

static void put_ints(FILE *f, const int *x, int n) {
  fputc('{', f);
  for (int i = 0; i < n; i++) {
    if (i) fputc(',', f);
    if (i % 24 == 23) fputc('\n', f);
    fprintf(f, "%d", x[i]);
  }
  fputc('}', f);
}

static void put_times(FILE *f, const int *ticks, int n) { /* ticks as seconds */
  fputc('{', f);
  for (int i = 0; i < n; i++) {
    if (i) fputc(',', f);
    if (i % 16 == 15) fputc('\n', f);
    fprintf(f, "%.3f", ticks[i] * TICK_S);
  }
  fputc('}', f);
}

/* ---------------------------------------------------------------- what is recorded */

typedef struct {
  int tick, p;
} Pulse;
typedef struct {
  int tick, b, n;
} Run;
typedef struct {
  int tick, v;
} Pitch;
typedef struct {
  int on, awake, grain, rel;
  double lvl, pos, ratio;
} VoiceShot;
typedef struct {
  int tick, len, wp, state;
  float scope_l[SCOPE_SHOWN], scope_r[SCOPE_SHOWN];
  float lo[BUF_COLS], hi[BUF_COLS];
  VoiceShot voice[BUF_VOICES];
} Snapshot;

/* The newest frames of output, as the app's scope ring holds them: frame n is ring[n & (SCOPE_KEEP - 1)]. */
static float ring_l[SCOPE_KEEP], ring_r[SCOPE_KEEP];

/* What the SCOPE tab would draw now: as desk/tab_scope.c, the newest SCOPE_SHOWN samples are always drawable, and we look
   earlier in the left ear for a rising crossing to start from. `head` is how many frames have been written in all. */
static void take_scope(Snapshot *s, unsigned head) {
  unsigned mask = SCOPE_KEEP - 1, start = head - SCOPE_SHOWN;
  for (unsigned back = SCOPE_SHOWN; back < SCOPE_SEARCH; back++) {
    unsigned i = head - back;
    if (ring_l[(i - 1) & mask] < 0.0f && ring_l[i & mask] >= 0.0f) {
      start = i;
      break;
    }
  }
  for (int k = 0; k < SCOPE_SHOWN; k++) {
    s->scope_l[k] = ring_l[(start + (unsigned)k) & mask];
    s->scope_r[k] = ring_r[(start + (unsigned)k) & mask];
  }
}

/* The buffer device's contents as BUF_COLS columns of lowest and highest sample, and where its head and voices are. */
static void take_buffer(Snapshot *s) {
  const BufEngine *e = &synth.audio.buf;
  s->len = e->len;
  s->wp = e->wp;
  s->state = e->state;
  for (int c = 0; c < BUF_COLS; c++) {
    int a = (int)((long long)c * e->len / BUF_COLS), b = (int)((long long)(c + 1) * e->len / BUF_COLS);
    float lo = 0, hi = 0;
    for (int i = a; i < b; i++) {
      if (e->buf[i] < lo) lo = e->buf[i];
      if (e->buf[i] > hi) hi = e->buf[i];
    }
    s->lo[c] = lo;
    s->hi[c] = hi;
  }
  for (int k = 0; k < BUF_VOICES; k++) {
    VoiceShot *v = &s->voice[k];
    v->on = e->vo[k].on;
    v->awake = !((e->asleep >> k) & 1);
    v->grain = e->c.v[k].len > 0;
    v->rel = e->c.v[k].flags & 1;
    v->lvl = e->vo[k].lvl_s;
    v->pos = e->vo[k].pos / e->len;
    v->ratio = e->ratio[k];
  }
}

/* ---------------------------------------------------------------- main */

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: %s PATCH [SECONDS [OUT.lua [SNAPSHOTS]]]\n", argv[0]);
    return 1;
  }
  double seconds = argc > 2 ? atof(argv[2]) : 240;
  const char *outpath = argc > 3 ? argv[3] : "-";
  int nsnap = argc > 4 ? atoi(argv[4]) : 24;
  if (seconds < 1 || seconds > 3600 || nsnap < 0 || nsnap > 1000) {
    fprintf(stderr, "SECONDS 1..3600, SNAPSHOTS 0..1000\n");
    return 1;
  }
  PatchInfo info;
  if (load(argv[1], &info) < 0) return 1;

  static char text[65536];
  if (patchfile_write(&synth, &info, text, sizeof text) < 0) {
    fprintf(stderr, "patch text too long\n");
    return 1;
  }
  uint32_t hash = fnv1a(text);

  int nticks = (int)(seconds / TICK_S + 0.5);
  int nroutes = synth.nroutes, nseries = nticks / SERIES_EVERY;

  /* storage: the most each list can hold, so nothing grows while running */
  Pulse *pulses = must(malloc(sizeof *pulses * (size_t)nticks * NUM_PULSERS));
  int npulses = 0;
  Run *runs = must(malloc(sizeof *runs * (size_t)nticks * NUM_BLOCKS));
  int nruns = 0;
  Pitch *pitch = must(malloc(sizeof *pitch * (size_t)nticks));
  int npitch = 0;
  float *series = must(malloc(sizeof *series * (size_t)(nroutes + 1) * (size_t)(nseries + 1)));
  int ns = 0; /* row r = route r; the last row is AMP */
  float *lz[3];
  for (int i = 0; i < 3; i++) lz[i] = must(malloc(sizeof **lz * (size_t)(nticks / LZ_EVERY + 1)));
  int nlz = 0;
  int *ca_row = must(malloc(sizeof *ca_row * (size_t)nticks * FEZ_RING)),
      *ca_t = must(malloc(sizeof *ca_t * (size_t)nticks * FEZ_RING));
  int nca = 0;
  int *tm_row = must(malloc(sizeof *tm_row * (size_t)nticks * FEZ_RING)),
      *tm_t = must(malloc(sizeof *tm_t * (size_t)nticks * FEZ_RING));
  int ntm = 0;
  Snapshot *snap = must(malloc(sizeof *snap * (size_t)(nsnap + 1)));
  int next_snap = 0;
  int runs_total[NUM_BLOCKS] = {0}, runs_seen[NUM_BLOCKS];
  for (int b = 0; b < NUM_BLOCKS; b++) runs_seen[b] = synth.vm.blocks[b].runs;
  unsigned ca_gen = synth.ca.gen, tm_steps = synth.tm.steps;
  int last_pitch = -1;
  unsigned head = 0; /* frames rendered so far */
  static float out[TICK_FRAMES * 2];

  /* 1. render one tick at a time and read what happened in it */
  for (int tick = 1; tick <= nticks; tick++) {
    fez_render_stereo(&synth, out, TICK_FRAMES);
    for (int i = 0; i < TICK_FRAMES; i++) {
      ring_l[(head + (unsigned)i) & (SCOPE_KEEP - 1)] = out[2 * i];
      ring_r[(head + (unsigned)i) & (SCOPE_KEEP - 1)] = out[2 * i + 1];
    }
    head += TICK_FRAMES;

    for (int p = 0; p < NUM_PULSERS; p++) /* a pulser that fired in this tick stamped it (synth.c) */
      if (synth.pulsers[p].last_fire && synth.pulsers[p].last_fire == synth.tick_count) pulses[npulses++] = (Pulse){tick, p};
    for (int b = 0; b < NUM_BLOCKS; b++) { /* runs is a counter that rolls over at 32768 */
      int n = (synth.vm.blocks[b].runs - runs_seen[b] + 32768) % 32768;
      runs_seen[b] = synth.vm.blocks[b].runs;
      if (n) {
        runs[nruns++] = (Run){tick, b, n};
        runs_total[b] += n;
      }
    }
    int pv = fez_modulated_now(&synth, REG_PITCH);
    if (pv != last_pitch) {
      pitch[npitch++] = (Pitch){tick, pv};
      last_pitch = pv;
    }

    if (tick % SERIES_EVERY == 0 && ns < nseries) {
      for (int r = 0; r < nroutes; r++)
        series[(size_t)r * (size_t)nseries + (size_t)ns] = (float)(fez_matrix_source(&synth, synth.routes[r].src) / 32768.0);
      series[(size_t)nroutes * (size_t)nseries + (size_t)ns] = (float)(fez_amp_read(&synth) / 32768.0);
      ns++;
    }
    if (tick % LZ_EVERY == 0) {
      lz[0][nlz] = (float)synth.lz.x;
      lz[1][nlz] = (float)synth.lz.y;
      lz[2][nlz] = (float)synth.lz.z;
      nlz++;
    }
    if (synth.ca.gen - ca_gen > FEZ_RING)
      fprintf(stderr, "warning: the cellular automaton took more than %d steps in one tick; rows lost\n", FEZ_RING);
    for (; ca_gen != synth.ca.gen; ca_gen++) {
      ca_row[nca] = synth.ca.hist[ca_gen % FEZ_RING];
      ca_t[nca++] = tick;
    }
    for (; tm_steps != synth.tm.steps; tm_steps++) {
      tm_row[ntm] = synth.tm.hist[tm_steps % FEZ_RING];
      tm_t[ntm++] = tick;
    }

    if (next_snap < nsnap && tick >= (int)((next_snap + 1) * (double)nticks / nsnap + 0.5)) {
      Snapshot *s = &snap[next_snap++];
      s->tick = tick;
      take_scope(s, head);
      take_buffer(s);
    }
  }

  /* 2. write it */
  FILE *f = strcmp(outpath, "-") == 0 ? stdout : fopen(outpath, "w");
  if (!f) {
    perror(outpath);
    return 1;
  }
  fprintf(f, "-- FEZ state dump from tools/dump.c; format in its header comment\nreturn {\n  format = 2, name = ");
  put_str(f, info.name);
  fprintf(f, ", hash = \"%08x\", seed = %d, sample_rate = %d, tick_ms = 5, seconds = %g,\n", hash, SEED, FEZ_SAMPLE_RATE,
          seconds);

  fprintf(f, "  pulsers = {");
  for (int p = 0; p < NUM_PULSERS; p++)
    fprintf(f, "%s[%d] = { on = %d, rate = %d, blocks = %d }", p ? ", " : " ", p, synth.pulsers[p].on,
            synth.mem[REG_PRATE0 + p], synth.mem[REG_PBLK0 + p] & 0xffff);
  fprintf(f, " },\n  blocks = {\n");
  for (int b = 0; b < NUM_BLOCKS; b++) {
    const Block *k = &synth.vm.blocks[b];
    if (!k->c.count) continue;
    fprintf(f, "    [%d] = { count = %d, sources = %d, runs = %d, halted = %d, fault = %u, slots = {", b, k->c.count,
            fez_block_sources(&synth, b), runs_total[b], k->halted, k->fault);
    for (int i = 0; i < k->c.count; i++) {
      if (i) fputc(',', f);
      if (k->c.slots[i].is_op) put_str(f, OP_NAMES[k->c.slots[i].value]);
      else fprintf(f, "%d", k->c.slots[i].value);
    }
    fprintf(f, "}, labels = {");
    for (int n = 0, first = 1; n < 16; n++)
      if (k->c.labels[n] >= 0) {
        fprintf(f, "%s[%d] = %d", first ? "" : ", ", n, k->c.labels[n] + 1);
        first = 0;
      } /* +1: Lua indexes from 1 */
    fprintf(f, "} },\n");
  }
  fprintf(f, "  },\n  routes = {");
  for (int r = 0; r < nroutes; r++) {
    fprintf(f, "%s{ src = ", r ? ", " : " ");
    put_str(f, SRC_TABLE[synth.routes[r].src].name);
    fprintf(f, ", dst = ");
    put_str(f, param_name(synth.routes[r].dst));
    fprintf(f, ", w = %d }", synth.routes[r].w);
  }
  fprintf(f, " },\n  pulses = {");
  for (int i = 0; i < npulses; i++) fprintf(f, "%s{%.3f,%d}", i ? "," : "", pulses[i].tick * TICK_S, pulses[i].p);
  fprintf(f, "},\n  runs = {");
  for (int i = 0; i < nruns; i++) fprintf(f, "%s{%.3f,%d,%d}", i ? "," : "", runs[i].tick * TICK_S, runs[i].b, runs[i].n);
  fprintf(f, "},\n  pitch = {");
  for (int i = 0; i < npitch; i++) fprintf(f, "%s{%.3f,%d}", i ? "," : "", pitch[i].tick * TICK_S, pitch[i].v);
  fprintf(f, "},\n  series_hz = %d,\n  series = {\n", (int)(1.0 / (SERIES_EVERY * TICK_S) + 0.5));
  for (int r = 0; r < nroutes; r++) {
    fprintf(f, "    { src = ");
    put_str(f, SRC_TABLE[synth.routes[r].src].name);
    fprintf(f, ", dst = ");
    put_str(f, param_name(synth.routes[r].dst));
    fprintf(f, ", w = %d, v = ", synth.routes[r].w);
    put_floats(f, series + (size_t)r * (size_t)nseries, ns, "%.3f");
    fprintf(f, " },\n");
  }
  fprintf(f, "  },\n  amp = ");
  put_floats(f, series + (size_t)nroutes * (size_t)nseries, ns, "%.3f");

  fprintf(f, ",\n  devices = {\n    ca = { rule = %d, tap = %d, blocks = %d,\n      t = ", synth.ca.rule, synth.ca.tap,
          synth.mem[REG_CABLK] & 0xffff);
  put_times(f, ca_t, nca);
  fprintf(f, ",\n      rows = ");
  put_ints(f, ca_row, nca);
  int tmlen = fez_clamp(synth.mem[REG_TMLEN], 1, 16);
  fprintf(f, " },\n    tm = { len = %d,\n      t = ", tmlen);
  put_times(f, tm_t, ntm);
  fprintf(f, ",\n      rows = ");
  put_ints(f, tm_row, ntm);
  fprintf(f, " },\n    lz = { every_ms = %d,\n      x = ", (int)(LZ_EVERY * TICK_S * 1000 + 0.5));
  put_floats(f, lz[0], nlz, "%.2f");
  fprintf(f, ",\n      y = ");
  put_floats(f, lz[1], nlz, "%.2f");
  fprintf(f, ",\n      z = ");
  put_floats(f, lz[2], nlz, "%.2f");
  fprintf(f, " },\n  },\n  snapshots = {\n");
  for (int i = 0; i < next_snap; i++) {
    const Snapshot *s = &snap[i];
    fprintf(f, "    { t = %.3f,\n      scope = { l = ", s->tick * TICK_S);
    put_floats(f, s->scope_l, SCOPE_SHOWN, "%.3f");
    fprintf(f, ",\n        r = ");
    put_floats(f, s->scope_r, SCOPE_SHOWN, "%.3f");
    fprintf(f, " },\n      buffer = { len = %d, wp = %d, state = %d,\n        lo = ", s->len, s->wp, s->state);
    put_floats(f, s->lo, BUF_COLS, "%.3f");
    fprintf(f, ",\n        hi = ");
    put_floats(f, s->hi, BUF_COLS, "%.3f");
    fprintf(f, ",\n        voices = {\n");
    for (int k = 0; k < BUF_VOICES; k++) {
      const VoiceShot *v = &s->voice[k];
      fprintf(f, "          [%d] = { awake = %s, grain = %s, rel = %s, on = %s, lvl = %.3f, pos = %.4f, ratio = %.4f },\n",
              k, v->awake ? "true" : "false", v->grain ? "true" : "false", v->rel ? "true" : "false",
              v->on ? "true" : "false", v->lvl, v->pos, v->ratio);
    }
    fprintf(f, "        } } },\n");
  }
  fprintf(f, "  },\n}\n");
  if (f != stdout) fclose(f);

  fprintf(
      stderr,
      "%s (%08x): %.0f s, %d pulses, %d block runs, %d pitch changes, %d CA rows, %d TM steps, %d routes, %d snapshots\n",
      info.name, hash, seconds, npulses, nruns, npitch, nca, ntm, nroutes, next_snap);
  return 0;
}
