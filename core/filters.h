/* The filters. Three kinds, each a few lines, with no tables and no allocation.

   one-pole   6 dB per octave lowpass. The vactrol lowpass gate and the delay damper use it.
   svf        2-pole state-variable filter (a "topology-preserving transform" design by Zavalishin). Stays
              stable while its cutoff is modulated. Gives lowpass or allpass. Noise tone and spring use it.
   ladder     4-pole, 24 dB per octave, Moog style, with resonance and gentle saturation. The mod voice uses it.

   Every coefficient function takes a frequency in hertz; coefficients are computed once per chunk of samples,
   not per sample, except where noted (they are in filters.c).

   The per-sample steps are "static inline" functions here in the header rather than in filters.c. A function in another
   .c file is a real call every time (the compiler cannot see its body), and the sound code makes about a hundred of
   these small steps a sample. Measured on the Daisy, the calls alone took about a tenth of the time. With the body in the
   header, the compiler copies it into each place it is used, which is free for functions this short. */
#ifndef FEZ_FILTERS_H
#define FEZ_FILTERS_H

#include "fastmath.h"                                    /* fez_tanh */
#include "rate.h"                                        /* FEZ_SAMPLE_RATE */

#define FEZ_PI 3.14159265358979323846                    /* the one pi of the core */

/* x held to lo..hi (fez_clamp's twin for doubles).
   fmax and fmin rather than comparisons: the Daisy's processor has an instruction for each, while a compare makes it wait
   for the FPU to hand its result over before it can branch. One difference: a NaN comes out as lo, not as NaN. */
static inline double fez_clampd(double x, double lo, double hi) { return fmin(fmax(x, lo), hi); }

/* Replace tiny numbers with zero. Filters in feedback loops decay toward zero forever, and a desktop processor slows
   to a crawl on the "denormal" numbers near it.
   FEZ_HW_FLUSH (set by the Daisy build, h7/Makefile): the processor itself turns denormals into zero (its FPU's
   "flush to zero" bit, set in h7/fez_h7.cpp), so this check is not needed there. It is not free: about 40 of them a
   sample took a tenth of the Daisy's time, because a double compare stalls the processor while the FPU hands its
   result over. */
#ifdef FEZ_HW_FLUSH
static inline double flush_denormal(double x) { return x; }
#else
static inline double flush_denormal(double x) { return fabs(x) < 1e-20 ? 0.0 : x; }
#endif

/* ---- one-pole lowpass ---- */
typedef struct { double y; } OnePole;
double onepole_coef(double hz);                          /* a in y += a * (x - y) */
static inline double onepole_run(OnePole *f, double a, double x) {
  f->y += a * (x - f->y);
  f->y = flush_denormal(f->y);
  return f->y;
}

/* ---- DC blocker: a highpass at 10 Hz ----
   The input minus a one-pole lowpass of it: what is left is everything except the slowest drift. In a feedback loop it
   stops a constant offset building up: a loop with any gain can grow a tiny offset until the soft clip pins it at full
   scale, and the tape then holds a flat line (silence you cannot hear, but it takes up all the headroom). 10 Hz is below
   anything heard. The OnePole holds the lowpass's state.
   The coefficient: for a cutoff this far below the sample rate, 1 - e^(-w) is w to within 0.1 percent, so the plain
   2 pi f / sample rate does, and the compiler folds it to a constant (no exp() per sample). */
static inline double dc_block(OnePole *f, double x) { return x - onepole_run(f, 2.0 * FEZ_PI * 10.0 / FEZ_SAMPLE_RATE, x); }

/* ---- state-variable filter ---- */
/* In float, not double: plenty for a filter at audio rates, and the Daisy's processor does float arithmetic in about half
   the time (16 of these run every sample). */
typedef struct { float ic1, ic2; } Svf;                  /* the two integrator states */
typedef struct { float a1, a2, a3, k; } SvfCoef;         /* k = 1/Q: damping */
void svf_coef(SvfCoef *c, double hz, double q);

/* One step of the filter. Returns the lowpass output; *bp gets the bandpass. */
static inline float svf_step(Svf *f, const SvfCoef *c, float x, float *bp) {
  float v3 = x - f->ic2;
  float v1 = c->a1 * f->ic1 + c->a2 * v3;
  float v2 = f->ic2 + c->a2 * f->ic1 + c->a3 * v3;
  f->ic1 = (float)flush_denormal(2.0f * v1 - f->ic1);
  f->ic2 = (float)flush_denormal(2.0f * v2 - f->ic2);
  *bp = v1;
  return v2;
}

static inline double svf_lowpass(Svf *f, const SvfCoef *c, double x) { float bp; return svf_step(f, c, (float)x, &bp); }

/* An allpass passes every frequency at full level but shifts the phase around its centre. Lowpass + highpass
   - k*bandpass ... which simplifies to x - 2k*bandpass. */
static inline double svf_allpass(Svf *f, const SvfCoef *c, double x) {
  float bp, xf = (float)x;
  svf_step(f, c, xf, &bp);
  return xf - 2.0f * c->k * bp;
}

/* ---- Moog-style ladder ---- */
typedef struct { double s[4]; } Ladder;                  /* one state per pole */
typedef struct { double G, g1, k, G2, G3, inv; } LadderCoef;   /* G2, G3 and inv = 1 / (1 + k G^4): worked out once per chunk, not per sample */
/* resonance 0..1 maps to feedback 0..4.1. Feedback 4 is where the loop would sustain by itself, so the top of
   the range self-oscillates; the input saturation keeps the level bounded. */
void ladder_coef(LadderCoef *c, double hz, double resonance);

/* Four one-pole stages in a row, with the output fed back to the input (negative feedback of strength k).
   The feedback is what makes it resonate. Each stage is a "trapezoidal" one-pole: y = G*x + (1-G)*state with
   G = g/(1+g), g = tan(pi f / sr). Because every stage depends on the one before, the whole chain's response
   to the input right now is G^4; the rest comes from the stored states. That lets us solve the feedback loop
   exactly instead of guessing with a one-sample delay (which would detune the resonance). */
static inline double ladder_run(Ladder *f, const LadderCoef *c, double x) {
  double G = c->G, g1 = c->g1;
  /* what the four stages would output with zero input, from their stored states */
  double b1 = f->s[0] * g1, b2 = f->s[1] * g1, b3 = f->s[2] * g1, b4 = f->s[3] * g1;
  double rest = c->G3 * b1 + c->G2 * b2 + G * b3 + b4;
  /* solve u = x - k * y4 for the stage input u, where y4 = G^4 u + rest; the divide by 1 + k G^4 is a multiply by c->inv */
  double u = (x - c->k * rest) * c->inv;
  u = fez_tanh(u);                                   /* saturation: keeps resonance bounded and adds a little warmth */
  double in = u;
  for (int i = 0; i < 4; i++) {                      /* run the four stages and update their states */
    double v = (in - f->s[i]) * G;
    double y = v + f->s[i];
    f->s[i] = flush_denormal(y + v);
    in = y;
  }
  return in;
}

#endif
