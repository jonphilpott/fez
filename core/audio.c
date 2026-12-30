/* The audio side: turns the control side's effective parameters into sound.

   Signal flow (a west-coast style voice with a second, "mod" voice):

     complex osc (sine + a shaped wave, blended) --> wavefolder --> mixer --+
     mod osc ---------------------------------------------------> mixer ----+--> vactrol lowpass gate --> bus
     noise --> tone lowpass ------------------------------------> mixer ----+      ^ gate envelope
     buffer device (MIXBP) ---------------------------------------------- +

     mod osc / noise --> Moog ladder filter + its own lowpass gate --> MDLVL ---> bus
     (voice + mod voice) --> tape delay --> spring (two tanks that feed each other: a stereo pair) --> bus (left, right)
     buffer device (MIXBF) ------------------------------------------------------> bus
     bus --> compressor (one detector for both ears) --> master level --> output (left, right)

   Time structure: sound is made one sample at a time, but parameters only change once per CHUNK of 16 samples
   (0.33 ms): we smooth the registers, convert them to physical units, and ramp gains linearly across the chunk.
   Every 15 chunks (5 ms) the control side ticks. */
#include "fez.h"
#include "scales.h"
#include <math.h>
#include <string.h>

#define TWO_PI (2 * FEZ_PI)
/* The spring is a stereo pair of tanks. Each is a short loop with a chain of allpass filters (see render_sample). They are tuned
   differently, which is what makes the two ears hear two different chirps instead of one: tank 0 (left) loops in 34 ms, tank 1
   (right) in 41 ms, and its allpass corners and lowpass sit a little higher. SPR_CROSS is how much of each tank's output is fed
   into the other's loop: 0 would be two separate springs, 0.5 would make them one. At 0.3 the loop is still stable at full
   feedback: the mixing matrix [1-x x; x 1-x] has eigenvalues 1 and 1-2x, neither above 1 in size. */
static const int SPR_LEN[SPR_TANKS] = {(int)(0.034 * FEZ_SAMPLE_RATE), (int)(0.041 * FEZ_SAMPLE_RATE)};
static const double SPR_AP_HZ[SPR_TANKS][SPR_ALLPASS] = {
    {330, 520, 780, 1100, 1500, 2100, 2800},
    {406, 640, 960, 1353, 1845, 2583, 3444}
};
static const double SPR_LP_HZ[SPR_TANKS] = {3200, 3000};
#define SPR_CROSS 0.3
/* SPRTONE takes the metal out in three ways, each scaled by the knob (0 is the old spring exactly):
   1) diffusers: three short allpass delays in each loop (lengths in samples, about 2.4, 7 and 10.6 ms, no two sharing a
      factor so their echoes never line up). Each one smears every echo into a spread of smaller ones, so the loop stops
      repeating one clean copy of itself every 34 ms, which is what rings like a tin can.
   2) the chirp allpasses get gentler: their Q falls from 2.5 (each one rings at its own pitch) to 0.9.
   3) each loop's length wobbles a little (up to SPR_WOB samples, at slow rates that differ per tank), so the loop's
      resonances keep moving instead of settling on fixed pitches.
   The diffusers delay the sound too, so the main loop is shortened by their total: each tank's loop time stays the same. */
static const int SPR_DIFF_LEN[SPR_TANKS][SPR_DIFF] = {
    {113, 337, 509},
    {127, 373, 563}
};
static const double SPR_WOB_HZ[SPR_TANKS] = {0.71, 0.93};

/* Fezverb (SPRTYPE 1): Jon's Schroeder-style reverb from his Pure Data patch Fezverb9000.pd, made stereo. The path:
     pre-delay (120 ms, 10 percent fed back to itself) + the feedback path
       -> two allpasses (13.5 and 5.1 ms) -> four combs in parallel, per ear, summed at a quarter -> two allpasses per ear -> out
     and 5 percent of the combs' sum returns to the input through a 120 ms delay (the feedback path).
   A comb is a delay whose output is fed back into its input (gain SPRDEC), so a sound repeats every comb length, quieter each
   time: four of them at nearby lengths make a dense tail. Each loop has a 50 Hz highpass and a lowpass (a different corner per
   comb), so the tail darkens as it fades, and each comb's length wobbles a little (a slow sine), so the tail never rings on
   fixed pitches. Comb 2 also takes a tenth of comb 1's line. The allpasses smear each echo into many without colouring it.
   The knobs: SPRTONE is the size (comb 1 from 30 to 110 ms, the others a few ms longer: the patch's "reflections"), SPRDEC the
   combs' feedback, SPRWID and SPRMIX as for the spring. The patch is mono; the right ear's combs and output allpasses are a
   little longer, so the ears differ as the spring's two tanks do. */
static const double VRB_COMB_OFS_MS[SPR_TANKS][VRB_COMBS] = {
    {0,   3,   5,   8  },
    {1.3, 4.1, 6.7, 9.6}
}; /* added to comb 1's length */
static const double VRB_LP_HZ[VRB_COMBS] = {2000, 1100, 900, 1200};
static const double VRB_WOB_HZ[SPR_TANKS][VRB_COMBS] = {
    {2,    0.3,  0.4,  0.8},
    {2.27, 0.34, 0.45, 0.9}
};
static const double VRB_WOB_MS[VRB_COMBS] = {0.5, 0.2, 0.1, 0.04}; /* how far each comb's length swings either way */
static const int VRB_AP_IN_LEN[2] = {648, 245};                    /* 13.5 and 5.1 ms, in samples */
static const int VRB_AP_OUT_LEN[SPR_TANKS][2] = {
    {224, 139},
    {250, 163}
};                      /* 4.67 and 2.89 ms on the left, a little longer on the right */
#define VRB_AP_G   0.7                            /* every allpass's gain, as in the patch */
#define VRB_PRE    (int)(0.120 * FEZ_SAMPLE_RATE) /* pre-delay, 120 ms */
#define VRB_PRE_FB 0.1                            /* the pre-delay's own feedback: a faint second slap */
#define VRB_FB     (int)(0.120 * FEZ_SAMPLE_RATE) /* the feedback path's delay */
#define VRB_FB_G   0.05                           /* how much of the combs' sum returns to the input */
#define VRB_CROSS  0.1                            /* comb 1's line into comb 2 */
#define VRB_GAIN                                                                                                            \
  0.7 /* level match with the spring at the default SPRDEC and SPRTONE (measured: the tail's RMS was
                                            1.5 times the spring's); judge by ear. SPRMIX's 1.7 applies on top */
/* The tape's speed error at full DLYWOB, as a fraction of normal speed (0.01 is one percent: a pitch 17 cents off). Wow is the
   slow part (a capstan or reel turning once or twice a second), flutter the quick part (5 to 15 Hz). Each is three sine
   waves at frequencies with no simple ratio, so the sum does not repeat for minutes. Drift is a random part, filtered noise
   with a corner near 1 Hz. DRIFT_K and WANDER_K are the one-pole coefficients that put those corners at 1 Hz and 0.1 Hz at
   one update per chunk; DRIFT_GAIN and WANDER_GAIN turn the filtered noise (about 0.019 and 0.006 rms) into an error of
   about 0.6 percent, and a change of the wow's depth between half and one and a half times. */
static const double WOW_HZ[3] = {0.43, 0.97, 1.61}, WOW_AMP[3] = {0.012, 0.007, 0.004};
static const double FLT_HZ[3] = {5.3, 8.9, 13.7}, FLT_AMP[3] = {0.006, 0.0035, 0.002};
#define FLT_AMP_SUM 0.0115 /* the three flutter amplitudes added, to scale the sum to -1..1 */
#define DRIFT_K     0.0021
#define DRIFT_GAIN  0.32
#define WANDER_K    0.00021
#define WANDER_GAIN 170.0
#define WOB_DIP     0.03 /* the deepest dip in level at full DLYWOB: 3 percent */
#define SPR_WOB     12.0 /* samples (0.25 ms) at full SPRTONE: a slight drift, too little to hear as pitch */
#define SPR_Q_METAL 2.5  /* the chirp allpasses' Q at SPRTONE 0 ... */
#define SPR_Q_SOFT  0.9  /* ... and at full */
#define SPR_DIFF_G  0.6  /* the diffusers' gain at full: above about 0.7 they ring themselves */

/* ---------------------------------------------------------------- small helpers */

/* Aim a ramp at a new value, reaching it by the end of the chunk. */
static void ramp_to(Ramp *r, double target) { r->step = (target - r->cur) / CHUNK; }
static double ramp_next(Ramp *r) {
  r->cur += r->step;
  return r->cur;
}

/* LPG's and MDLPG's own vactrol: time constants in seconds, opening and closing. A real vactrol opens in a few ms and closes over a
   few hundred; these are quicker, so a swell still follows the hand. Each coefficient is 1 / (tau * rate), which for taus
   this long is 1 - e^(-1/(tau * rate)) to within 0.5 percent, and the compiler folds it to a constant (no exp() per sample).
   ponytail: a plain asymmetric lag; the real part also slows as it closes (as the main vactrol below does), add that if it sounds too even */
#define HOLD_RISE   0.005
#define HOLD_FALL   0.05
#define HOLD_K_RISE (1.0 / (HOLD_RISE * FEZ_SAMPLE_RATE))
#define HOLD_K_FALL (1.0 / (HOLD_FALL * FEZ_SAMPLE_RATE))

/* x to the power 1.5, for x >= 0: the same as pow(x, 1.5), at a quarter of the cost. */
static double pow15(double x) { return x * sqrt(x); }

/* The synth's smoothed value of a parameter register (see begin_chunk). */
static double P(const FezSynth *s, int addr) { return s->audio.sm[s->param_index[addr]]; }

/* White noise in -1..1 from a small xorshift generator. */
static double white(Audio *a) {
  a->nz_state ^= a->nz_state << 13;
  a->nz_state ^= a->nz_state >> 17;
  a->nz_state ^= a->nz_state << 5;
  return (a->nz_state / 4294967296.0) * 2.0 - 1.0;
}

/* The noise generator's latest sample as a whole number, -32768..32767: the NOISE register and matrix source. It is the raw
   white noise, before NZTONE's lowpass: the matrix reads it once a tick (5 ms), so it is a fresh random value every tick,
   held between (a sample and hold at 200 Hz). The lowpass would only make it quieter as NZTONE falls, not smoother.
   The top 16 bits of the generator's state are the same number white() turned into -1..1. */
int fez_noise_read(const FezSynth *s) { return (int)(s->audio.nz_state >> 16) - 32768; }

/* The AMP register and matrix source: the loudness follower (see render_sample) as a whole number, 0..32767. */
int fez_amp_read(const FezSynth *s) { return fez_round(s->audio.amp_env * 32767); }

/* ---------------------------------------------------------------- oscillators
   A naive sawtooth or square jumps instantly, which creates frequencies above half the sample rate that fold
   back down as harsh "aliasing". PolyBLEP smooths the two samples around each jump with a short polynomial,
   which removes most of it for almost no cost. `t` is the phase (0..1), `dt` the phase step per sample. */
static double poly_blep(double t, double dt) {
  if (t < dt) {
    t /= dt;
    return t + t - t * t - 1.0;
  }
  if (t > 1.0 - dt) {
    t = (t - 1.0) / dt;
    return t * t + t + t + 1.0;
  }
  return 0.0;
}

/* shape 0 sine, 1 triangle, 2 square, 3 saw. At phase 0, sine and triangle are at 0, square is at +1 and saw at -1.
   dt is the phase step per sample, used to round off the square's and saw's jumps (poly_blep). The LFO passes 0, which
   turns that off: poly_blep(t, 0) is always 0, so the LFO gets the plain hard-edged shapes.
   w moves the square's falling edge from phase 0.5 to 0.5 + w. The audio oscillators pass SQ_SKEW, the LFO 0. */
double wave(int shape, double ph, double dt, double w) {
  switch (shape) {
  case 0: return fez_sin2pi(ph);
  case 1:
    return ph < 0.25   ? 4 * ph
           : ph < 0.75 ? 2 - 4 * ph
                       : 4 * ph - 4; /* ponytail: naive triangle; harmonics fall as 1/n^2, so aliasing is mild */
  case 2: {
    double e = 0.5 + w; /* where the falling edge is */
    double sq = ph < e ? 1.0 : -1.0;
    double ph2 = ph - e;
    if (ph2 < 0) ph2 += 1; /* ph2: the phase counted from that edge */
    /* - 2 w: high for 0.5 + w, low for 0.5 - w, so the average is 2 w; take it off, or a gate would thump */
    return sq + poly_blep(ph, dt) - poly_blep(ph2, dt) - 2 * w;
  }
  default: return 2 * ph - 1 - poly_blep(ph, dt);
  }
}

/* The audio square is a 52/48 pulse, not a perfect 50/50 one. Measured on a Moog at 51.5 Hz (5 Dec 2026): its square
   had even harmonics all at one level, about 24 dB below the fundamental, and odd ones falling away a little faster than
   a perfect square's; a pulse 2 percent off centre gives exactly that (the even ones sit pi * 0.02 below the fundamental).
   A perfect square has no even harmonics and sounds hollow, like a clarinet; this one is a touch fuller. It costs nothing. */
#define SQ_SKEW 0.02

static double advance_phase(double ph, double hz) {
  ph += hz * (1.0 / FEZ_SAMPLE_RATE); /* a multiply: the compiler works 1 / rate out once (a divide costs ~40 cycles) */
  return ph - floor(ph);              /* wrap into 0..1, also for negative frequencies */
}

/* ---------------------------------------------------------------- setup */

/* The release time of the vactrol, and the slow part's fall coefficient that goes with it (see vactrol_run).
   That coefficient depends on the release time alone, so it is worked out here, once per gate, not once per sample. */
static void set_rel(Vactrol *v, double rel) {
  v->rel = rel;
  v->k_slow = 1.0 - exp(-1.0 / (rel * 0.8 * FEZ_SAMPLE_RATE));
}

void audio_init(Audio *a, float *dly, float *buf) {
  memset(a, 0, sizeof *a);
  a->dly = dly;
  memset(a->dly, 0, DLY_SAMPLES * sizeof *a->dly);
  buf_init(&a->buf, buf);
  a->nz_state = 2463534242u;
  for (int i = 0; i < PARAM_COUNT; i++) {
    double tau = PARAM_TABLE[i].tau;
    a->k_sm[i] = tau > 0 ? 1.0 - exp(-(double)CHUNK / (FEZ_SAMPLE_RATE * tau)) : 1.0; /* tau 0: no smoothing */
  }
  for (int t = 0; t < SPR_TANKS; t++) {
    for (int i = 0; i < SPR_ALLPASS; i++)
      svf_coef(&a->spr_ap_c[t][i], SPR_AP_HZ[t][i], SPR_Q_METAL); /* until the first chunk sets SPRTONE's */
    svf_coef(&a->spr_c[t], SPR_LP_HZ[t], 0.7071);                 /* Q 0.7071: flattest lowpass, gain never above 1 */
  }
  for (int k = 0; k < VRB_COMBS; k++) a->vrb_lp_a[k] = onepole_coef(VRB_LP_HZ[k]);
  a->vrb_hp_a = onepole_coef(50.0); /* the highpass is the input less this lowpass (as dc_block does at 10 Hz) */
  a->comp_ka = 1.0 - exp(-1.0 / (0.003 * FEZ_SAMPLE_RATE)); /* compressor attack 3 ms */
  a->comp_kr = 1.0 - exp(-1.0 / (0.2 * FEZ_SAMPLE_RATE));   /* release 200 ms */
  a->amp_ka = 1.0 - exp(-1.0 / (0.005 * FEZ_SAMPLE_RATE));  /* AMP rises in 5 ms ... */
  a->amp_kr = 1.0 - exp(-1.0 / (0.150 * FEZ_SAMPLE_RATE));  /* ... and falls in 150 ms */
  a->dly_len = 0.3 * FEZ_SAMPLE_RATE;
  set_rel(&a->gate, 0.2); /* so the gate maths never divides by zero before the first note */
  set_rel(&a->md_gate, 0.2);
  a->lpg_y = -1;   /* no gate coefficient worked out yet (y is never below 0) */
}

/* ---------------------------------------------------------------- clearing the effects */

/* Empty Fezverb's rings and filters (a patch load, and a switch to it, so an old tail never comes back). */
static void vrb_clear(Audio *a) {
  memset(a->vrb_pre, 0, sizeof a->vrb_pre);
  memset(a->vrb_fb, 0, sizeof a->vrb_fb);
  memset(a->vrb_comb, 0, sizeof a->vrb_comb);
  memset(a->vrb_hp, 0, sizeof a->vrb_hp);
  memset(a->vrb_lp, 0, sizeof a->vrb_lp);
  memset(a->vrb_ap_in, 0, sizeof a->vrb_ap_in);
  memset(a->vrb_ap_out, 0, sizeof a->vrb_ap_out);
}

/* The spring's likewise, for a switch back to it. */
static void spr_clear(Audio *a) {
  memset(a->spr, 0, sizeof a->spr);
  memset(a->spr_ap, 0, sizeof a->spr_ap);
  memset(a->spr_svf, 0, sizeof a->spr_svf);
  memset(a->spr_dif, 0, sizeof a->spr_dif);
}

/* Empty everything that remembers sound: the delay ring and its feedback lowpass, the spring's ring and filters, the
   compressor's level follower, and the voice's own filters and gate (which also clears any NaN stuck in them). Only state is cleared. Settings (delay length, filter coefficients, freeze) are left alone, because
   the new patch's registers are about to set them. memset on the arrays is safe here: float and double zero is all-bits-zero. */
void audio_clear_fx(Audio *a) {
  memset(a->dly, 0, DLY_SAMPLES * sizeof *a->dly);
  a->dly_damp.y = 0;
  a->dly_dc.y = 0;
  memset(a->wob_hist, 0, sizeof a->wob_hist); /* the tape's stray so far: none, with the ring that held the sound */
  a->wob_sum = 0;
  spr_clear(a); /* both tanks */
  vrb_clear(a);
  a->comp_env = 0;
  a->amp_env = 0;
  memset(&a->lpg_lp, 0, sizeof a->lpg_lp);
  memset(&a->nz_svf, 0, sizeof a->nz_svf);
  memset(&a->md_ladder, 0, sizeof a->md_ladder);
  Vactrol *gates[2] = {&a->gate, &a->md_gate};
  for (int i = 0; i < 2; i++) {
    gates[i]->yf = gates[i]->ys = gates[i]->hold = 0;
    gates[i]->led_left = 0; /* a gate still holding the LED on would open the next patch's gate */
  }
  a->buf_prev = 0;
}

/* ---------------------------------------------------------------- once per control tick (5 ms) */

/* Hand the buffer device its settings from the registers, then deliver the events (trigger, stop, record,
   clear) and the envelope gates the control side queued. */
static void service_events(FezSynth *s) {
  Audio *a = &s->audio;
  BufCfg c;
  c.mode = s->mem[REG_BWMODE];
  c.fb = s->eff[REG_BWFB] / 32767.0;
  c.bin = s->mem[REG_BIN] / 32767.0;
  c.keep = s->eff[REG_BWKP] / 32767.0;
  c.ms = s->mem[REG_BUFMS];
  c.bwlen = s->mem[REG_BWLEN];
  c.win = s->mem[REG_GWIN] / 32767.0;
  c.pitch = s->eff[REG_PITCH];
  for (int i = 0; i < BUF_VOICES; i++) { /* every voice's position, rate and level can be modulated */
    c.v[i].pos = s->eff[REG_GPOS0 + i];
    c.v[i].rate = s->eff[REG_GRATE0 + i];
    c.v[i].len = s->mem[REG_GLEN0 + i];
    c.v[i].lvl = s->eff[REG_GLVL0 + i];
    c.v[i].flags = s->mem[REG_GFLG0 + i];
  }
  buf_set_cfg(&a->buf, &c);

  if (s->fx_clear) {
    audio_clear_fx(a);
    s->fx_clear = 0;
  }

  BufEvent be;
  while (fez_pop_buf_event(s, &be)) {
    if (be.type == EV_CLEAR) buf_clear(&a->buf);
    else if (be.type == EV_TRIG) buf_trig(&a->buf, be.mask);
    else if (be.type == EV_STOP) buf_stop(&a->buf, be.mask);
    else if (be.type == EV_REC) buf_record(&a->buf);
    else if (be.type == EV_MODE) buf_set_mode(&a->buf); /* after buf_set_cfg above, so it reads this tick's BWMODE */
  }

  /* A gate lights the vactrol's LED. The LED stays on long enough for the photoresistor to open fully:
     ATK sets how fast it opens (time constant ATK/3, held for five of them); REL is used as it falls. */
  GateEvent g;
  while (fez_pop_gate_event(s, &g)) {
    Vactrol *v = g.mod ? &a->md_gate : &a->gate;
    double tau_r = g.atk / 3.0 < 0.0005 ? 0.0005 : g.atk / 3.0;
    v->k_rise = 1.0 - exp(-1.0 / (tau_r * FEZ_SAMPLE_RATE));
    v->led_left = (int)(5.0 * tau_r * FEZ_SAMPLE_RATE) + 1;
    set_rel(v, g.rel);
  }
}

/* ---------------------------------------------------------------- once per chunk (16 samples) */

#define FULL    32767.0      /* a parameter register's top value */
#define HALF_PI (TWO_PI / 4) /* the angle of a full blend: cos goes from 1 to 0 while sin goes from 0 to 1 */

/* Move a ramp towards a new value over the coming chunk. In the very first chunk it starts there: nothing fades in. */
static void ramp_or_set(const Audio *a, Ramp *r, double next) {
  if (!a->primed) r->cur = next;
  ramp_to(r, next);
}

/* Smooth every parameter register toward its effective value (register + matrix). P() reads the result. */
static void smooth_params(FezSynth *s) {
  Audio *a = &s->audio;
  for (int i = 0; i < PARAM_COUNT; i++) {
    int addr = PARAM_TABLE[i].addr;
    double target = addr == REG_GATE ? 0 : s->eff[addr];
    if (!a->primed) a->sm[i] = target;
    else a->sm[i] += (target - a->sm[i]) * a->k_sm[i];
  }
}

/* The oscillators' speeds and shapes, and DRIVE. */
static void set_oscillators(FezSynth *s) {
  Audio *a = &s->audio;
  a->f_cx = pitch_hz(P(s, REG_PITCH));
  /* MDTRACK on: MDPITCH is an interval above the voice's pitch as heard (after glide, matrix and quantiser), C4 being none */
  a->f_md = pitch_hz(P(s, REG_MDTRACK) >= 16384 ? P(s, REG_PITCH) + P(s, REG_MDPITCH) - 15360 : P(s, REG_MDPITCH));
  a->drv_amt = P(s, REG_DRIVE) / FULL;      /* DRIVE, 0..1 (see render_sample) */
  a->drv_g = 1.0 + 3.0 * a->drv_amt;        /* how far the mix is turned up into the soft clip: 1 to 4 (+12 dB) */
  a->drv_wet = fmin(1.0, 3.0 * a->drv_amt); /* how much of the driven mix is heard: all of it from a third up */
  a->fm_depth = fm_depth_hz(P(s, REG_FMAMT));
  a->cx_shape = cx_shape(s->eff[REG_CXWAVE]);
  a->md_shape = md_shape(s->eff[REG_MDWAVE]);
}

/* Every gain in the chain. Blends are "equal power": cos and sin of an angle, so the loudness stays steady across the blend. */
static void set_gains(FezSynth *s, double md_cut) { /* md_cut: the mod voice's cutoff in hertz */
  Audio *a = &s->audio;
  static const double cx_scale[3] = {1.0, 0.55, 0.75}; /* level-match the shapes (by ear): triangle, square, saw */
  static const double md_scale[4] = {1.0, 1.0, 0.5, 0.65};
  double bl = P(s, REG_CXBLEND) / FULL * HALF_PI;
  double mdb = P(s, REG_MDNZ) / FULL * HALF_PI;
  /* White noise through a low cutoff carries little energy, so lift it as the cutoff falls to keep sweeps level. */
  double lift = fez_clampd(sqrt(8000.0 / md_cut), 1.0, 6.0);
  /* Each ramped gain and the value it heads for this chunk, side by side, so the two cannot get out of step.
     The constants 0.9 (noise), 1.7 (spring) and 1.8 (master) are loudness matches set by ear when the voice was built;
     change them by listening, not by calculation. */
  struct {
    Ramp *ramp;
    double next;
  } gains[] = {
      {&a->g_sine, cos(bl)}, /* complex oscillator: the sine ... */
      {&a->g_shape, sin(bl) * cx_scale[a->cx_shape]}, /* ... and the shaped wave, blended */
      {&a->pre, 0.25 + 0.75 * P(s, REG_FOLD) / FULL}, /* drive into the folder */
      {&a->mix_cx, P(s, REG_MIXCX) / FULL}, /* mixer: complex, mod, noise */
      {&a->mix_md, P(s, REG_MIXMD) / FULL},
      {&a->mix_nz, P(s, REG_MIXNZ) / FULL},
      {&a->md_osc_g, cos(mdb) * md_scale[a->md_shape]}, /* mod voice: oscillator ... */
      {&a->md_nz_g, sin(mdb) * 0.9 * lift}, /* ... and noise */
      {&a->md_vca, pow15(P(s, REG_MDLVL) / FULL)}, /* mod voice VCA */
      {&a->master, pow15(P(s, REG_LEVEL) / FULL) * 1.8}, /* master level */
      {&a->out_bf, P(s, REG_MIXBF) / FULL}, /* buffer out: to the bus ... */
      {&a->out_bp, P(s, REG_MIXBP) / FULL}, /* ... and to the gate */
      {&a->dly_dry, cos(P(s, REG_DLYMIX) / FULL * HALF_PI)}, /* delay mix, equal power: dry ... */
      {&a->dly_wet, sin(P(s, REG_DLYMIX) / FULL * HALF_PI)}, /* ... and wet, so the level holds across the knob */
      {&a->spr_wet, P(s, REG_SPRMIX) / FULL * 1.7}, /* spring wet */
      {&a->spr_wid, P(s, REG_SPRWID) / FULL}, /* spring stereo width: 0 mono, 1 wide */
      {&a->dly_in, (P(s, REG_DLYIN) / FULL) *
                       (P(s, REG_DLYIN) / FULL)}, /* sound written into the delay loop: squared, so the quiet end has room */
  };
  for (size_t i = 0; i < sizeof gains / sizeof gains[0]; i++) ramp_or_set(a, gains[i].ramp, gains[i].next);
}

static void set_filters(FezSynth *s, double md_cut) {
  Audio *a = &s->audio;
  svf_coef(&a->nz_c, fmin(nz_hz(P(s, REG_NZTONE)), 20000.0), 0.5);
  a->md_ln_ratio = log(md_cut / 40.0); /* the ladder's coefficients follow the mod gate: see render_sample */
  a->md_res = P(s, REG_MDRES) / FULL;
  a->lpg_ln_ratio = log(cut_hz(P(s, REG_CUTOFF)) / 40.0);
}

static void set_delay(FezSynth *s) {
  Audio *a = &s->audio;
  a->dly_len = fez_clampd(dly_sec(P(s, REG_DLYTIME)) * FEZ_SAMPLE_RATE, 1.0, DLY_SAMPLES - 2.0);
  a->dly_fb_g = dly_fb(P(s, REG_DLYFB));
  a->dly_damp_a = onepole_coef(dly_lp_hz(P(s, REG_DLYLP))); /* tape delay: where each echo loses its treble */
  double wob = P(s, REG_DLYWOB) / FULL, hiss = P(s, REG_DLYNZ) / FULL;
  a->dly_wob = wob * wob;           /* squared: the first part of the knob is subtle */
  a->dly_nz_g = hiss * hiss * 0.05; /* at most 5 percent of full scale: audible hiss, not a wall */
  a->dly_frz_target = P(s, REG_DLYFRZ) >= 16384 ? 1.0 : 0.0;
}

/* The tape's wobble, the way a tape does it. The tape's speed strays from true (wow, flutter, drift), and the delay is
   the length of tape between the two heads, so the echo is late or early by how far the tape has strayed in the time
   since the sound was written: the running total of the speed error now, minus the total one delay ago. So a short
   echo hardly wobbles (the tape has not had time to stray) and a long loop wobbles a lot, and each repeat keeps the pitch
   errors of the moment it was recorded. The running total is kept once a chunk in a ring as long as the longest delay.

   The slow wobbles (this one, and each spring tank's length in set_spring) are worked out once a chunk and ramped in a
   straight line across it, rather than with a sine every sample: four sines a sample were a tenth of the Daisy's time. Over
   16 samples (0.33 ms) a wave this slow is a straight line to far below anything heard. Each phase moves on a whole chunk's
   worth (hz x CHUNK), so the ramp ends where the next chunk's value begins. */
static void tape_wobble(Audio *a) {
  double wow = 0, flt = 0;
  for (int i = 0; i < 3; i++) {
    a->ph_wow[i] = advance_phase(a->ph_wow[i], WOW_HZ[i] * CHUNK);
    a->ph_flt[i] = advance_phase(a->ph_flt[i], FLT_HZ[i] * CHUNK);
    wow += WOW_AMP[i] * fez_sin2pi(a->ph_wow[i]);
    flt += FLT_AMP[i] * fez_sin2pi(a->ph_flt[i]);
  }
  a->drift += (white(a) - a->drift) * DRIFT_K; /* noise through a one-pole lowpass, once a chunk, not a sample */
  a->wander += (white(a) - a->wander) * WANDER_K;
  wow *= 1.0 +
         0.5 * fez_clampd(a->wander * WANDER_GAIN, -1.0, 1.0); /* the wow's depth drifts between half and one and a half */
  a->wob_sum +=
      (wow + flt + a->drift * DRIFT_GAIN) * CHUNK; /* speed error x chunk length: how many samples of tape it moved */
  if (++a->wob_pos >= WOB_CHUNKS) a->wob_pos = 0;
  a->wob_hist[a->wob_pos] = (float)a->wob_sum;
  double back = a->dly_len / CHUNK; /* the delay, in chunks (at most WOB_CHUNKS - 4 of them) */
  int k = (int)back, p0 = a->wob_pos - k,
      p1 = p0 - 1; /* the entries k and k + 1 chunks ago; between them, by linear interpolation */
  if (p0 < 0) p0 += WOB_CHUNKS;
  if (p1 < 0) p1 += WOB_CHUNKS;
  double then = a->wob_hist[p0] * (1.0 - (back - k)) + a->wob_hist[p1] * (back - k);
  double wow_flt = a->dly_wob * (a->wob_sum - then); /* the read point's move in samples, at DLYWOB's depth */
  double dip = a->dly_wob * WOB_DIP *
               (0.5 - 0.5 * flt / FLT_AMP_SUM); /* flutter also dips the level a little: 0 to WOB_DIP, never a boost */
  ramp_or_set(a, &a->wow_flt, wow_flt);
  ramp_or_set(a, &a->wob_dip, dip);
}

/* The spring and Fezverb share three knobs: SPRDEC, SPRTONE and SPRMIX. Call after set_gains, which ramps SPRMIX. */
static void set_spring(FezSynth *s) {
  Audio *a = &s->audio;
  /* 1) the spring's feedback, and each tank's slow wobble in length */
  a->spr_fb_g = spring_fb(P(s, REG_SPRDEC));
  a->spr_tone = P(s, REG_SPRTONE) / FULL; /* see SPR_DIFF_LEN: how far from the old metallic spring */
  for (int t = 0; t < SPR_TANKS; t++) {
    a->ph_spr[t] = advance_phase(a->ph_spr[t], SPR_WOB_HZ[t] * CHUNK);
    /* 0 to 2 x SPR_WOB: never reads ahead; 0 at SPRTONE 0 */
    ramp_or_set(a, &a->spr_wob[t], SPR_WOB * a->spr_tone * (1.0 + fez_sin2pi(a->ph_spr[t])));
  }
  /* 2) Fezverb's combs: their lengths (SPRTONE's size plus each comb's offset and slow wobble, worked out once a chunk like the
     spring's) and their feedback. A switch of SPRTYPE empties the one switched to, so no stale tail plays; the one left
     simply stops (its tail is cut: a switch is a choice of sound, not something played). */
  int type = P(s, REG_SPRTYPE) >= 16384;
  if (type != a->spr_type) {
    if (type) vrb_clear(a);
    else spr_clear(a);
    a->spr_type = type;
  }
  if (a->spr_type) {
    a->vrb_g = 0.7 + 0.25 * P(s, REG_SPRDEC) / FULL; /* 0.7 to 0.95, the patch's own setting at full */
    double size_ms = 30.0 + 80.0 * a->spr_tone;      /* comb 1: 30 to 110 ms */
    for (int t = 0; t < SPR_TANKS; t++)
      for (int k = 0; k < VRB_COMBS; k++) {
        a->ph_vrb[t][k] = advance_phase(a->ph_vrb[t][k], VRB_WOB_HZ[t][k] * CHUNK);
        double ms = size_ms + VRB_COMB_OFS_MS[t][k] + VRB_WOB_MS[k] * fez_sin2pi(a->ph_vrb[t][k]);
        Ramp *r = &a->vrb_len[t][k];
        if (!a->primed || r->cur == 0)
          r->cur = ms * FEZ_SAMPLE_RATE / 1000.0; /* first time: start there, do not sweep up from 0 */
        ramp_to(r, ms * FEZ_SAMPLE_RATE / 1000.0);
      }
  }
  a->spr_dif_g = SPR_DIFF_G * a->spr_tone;
  /* 3) SPRMIX at 0 (the default) for the whole chunk: the spring or Fezverb would be worked out and then multiplied by 0, so
     render_sample skips it (on the spring, 28 filters a sample). Its rings keep what they held, so when SPRMIX comes up again
     they are emptied first, or a frozen scrap of the old tail would play. 1e-6 (-120 dB), not 0: the smoothed SPRMIX falls
     toward 0 in steps that shrink and may never land on it exactly. */
  int off = fabs(a->spr_wet.cur) < 1e-6 && fabs(a->spr_wet.cur + CHUNK * a->spr_wet.step) < 1e-6;
  if (!off && a->spr_off) {
    if (a->spr_type) vrb_clear(a);
    else spr_clear(a);
  }
  a->spr_off = off;
  /* 4) the 14 chirp allpasses' Q glides with SPRTONE. Retuned only when the knob has moved: 14 tan() a chunk was about a tenth
     of the Daisy's time. audio_init tuned them for SPRTONE 0, the value spr_coef_tone starts at. */
  if (a->spr_tone != a->spr_coef_tone) {
    a->spr_coef_tone = a->spr_tone;
    for (int t = 0; t < SPR_TANKS; t++)
      for (int i = 0; i < SPR_ALLPASS; i++)
        svf_coef(&a->spr_ap_c[t][i], SPR_AP_HZ[t][i], SPR_Q_METAL + (SPR_Q_SOFT - SPR_Q_METAL) * a->spr_tone);
  }
}

/* Work out everything that need not change every sample: the smoothed parameters first, then what each part of the sound
   makes of them. (tape_wobble needs set_delay's length, and set_spring needs the gains, so the order matters.) */
static void begin_chunk(FezSynth *s) {
  Audio *a = &s->audio;
  if (a->chunks_to_tick == 0) {
    fez_tick(s, 1000.0 * TICK_CHUNKS * CHUNK / FEZ_SAMPLE_RATE); /* one tick's worth of time: 5 ms */
    service_events(s);
    a->chunks_to_tick = TICK_CHUNKS;
  }
  a->chunks_to_tick--;

  smooth_params(s);
  set_oscillators(s);
  double md_cut = cut_hz(P(s, REG_MDCUT));
  set_gains(s, md_cut);
  set_filters(s, md_cut);
  set_delay(s);
  tape_wobble(a);
  set_spring(s);
  a->primed = 1;
}

/* ---------------------------------------------------------------- one sample */

#define FULL_GATE 32767.0 /* LPG's and MDLPG's top value */

/* One sample of a vactrol: returns how open its gate is, 0..1. key_down holds the LED on; hold is LPG or MDLPG, 0..32767. */
static double vactrol_run(Vactrol *v, int key_down, double hold) {
  double drive = 0;
  if (v->led_left > 0) {
    drive = 1;
    v->led_left--;
  }
  if (key_down) drive = 1;     /* the LED stays on until the key is let go, then REL takes over */
  if (drive > 0) {             /* LED on: the photoresistor opens quickly */
    v->yf += (1 - v->yf) * v->k_rise;
    v->ys += (1 - v->ys) * v->k_rise * 0.3;
  } else {
    /* LED off: it closes, and the lower it gets the slower it goes (tau grows as y falls). That long tail is
       the vactrol's signature. A second, slower part adds the photoresistor's "memory". */
    double tau_f = (v->rel * (1.0 / 3.0)) * (0.4 + 1.6 * (1.0 - v->yf));
    /* The fall coefficient is 1 - e^(-u) with u = 1 / (tau_f x rate). u is small: REL is at least 10 ms, so tau_f is at
       least 1.3 ms and u at most 0.016. For u that small, the series u - u^2/2 + u^3/6 is exact to 1e-10, and costs a
       few multiplies where exp() costs about 140 cycles on the Daisy, every sample the gate is closing. */
    double u = 1.0 / (tau_f * FEZ_SAMPLE_RATE);
    v->yf -= v->yf * (u * (1.0 - u * (0.5 - u * (1.0 / 6.0))));
    v->ys -= v->ys * v->k_slow; /* 1 - e^(-1 / (0.8 REL x rate)): see set_rel */
    v->yf = flush_denormal(v->yf);
    v->ys = flush_denormal(v->ys);
  }
  double y = 0.7 * v->yf + 0.3 * v->ys;
  /* LPG (MDLPG) holds the gate open by a fixed amount; the envelope (the vactrol above) adds to it. 0 leaves it to the
     envelope, full is a gate that is always wide open, so the voice drones. Both limits are 0 and 1, the vactrol's own range. */
  /* The held amount passes through a second, fixed vactrol of its own before it is added: quick to open (HOLD_RISE), slower to close
     (HOLD_FALL). So a block can write it in jumps (sample and hold, random levels) and each jump comes out as a short swell
     up or a sag down, never a click. It is a one-pole lag (see filters.h) with a different speed each way. */
  double lpg_target = hold * (1.0 / FULL_GATE);
  v->hold += (lpg_target - v->hold) * (lpg_target > v->hold ? HOLD_K_RISE : HOLD_K_FALL);
  v->hold = flush_denormal(v->hold);
  return fez_clampd(y + v->hold, 0.0, 1.0);
}

/* A Schroeder allpass (the spring's diffusers are the same thing): delays by `len` and mixes in -g of its input and +g of its
   own output, which smears an echo into many without changing the level of any frequency. `w` is the shared write counter. */
static double vrb_allpass(float *ring, int len, unsigned w, double x) {
  double y = ring[(w - (unsigned)len) & (VRB_AP_RING - 1)] - VRB_AP_G * x;
  ring[w & (VRB_AP_RING - 1)] = (float)flush_denormal(x + VRB_AP_G * y);
  return y;
}

/* Read a ring `back` samples behind the write counter, between two samples (linear interpolation, so a wobbling length glides). */
static double vrb_read(const float *ring, unsigned w, double back) {
  int n = (int)back;
  double fr = back - n;
  unsigned i0 = (w - (unsigned)n) & (VRB_RING - 1), i1 = (i0 - 1) & (VRB_RING - 1); /* i1 is one sample further back */
  return ring[i0] * (1 - fr) + ring[i1] * fr;
}

/* One sample of Fezverb (SPRTYPE 1; see VRB_COMB_OFS_MS for the whole path). `in` is mono; out[0] and out[1] are the two
   ears, before the wet level and the width, exactly where the spring's two tanks come out.
   noinline: left to itself the compiler copies this function into render_sample, which made the whole sample about 5 percent
   slower with the spring chosen (measured over every example patch), though this code never ran: the bigger function no
   longer kept its values in the processor's registers as well. Kept apart, the spring is as fast as before and this is
   faster still. (__attribute__ is a gcc and clang extension; every compiler FEZ is built with understands it.) */
__attribute__((noinline)) static void render_verb(Audio *a, double in, double out[SPR_TANKS]) {
  unsigned w = a->vrb_w;
  /* 1) pre-delay with a little of its own feedback, then the feedback path's return, then the two shared allpasses */
  double pre = a->vrb_pre[(w - VRB_PRE) & (VRB_RING - 1)];
  a->vrb_pre[w & (VRB_RING - 1)] = (float)flush_denormal(in + VRB_PRE_FB * pre);
  double x = pre + a->vrb_fb[(w - VRB_FB) & (VRB_RING - 1)];
  x = vrb_allpass(a->vrb_ap_in[0], VRB_AP_IN_LEN[0], w, x);
  x = vrb_allpass(a->vrb_ap_in[1], VRB_AP_IN_LEN[1], w, x);
  /* 2) each ear: four combs in parallel. A comb's output is its input plus g times what it wrote one length ago; what it
        writes is that output through its highpass and lowpass, so every trip round the loop loses lows and highs. */
  double both = 0;
  for (int t = 0; t < SPR_TANKS; t++) {
    double sum = 0;
    for (int k = 0; k < VRB_COMBS; k++) {
      double len = ramp_next(&a->vrb_len[t][k]);
      double back = vrb_read(a->vrb_comb[t][k], w, len);
      if (k == 1) back += VRB_CROSS * vrb_read(a->vrb_comb[t][0], w, len); /* comb 2 also hears comb 1's line */
      double y = x + a->vrb_g * back;
      double hp = y - onepole_run(&a->vrb_hp[t][k], a->vrb_hp_a, y); /* highpass: the input less its lowpass */
      a->vrb_comb[t][k][w & (VRB_RING - 1)] = (float)onepole_run(&a->vrb_lp[t][k], a->vrb_lp_a[k], hp);
      sum += y;
    }
    sum *= 0.25;
    both += sum;
    /* 3) the ear's two output allpasses */
    sum = vrb_allpass(a->vrb_ap_out[t][0], VRB_AP_OUT_LEN[t][0], w, sum);
    out[t] = vrb_allpass(a->vrb_ap_out[t][1], VRB_AP_OUT_LEN[t][1], w, sum) * VRB_GAIN;
  }
  /* 4) the feedback path: a little of the combs' sum (both ears) back to the input 120 ms later. The combs alone are stable
        (feedback at most 0.95, filters that never gain), but this loop round all of them could add up past 1 where their
        peaks line up, so it is soft clipped: whatever it does, it can never feed back more than a bounded amount. */
  a->vrb_fb[w & (VRB_RING - 1)] = (float)flush_denormal(fez_tanh(VRB_FB_G * 0.5 * both));
  a->vrb_w = w + 1; /* unsigned: it wraps past 4 billion to 0, and every mask still lines up */
}

/* One sample of the whole synth, as a left and a right value. Everything up to the spring is mono; the spring makes it stereo. */
static void render_sample(FezSynth *s, double *out_l, double *out_r) {
  Audio *a = &s->audio;

  /* ---- sources ---- */
  double dt_md = fabs(a->f_md) * (1.0 / FEZ_SAMPLE_RATE);
  /* The mod oscillator, as in west-coast synthesis: one oscillator that is both the FM source (it moves the complex oscillator's
     pitch, by FMAMT) and the mod voice's sound. MDPITCH tunes it like PITCH. */
  double m = wave(a->md_shape, a->ph_md, dt_md, SQ_SKEW);
  a->ph_md = advance_phase(a->ph_md, a->f_md);
  double zraw = white(a);
  double nz = svf_lowpass(&a->nz_svf, &a->nz_c, zraw * 0.7); /* noise through its tone control (0.7: a level set by ear) */

  /* complex oscillator: a sine plus a shaped wave on the same phase, FM'd by the mod oscillator */
  double f = a->f_cx + m * a->fm_depth;
  double dt_cx = fabs(f) * (1.0 / FEZ_SAMPLE_RATE);
  double sine = fez_sin2pi(a->ph_cx);
  double shaped =
      wave(a->cx_shape + 1, a->ph_cx, dt_cx, SQ_SKEW); /* cx_shape counts from triangle, wave() from sine: hence + 1 */
  a->ph_cx = advance_phase(a->ph_cx, f);
  double cx = ramp_next(&a->g_sine) * sine + ramp_next(&a->g_shape) * shaped;
  /* wavefolder: sin(2 pi x) bends the wave back on itself when it gets loud, adding harmonics (the "fold") */
  double folded = fez_sin2pi(ramp_next(&a->pre) * cx);

  /* ---- mixer ---- */
  double mix_cx = folded * ramp_next(&a->mix_cx);
  double mix_md = m * ramp_next(&a->mix_md);
  double mix_nz = nz * ramp_next(&a->mix_nz);
  double mix = mix_cx + mix_md + mix_nz;
  /* DRIVE: the mixer is overdriven into the lowpass gate, as a Moog's mixer often is into its filter. How it works:
     1. Turn the mix up by drv_g (1 to 4) and pass it through a soft clip: d - (4/27) d^3 bends smoothly from a straight line
        at small levels to flat at d = +-1.5, where it reaches +-1; beyond that it is held at +-1. The bend rounds the peaks,
        adding odd harmonics, and where two sources are mixed (oscillator and mod voice, or noise) they multiply and make new
        tones: the thickness. Pushed hard, a saw turns toward a square.
     2. Divide by drv_g again, so quiet sounds keep their level and only loud peaks are squashed.
     3. Blend with the clean mix (drv_wet), so the effect grows from nothing as DRIVE leaves 0, with no jump.
     A few multiplies, no tanh (about 140 cycles on the Daisy). At DRIVE 0 the clean mix passes untouched. */
  if (a->drv_amt > 0.0) {
    double d = mix * a->drv_g;
    d = d > 1.5 ? 1.0 : d < -1.5 ? -1.0 : d - (4.0 / 27.0) * d * d * d;
    mix += a->drv_wet * (d / a->drv_g - mix);
  }

  /* ---- lowpass gate: a vactrol. y is how open it is. ---- */
  double y = vactrol_run(&a->gate, s->gate_hold, P(s, REG_LPG)); /* a keyboard key held down keeps the LED on */
  /* one gate state drives both the level and the cutoff, as in a west-coast lowpass gate: closing the gate also dulls the sound */
  /* The cutoff is 40 Hz * e^(y * ln(ceiling / 40)): 40 Hz shut, the CUTOFF ceiling wide open. It costs two exp() (here and in
     onepole_coef), so it is worked out once a chunk (16 samples, 0.33 ms), at the chunk's first sample, and only if y or CUTOFF
     has moved. Once a chunk, not whenever y moves: the vactrol's tail moves y a little on nearly every sample for seconds
     after a note (measured: 92 to 100 percent of samples in the example patches), so "only when it moves" saved nothing.
     The fastest the gate opens is 5 ms, 15 chunks, so the cutoff still follows it in small steps. */
  if (a->chunk_pos == 0 && (y != a->lpg_y || a->lpg_ln_ratio != a->lpg_ln)) {
    a->lpg_y = y;
    a->lpg_ln = a->lpg_ln_ratio;
    a->lpg_a = onepole_coef(40.0 * exp(y * a->lpg_ln_ratio));
  }
  double lpg_in = mix + a->buf_prev * ramp_next(&a->out_bp);
  double vca = onepole_run(&a->lpg_lp, a->lpg_a, lpg_in) * y;

  /* ---- mod voice: oscillator and noise through a Moog ladder and its own lowpass gate, then its level ---- */
  /* Its gate works like the main one, but the filter it moves is the ladder: 40 Hz shut, MDCUT wide open, so a ping sweeps
     the resonance. The coefficients are worked out once a chunk, like the main gate's. */
  double md_y = vactrol_run(&a->md_gate, 0, P(s, REG_MDLPG));
  if (a->chunk_pos == 0) ladder_coef(&a->md_c, 40.0 * exp(md_y * a->md_ln_ratio), a->md_res);
  double md_src = m * ramp_next(&a->md_osc_g) + zraw * ramp_next(&a->md_nz_g);
  double md_rec = ladder_run(&a->md_ladder, &a->md_c, md_src) * md_y; /* after the gate, before MDLVL: BWSRC 2 records it */
  double md = md_rec * ramp_next(&a->md_vca);

  /* ---- buffer device. Its input is chosen by BWSRC; its output returns one sample late.
       0: the voice after the gate, as you hear it (with MIXBP this loops the buffer back to itself: see buf.c)
       1: the complex oscillator, raw: after the wavefolder, before MIXCX and the gate
       2: the mod voice after its gate, before its level MDLVL
       3: the mixer's sum: every source at its MIX* level, before the gate
     1 and 2 are taken before any level you hear by, like a send before a mixing desk's fader: MIXCX 0 or MDLVL 0
     silences that sound in your ears but not on the tape. To record something shaped by the gate, use 0. ---- */
  int src = s->mem[REG_BWSRC];
  double buf_in = src == 0 ? vca : src == 1 ? folded : src == 2 ? md_rec : mix;
  double buf_out = buf_process(&a->buf, buf_in);
  a->buf_prev = buf_out;

  /* ---- effects, in series: the voice, the mod voice and the buffer's return all go through the tape delay, then the
     spring, then the compressor. (The buffer's own input is chosen by BWSRC above, before any of this, so no loop
     runs through the effects.) ---- */
  double dry = vca + md + buf_out * ramp_next(&a->out_bf);

  /* 1) TAPE DELAY: a line with, in its feedback loop, a lowpass (each echo duller), a trace of hiss, a soft clip,
     and a wobbling read point. Everything in the loop has a gain of at most 1, so even 100 percent feedback holds. */

  /* the tape's wobble moves the read point a few ms, which bends the pitch of the echo; begin_chunk works out how far
     (wow, flutter and drift, scaled by how much tape lies between the heads) and DLYWOB's depth, and we only follow its ramp */
  double wob = ramp_next(&a->wow_flt); /* in samples */

  /* freeze glides (about 10 ms) so engaging it does not click */
  a->dly_frz += (a->dly_frz_target - a->dly_frz) * 0.002;
  if (fabs(a->dly_frz - a->dly_frz_target) < 1e-9)
    a->dly_frz = a->dly_frz_target; /* arrive exactly: the glide alone never quite gets there */
  double frz = a->dly_frz;

  /* read between two samples (linear interpolation); the time itself also glides (DLYTIME is smoothed), so changing
     it bends the echoes like a tape machine whose speed you turn */
  double len = fez_clampd(a->dly_len + wob, 1.0, DLY_SAMPLES - 2.0);
  /* Reading between two samples averages them, which dulls the sound a little on every trip round the loop. That is
     right for an echo but would make a frozen loop slowly fade, so as freeze engages the read point slides onto a
     whole sample, where the read is an exact copy. */
  len -= frz * (len - floor(len + 0.5));
  double rp = a->dly_w - len;
  if (rp < 0) rp += DLY_SAMPLES;
  a->dly_rp = rp; /* remembered only so the screen can draw the read head */
  int i0 = (int)rp;
  if (i0 >= DLY_SAMPLES) i0 -= DLY_SAMPLES; /* a tiny negative rp plus DLY_SAMPLES can round up to exactly DLY_SAMPLES */
  int i1 = i0 + 1 >= DLY_SAMPLES ? 0 : i0 + 1;
  double fr = rp - i0;
  double d_out = a->dly[i0] * (1 - fr) + a->dly[i1] * fr;
  d_out *=
      1.0 -
      (1.0 - frz) *
          ramp_next(
              &a->wob_dip); /* the level dips of flutter: only ever quieter, so the loop's gain stays at most 1; a frozen loop has none */
  /* the loop's two filters: the lowpass (each echo duller) and a 10 Hz DC blocker (so no offset can build up round the loop) */
  double lp = dc_block(&a->dly_dc, onepole_run(&a->dly_damp, a->dly_damp_a, d_out));

  /* Frozen means: the loop is a perfect copy of itself. No input, no hiss, no lowpass or DC blocker, feedback exactly 1, no soft clip
     (the soft clip is what makes ordinary echoes die away, so a frozen loop would fade without this). Each part below is
     blended by frz rather than switched, so the change glides.
     That is only about what goes back onto the tape. What you HEAR still comes through the lowpass (lp), frozen or not:
     the tape holds the hiss unfiltered, and without the lowpass it would leap out the moment you froze the loop. */
  double damped = d_out + (lp - d_out) * (1.0 - frz);
  double g = a->dly_fb_g + (1.0 - a->dly_fb_g) * frz;
  double loop = fez_tanh(damped * g) * (1.0 - frz) + damped * g * frz;
  double hiss = white(a) * a->dly_nz_g * (1.0 - frz);
  a->dly[a->dly_w] = (float)flush_denormal(dry * ramp_next(&a->dly_in) * (1.0 - frz) + hiss +
                                           loop); /* DLYIN scales only what is written into the loop */
  if (++a->dly_w >= DLY_SAMPLES) a->dly_w = 0;
  /* DLYMIX is a true dry/wet crossfade: 0 is the dry sound alone, 1 is the loop alone, so with the loop's input
     closed (DLYIN 0) and MIX at full you hear only what the tape holds. The two gains are cos and sin of the same angle
     (an "equal power" crossfade), so halfway is not 3 dB quieter than either end, as a straight-line crossfade would be. */
  double stage1 = dry * ramp_next(&a->dly_dry) + lp * ramp_next(&a->dly_wet);

  /* 2) SPRING, as a stereo pair. Each tank is a short loop with a chain of allpass filters, which delay low frequencies more
     than high ones, so each echo is a "chirp" like a real spring tank. Both tanks are fed by the delay stage's output, but
     they are tuned differently (see SPR_LEN) and each is also fed a little of the other, so the two ears get related but
     different reverb. Steps: (a) read both tanks, (b) write both loops, (c) blend the two outputs by the width control. */
  double tank[SPR_TANKS];
  if (a->spr_off) tank[0] = tank[1] = 0;              /* SPRMIX at 0: nothing of it would be heard (see begin_chunk) */
  else if (a->spr_type) render_verb(a, stage1, tank); /* SPRTYPE 1: Fezverb in its place, the spring skipped */
  else {
    for (int t = 0; t < SPR_TANKS; t++) { /* (a) */
      /* read the loop SPR_LEN back, less what the diffusers add, plus the slow wobble (between two samples, so it glides) */
      double back = SPR_LEN[t] - SPR_DIFF_LEN[t][0] - SPR_DIFF_LEN[t][1] - SPR_DIFF_LEN[t][2] +
                    ramp_next(&a->spr_wob[t]); /* the wobble, from begin_chunk */
      double rp = a->spr_w - back;
      if (rp < 0) rp += SPR_SAMPLES;
      int i0 = (int)rp;
      double fr = rp - i0;
      if (i0 >= SPR_SAMPLES) i0 -= SPR_SAMPLES;
      int i1 = i0 + 1 >= SPR_SAMPLES ? 0 : i0 + 1;
      double x = a->spr[t][i0] * (1 - fr) + a->spr[t][i1] * fr;
      /* the diffusers: Schroeder allpasses. Each delays by its length D and mixes in -g of its input and +g of its own
         output, which spreads an echo out without colouring it (every frequency passes at the same level). At g 0 each is a
         plain delay of D, which is why the read above is shortened by the three D: at SPRTONE 0 the loop is the old one. */
      for (int k = 0; k < SPR_DIFF; k++) {
        float *ring = a->spr_dif[t][k];
        double delayed = ring[((unsigned)a->spr_dif_w - (unsigned)SPR_DIFF_LEN[t][k]) &
                              (SPR_DIFF_MAX - 1)]; /* a power of two long, so a mask wraps it (as Fezverb's rings) */
        double y = delayed - a->spr_dif_g * x;
        ring[a->spr_dif_w] = (float)flush_denormal(x + a->spr_dif_g * y);
        x = y;
      }
      for (int i = 0; i < SPR_ALLPASS; i++) x = svf_allpass(&a->spr_ap[t][i], &a->spr_ap_c[t][i], x);
      tank[t] = svf_lowpass(&a->spr_svf[t], &a->spr_c[t], x);
    }
    for (int t = 0; t < SPR_TANKS; t++) { /* (b) the loop is the tank's own output mixed with the other's, soft clipped */
      double fed = (1.0 - SPR_CROSS) * tank[t] + SPR_CROSS * tank[1 - t];
      a->spr[t][a->spr_w] = (float)flush_denormal(stage1 + fez_tanh(fed * a->spr_fb_g));
    }
    if (++a->spr_w >= SPR_SAMPLES) a->spr_w = 0;
    if (++a->spr_dif_w >= SPR_DIFF_MAX) a->spr_dif_w = 0;
  }
  /* (c) width by mid and side: mid is what the tanks share, side is how they differ. Width 0 keeps only the mid, so both ears
     hear the same signal (mono); full width gives each ear its own tank. This changes smoothly, with no retuning clicks. */
  double wet_g = ramp_next(&a->spr_wet), wid = ramp_next(&a->spr_wid);
  double mid = 0.5 * (tank[0] + tank[1]), side = 0.5 * (tank[0] - tank[1]) * wid;
  double bus_l = stage1 + (mid + side) * wet_g;
  double bus_r = stage1 + (mid - side) * wet_g;

  /* ---- compressor, master ---- */
  /* compressor: follow the louder ear; above -10 dB (0.316) reduce it so every 8 dB in gives 1 dB out. One detector and one
     gain for both ears, so the compressor never moves the stereo image.
     The gain is r to the power 1/8 - 1 (r: the level over the threshold), which is r^(1/8) / r, and r^(1/8) is three square
     roots in a row (each one halves the power: 1/2, 1/4, 1/8). The same number as pow(r, -7/8), but square root is one
     instruction on the Daisy, where pow() was about 380 cycles, every sample the compressor works. */
  double lvl = fmax(fabs(bus_l), fabs(bus_r));
  a->comp_env += (lvl - a->comp_env) * (lvl > a->comp_env ? a->comp_ka : a->comp_kr);
  const double thr = 0.3162;
  double over = a->comp_env / thr; /* r above */
  double gain = over > 1.0 ? sqrt(sqrt(sqrt(over))) / over : 1.0;
  /* AMP: an "envelope follower". Each sample it moves a fraction of the way towards the current level: a big fraction on the
     way up (5 ms), a small one on the way down (150 ms), so it catches hits and does not flicker between the peaks of a wave.
     Taken after the compressor but before the master level, so the volume knob never changes what a patch decides.
     fmin also turns a NaN into 1, so a bad sample cannot stick in the follower for ever. */
  double amp = fmin(lvl * gain, 1.0);
  a->amp_env += (amp - a->amp_env) * (amp > a->amp_env ? a->amp_ka : a->amp_kr);
  double out_gain = gain * ramp_next(&a->master);
  double l = bus_l * out_gain, r = bus_r * out_gain;

  /* safety: never output NaN, never exceed full scale (a final hard limit protects speakers and ears) */
  /* Counted, so tests and tools can still see that it happened. And the effects are emptied at the next control tick (5 ms): a NaN written
     into the delay or spring would go round their loops for ever, and one in the compressor's follower would switch the
     compressor off for good (a NaN is never "over" the threshold), both until the next patch load. */
  if (!(l == l) || !(r == r)) {
    a->nan_count++;
    l = r = 0;
    s->fx_clear = 1;
  }
  *out_l = fez_clampd(l, -1.0, 1.0);
  *out_r = fez_clampd(r, -1.0, 1.0);
}

/* Fill `out` with interleaved stereo: left, right, left, right ... (2 * frames floats). */
void fez_render_stereo(FezSynth *s, float *out, int frames) {
  Audio *a = &s->audio;
  for (int i = 0; i < frames; i++) {
    if (a->chunk_pos == 0) begin_chunk(s);
    double l, r;
    render_sample(s, &l, &r);
    out[2 * i] = (float)l;
    out[2 * i + 1] = (float)r;
    if (++a->chunk_pos == CHUNK) a->chunk_pos = 0;
  }
}

/* The same sound mixed down to one channel, (left + right) / 2: for the tools and tests that want a mono signal.
   It renders stereo in short pieces and mixes them, so there is one render loop. */
void fez_render(FezSynth *s, float *out, int frames) {
  float lr[2 * 256];
  while (frames > 0) {
    int n = frames < 256 ? frames : 256;
    fez_render_stereo(s, lr, n);
    for (int i = 0; i < n; i++) out[i] = 0.5f * (lr[2 * i] + lr[2 * i + 1]);
    out += n;
    frames -= n;
  }
}
