/* The register file: what happens when a block (or a UI, or MIDI) reads or writes an address.
   Most registers are plain stored numbers with a legal range. A few have side effects (GATE fires the
   envelope, SQCLK clocks the sequencer, CASTEP steps the automaton) and a few are read-only.
   The address map is core/reg_names.h; names and defaults come from the tables in tables.c. */
#include "fez.h"
#include <ctype.h>
#include <math.h>

int fez_clamp(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }

/* Halves round up (-0.5 gives 0, 2.5 gives 3). C's round() rounds halves away from zero (-0.5 gives -1), which would
   make a negative half land one step lower than a positive one. */
int fez_round(double x) { return (int)floor(x + 0.5); }

/* Division that rounds toward minus infinity. C's / truncates toward zero, which differs for negatives: -7 / 2 is -3 in C,
   but -4 here, so steps of a negative pitch line up with the positive ones. */
int fez_floor_div(int a, int b) { int q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }

/* Wrap any int into the signed 16-bit range: what a 16-bit register would hold after the same bit operations. */
int fez_i16(int x) { x &= 0xffff; return x >= 0x8000 ? x - 0x10000 : x; }

static int in(int a, int lo, int hi) { return a >= lo && a <= hi; }

/* Is this register a trigger source's set of blocks (PBLK0..3, CABLK, LZBLK, KBBLK, PADBLK0..3)? Those hold all 16 bits,
   one per block, so they are signed: block 15 is the sign bit. TRIG_SOURCE_TABLE is the one list of them. */
int fez_is_trigger_set(int addr) {
  for (int i = 0; i < TRIG_SOURCE_COUNT; i++) if (TRIG_SOURCE_TABLE[i].addr == addr) return 1;
  return 0;
}

/* ---------------------------------------------------------------- queues to the audio side */

void fez_push_buf_event(FezSynth *s, int type, int mask) {
  if (s->buf_q_count >= BUF_Q_SIZE) return;                  /* full: drop. The audio side drains every tick, so this is a bug guard */
  BufEvent *e = &s->buf_q[(s->buf_q_head + s->buf_q_count++) % BUF_Q_SIZE];
  e->type = type; e->mask = mask;
}

int fez_pop_buf_event(FezSynth *s, BufEvent *out) {
  if (s->buf_q_count == 0) return 0;
  *out = s->buf_q[s->buf_q_head];
  s->buf_q_head = (s->buf_q_head + 1) % BUF_Q_SIZE;
  s->buf_q_count--;
  return 1;
}

int fez_pop_gate_event(FezSynth *s, GateEvent *out) {
  if (s->gate_q_count == 0) return 0;
  *out = s->gate_q[s->gate_q_head];
  s->gate_q_head = (s->gate_q_head + 1) % GATE_Q_SIZE;
  s->gate_q_count--;
  return 1;
}

/* ---------------------------------------------------------------- reading */

int fez_read(FezSynth *s, int a, int b, unsigned *fault) {
  if (a < 0 || a >= NUM_REGS) { *fault |= FAULT_ADDR; return 0; }
  if (s->param_index[a] >= 0 && a != REG_GATE) return s->mem[a];       /* every parameter (GATE is special) */
  if (a == REG_GATE) return s->env.phase == ENV_IDLE ? 0 : 1;          /* GATE reads 1 while the envelope runs */
  if (fez_is_trigger_set(a)) return s->mem[a];                         /* the trigger sets, before the devices whose runs hold CABLK and LZBLK */
  if (in(a, REG_CARULE, REG_CABIT)) return fez_ca_read(s, a);
  if (in(a, REG_LZRATE, REG_LZSEED)) return fez_lz_read(s, a);
  if (a == REG_BWPOS) { double p = s->bw.pos < 0 ? 0 : s->bw.pos > 1 ? 1 : s->bw.pos; return fez_round(p * 32767); }   /* BWPOS */
  if (a == REG_BWSTAT) return s->bw.state;                               /* BWSTAT */
  if (in(a, REG_BWMODE, REG_BIN) && a != REG_BWTRIG) return s->mem[a];
  if (in(a, REG_GPOS0, REG_GFLG7)) return s->mem[a];
  if (a == REG_GWIN) return s->mem[a];
  if (in(a, REG_PRATE0, REG_PRATE3)) return s->mem[a];                               /* pulser rates */
  if (a == REG_SQPUL || a == REG_GRPUL || a == REG_TMPUL) return s->mem[a];        /* pulser masks */
  if (in(a, REG_KBMODE, REG_KBOCT) || a == REG_KBROOT || in(a, REG_STKTYPE, REG_STKSWELL)) return s->mem[a];   /* keyboard (mode, swell, type, colour, note, gate, octave) and stick */
  if (in(a, REG_QON, REG_QROOT) || a == REG_TMCHANCE || a == REG_TMLEN) return s->mem[a];                  /* quantiser, and the Turing machine's settings */
  if (a == REG_TMBITS) return (int16_t)(s->tm.bits & 0xffff);                        /* TMBITS reads signed, like CAROW */
  if (a == REG_TMOUT) return fez_tm_out(s);
  if (a == REG_SQSTEP) return fez_clamp(s->sq_cur, 0, 7);
  if (a == REG_SQOUT) return s->mem[REG_SQ0 + fez_clamp(s->sq_cur, 0, 7)];  /* SQOUT: the current step's value */
  if (in(a, REG_SQEN, REG_SQDRV) || in(a, REG_SQ0, REG_SQ7)) return s->mem[a];
  if (in(a, REG_CV0, REG_CV3) || in(a, REG_MP0, REG_MP15) || in(a, REG_SLT0, REG_SLT3) || in(a, REG_SLO0, REG_SLO3) || in(a, REG_S0, REG_S15) || in(a, REG_OSC0, REG_OSC15)) return s->mem[a];
  if (in(a, REG_P0, REG_P15)) return s->priv[b][a - REG_P0];                /* P0..P15 belong to the running block */
  if (a == REG_CTR) return s->vm.blocks[b].runs;                          /* the running block's own count (read only) */
  if (a == REG_LFO) return s->lfo_val;                                     /* the LFO and envelope as they stand, as the matrix reads them */
  if (a == REG_ENV) return fez_round(s->env.v * 32767);
  if (a == REG_AMP) return fez_amp_read(s);                               /* how loud the output is */
  if (a == REG_NOISE) return fez_noise_read(s);                           /* the raw white noise, a new value every tick */
  *fault |= FAULT_ADDR;
  return 0;
}

/* ---------------------------------------------------------------- the buffer device's registers */

/* Returns 1 if the address belongs to the buffer device (handled, even if only to flag an error). */
static int buf_write(FezSynth *s, int a, int v, unsigned *fault) {
  if (a == REG_BWMODE) {                                                                       /* BWMODE: the audio side follows every write */
    s->mem[a] = (int16_t)fez_clamp(v, 0, 2); s->bw.state = s->mem[a] == 1 ? 1 : 0; fez_push_buf_event(s, EV_MODE, 0); return 1;
  }
  if (a == REG_BWSRC) { s->mem[a] = (int16_t)fez_clamp(v, 0, 3); return 1; }                  /* BWSRC */
  if (a == REG_BWLEN) { s->mem[a] = (int16_t)fez_clamp(v, 1, 32767); return 1; }              /* BWLEN */
  if (a == REG_BWTRIG) {                                                                       /* BWTRIG: start a one-shot recording */
    if (v != 0) { s->bw.rec = 0; s->bw.state = 2; fez_push_buf_event(s, EV_REC, 0); }   /* from where the head is: bw.pos goes on */
    return 1;
  }
  if (a == REG_BUFMS) { s->mem[a] = (int16_t)fez_clamp(v, 50, 30000); return 1; }              /* BUFMS */
  if (a == REG_BWPOS || a == REG_BWSTAT) { *fault |= FAULT_ADDR; return 1; }                         /* read-only */
  if (a == REG_BIN) { s->mem[a] = (int16_t)fez_clamp(v, 0, 32767); return 1; }              /* BIN */
  if (in(a, REG_GPOS1, REG_GPOS7) || in(a, REG_GRATE1, REG_GRATE7) || in(a, REG_GLEN0, REG_GLEN7) || in(a, REG_GLVL1, REG_GLVL7)) { s->mem[a] = (int16_t)fez_clamp(v, 0, 32767); return 1; }
  if (in(a, REG_GFLG0, REG_GFLG7)) { s->mem[a] = (int16_t)fez_clamp(v, 0, 15); return 1; }          /* GFLG: four flag bits */
  if (a == REG_GTRIG) { if (v & 255) fez_push_buf_event(s, EV_TRIG, v & 255); return 1; }     /* GTRIG */
  if (a == REG_GSTOP) { if (v & 255) fez_push_buf_event(s, EV_STOP, v & 255); return 1; }     /* GSTOP */
  if (a == REG_GWIN) { s->mem[a] = (int16_t)fez_clamp(v, 0, 32767); return 1; }              /* GWIN */
  return 0;
}

/* ---------------------------------------------------------------- writing */

void fez_write(FezSynth *s, int a, int v, int b, unsigned *fault) {
  v = fez_clamp(v, -32768, 32767);
  if (a < 0 || a >= NUM_REGS) { *fault |= FAULT_ADDR; return; }
  s->wr_count[a]++; s->wr_last[a] = (int16_t)v;                    /* a note of every write, even to a register that cannot be read */
  if (fez_is_trigger_set(a)) { s->mem[a] = (int16_t)v; return; }   /* a set of blocks: all 16 bits (v is already -32768..32767) */
  if (in(a, REG_CARULE, REG_CABIT)) { fez_ca_write(s, a, v, fault); return; }
  if (in(a, REG_LZRATE, REG_LZSEED)) { fez_lz_write(s, a, v, fault); return; }
  if (buf_write(s, a, v, fault)) return;
  if (in(a, REG_PRATE0, REG_PRATE3)) { s->mem[a] = (int16_t)fez_clamp(v, PRATE_MIN, PRATE_MAX); return; }   /* pulses per minute: 10 is the slowest (use probability for rarer events) */
  if (a == REG_SQPUL || a == REG_GRPUL || a == REG_TMPUL) { s->mem[a] = (int16_t)fez_clamp(v, 0, 15); return; }   /* pulser masks: 4 bits, one per pulser */
  if (a == REG_KBNOTE || a == REG_KBGATE) { *fault |= FAULT_ADDR; return; }                         /* keyboard state: read only */
  if (a == REG_KBOCT) { s->mem[a] = (int16_t)fez_clamp(v, 0, 8); return; }                        /* KBOCT */
  if (a == REG_KBMODE) { s->mem[a] = (int16_t)fez_clamp(v, 0, 2); return; }                      /* play, swell or pitch only */
  if (a == REG_KBSWELL) { s->mem[a] = (int16_t)fez_clamp(v, 50, 4000); return; }                 /* milliseconds */
  if (a == REG_KBTYPE) { s->mem[a] = (int16_t)fez_clamp(v, 0, 1); return; }                      /* chromatic or colour */
  if (a == REG_KBCOL) { s->mem[a] = (int16_t)fez_clamp(v, 0, 15); return; }                      /* 16 colours */
  if (a == REG_KBROOT) { s->mem[a] = (int16_t)fez_clamp(v, 0, 32767); return; }                  /* a pitch, 8.8 */
  if (a == REG_STKTYPE || a == REG_STKMODE) { s->mem[a] = (int16_t)fez_clamp(v, 0, 1); return; }  /* the stick: scales or colours; play or swell */
  if (a == REG_STKSCALE) { s->mem[a] = (int16_t)fez_clamp(v, 0, 255); return; }                   /* a scale (0xGI, wraps) or one of 16 colours (wraps) */
  if (a == REG_STKSWELL) { s->mem[a] = (int16_t)fez_clamp(v, 50, 4000); return; }                 /* milliseconds */
  if (a == REG_STKROOT)  { s->mem[a] = (int16_t)fez_clamp(v, 0, 32767); return; }                 /* a pitch, 8.8 */
  if (a == REG_QON) { s->mem[a] = (int16_t)fez_clamp(v, 0, 1); return; }                     /* QON */
  if (a == REG_QSCALE) { s->mem[a] = (int16_t)fez_clamp(v, 0, 255); return; }                   /* QSCALE: 0xGI, group and scale (see fez.h) */
  if (a == REG_QROOT || a == REG_TMCHANCE) { s->mem[a] = (int16_t)fez_clamp(v, 0, 32767); return; }     /* QROOT, TMCHANCE */
  if (a == REG_TMLEN) { s->mem[a] = (int16_t)fez_clamp(v, 2, 16); return; }                    /* TMLEN */
  if (a == REG_TMSTEP) { if (v != 0) fez_tm_step(s); return; }                                  /* TMSTEP */
  if (a == REG_TMBITS) { s->tm.bits = v & 0xffff; return; }                                     /* TMBITS */
  if (a == REG_RUN) { if (v >= 0 && v < NUM_BLOCKS) fez_trigger(s, 1 << v); else *fault |= FAULT_ADDR; return; }   /* RUN: trigger one block */
  if (a == REG_SQSTEP) { s->sq_cur = fez_clamp(v, 0, 7); return; }
  if (a == REG_SQCLK) { if (v != 0) fez_seq_clock(s); return; }
  if (a == REG_SQEN) { s->mem[a] = (int16_t)fez_clamp(v, 0, 255); return; }
  if (a == REG_SQLEN) { s->mem[a] = (int16_t)fez_clamp(v, 1, 8); return; }
  if (a == REG_SQDRV) { s->mem[a] = (int16_t)fez_clamp(v, 0, 3); return; }
  if (in(a, REG_SQ0, REG_SQ7)) { s->mem[a] = (int16_t)fez_clamp(v, 0, 32767); return; }
  if (s->param_index[a] >= 0) {
    if (a == REG_LEVEL) return;                                         /* LEVEL is the master volume (master_level): CTRL and Vol +/- set it, never code */
    if (a == REG_GATE) { if (v != 0) fez_fire_gate(s); return; }       /* GATE */
    s->mem[a] = (int16_t)fez_clamp(v, 0, 32767);
    return;
  }
  if (in(a, REG_CV0, REG_CV3) || in(a, REG_S0, REG_S15)) { s->mem[a] = (int16_t)v; return; }           /* CV0..CV3 and scratch hold signed values */
  if (in(a, REG_OSC0, REG_OSC15)) {                                 /* OSC output: keep the value and queue it to be sent */
    s->mem[a] = (int16_t)v;
    /* ponytail: a full queue drops the new message. The host empties it every frame (16 ms); a bigger OSC_QUEUE if that is not enough */
    if (s->osc_out.count < OSC_QUEUE) {
      int at = (s->osc_out.head + s->osc_out.count++) % OSC_QUEUE;   /* the first free place after the newest, wrapping round */
      s->osc_out.q[at].n = (uint8_t)(a - REG_OSC0); s->osc_out.q[at].value = (int16_t)v;
    }
    return;
  }
  if (in(a, REG_SLT0, REG_SLT3)) { s->mem[a] = (int16_t)fez_clamp(v, 0, 32767); return; }         /* SLT0..SLT3 */
  if (in(a, REG_P0, REG_P15)) { s->priv[b][a - REG_P0] = (int16_t)v; return; }
  *fault |= FAULT_ADDR;                                           /* read-only registers and unmapped addresses */
}

/* ---------------------------------------------------------------- modulation matrix routing (the ROUTE word) */

void fez_set_route(FezSynth *s, int sr, int d, int w, unsigned *fault) {
  /* Translate a source register address into the matrix's own source number: its row in SRC_TABLE (0 if it is not a source). */
  int src = 0;
  for (int i = 1; i < SRC_COUNT; i++) if (SRC_TABLE[i].addr == sr) src = i;
  if (!src || d < 0 || d >= NUM_REGS || s->param_index[d] < 0 || d == REG_GATE) { *fault |= FAULT_ADDR; return; }
  for (int i = 0; i < s->nroutes; i++)
    if (s->routes[i].src == src && s->routes[i].dst == d) { s->routes[i].w = w; return; }   /* same pair: update the weight */
  if (s->nroutes < MAX_ROUTES) { s->routes[s->nroutes].src = src; s->routes[s->nroutes].dst = d; s->routes[s->nroutes].w = w; s->nroutes++; }
  else *fault |= FAULT_ADDR;                                      /* matrix full */
}

void fez_remove_route(FezSynth *s, int i) {
  if (i < 0 || i >= s->nroutes) return;
  for (int k = i; k < s->nroutes - 1; k++) s->routes[k] = s->routes[k + 1];   /* close the gap, keeping the order */
  s->nroutes--;
}

/* A matrix source by name (any case), as SRC_TABLE spells it. Returns its number (its row), or -1. Patch files and the
   example patches hold names, never numbers, so adding or moving a source cannot change what a saved route means. */
int fez_source_index(const char *name) {
  for (int i = 1; i < SRC_COUNT; i++) {
    const char *n = SRC_TABLE[i].name, *w = name;
    while (*n && *w && toupper((unsigned char)*n) == toupper((unsigned char)*w)) { n++; w++; }
    if (!*n && !*w) return i;
  }
  return -1;
}

/* ---------------------------------------------------------------- public register access (UI, MIDI, tests) */

int fez_reg_read(FezSynth *s, int addr) { unsigned ignore = 0; return fez_read(s, addr, 0, &ignore); }
/* Pots are signed, -32767..32767: a stick rests at 0 and pushes either way, so a route from it swings a register around
   where the patch set it and returns there when the stick springs back. A knob (MIDI) uses only 0..32767. */
void fez_set_pot(FezSynth *s, int pot, int value) {
  s->mem[REG_MP0 + fez_clamp(pot, 0, 15)] = (int16_t)fez_clamp(value, -32767, 32767);
}

int fez_osc_pop(FezSynth *s, int *n, int *value) {
  if (!s->osc_out.count) return 0;
  *n = s->osc_out.q[s->osc_out.head].n; *value = s->osc_out.q[s->osc_out.head].value;
  s->osc_out.head = (s->osc_out.head + 1) % OSC_QUEUE; s->osc_out.count--;
  return 1;
}

void fez_reg_write(FezSynth *s, int addr, int value) { unsigned ignore = 0; fez_write(s, addr, value, 0, &ignore); }
