/* See filters.h. Only the coefficient functions live here: they run once a chunk, not once a sample. The per-sample
   steps are inline functions in filters.h, so each costs a few instructions instead of a function call. */
#include "filters.h"
#include "rate.h"           /* FEZ_SAMPLE_RATE */
#include <math.h>

/* Keep cutoffs below about 0.45 of the sample rate, where the maths for tan() and exp() stays well behaved. */
static double limit_hz(double hz) {
  double top = 0.45 * FEZ_SAMPLE_RATE;
  return hz < 1 ? 1 : hz > top ? top : hz;
}

/* ---------------------------------------------------------------- one-pole */

/* A one-pole lowpass moves a fixed fraction `a` of the remaining distance to the input each sample.
   For cutoff f, a = 1 - e^(-2 pi f / sample rate). */
double onepole_coef(double hz) { return 1.0 - exp(-2.0 * FEZ_PI * limit_hz(hz) / FEZ_SAMPLE_RATE); }

/* ---------------------------------------------------------------- state-variable filter */

/* Two integrators in a loop. g = tan(pi f / sr) "pre-warps" the cutoff so it lands exactly on f even near the
   top of the spectrum; a1..a3 fold the loop's algebra into three constants so each sample needs only a few
   multiplies. q = 0.707 is the flattest lowpass (no peak, so its gain never exceeds 1). */
void svf_coef(SvfCoef *c, double hz, double q) {
  double g = tan(FEZ_PI * limit_hz(hz) / FEZ_SAMPLE_RATE);
  c->k = 1.0 / q;
  c->a1 = 1.0 / (1.0 + g * (g + c->k));
  c->a2 = g * c->a1;
  c->a3 = g * c->a2;
}

/* ---------------------------------------------------------------- ladder */

/* See ladder_run in filters.h for how the four stages use these. */
void ladder_coef(LadderCoef *c, double hz, double resonance) {
  double g = tan(FEZ_PI * limit_hz(hz) / FEZ_SAMPLE_RATE);
  c->G = g / (1.0 + g);
  c->g1 = 1.0 / (1.0 + g);
  c->k = 4.1 * (resonance < 0 ? 0 : resonance > 1 ? 1 : resonance);
  c->G2 = c->G * c->G;                                   /* the powers of G that ladder_run needs, here once a chunk ... */
  c->G3 = c->G2 * c->G;
  c->inv = 1.0 / (1.0 + c->k * c->G2 * c->G2);           /* ... and the loop's divide as a reciprocal (a divide costs ~40 cycles) */
}
