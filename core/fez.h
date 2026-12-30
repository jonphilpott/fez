/* FEZ core: the one public header. The caller owns a FezSynth (no malloc, no globals, no OS calls inside the core),
   so the same code runs in a desktop app, on a Raspberry Pi, or on a microcontroller.

   The core has two halves that talk through small queues:
     control side  registers, the VM, pulsers, the modulation matrix, the devices (cellular automaton, Lorenz
                   attractor, sequencer). It runs in "ticks" of a few milliseconds.
     audio side    the voice, effects and buffer device. It runs sample by sample (audio.c, buf.c).
   Everything is deterministic: given the same patch, random seed and sequence of calls, a run repeats exactly.
   (A change that alters a run for the same inputs is a change in behaviour: look at it twice.) */
#ifndef FEZ_H
#define FEZ_H

#include <stdint.h>
#include "tables.h"
#include "reg_names.h" /* REG_DLYTIME etc: one constant per register name */
#include "vm.h"
#include "audio.h"

#define OSC_QUEUE   256 /* OSC output messages that can wait to be sent */
#define NUM_REGS    640 /* the register file: addresses 0..639 */
#define NUM_PULSERS 4
#define FEZ_RING    16 /* recent rows each device keeps for its picture (see ca.hist, tm.hist) */
#define NUM_SLEW    4  /* slew generators: CV0..CV3 smoothed into SLO0..SLO3 */
#define MAX_ROUTES  16 /* modulation matrix size */
#define BUF_Q_SIZE  64 /* events waiting for the audio side; extra events are dropped */
#define GATE_Q_SIZE 32
#define NUM_SOURCES 37 /* matrix sources, 0 (none) to 36 (SWELL); test_core checks it against SRC_TABLE */
#define KB_MAX_HELD 16 /* keys the keyboard device tracks at once */

/* Events the control side hands to the audio side. */
enum { EV_CLEAR, EV_TRIG, EV_STOP, EV_REC, EV_MODE }; /* EV_MODE: the head takes up BWMODE again (see buf_set_mode) */
typedef struct {
  int type;
  int mask;
} BufEvent; /* mask: bit n is grain voice n */
typedef struct {
  double atk, rel, v0;
  int mod; /* 1: the mod voice's gate (MDGATE), 0: the main voice's (GATE) */
} GateEvent; /* a gate fired: times in seconds, and the level the envelope started from (main voice only) */

enum { ENV_IDLE, ENV_ATT, ENV_REL };

/* The two big rings of sound memory, 8 MB together: the tape delay's (12 s) and the buffer device's (30 s). They are kept
   apart from the rest of the synth (about 90 KB) so that a small machine can put them in its big, slow memory and the rest
   in its small, fast memory. The Daisy does (h7/Makefile sets FEZ_EXTERNAL_RINGS): its hot state in the chip's own RAM was
   about 6 points of CPU faster than all of it in the external SDRAM.
   Everywhere else the rings are simply the last field of FezSynth, so each synth has its own and nothing else changes. */
typedef struct {
  float dly[DLY_SAMPLES];
  float buf[BUF_SAMPLES];
} FezRings;
#ifdef FEZ_EXTERNAL_RINGS
extern FezRings fez_rings; /* defined by the host program, in its big memory. One synth per program. */
#endif

typedef struct FezSynth {
  /* ---- registers ---- */
  int16_t mem[NUM_REGS];        /* every public register lives here, one cell per address */
  int16_t priv[NUM_BLOCKS][16]; /* P0..P15: private to each block */
  uint16_t wr_count
      [NUM_REGS]; /* writes seen per address (wraps); lets the SCOPE log show write-only registers, which cannot be read back */
  int16_t wr_last[NUM_REGS];    /* the value of the latest write to each address */
  int8_t param_index[NUM_REGS]; /* address -> row of PARAM_TABLE, or -1 if the register is not a parameter */
  int eff[NUM_REGS];            /* effective value of each parameter: register + modulation matrix. Voice reads these. */
  int master_level; /* the master volume: LEVEL reads this, not the register, so blocks cannot set it (CTRL and Vol +/- do) */

  /* ---- the VM and its random numbers ---- */
  Vm vm;
  uint32_t rng; /* xorshift32 state, never 0 */

  /* ---- clock ---- */
  struct {
    int on;
    double acc;
    unsigned long last_fire;
  } pulsers
      [NUM_PULSERS]; /* (the rate is the register PRATE0+i) acc: ms since last pulse; last_fire: tick_count when it last fired, 0 if never */
  /* Every block has one trigger. Anything can trigger a block during a tick: a pulser, the automaton, the Lorenz
     attractor, a key press, a pad, a MIDI CC, a write to RUN. On the next tick each triggered block runs once, however
     many things triggered it. Each source keeps its own set of blocks in a register (PBLK0..3, CABLK, LZBLK, KBBLK,
     PADBLK0..3): bit n of that register is block n. */
  unsigned trig; /* bit n: block n is triggered and runs on the next tick (fez_trigger sets these) */
  unsigned long block_last_run
      [NUM_BLOCKS]; /* tick_count when each block last ran from a trigger, 0 if never: for the screens' lights */
  unsigned long tick_count;

  /* ---- OSC output ---- */
  /* Writes to OSC0..OSC15 waiting to be sent. The core makes no OS calls (and blocks run on the audio thread), so a write
     only joins this queue; the host takes messages out with fez_osc_pop. A ring: `head` is the oldest, `count` how many. */
  struct {
    struct {
      uint8_t n;
      int16_t value;
    } q[OSC_QUEUE];
    int head, count;
  } osc_out;

  /* ---- modulation matrix ---- */
  RouteDef routes[MAX_ROUTES];
  int nroutes;

  /* ---- slow modulators ---- */
  double slew[NUM_SLEW]; /* CV0..CV3 smoothed by their slew time (the SLO registers hold the rounded value) */
  double glide;          /* PITCH on its way to a new note: what the matrix adds to and the voice plays (see GLIDE) */
  double lfo_phase;      /* cycles, 0..1 */
  int lfo_val;           /* -32767..32767 */
  struct {
    double v;
    int phase;
    double atk, rel;
  } env; /* control-rate envelope: a modulation source only */

  /* ---- devices ---- */
  struct {
    int rule, row, tap;
    unsigned gen;
    int hist[FEZ_RING];
  } ca; /* cellular automaton: 16 cells in a ring. gen counts generations run; hist keeps the last FEZ_RING rows (generation g is hist[g % FEZ_RING]), so a screen can draw every step, even several within one frame, or a step that changed nothing */
  struct {
    double x, y, z;
    int rho;
  } lz; /* (its speed is the register LZRATE, a matrix destination) */ /* Lorenz attractor */
  int sq_cur, sq_count;                                                /* step sequencer position, number of clocks so far */
  struct {
    int bits;
    unsigned steps;
    int hist[FEZ_RING];
  } tm; /* Turing machine: the 16-bit ring (only the low TMLEN bits are used). steps and hist: the same record as ca.gen and ca.hist */
  int kb_held[KB_MAX_HELD], kb_n; /* keyboard device: MIDI notes held, oldest first; the newest one sounds */
  int gate_hold;                  /* 1 while a keyboard key is down: the envelope (control and audio) stays open */
  int fx_clear; /* set by a patch load: the audio side empties the delay, spring and compressor at its next tick */
  struct {
    double rec; /* a one-shot recording: how much of the tape it has covered, 0..1 */
    int state;  /* BWSTAT: 0 frozen, 1 running, 2 a one-shot */
  } bw;         /* write head of the buffer device, as the registers see it (BWPOS reads the head itself, audio.buf.wp) */
  int grn_next; /* next grain voice for a pulser aimed at GRN (round robin) */

  /* ---- queues to the audio side (ring buffers) ---- */
  BufEvent buf_q[BUF_Q_SIZE];
  int buf_q_head, buf_q_count;
  GateEvent gate_q[GATE_Q_SIZE];
  int gate_q_head, gate_q_count;

  /* ---- audio side ---- */
  Audio audio;
#ifndef FEZ_EXTERNAL_RINGS
  FezRings rings; /* the delay's and the buffer's sound memory (see FezRings above) */
#endif
} FezSynth;

/* ---- lifecycle ---- */
void fez_init(FezSynth *s, uint32_t seed); /* zero everything, set the random seed, load patch 0 */
void fez_default_registers(
    int16_t mem[NUM_REGS]);                  /* the register values every patch starts from (mem must be zeroed first) */
void fez_clear_buffer(FezSynth *s);          /* empty the buffer device's recording (queues the event for the audio side) */
void fez_load_blank(FezSynth *s);            /* an empty patch: defaults, no code, pulsers off */
void fez_load_patch(FezSynth *s, int index); /* replace the whole machine state with an example patch */

/* ---- registers: what a UI, MIDI input or test uses. Bad addresses read as 0 and writes are ignored. ---- */
int fez_reg_read(FezSynth *s, int addr);
void fez_reg_write(FezSynth *s, int addr, int value);
/* Set modulation pot n (0..15) to value (0..32767). The pots are read only to code, so this is how a knob or a MIDI controller
   moves one: the host calls it, the matrix reads it (sources MP0..MP15). Out-of-range arguments are clamped. */
void fez_set_pot(FezSynth *s, int pot, int value);
/* Take the oldest waiting OSC output message: which register (0..15 for OSC0..OSC15) and the value written. Returns 0 if
   none waits. */
int fez_osc_pop(FezSynth *s, int *n, int *value);
/* Fire pulser n (0..3) on the next tick, as the word TRIG does: the blocks in its set (PBLKn) run then, and the sequencer,
   grains or Turing machine step if its bit is in SQPUL, GRPUL or TMPUL. The Pulsers tab and an OSC message use this.
   Any other n is ignored. */
void fez_pulse(FezSynth *s, int n);
/* Trigger a set of blocks (bit n = block n; only the low 16 bits count): each runs once on the next tick. A MIDI CC, the
   devices and a write to RUN use this. */
void fez_trigger(FezSynth *s, int set);
/* Press pad n (0..3): trigger the blocks in its set, PADBLKn. The KEYS tab's K L ; ', the handheld's A B X Y on STICKS,
   the tablet's pads and the slide switch use this. Any other n is ignored. */
void fez_pad(FezSynth *s, int n);
/* The trigger sources whose sets hold block b, as bits in TRIG_SOURCE_TABLE order (bit 0 = the first row). 0: nothing
   triggers it (it runs only when code writes RUN, or from the editor). */
int fez_block_sources(const FezSynth *s, int b);
/* Wire a matrix source to a parameter with a weight (-32768..32767), as the word ROUTE does: src is the source's register
   (REG_LZX, REG_MP0 ...), dst the parameter's. A pair already wired just changes its weight. If src is not a source, dst
   is not a parameter (or is GATE), or all MAX_ROUTES are in use, nothing changes and FAULT_ADDR is set in *fault. */
void fez_set_route(FezSynth *s, int src, int dst, int w, unsigned *fault);
/* Take route i (0..nroutes - 1) out of the modulation matrix, as deleting a line in the MATRIX tab does: the routes after it
   move up one, so their order is kept. Any other i is ignored. */
void fez_remove_route(FezSynth *s, int i);

/* ---- time ---- */
void fez_tick(FezSynth *s, double dt_ms); /* advance the control side by dt_ms milliseconds */

/* ---- sound ----
   fez_render_stereo writes `frames` left/right pairs (-1..1) at FEZ_SAMPLE_RATE (48 kHz); fez_render writes the mono mix of the same. Runs the control side itself, one tick every
   5 ms of audio, so the app only has to call this from its audio callback. Registers may be written between calls
   (from the same thread, or with the audio device locked). */
void fez_render(FezSynth *s, float *out, int frames);        /* mono: (left + right) / 2, `frames` floats */
void fez_render_stereo(FezSynth *s, float *out, int frames); /* interleaved left, right: 2 * `frames` floats */

/* ---- queues the audio side drains ---- */
int fez_pop_buf_event(FezSynth *s, BufEvent *out); /* 1 if an event was returned */
int fez_pop_gate_event(FezSynth *s, GateEvent *out);

/* ---- internals shared between core files (not for apps) ---- */
int fez_read(FezSynth *s, int addr, int block, unsigned *fault);
void fez_write(FezSynth *s, int addr, int value, int block, unsigned *fault);
const RegLimits *
fez_reg_limits(int addr);               /* the register's row of REG_LIMITS (what it may hold), or NULL if there is none */
int fez_reg_clamp(int addr, int v);     /* v held to the register's own limits */
const char *fez_reg_name(int addr);     /* the register's name, or NULL if it has none */
int fez_source_index(const char *name); /* a matrix source's number from its name (any case), or -1 */
int fez_modulated_now(const FezSynth *s, int addr); /* one register plus its routes, worked out now (eff is a tick old) */
void fez_compute_eff(FezSynth *s);
void fez_settle(FezSynth *s); /* after a patch load: the pitch starts on PITCH, with no glide to it, then fez_compute_eff */
int fez_matrix_source(const FezSynth *s, int src); /* a matrix source's current value, -32768..32767 */
void fez_fire_gate(FezSynth *s);
void fez_fire_mod_gate(FezSynth *s);

/* ---- the keyboard device (also where MIDI will land) ---- Notes are MIDI numbers 0..127. */
void fez_note_on(
    FezSynth *s,
    int note); /* PITCH and KBNOTE take the note, the envelope fires and is held open, the blocks in KBBLK are triggered */
void fez_note_off(FezSynth *s,
                  int note); /* the newest key up returns to the key before it; the last key up lets the envelope fall */
void fez_all_notes_off(FezSynth *s); /* every key up (window lost focus, patch loaded) */
int fez_ca_read(const FezSynth *s, int addr);
void fez_ca_write(FezSynth *s, int addr, int v, unsigned *fault);
int fez_lz_read(const FezSynth *s, int addr);
void fez_lz_write(FezSynth *s, int addr, int v, unsigned *fault);
void fez_lz_advance(FezSynth *s, double dt_ms);
void fez_seq_clock(FezSynth *s);
void fez_tm_step(FezSynth *s);
int fez_amp_read(const FezSynth *s);   /* how loud the output is, before the master level, 0..32767 */
int fez_noise_read(const FezSynth *s); /* the white noise generator's latest sample, -32768..32767 */
int fez_tm_out(const FezSynth *s);     /* the Turing machine's output, 0..32767 */
/* A scale number is 0xGI: G picks a group (0 the major scale's modes, 1 the rest), I a scale in it. Any number works:
   past the end of a group or of the groups it wraps round (see scale_of in devices.c). */
int fez_scale_mask(int scale); /* 12 bits: bit k set = k semitones above the root is in the scale */
const char *fez_scale_name(int scale);
int fez_scale_degree(int scale, int k); /* degree k (any integer) of the scale, 8.8 pitch above the root */
int fez_scale_step(int scale, int dir); /* the next (+1) or previous (-1) scale, skipping numbers that wrap */
int fez_colour_mask(int col);           /* the colour as 12 bits like fez_scale_mask, each note rounded to a semitone */
int fez_colour_degree(int col, int k);  /* degree k (any integer) of the colour (0..15), 8.8 pitch above the root */
int fez_quantise(int pitch, int scale, int root); /* snap a pitch (8.8 semitones) to a scale over a root */
void fez_push_buf_event(FezSynth *s, int type, int mask);
int fez_clamp(int x, int lo, int hi);
int fez_round(double x);          /* round half up (C round() differs for -0.5) */
int fez_floor_div(int a, int b);  /* a / b rounded toward minus infinity (C's / rounds toward zero) */
int fez_is_trigger_set(int addr); /* 1 for a trigger source's set of blocks (PBLK0, CABLK, ...: TRIG_SOURCE_TABLE) */
int fez_i16(int x);               /* wrap into -32768..32767, as a 16-bit register would */

#endif
