/* The buffer device: one circular buffer of audio, one write head that records into it, and eight read voices.
   A voice is either a continuous tap (a delay line or a free-running loop) or a windowed "grain" (a short snippet
   played once or looped). */
#ifndef FEZ_BUF_H
#define FEZ_BUF_H

#include "rate.h"                                 /* FEZ_SAMPLE_RATE */
#include "filters.h"                              /* OnePole, for the DC blocker */
#define BUF_MAX_SECONDS 30                        /* the longest BUFMS */
#define BUF_SAMPLES (FEZ_SAMPLE_RATE * BUF_MAX_SECONDS + 16)
#define BUF_VOICES 8

/* Settings the control side hands over (a copy of registers, in friendly units). */
typedef struct {
  int mode;            /* 0 frozen, 1 running, 2 one-shot */
  double fb;           /* feedback from the voices back into the write head, 0..1 */
  double bin;          /* record level, 0..1 */
  double keep;         /* how much of the old tape under the head survives a write (BWKP), 0..1 */
  int ms;              /* buffer length in milliseconds */
  int bwlen;           /* one-shot length, 1..32767 (fraction of the buffer) */
  double win;          /* grain window: 0 rectangular .. 1 Hann */
  int pitch;           /* the voice's current pitch, 8.8 semitones (for voices that track it) */
  struct { int pos, rate, len, lvl, flags; } v[BUF_VOICES];   /* flags: 1 REL, 2 REV, 4 TRK, 8 LOOP */
} BufCfg;

typedef struct {
  int on, started;
  int kill;                                   /* grain: samples left of a fade-out before a retrigger restarts it; 0 = none */
  double pos, rem, tot, lvl_s, off_s, env;   /* pos is always inside the buffer, 0..len (see buf_set_cfg) */
  double inv_tot;                             /* 1 / tot, worked out once per grain: a multiply each sample, not a divide */
} BufVoice;

typedef struct {
  float *buf;                    /* BUF_SAMPLES of sound memory, owned by the caller of buf_init (see FezRings in fez.h) */
  int len;                       /* samples in use (BUFMS worth) */
  int wp;                        /* write position, 0..len-1 */
  int state;                     /* 0 frozen, 1 running, 2 recording a one-shot */
  int rec_left;
  BufCfg c;
  BufVoice vo[BUF_VOICES];
  double ratio[BUF_VOICES];      /* playback speed of each voice, from RATE (and PITCH if tracking); negative plays backwards */
  double tap_target[BUF_VOICES]; /* REL delay in samples, before the per-sample glide */
  double k_off, k_lvl, declick, duck, inv_duck;  /* smoothing coefficients; grain edge length in samples */
  double inv_declick;            /* 1 / declick */
  OnePole dc;                    /* the DC blocker on what the head writes (see buf_process) */
  unsigned asleep;               /* bit k set: voice k is silent and staying so, and buf_process skips it. buf_process sets
                                    it; a level above 0 (buf_set_cfg) or a trigger (buf_trig) clears it */
} BufEngine;

void buf_init(BufEngine *e, float *store);   /* store: BUF_SAMPLES floats; emptied here */
void buf_set_cfg(BufEngine *e, const BufCfg *c);
void buf_record(BufEngine *e);
void buf_set_mode(BufEngine *e);    /* the head does what BWMODE says now: run (1) or stay frozen (0, 2) */
void buf_trig(BufEngine *e, int mask);
void buf_stop(BufEngine *e, int mask);
void buf_clear(BufEngine *e);
/* One sample in, one sample out: x goes to the write head (scaled by BIN); the return value is the sum of the
   read voices. Call buf_set_cfg only between samples. */
double buf_process(BufEngine *e, double x);

#endif
