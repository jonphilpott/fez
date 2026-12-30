/* The register file: what happens when a block (or a UI, or MIDI) reads or writes an address.
   Most registers are plain stored numbers with a legal range. A few have side effects (GATE fires the
   envelope, SQCLK clocks the sequencer, CASTEP steps the automaton) and a few are read-only.
   The address map is core/reg_names.h; names, defaults and limits come from the tables in tables.c. */
#include "fez.h"
#include <ctype.h>
#include <math.h>
#include <stddef.h>

int fez_clamp(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }

/* Halves round up (-0.5 gives 0, 2.5 gives 3). C's round() rounds halves away from zero (-0.5 gives -1), which would
   make a negative half land one step lower than a positive one. */
int fez_round(double x) { return (int)floor(x + 0.5); }

/* Division that rounds toward minus infinity. C's / truncates toward zero, which differs for negatives: -7 / 2 is -3 in C,
   but -4 here, so steps of a negative pitch line up with the positive ones. */
int fez_floor_div(int a, int b) {
  int q = a / b;
  return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

/* Wrap any int into the signed 16-bit range: what a 16-bit register would hold after the same bit operations. */
int fez_i16(int x) {
  x &= 0xffff;
  return x >= 0x8000 ? x - 0x10000 : x;
}

static int in(int a, int lo, int hi) { return a >= lo && a <= hi; }

/* Is this register a trigger source's set of blocks (PBLK0..3, CABLK, LZBLK, KBBLK, PADBLK0..3)? Those hold all 16 bits,
   one per block, so they are signed: block 15 is the sign bit. TRIG_SOURCE_TABLE is the one list of them. */
int fez_is_trigger_set(int addr) {
  for (int i = 0; i < TRIG_SOURCE_COUNT; i++)
    if (TRIG_SOURCE_TABLE[i].addr == addr) return 1;
  return 0;
}

/* ---------------------------------------------------------------- queues to the audio side */

void fez_push_buf_event(FezSynth *s, int type, int mask) {
  if (s->buf_q_count >= BUF_Q_SIZE) return; /* full: drop. The audio side drains every tick, so this is a bug guard */
  BufEvent *e = &s->buf_q[(s->buf_q_head + s->buf_q_count++) % BUF_Q_SIZE];
  e->type = type;
  e->mask = mask;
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

/* ---------------------------------------------------------------- what a register is called and may hold */

const RegLimits *fez_reg_limits(int addr) {
  for (int i = 0; i < REG_LIMITS_COUNT && REG_LIMITS[i].first <= addr; i++) /* (the rows are in address order) */
    if (addr <= REG_LIMITS[i].last) return &REG_LIMITS[i];
  return NULL;
}

int fez_reg_clamp(int addr, int v) {
  const RegLimits *r = fez_reg_limits(addr);
  return r ? fez_clamp(v, r->lo, r->hi) : v;
}

const char *fez_reg_name(int addr) {
  for (int i = 0; i < NAME_COUNT; i++)
    if (NAME_TABLE[i].addr == addr) return NAME_TABLE[i].name;
  return NULL;
}

/* ---------------------------------------------------------------- reading */

int fez_read(FezSynth *s, int a, int b, unsigned *fault) {
  if (a < 0 || a >= NUM_REGS) {
    *fault |= FAULT_ADDR;
    return 0;
  }
  /* 1) every parameter is a plain number. (GATE is a parameter too, but reads 1 while the envelope runs.) */
  if (a == REG_GATE) return s->env.phase == ENV_IDLE ? 0 : 1;
  if (s->param_index[a] >= 0) return s->mem[a];
  /* 2) the registers that are worked out, or kept somewhere else */
  if (in(a, REG_P0, REG_P15)) return s->priv[b][a - REG_P0]; /* P0..P15 belong to the running block */
  switch (a) {
  case REG_LFO: return s->lfo_val; /* the LFO and envelope as they stand, as the matrix reads them */
  case REG_ENV: return fez_round(s->env.v * 32767);
  case REG_NOISE: return fez_noise_read(s);  /* the raw white noise, a new value every tick */
  case REG_AMP: return fez_amp_read(s);      /* how loud the output is */
  case REG_CTR: return s->vm.blocks[b].runs; /* the running block's own count */
  case REG_CARULE:
  case REG_CAROW:
  case REG_CASTEP:
  case REG_CACOUNT:
  case REG_CADENS:
  case REG_CATAP:
  case REG_CABIT: return fez_ca_read(s, a);
  case REG_LZRHO:
  case REG_LZX:
  case REG_LZY:
  case REG_LZZ:
  case REG_LZSEED: return fez_lz_read(s, a);
  case REG_SQSTEP: return fez_clamp(s->sq_cur, 0, 7);
  case REG_SQOUT: return s->mem[REG_SQ0 + fez_clamp(s->sq_cur, 0, 7)]; /* the current step's value */
  case REG_BWPOS: { /* where the write head really is, as a fraction of the tape */
    const BufEngine *e = &s->audio.buf;
    return e->len > 0 ? fez_round((double)e->wp / e->len * 32767) : 0;
  }
  case REG_BWSTAT: return s->bw.state;
  case REG_TMBITS: return fez_i16(s->tm.bits); /* signed, like CAROW */
  case REG_TMOUT: return fez_tm_out(s);
  default: break;
  }
  /* 3) the rest are plain numbers, unless they do not exist or can only be written */
  const RegLimits *r = fez_reg_limits(a);
  if (!r || (r->flags & REG_WO)) {
    *fault |= FAULT_ADDR;
    return 0;
  }
  return s->mem[a];
}

/* ---------------------------------------------------------------- writing */

/* A write to OSC0..OSC15: keep the value and queue it to be sent. */
static void osc_write(FezSynth *s, int a, int v) {
  s->mem[a] = (int16_t)v;
  /* ponytail: a full queue drops the new message. The host empties it every frame (16 ms); a bigger OSC_QUEUE if that is not enough */
  if (s->osc_out.count >= OSC_QUEUE) return;
  int at = (s->osc_out.head + s->osc_out.count++) % OSC_QUEUE; /* the first free place after the newest, wrapping round */
  s->osc_out.q[at].n = (uint8_t)(a - REG_OSC0);
  s->osc_out.q[at].value = (int16_t)v;
}

void fez_write(FezSynth *s, int a, int v, int b, unsigned *fault) {
  v = fez_clamp(v, -32768, 32767);
  if (a < 0 || a >= NUM_REGS) {
    *fault |= FAULT_ADDR;
    return;
  }
  /* 1) a note of every write, even to a register that cannot be read (the SCOPE tab shows them) */
  s->wr_count[a]++;
  s->wr_last[a] = (int16_t)v;
  /* 2) may it be written, and what may it hold? */
  if (a == REG_LEVEL)
    return; /* the master volume (master_level): CTRL and Vol +/- set it. Code's write is ignored, not a fault */
  const RegLimits *r = fez_reg_limits(a);
  if (!r || (r->flags & REG_RO)) {
    *fault |= FAULT_ADDR;
    return;
  }
  v = fez_clamp(v, r->lo, r->hi);
  /* 3) the registers that do something, or are kept somewhere else; every other is a plain number */
  if (in(a, REG_P0, REG_P15)) {
    s->priv[b][a - REG_P0] = (int16_t)v;
    return;
  }
  if (in(a, REG_OSC0, REG_OSC15)) {
    osc_write(s, a, v);
    return;
  }
  switch (a) {
  case REG_GATE:
    if (v != 0) fez_fire_gate(s);
    break;
  case REG_MDGATE:
    if (v != 0) fez_fire_mod_gate(s);
    break;
  case REG_CARULE:
  case REG_CAROW:
  case REG_CASTEP:
  case REG_CATAP: fez_ca_write(s, a, v, fault); break;
  case REG_LZRHO:
  case REG_LZSEED: fez_lz_write(s, a, v, fault); break;
  case REG_SQSTEP: s->sq_cur = v; break;
  case REG_SQCLK:
    if (v != 0) fez_seq_clock(s);
    break;
  case REG_BWMODE: /* the audio side follows every write, even of the value it already had */
    s->mem[a] = (int16_t)v;
    s->bw.state = v == 1 ? 1 : 0;
    fez_push_buf_event(s, EV_MODE, 0);
    break;
  case REG_BWTRIG: /* start a one-shot recording, from where the head is */
    if (v == 0) break;
    s->bw.rec = 0;
    s->bw.state = 2;
    fez_push_buf_event(s, EV_REC, 0);
    break;
  case REG_GTRIG:
    if (v & 255) fez_push_buf_event(s, EV_TRIG, v & 255);
    break;
  case REG_GSTOP:
    if (v & 255) fez_push_buf_event(s, EV_STOP, v & 255);
    break;
  case REG_RUN: /* trigger one block */
    if (v >= 0 && v < NUM_BLOCKS) fez_trigger(s, 1 << v);
    else *fault |= FAULT_ADDR;
    break;
  case REG_TMSTEP:
    if (v != 0) fez_tm_step(s);
    break;
  case REG_TMBITS: s->tm.bits = v & 0xffff; break;
  default: s->mem[a] = (int16_t)v; break;
  }
}

/* ---------------------------------------------------------------- modulation matrix routing (the ROUTE word) */

void fez_set_route(FezSynth *s, int sr, int d, int w, unsigned *fault) {
  /* Translate a source register address into the matrix's own source number: its row in SRC_TABLE (0 if it is not a source). */
  int src = 0;
  for (int i = 1; i < SRC_COUNT; i++)
    if (SRC_TABLE[i].addr == sr) src = i;
  if (!src || d < 0 || d >= NUM_REGS || s->param_index[d] < 0 || d == REG_GATE) {
    *fault |= FAULT_ADDR;
    return;
  }
  for (int i = 0; i < s->nroutes; i++)
    if (s->routes[i].src == src && s->routes[i].dst == d) {
      s->routes[i].w = w;
      return;
    } /* same pair: update the weight */
  if (s->nroutes < MAX_ROUTES) {
    s->routes[s->nroutes].src = src;
    s->routes[s->nroutes].dst = d;
    s->routes[s->nroutes].w = w;
    s->nroutes++;
  } else *fault |= FAULT_ADDR; /* matrix full */
}

void fez_remove_route(FezSynth *s, int i) {
  if (i < 0 || i >= s->nroutes) return;
  for (int k = i; k < s->nroutes - 1; k++) s->routes[k] = s->routes[k + 1]; /* close the gap, keeping the order */
  s->nroutes--;
}

/* A matrix source by name (any case), as SRC_TABLE spells it. Returns its number (its row), or -1. Patch files and the
   example patches hold names, never numbers, so adding or moving a source cannot change what a saved route means. */
int fez_source_index(const char *name) {
  for (int i = 1; i < SRC_COUNT; i++) {
    const char *n = SRC_TABLE[i].name, *w = name;
    while (*n && *w && toupper((unsigned char)*n) == toupper((unsigned char)*w)) {
      n++;
      w++;
    }
    if (!*n && !*w) return i;
  }
  return -1;
}

/* ---------------------------------------------------------------- public register access (UI, MIDI, tests) */

int fez_reg_read(FezSynth *s, int addr) {
  unsigned ignore = 0;
  return fez_read(s, addr, 0, &ignore);
}
/* Pots are signed, -32767..32767: a stick rests at 0 and pushes either way, so a route from it swings a register around
   where the patch set it and returns there when the stick springs back. A knob (MIDI) uses only 0..32767. */
void fez_set_pot(FezSynth *s, int pot, int value) {
  s->mem[REG_MP0 + fez_clamp(pot, 0, 15)] = (int16_t)fez_clamp(value, -32767, 32767);
}

int fez_osc_pop(FezSynth *s, int *n, int *value) {
  if (!s->osc_out.count) return 0;
  *n = s->osc_out.q[s->osc_out.head].n;
  *value = s->osc_out.q[s->osc_out.head].value;
  s->osc_out.head = (s->osc_out.head + 1) % OSC_QUEUE;
  s->osc_out.count--;
  return 1;
}

void fez_reg_write(FezSynth *s, int addr, int value) {
  unsigned ignore = 0;
  fez_write(s, addr, value, 0, &ignore);
}
