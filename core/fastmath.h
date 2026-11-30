/* Cheap stand-ins for sin() and tanh(), for the per-sample sound code.

   Why: the C library's sin() and tanh() are written to be exact to the last bit for any input, which costs 150 to 300
   processor cycles each on the Daisy's Cortex-M7 (measured: tools/h7.sh m). The sound needs a few of them every sample,
   at 48000 samples a second. These versions take 15 to 30 cycles and are accurate far below anything audible (checked
   against the library on a desktop: sine within 2e-7, tanh within 1e-4).

   Both are plain polynomials: a few multiplies and adds, and one divide for tanh. */
#ifndef FEZ_FASTMATH_H
#define FEZ_FASTMATH_H

#include <math.h>   /* floor */

/* sin(2 pi x), for any x: x is in cycles (turns), so x = 0.25 is the top of the wave.
   How:
   1. Keep only the part of x that matters: r = x minus the nearest whole number, so -0.5..0.5 (one cycle centred on 0).
      This step is in double, as phases are; the rest is in float, which is faster and plenty for a sample.
   2. Fold r into -0.25..0.25 (a quarter cycle each side of 0), using sin(half a turn - a) = sin(a). There the series
      below converges quickly.
   3. The Taylor series z - z^3/3! + z^5/5! ... up to z^11, with z = 2 pi r (at most pi/2). Its error there is about 1e-7.
      The series is written "nested" (Horner's form: z * (1 + z2 * (a + z2 * (b + ...)))), which needs one multiply and
      one add per term. Each fraction is a constant the compiler works out once: written as a multiply, not a divide,
      since a divide by a variable costs as much as the rest of the line. */
static inline double fez_sin2pi(double x) {
  float r = (float)(x - floor(x + 0.5));                                   /* 1 */
  if (r > 0.25f) r = 0.5f - r; else if (r < -0.25f) r = -0.5f - r;         /* 2 */
  float z = r * 6.28318531f, z2 = z * z;                                   /* 3 */
  return z * (1 + z2 * (-1 / 6.f + z2 * (1 / 120.f + z2 * (-1 / 5040.f + z2 * (1 / 362880.f - z2 * (1 / 39916800.f))))));
}

/* cos(2 pi x): the same wave a quarter turn on. */
static inline double fez_cos2pi(double x) { return fez_sin2pi(x + 0.25); }

/* tanh(x), the soft clip: about x for small x, bending smoothly to +-1.
   A Pade approximant: a ratio of two polynomials, chosen so that it matches tanh's own series as far as these terms go.
   It reaches 1 at x = 4.97, so beyond that it is held at +-1. It never gains (|result| <= |x|) and never passes 1, which
   matters because it sits in feedback loops at full feedback. */
static inline double fez_tanh(double xd) {
  float x = (float)xd;
  if (x > 4.97f) return 1;
  if (x < -4.97f) return -1;
  float x2 = x * x;
  return x * (135135.f + x2 * (17325.f + x2 * (378.f + x2))) / (135135.f + x2 * (62370.f + x2 * (3150.f + 28.f * x2)));
}

#endif
