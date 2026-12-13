/* State of the audio side: the voice, the effects and the buffer device. Only audio.c touches these fields; they
   live in a struct (rather than static variables) so the whole synth is one block of memory the caller owns. */
#ifndef FEZ_AUDIO_H
#define FEZ_AUDIO_H

#include <stdint.h>
#include "buf.h"
#include "filters.h"

#define CHUNK        16                 /* samples per control update of the audio parameters (0.33 ms) */
#define TICK_CHUNKS  15                 /* chunks per control tick: 15 x 16 = 240 samples = 5 ms */
#define PARAM_MAX    80                 /* room for every parameter register (67 on 27 Nov 2026) */
#define DLY_SAMPLES  (FEZ_SAMPLE_RATE * 12 + 8)      /* longest delay time is 12 s (2.3 MB as floats) */
#define WOB_CHUNKS   (DLY_SAMPLES / CHUNK + 4)     /* the tape's speed-error history: one entry a chunk, as long as the longest delay */
#define SPR_SAMPLES  2048               /* each spring tank's loop is 34 or 41 ms (1632 and 1968 samples) */
#define SPR_ALLPASS  7
#define SPR_TANKS    2                  /* the spring is a stereo pair: tank 0 feeds the left ear, tank 1 the right */
#define SPR_DIFF     3                  /* diffusers in each tank's loop (SPRTONE) */
#define SPR_DIFF_MAX 1024               /* samples in each diffuser's ring; the longest diffuser is 563 */
/* Fezverb (SPRTYPE 1), the other kind of "spring". Every ring is a power of two long, so one counter, masked, indexes them all. */
#define VRB_COMBS    4                  /* parallel combs per ear */
#define VRB_RING     8192               /* samples in each comb's ring, the pre-delay's and the feedback's (170 ms; the longest use is 121 ms) */
#define VRB_AP_RING  1024               /* samples in each allpass's ring (the longest allpass is 648) */

/* A gain that moves linearly from where it is to a new target over one chunk, so a parameter change never
   makes a step (a step in gain is a click). */
typedef struct { double cur, step; } Ramp;

typedef struct {
  /* ---- parameters: each register value smoothed over time (a one-pole, time constant from PARAM_TABLE) ---- */
  double sm[PARAM_MAX];
  double k_sm[PARAM_MAX];               /* per-chunk smoothing coefficient for each parameter */
  int primed;                           /* the smoothers have been set to their first values */
  int chunk_pos, chunks_to_tick;        /* position in the current chunk; chunks until the next control tick */

  /* ---- oscillators ---- */
  double ph_cx, ph_md;                  /* phases, 0..1: the complex oscillator, the mod oscillator */
  uint32_t nz_state;                    /* white-noise generator (separate from the synth's, which must stay deterministic) */
  double f_cx, f_md, fm_depth;          /* frequencies in Hz (PITCH, MDPITCH), FM depth in Hz (per chunk) */
  int cx_shape, md_shape;
  double drv_amt, drv_g, drv_wet;       /* DRIVE: 0..1, the gain into the soft clip, the share of it heard (see render_sample) */

  /* ---- gains (ramped) ---- */
  Ramp g_sine, g_shape, pre, mix_cx, mix_md, mix_nz, md_osc_g, md_nz_g, md_vca, master, out_bf, out_bp, dly_dry, dly_wet, spr_wet, spr_wid, dly_in;
  double dly_fb_g, spr_fb_g;            /* feedback gains (per chunk) */

  /* ---- noise tone, mod-voice ladder, lowpass gate ---- */
  Svf nz_svf; SvfCoef nz_c;
  Ladder md_ladder; LadderCoef md_c;
  double lpg_ln_ratio;                  /* ln(cutoff ceiling / 40 Hz); the gate's cutoff = 40 Hz * e^(y * this) */
  OnePole lpg_lp;
  double lpg_y, lpg_ln, lpg_a;          /* the gate lowpass's coefficient lpg_a, kept with the opening y and lpg_ln_ratio it was
                                           worked out for: worked out again once a chunk, if either has moved */

  /* ---- the vactrol: a photoresistor lit by an LED. y is how open the gate is, 0..1. ---- */
  double yf, ys;                        /* fast and slow parts of the photoresistor's response */
  int led_left;                         /* samples the LED stays on */
  double k_rise, rel;                   /* rise coefficient (per sample); release time of the last gate, seconds */
  double k_slow;                        /* the slow part's fall coefficient (per sample): set with rel, as it depends on nothing else */
  double lpg;                           /* LPG after its own fixed vactrol, 0..1 (see LPG_RISE in audio.c) */

  /* ---- effects ---- */
  float *dly; int dly_w; double dly_len;                    /* delay line (DLY_SAMPLES, see FezRings in fez.h), write index, current delay in samples */
  OnePole dly_damp; double dly_damp_a;                      /* the tape delay's feedback lowpass and its coefficient */
  OnePole dly_dc;                                           /* the tape delay's DC blocker, in the loop with the lowpass */
  double dly_wob, dly_nz_g, dly_frz_target;                  /* per chunk: wobble depth (0..1), hiss gain, freeze (0 or 1) */
  double dly_frz;                                            /* freeze, glided to its target so engaging it does not click */
  double dly_rp;                                             /* where the tape was read last (in samples; wobble included), for the display */
  /* the tape's wobble (see begin_chunk): a speed error made of wow, flutter and drift, and its running total, so the read point
     can move by how far the tape has strayed since one delay ago */
  double ph_wow[3], ph_flt[3];                               /* wow and flutter: three unrelated frequencies each, so the motion never repeats */
  double drift, wander;                                      /* random speed error (about 1 Hz) and the slow random change of the wow's depth (about 0.1 Hz) */
  double wob_sum;                                            /* the speed error added up, in samples of tape */
  float wob_hist[WOB_CHUNKS]; int wob_pos;                   /* that total as it was each chunk, and the newest entry's index */
  Ramp wow_flt;                                              /* the read point's move in samples, worked out once a chunk and ramped */
  Ramp wob_dip;                                              /* the small dips in level that go with flutter (head contact), 0..1 */
  float spr[SPR_TANKS][SPR_SAMPLES]; int spr_w;               /* the two spring tanks' rings, and the one write index they share */
  Svf spr_ap[SPR_TANKS][SPR_ALLPASS]; SvfCoef spr_ap_c[SPR_TANKS][SPR_ALLPASS];
  Svf spr_svf[SPR_TANKS]; SvfCoef spr_c[SPR_TANKS];
  float spr_dif[SPR_TANKS][SPR_DIFF][SPR_DIFF_MAX]; int spr_dif_w;   /* the diffusers' rings, one write index shared */
  double spr_tone, spr_dif_g;            /* per chunk: SPRTONE as 0..1, and the diffusers' gain */
  double spr_coef_tone;                 /* the SPRTONE the allpass coefficients were last worked out for */
  double ph_spr[SPR_TANKS];              /* each tank's slow length wobble (SPRTONE) ... */
  Ramp spr_wob[SPR_TANKS];               /* ... in samples, worked out once a chunk and ramped */
  /* Fezverb (SPRTYPE 1; see render_verb in audio.c). The two ears share the pre-delay, the feedback path and the input allpasses;
     each has its own four combs and two output allpasses. */
  int spr_type;                          /* which one runs: 0 the spring, 1 Fezverb (the other is skipped) */
  int spr_off;                           /* SPRMIX is 0 for this whole chunk: neither runs (see begin_chunk) */
  float vrb_pre[VRB_RING], vrb_fb[VRB_RING];                /* the pre-delay, and the 120 ms path from the combs back to the input */
  float vrb_comb[SPR_TANKS][VRB_COMBS][VRB_RING];           /* the combs, per ear */
  OnePole vrb_hp[SPR_TANKS][VRB_COMBS], vrb_lp[SPR_TANKS][VRB_COMBS];   /* each comb's loop filters */
  float vrb_ap_in[2][VRB_AP_RING], vrb_ap_out[SPR_TANKS][2][VRB_AP_RING];
  unsigned vrb_w;                        /* the one write counter; each ring masks it to its own length */
  double vrb_g;                          /* per chunk: the combs' feedback (SPRDEC) */
  double vrb_lp_a[VRB_COMBS], vrb_hp_a;  /* the loop filters' coefficients: fixed, worked out in audio_init */
  double ph_vrb[SPR_TANKS][VRB_COMBS];   /* each comb's slow wobble ... */
  Ramp vrb_len[SPR_TANKS][VRB_COMBS];    /* ... and its length in samples, wobble included, ramped across the chunk */
  double comp_env, comp_ka, comp_kr;    /* compressor level follower and its attack/release coefficients (one detector for both ears) */

  double amp_env, amp_ka, amp_kr;       /* the AMP register: how loud the output is (a second follower, slower than the compressor's) */

  /* ---- buffer device ---- */
  BufEngine buf;
  double buf_prev;                      /* its output one sample ago (used to break the loop through the gate) */

  unsigned long nan_count;              /* samples where the output was NaN and was replaced by silence (a bug if ever above 0) */
} Audio;

void audio_init(Audio *a, float *dly, float *buf);   /* the delay's and the buffer device's sound memory: DLY_SAMPLES and BUF_SAMPLES floats */
double wave(int shape, double ph, double dt, double w);  /* w: the square's skew (0 = 50/50); one cycle of shape 0 sine, 1 tri, 2 square, 3 saw at phase 0..1; -1..1. Shared with the LFO */
void audio_clear_fx(Audio *a);        /* empty the delay, spring and compressor (state only, not settings) */

#endif
