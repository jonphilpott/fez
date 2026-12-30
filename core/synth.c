/* The control side of the synth: loading a patch, the clock (pulsers and ticks), the modulation matrix and the
   slow modulators (LFO, slew generators, control envelope). */
#include "fez.h"
#include "scales.h"
#include <math.h>
#include <string.h>

/* ---------------------------------------------------------------- VM host callbacks
   The VM calls these to touch the synth. `ctx` is the FezSynth that owns the Vm. (So a FezSynth must not be
   copied after fez_init: the pointer inside would still point at the original.) */

static int host_read(void *ctx, int addr, int block, unsigned *fault) { return fez_read(ctx, addr, block, fault); }
static void host_write(void *ctx, int addr, int v, int block, unsigned *fault) { fez_write(ctx, addr, v, block, fault); }
static void host_route(void *ctx, int src, int dst, int w, unsigned *fault) { fez_set_route(ctx, src, dst, w, fault); }

/* xorshift32: three shifts and xors give a decent random stream from one 32-bit number. Small, fast, and the same
   on every platform, which is what the tests need. (Not for cryptography.) */
static double host_rnd(void *ctx) {
  FezSynth *s = ctx;
  s->rng ^= s->rng << 13;
  s->rng ^= s->rng >> 17;
  s->rng ^= s->rng << 5;
  return s->rng / 4294967296.0;
}

/* ---------------------------------------------------------------- loading */

void fez_init(FezSynth *s, uint32_t seed) {
  memset(s, 0, sizeof *s);
  s->rng = seed ? seed : 1; /* xorshift must never hold 0 */
  memset(s->param_index, -1, sizeof s->param_index);
  for (int i = 0; i < PARAM_COUNT; i++) s->param_index[PARAM_TABLE[i].addr] = (int8_t)i;
  VmHost host = {s, host_read, host_write, host_route, host_rnd};
  vm_init(&s->vm, host);
#ifdef FEZ_EXTERNAL_RINGS
  FezRings *r = &fez_rings;
#else
  FezRings *r = &s->rings;
#endif
  audio_init(&s->audio, r->dly, r->buf);
  fez_load_blank(s); /* a neutral machine, so no example patch sets the state tests and tools start from */
}

/* Registers that every patch starts with (the buffer device and the sequencer), before the patch's own presets.
   Public because a saved patch lists only the registers that differ from these. `mem` must be all zero on entry. */
void fez_default_registers(int16_t mem[NUM_REGS]) {
  static const int seq_default[8] = {15360, 15872, 16384, 17152, 17664, 17152, 16384, 15872}; /* C4 D4 E4 G4 A4 G4 E4 D4 */
  for (int i = 0; i < PARAM_COUNT; i++) mem[PARAM_TABLE[i].addr] = (int16_t)PARAM_TABLE[i].def;
  mem[REG_QSCALE] = 0;
  mem[REG_QROOT] = 15360; /* QSCALE 0x00 ionian (major), QROOT C4 */
  mem[REG_TMCHANCE] = 4096;
  mem[REG_TMLEN] = 16;     /* TMCHANCE about 12 percent, TMLEN 16 */
  mem[REG_KBOCT] = 3;      /* the keyboard's bottom key is C3 */
  mem[REG_KBSWELL] = 1000; /* a key swell takes a second */
  mem[REG_KBROOT] = 12288; /* colour mode starts from C3, the old fixed root */
  mem[REG_STKSCALE] = 0;
  mem[REG_STKROOT] = 15360;
  mem[REG_STKSWELL] = 1000; /* the stick: C major from C4; a D-pad swell takes a second */
  mem[REG_SQEN] = 255;
  mem[REG_SQLEN] = 8;
  mem[REG_SQDRV] = 3; /* SQEN all on, SQLEN 8, SQDRV pitch and gate */
  for (int i = 0; i < 8; i++) mem[REG_SQ0 + i] = (int16_t)seq_default[i];
  for (int i = 0; i < 4; i++)
    mem[REG_PADBLK0 + i] = (int16_t)(1 << i); /* pad n triggers block n (A runs block 0, B block 1 ...) */
  mem[REG_BWMODE] = 1;
  mem[REG_BWSRC] = 0;
  mem[REG_BWLEN] = 32767;
  mem[REG_BUFMS] = 2000;
  mem[REG_BIN] = 32767;
  mem[REG_GWIN] = 16000;
}

/* Everything a patch load resets, whatever patch comes next: registers to their defaults (the pots excepted), every block
   empty, every moving part at rest, the queues empty, and the buffer and effects told to clear. The two loaders
   below start here and then add their own content. */
static void reset_machine(FezSynth *s) {
  /* 1) registers. The pots are the controls themselves (knobs, sticks, MIDI), not part of a patch, so they stay put. */
  int16_t pots[16];
  memcpy(pots, s->mem + REG_MP0, sizeof pots);
  memset(s->mem, 0, sizeof s->mem);
  memset(s->priv, 0, sizeof s->priv);
  fez_default_registers(s->mem);
  memcpy(s->mem + REG_MP0, pots, sizeof pots);
  memset(s->eff, 0, sizeof s->eff);

  /* 2) code: every block empty */
  for (int i = 0; i < NUM_BLOCKS; i++) {
    vm_set_block(&s->vm, i, "");
    s->vm.blocks[i].runs = 0;
    s->vm.blocks[i].steps = 0;
  }
  s->vm.pending = 0;
  s->trig = 0;
  memset(s->block_last_run, 0, sizeof s->block_last_run);

  /* 3) pulsers off, at a usual rate; the matrix empty */
  for (int i = 0; i < NUM_PULSERS; i++) {
    s->pulsers[i].on = 0;
    s->pulsers[i].acc = 0;
    s->pulsers[i].last_fire = 0;
  }
  s->nroutes = 0;

  /* 4) everything that moves, at rest */
  memset(s->slew, 0, sizeof s->slew);
  s->tm.bits = 0x5ac3;
  s->kb_n = 0;
  s->gate_hold = 0; /* a new patch lets go of every key */
  s->sq_cur = 7;
  s->sq_count = 0; /* so the first clock lands on step 0 */
  s->bw.rec = 0;
  s->grn_next = 0;
  s->env.v = 0;
  s->env.phase = ENV_IDLE;
  s->env.atk = 0.01;
  s->env.rel = 0.2;
  s->lfo_phase = 0;
  s->lfo_val = 0;
  s->lz.x = 1;
  s->lz.y = 1;
  s->lz.z = 1;
  s->tick_count = 0;

  /* 5) queues: a new patch starts with an empty buffer, so the last patch's audio cannot play back */
  s->buf_q_head = s->buf_q_count = 0;
  s->gate_q_head = s->gate_q_count = 0;
  s->osc_out.head = s->osc_out.count = 0;
  fez_push_buf_event(s, EV_CLEAR, 0);
  fez_push_buf_event(s, EV_MODE,
                     0); /* and the head runs or freezes as the new patch's BWMODE says (read when it is handled) */
  s->fx_clear = 1;       /* and the effects start cold too: no tail from the last patch */
}

void fez_load_patch(FezSynth *s, int index) {
  const PatchDef *p = &PATCH_TABLE[fez_clamp(index, 0, PATCH_COUNT - 1)];
  reset_machine(s);

  /* 1) the patch's register presets (raw writes, no range checks: the table is written by hand and trusted) */
  for (int i = 0; i < PATCH_MAX_PRESETS && p->presets[i].addr != 0; i++)
    s->mem[p->presets[i].addr] = (int16_t)p->presets[i].value;

  /* 2) code */
  for (int i = 0; i < NUM_BLOCKS; i++) vm_set_block(&s->vm, i, p->blocks[i]);

  /* 3) pulsers. Each names one block it triggers, added to its set PBLKn (a preset in step 1 may already hold more), or
     the sequencer (16) or the grains (17), which keep a 4-bit mask of the pulsers that clock them (SQPUL, GRPUL), or
     nothing (-1): an unused pulser must not trigger block 0. */
  for (int i = 0; i < NUM_PULSERS; i++) {
    s->pulsers[i].on = p->pulsers[i].on;
    s->mem[REG_PRATE0 + i] = (int16_t)p->pulsers[i].rate;
    int blk = p->pulsers[i].block;
    if (blk >= 0 && blk < 16) s->mem[REG_PBLK0 + i] = (int16_t)(s->mem[REG_PBLK0 + i] | (1 << blk));
    else if (blk == 16) s->mem[REG_SQPUL] |= (int16_t)(1 << i);
    else if (blk == 17) s->mem[REG_GRPUL] |= (int16_t)(1 << i);
  }

  /* 4) matrix, master volume, devices */
  s->nroutes = 0;
  for (int i = 0; i < p->nroutes; i++) { /* sources are named in the table; the live matrix holds their numbers */
    int src = fez_source_index(p->routes[i].src);
    if (src < 1) continue; /* a misspelt name: test_core catches it, so this never happens */
    s->routes[s->nroutes].src = src;
    s->routes[s->nroutes].dst = p->routes[i].dst;
    s->routes[s->nroutes].w = p->routes[i].w;
    s->nroutes++;
  }
  s->master_level = p->level;
  s->ca.rule = p->ca.rule;
  s->ca.row = p->ca.row;
  s->ca.tap = p->ca.tap;
  s->mem[REG_CABLK] = (int16_t)fez_i16(p->ca.blocks);
  s->mem[REG_LZRATE] = (int16_t)p->lz.rate;
  s->lz.rho = p->lz.rho;
  s->mem[REG_LZBLK] = (int16_t)fez_i16(p->lz.blocks);
  s->bw.state = s->mem[REG_BWMODE] == 1 ? 1 : 0;

  /* 5) setup blocks run once (they fill scratch registers with scales, chords and so on) */
  for (int i = 0; i < p->nsetup; i++) vm_run_block(&s->vm, p->setup[i]);
  fez_settle(s);
}

/* A blank patch: default registers, no code, no matrix routes, every pulser off, the master volume at half. The starting
   point for a new patch, and for reading a patch file (a file only lists what differs). */
void fez_load_blank(FezSynth *s) {
  reset_machine(s);
  s->master_level = 16384;
  /* The devices start from their standard settings. Automaton: rule 30, the usual seed row, watching cell 0, triggering
     no blocks (CABLK 0, a register default). Lorenz: sigma 10 and beta 8/3 are fixed in the equations; rho 28 is the
     classic chaotic setting (register 15291 is 27.9995 on the scale of lz_rho, the nearest the 15-bit register can get);
     start point (1, 1, 1); no blocks (LZBLK 0). */
  s->ca.rule = 30;
  s->ca.row = 0x2a54;
  s->ca.tap = 0;
  s->mem[REG_LZRATE] = 8000;
  s->lz.rho = 15291;
  s->bw.state = s->mem[REG_BWMODE] == 1 ? 1 : 0;
  fez_settle(s);
}

void fez_clear_buffer(FezSynth *s) { fez_push_buf_event(s, EV_CLEAR, 0); }

/* ---------------------------------------------------------------- envelope gate */

/* Tell the audio side to light one voice's vactrol, with the attack and release in registers atk_reg and rel_reg, their
   modulation included (ENV to REL, a pot to ATK ...). A full queue drops the event: 32 gates in 5 ms is noise anyway. */
static void queue_gate(FezSynth *s, int atk_reg, int rel_reg, int mod) {
  if (s->gate_q_count >= GATE_Q_SIZE) return;
  GateEvent *g = &s->gate_q[(s->gate_q_head + s->gate_q_count++) % GATE_Q_SIZE];
  g->atk = atk_sec(fez_modulated_now(s, atk_reg));
  g->rel = rel_sec(fez_modulated_now(s, rel_reg));
  g->v0 = s->env.v;
  g->mod = mod;
}

void fez_fire_gate(FezSynth *s) {
  queue_gate(s, REG_ATK, REG_REL, 0);
  s->env.phase = ENV_ATT;
  s->env.atk = atk_sec(fez_modulated_now(s, REG_ATK));
  s->env.rel = rel_sec(fez_modulated_now(s, REG_REL));
}

/* The mod voice's gate is only a vactrol: it does not restart ENV, which belongs to GATE. */
void fez_fire_mod_gate(FezSynth *s) { queue_gate(s, REG_MDATK, REG_MDREL, 1); }

/* ---------------------------------------------------------------- the keyboard device */

/* The newest held key sets the pitch. PITCH and KBNOTE are written together: PITCH is what you hear, KBNOTE is what a
   block or the matrix can read afterwards (PITCH may be changed by a block, KBNOTE only by playing). */
static void kb_set_note(FezSynth *s, int note) {
  s->mem[REG_PITCH] = (int16_t)(note * 256);
  s->mem[REG_KBNOTE] = (int16_t)(note * 256);
}

void fez_note_on(FezSynth *s, int note) {
  note = fez_clamp(note, 0, 127);
  int n = 0;
  for (int i = 0; i < s->kb_n; i++)
    if (s->kb_held[i] != note) s->kb_held[n++] = s->kb_held[i]; /* pressing a held key again moves it to the top */
  s->kb_n = n;
  if (s->kb_n == KB_MAX_HELD) {
    memmove(s->kb_held, s->kb_held + 1, (KB_MAX_HELD - 1) * sizeof s->kb_held[0]);
    s->kb_n--;
  } /* forget the oldest */
  s->kb_held[s->kb_n++] = note;
  kb_set_note(s, note);
  s->mem[REG_KBGATE] = 1;
  s->gate_hold = 1;
  fez_fire_gate(s);
  fez_trigger(s, s->mem[REG_KBBLK]); /* the blocks a key press triggers */
}

void fez_note_off(FezSynth *s, int note) {
  note = fez_clamp(note, 0, 127);
  int i = s->kb_n - 1;
  while (i >= 0 && s->kb_held[i] != note) i--; /* the newest press of this note */
  if (i < 0) return;                           /* it was never down: nothing to do */
  int was_newest = i == s->kb_n - 1;
  memmove(s->kb_held + i, s->kb_held + i + 1, (size_t)(s->kb_n - 1 - i) * sizeof s->kb_held[0]);
  s->kb_n--;
  if (s->kb_n == 0) {
    s->mem[REG_KBGATE] = 0;
    s->gate_hold = 0;
  } /* the envelope now falls over REL */
  else if (was_newest)
    kb_set_note(s, s->kb_held[s->kb_n - 1]); /* back to the key before, with no new trigger */
}

void fez_all_notes_off(FezSynth *s) {
  while (s->kb_n > 0) fez_note_off(s, s->kb_held[s->kb_n - 1]);
}

/* ---------------------------------------------------------------- modulation matrix */

/* The value of one matrix source, named by the register address SRC_TABLE gives it. Each is a signed number, nominally
   -32768..32767. Most are a register as it stands; a few are scaled so that "around the middle" is 0. */
static int source_value(const FezSynth *s, int addr) {
  if (addr == REG_LFO) return s->lfo_val;
  if (addr == REG_ENV) return fez_round(s->env.v * 32767);
  if (addr == REG_NOISE) return fez_noise_read(s);
  if (addr == REG_AMP) return fez_amp_read(s);
  if (addr == REG_CADENS) return fez_ca_read(s, REG_CADENS);
  if (addr >= REG_LZX && addr <= REG_LZZ) return fez_lz_read(s, addr);
  if (addr == REG_SQOUT)
    return fez_clamp((s->mem[REG_SQ0 + fez_clamp(s->sq_cur, 0, 7)] - 15360) * 8, -32768,
                     32767); /* the step's note around C4 */
  if (addr == REG_TMOUT) return fez_tm_out(s);
  if (addr == REG_KBNOTE)
    return s->mem[REG_KBGATE] ? fez_clamp((s->mem[REG_KBNOTE] - 15360) * 8, -32768, 32767)
                              : 0; /* held note around C4, 0 with no key down */
  if (addr == 0) return 0;         /* source 0: none */
  return s->mem[addr];             /* CV0..CV3, MP0..MP15, SLO0..SLO3 */
}

/* A screen or a route needs just one entry in the source table. */
int fez_matrix_source(const FezSynth *s, int src) {
  return src >= 0 && src < NUM_SOURCES ? source_value(s, SRC_TABLE[src].addr) : 0;
}

static double contribution(const FezSynth *s, const RouteDef *route) {
  return (double)route->w * fez_matrix_source(s, route->src) / 32768.0;
}

/* Apply the full sum once, so opposite routes can cancel before rounding or clipping.
   A full weight on a pulser sweeps its range in pulses per minute.
   PITCH starts from where its glide has got to, not from the register: so a route to PITCH (a vibrato, say) is added
   after the glide and is not slowed by it. */
static int modulated(const FezSynth *s, int a, double sum) {
  double base = a == REG_LEVEL ? s->master_level : a == REG_PITCH ? s->glide : s->mem[a];
  if (a >= REG_PRATE0 && a <= REG_PRATE3)
    return fez_clamp(fez_round(base + sum * (PRATE_MAX - PRATE_MIN) / 32767.0), PRATE_MIN, PRATE_MAX);
  return fez_clamp(fez_round(base + sum), 0, 32767);
}

/* One register's modulated value right now, worked out on the spot rather than read from eff (which is updated at the
   end of each tick). For a gate: a block that writes ATK and then fires GATE must get the new attack at once. */
int fez_modulated_now(const FezSynth *s, int a) {
  double sum = 0;
  for (int r = 0; r < s->nroutes; r++)
    if (s->routes[r].dst == a) sum += contribution(s, &s->routes[r]);
  return modulated(s, a, sum);
}

/* eff[a] for every parameter. The voice, the effects and the devices read eff, not the raw registers. */
void fez_compute_eff(FezSynth *s) {
  /* Group by parameter in a single pass, preserving addition order for each destination. */
  double sums[PARAM_MAX] = {0};
  for (int r = 0; r < s->nroutes; r++) {
    const RouteDef *route = &s->routes[r];
    int i = s->param_index[route->dst];
    if (i >= 0) sums[i] += contribution(s, route);
  }
  for (int i = 0; i < PARAM_COUNT; i++) {
    int a = PARAM_TABLE[i].addr;
    if (a == REG_GATE) continue; /* GATE has no continuous value */
    s->eff[a] = modulated(s, a, sums[i]);
  }
  if (s->mem[REG_QON])
    s->eff[REG_PITCH] = fez_quantise(s->eff[REG_PITCH], s->mem[REG_QSCALE],
                                     s->mem[REG_QROOT]); /* the quantiser snaps what the voice hears */
}

void fez_settle(FezSynth *s) {
  s->glide = s->mem[REG_PITCH];
  fez_compute_eff(s);
}

/* ---------------------------------------------------------------- the clock */

/* A pulser aimed at GRN starts the next grain voice, round robin, skipping voices with no length or no level. */
static void grain_trigger(FezSynth *s) {
  for (int k = 0; k < 8; k++) {
    int i = (s->grn_next + k) % 8;
    int lvl = s->eff[REG_GLVL0 + i]; /* the level as modulated */
    if (s->mem[REG_GLEN0 + i] > 0 && lvl > 0) {
      fez_push_buf_event(s, EV_TRIG, 1 << i);
      s->grn_next = (i + 1) % 8;
      return;
    }
  }
}

/* One step of a slew, for the slew generators and GLIDE: y after dt_ms of moving toward target, where time_reg is the raw
   value of its time register (SLT0..3, GLIDE). It is a one-pole filter: each step covers a fixed fraction of the distance
   left, y += (target - y) * (1 - e^(-dt/tau)), so it moves fast at first and slows as it arrives. */
static double slew_step(double y, double target, int time_reg, double dt_ms) {
  if (time_reg == 0) return target; /* time 0 means off */
  y += (target - y) * (1 - exp(-dt_ms / 1000.0 / slew_sec(time_reg)));
  return fabs(target - y) < 1 ? target : y; /* snap when close, so the tail ends */
}

/* Portamento: the pitch the voice plays follows the PITCH register, taking GLIDE to get there. PITCH itself changes at once,
   so whoever wrote it (a key, a stick, the sequencer, a block) reads back the note it asked for. GLIDE is worked out
   on the spot, so a block that writes GLIDE and then PITCH gets the new time at once. */
static void advance_glide(FezSynth *s, double dt_ms) {
  s->glide = slew_step(s->glide, s->mem[REG_PITCH], fez_modulated_now(s, REG_GLIDE), dt_ms);
}

/* Move everything that changes continuously over time forward by dt_ms. */
static void advance(FezSynth *s, double dt_ms) {
  fez_lz_advance(s, dt_ms);

  /* a one-shot recording ends after BWLEN of the tape (the head itself moves on the audio side, buf.c) */
  if (s->bw.state == 2) {
    s->bw.rec += dt_ms / s->mem[REG_BUFMS];
    if (s->bw.rec >= s->mem[REG_BWLEN] / 32767.0) s->bw.state = 0;
  }

  /* LFO: rate set by LFORATE, shape by LFOWAVE (cut into four bands like MDWAVE). The phase counts cycles, 0..1,
     and wraps, so every shape reads it the same way. The shapes come from the audio oscillator's wave(), with no
     edge rounding (dt 0): a square jumps straight between full up and full down, which is what makes it useful
     for gating the mod voice (route LFO to MDLVL) or for trills. */
  s->lfo_phase += lfo_hz(s->eff[REG_LFORATE]) * dt_ms / 1000.0;
  s->lfo_phase -= floor(s->lfo_phase);
  s->lfo_val = fez_round(wave(md_shape(s->eff[REG_LFOWAVE]), s->lfo_phase, 0, 0) * 32767);

  /* slew generators: CV0..CV3 smoothed, written to SLO0..SLO3; and the pitch's glide */
  for (int i = 0; i < NUM_SLEW; i++) {
    s->slew[i] = slew_step(s->slew[i], s->mem[REG_CV0 + i], s->mem[REG_SLT0 + i], dt_ms);
    s->mem[REG_SLO0 + i] = (int16_t)fez_round(s->slew[i]);
  }
  advance_glide(s, dt_ms);

  /* control envelope: linear attack, then exponential release with time constant rel/3 */
  double sec = dt_ms / 1000.0;
  if (s->env.phase == ENV_ATT) {
    s->env.v += sec / s->env.atk;
    if (s->env.v >= 1) {
      s->env.v = 1;
      s->env.phase = s->gate_hold ? ENV_ATT : ENV_REL;
    } /* a held key keeps it at the top */
  } else if (s->env.phase == ENV_REL) {
    s->env.v *= exp(-sec / (s->env.rel / 3));
    if (s->env.v < 0.0005) {
      s->env.v = 0;
      s->env.phase = ENV_IDLE;
    }
  }
}

void fez_pulse(FezSynth *s, int n) {
  if (n >= 0 && n < NUM_PULSERS) s->vm.pending |= 1u << n; /* fez_tick reads and clears these bits */
}

void fez_trigger(FezSynth *s, int set) {
  s->trig |= (unsigned)set & 0xffffu; /* a set read from a register is signed: keep its 16 bits */
}

void fez_pad(FezSynth *s, int n) {
  if (n >= 0 && n < 4) fez_trigger(s, s->mem[REG_PADBLK0 + n]);
}

int fez_block_sources(const FezSynth *s, int b) {
  int who = 0;
  for (int i = 0; i < TRIG_SOURCE_COUNT; i++)
    if ((s->mem[TRIG_SOURCE_TABLE[i].addr] >> b) & 1) who |= 1 << i;
  return who;
}

void fez_tick(FezSynth *s, double dt_ms) {
  s->tick_count++;

  /* 1) which pulsers fire: ones TRIGged last tick (by a block, the Pulsers tab or OSC), plus any whose timer ran out */
  unsigned fire = s->vm.pending;
  s->vm.pending = 0;
  for (int i = 0; i < NUM_PULSERS; i++) {
    if (!s->pulsers[i].on) continue;
    s->pulsers[i].acc += dt_ms;
    double period =
        60000.0 / s->eff[REG_PRATE0 +
                         i]; /* read every tick (with its modulation), so a block writing PRATE changes the rhythm at once */
    /* The tiny allowance (a millionth of a ms) is for rounding. At 450 a minute the period is 133.333... ms, so every third
       pulse is due exactly on a tick, but the sums leave acc a hair short of it and the pulse would wait for the next tick. */
    if (s->pulsers[i].acc >= period - 1e-6) {
      s->pulsers[i].acc -= period;
      if (s->pulsers[i].acc > period) s->pulsers[i].acc = 0; /* we fell far behind: do not fire a burst */
      fire |= 1u << i;
    }
  }

  for (int i = 0; i < NUM_PULSERS; i++)
    if ((fire >> i) & 1) s->pulsers[i].last_fire = s->tick_count; /* for the screens' firing lights */

  /* 2) which blocks run: every block triggered since the last tick (by a device, a key, a pad, MIDI or RUN), plus the
     sets of the pulsers firing now. A block runs once per tick however many things triggered it. The pulsers also clock
     the sequencer, the Turing machine and the grains, through their own 4-bit masks of pulsers. */
  unsigned run = s->trig;
  s->trig = 0;
  for (int i = 0; i < NUM_PULSERS; i++)
    if ((fire >> i) & 1) run |= (unsigned)s->mem[REG_PBLK0 + i] & 0xffffu;
  if (s->mem[REG_SQPUL] & fire) fez_seq_clock(s);
  if (s->mem[REG_TMPUL] & fire) fez_tm_step(s);
  if (s->mem[REG_GRPUL] & fire) grain_trigger(s);
  for (int b = 0; b < NUM_BLOCKS; b++)
    if ((run >> b) & 1) {
      s->block_last_run[b] = s->tick_count;
      vm_run_block(&s->vm, b);
    }

  /* 3) let time pass, then refresh the effective parameters */
  advance(s, dt_ms);
  fez_compute_eff(s);
}
