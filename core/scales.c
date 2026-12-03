/* See scales.h. Each function is one formula that maps a 0..32767 register value to a real quantity. */
#include "scales.h"
#include <math.h>

#define FULL 32767.0            /* register full scale */

/* base to the power x, for a fixed base. The same number as pow(base, x), but pow() works out a logarithm of the base every
   call (it cannot know it is fixed), where here the compiler works log(base) out once, as a constant, and only exp() is left:
   about a third of pow()'s cost on the Daisy. Used only by the four that run several times a chunk for the sound (pitch,
   the cutoffs). The rest keep pow(): they run once a tick, and the Lorenz attractor, being chaotic, would take a different
   path from a change in the last digit of its speed. */
static inline double power(double base, double x) { return exp(log(base) * x); }

double atk_sec(double v)   { return 0.001 * pow(10000.0, v / FULL); }
double rel_sec(double v)   { return 0.01 * pow(400.0, v / FULL); }
double slew_sec(double v)  { return 0.001 * pow(5000.0, v / FULL); }
double lfo_hz(double v)    { return 0.01 * pow(2000.0, v / FULL); }   /* 0.01 Hz to 20 Hz (0.05 Hz until 2 Dec 2026; the examples were rescaled to keep their rates) */
double pitch_hz(double p)  { return 440.0 * power(2.0, (p / 256.0 - 69.0) / 12.0); }
double cut_hz(double v)    { return 40.0 * power(350.0, v / FULL); }
double fm_hz(double v)     { return 0.5 * pow(4000.0, v / FULL); }
double nz_hz(double v)     { return 100.0 * power(200.0, v / FULL); }
double fm_depth_hz(double v) { double x = v / FULL; return x * x * 2000.0; }
double lz_units_per_sec(double v) { return 0.2 * pow(1000.0, v / FULL); }
double lz_rho(double v)    { return (60.0 * v) / FULL; }
double dly_sec(double v)   { return 12.0 * v / FULL; }
double dly_lp_hz(double v)  { return 300.0 * power(40.0, v / FULL); }
double dly_fb(double v)    { return v / FULL; }
double spring_fb(double v) { return 0.3 + 0.7 * (v / FULL); }
int cx_shape(int v)     { int s = (v * 3) / 32768; return s > 2 ? 2 : s; }
int md_shape(int v)     { int s = (v * 4) / 32768; return s > 3 ? 3 : s; }
