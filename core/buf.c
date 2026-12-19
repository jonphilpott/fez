/* The buffer device. See buf.h. It makes one call per sample (buf_process), which suits the voice that feeds it
   sample by sample. */
#include "buf.h"
#include "filters.h"   /* flush_denormal, dc_block */
#include <math.h>
#include <string.h>


static double wrap(const BufEngine *e, double p) {
  double n = e->len;
  if (p >= 0 && p < n) return p;                     /* already inside: nearly always, and fmod is slow on small chips */
  p = fmod(p, n);                                    /* fmod keeps the sign of p, so a negative p comes out negative */
  if (p < 0) p += n;
  /* A tiny negative p (say -1e-14) plus n rounds to exactly n in floating point, which is one past the end. */
  return p >= n ? 0 : p;
}

void buf_init(BufEngine *e, float *store) {
  memset(e, 0, sizeof *e);
  e->buf = store;
  memset(e->buf, 0, BUF_SAMPLES * sizeof *e->buf);
  e->state = 1;
  e->c.mode = 1; e->c.bin = 1; e->c.ms = 2000; e->c.bwlen = 32767; e->c.win = 0.5; e->c.pitch = 15360;
  for (int i = 0; i < BUF_VOICES; i++) e->c.v[i].rate = 15360;
  /* k_off: the delay-time slew, about 40 ms, so changing a tap's position glides its pitch like tape.
     k_lvl: level smoothing, about 10 ms, so level changes do not click. Both are one-pole coefficients,
     1 - e^(-1/(tau * sample rate)). */
  e->k_off = 1 - exp(-1.0 / (0.04 * FEZ_SAMPLE_RATE));
  e->k_lvl = 1 - exp(-1.0 / (0.01 * FEZ_SAMPLE_RATE));
  e->declick = fmax(8, floor(0.002 * FEZ_SAMPLE_RATE + 0.5));    /* grain edge fade: 2 ms */
  e->inv_declick = 1 / e->declick;
  e->duck = e->declick;                                          /* quiet zone each side of the write head: 2 ms */
  e->inv_duck = 1 / e->duck;
  buf_set_cfg(e, &e->c);
}

void buf_set_cfg(BufEngine *e, const BufCfg *c) {
  e->c = *c;
  for (int i = 0; i < BUF_VOICES; i++) if (c->v[i].lvl != 0) e->asleep &= ~(1u << i);   /* a level: wake the voice */
  double l = floor(c->ms * (double)FEZ_SAMPLE_RATE / 1000.0 + 0.5);
  if (l < 64) l = 64;
  if (l > BUF_SAMPLES - 16) l = BUF_SAMPLES - 16;
  e->len = (int)l;
  if (e->wp >= e->len) e->wp = 0;
  /* Keep every voice's position inside the buffer, which may just have become shorter: read_at relies on it, so it need
     not check the position itself eight times a sample. */
  for (int i = 0; i < BUF_VOICES; i++) e->vo[i].pos = wrap(e, e->vo[i].pos);
  for (int i = 0; i < BUF_VOICES; i++) {
    const int *flags = &c->v[i].flags;
    double g = (c->v[i].rate - 15360) / 3072.0;               /* 8.8 semitones to octaves; C4 is unity speed */
    if (*flags & 4) g += (c->pitch - 15360) / 3072.0;         /* TRK: follow the voice's pitch */
    g = g < -4 ? -4 : g > 4 ? 4 : g;
    double r = exp2(g);                                       /* 2 to the power g: octaves to a speed */
    if (*flags & 2) r = -r;                                   /* REV: play backwards */
    e->ratio[i] = r;
    /* A relative tap depends on both position and tape length. Leave two samples at each end
       for interpolation. A triggered grain still starts at its exact, unclamped position. */
    double target = c->v[i].pos * (1.0 / 32767.0) * e->len;
    e->tap_target[i] = target < 2 ? 2 : target > e->len - 2 ? e->len - 2 : target;
  }
}

/* A one-shot recording: from wherever the head is now, write over the next BWLEN of the tape, then freeze (the head
   goes on moving, as it always does, but stops writing). The tape is not emptied first: the rest of it stays, so takes
   can be layered over old ones (C on the BUFFER page, or a patch load, still empties it). */
void buf_record(BufEngine *e) {
  e->state = 2;
  double n = floor(e->c.bwlen / 32767.0 * e->len + 0.5);
  e->rec_left = n < 1 ? 1 : (int)n;
}

/* Every write of BWMODE ends here (an EV_MODE event), even one that writes the value it already had: after a one-shot the head
   is frozen while BWMODE still says 1, so "1 BWMODE !" must start it again. (It used to follow only a change of the value,
   which left the head frozen and BWSTAT saying it ran.) 1 runs the head; 0 and 2 freeze it until BWTRIG. */
void buf_set_mode(BufEngine *e) { e->state = e->c.mode == 1 ? 1 : 0; }

/* Where a voice starts: behind the write head (flag REL) or at an absolute position, both given as a fraction. */
static double start_pos(const BufEngine *e, int k) {
  double off = e->c.v[k].pos / 32767.0 * e->len;
  return wrap(e, e->c.v[k].flags & 1 ? e->wp - off : off);
}

/* Start voice i's grain from the beginning: length from GLEN, position from start_pos, window at 0. */
static void grain_start(BufEngine *e, int i) {
  BufVoice *o = &e->vo[i];
  double t = floor(e->c.v[i].len * (double)FEZ_SAMPLE_RATE / 1000.0 + 0.5);
  o->tot = o->rem = t < 8 ? 8 : t;
  o->inv_tot = 1 / o->tot;
  o->pos = start_pos(e, i);
  o->kill = 0;
  o->on = 1;
}

void buf_trig(BufEngine *e, int mask) {
  for (int i = 0; i < BUF_VOICES; i++) {
    if (!((mask >> i) & 1)) continue;
    e->asleep &= ~(1u << i);                                   /* wake it (see BufEngine.asleep) */
    BufVoice *o = &e->vo[i];
    if (e->c.v[i].len > 0) {                                   /* a grain: length in ms */
      /* A grain still playing is not cut off: jumping its window and position in one sample would click. It fades out
         over the declick time (see read_voices) and only then restarts. A second trigger during the fade changes nothing. */
      if (o->on) { if (o->kill == 0) o->kill = (int)e->declick; }
      else grain_start(e, i);
    } else { o->pos = start_pos(e, i); o->started = 1; }       /* a continuous voice: restart the loop */
  }
}

void buf_clear(BufEngine *e) {                                 /* empty the buffer and silence every voice */
  memset(e->buf, 0, BUF_SAMPLES * sizeof *e->buf);
  e->wp = 0;
  e->dc.y = 0;
  for (int i = 0; i < BUF_VOICES; i++) { BufVoice *o = &e->vo[i]; o->on = 0; o->kill = 0; o->started = 0; o->env = 0; o->lvl_s = 0; }
}

void buf_stop(BufEngine *e, int mask) {
  for (int i = 0; i < BUF_VOICES; i++) if ((mask >> i) & 1) { e->vo[i].on = 0; e->vo[i].kill = 0; }
}

/* Read with 4-point Hermite interpolation on the circular buffer: a smooth curve through four neighbouring
   samples, much cleaner than linear interpolation when a voice plays at a fractional speed.
   p must already be inside the buffer (0 <= p < len): every caller passes a voice's wrapped position. */
static double read_at(const BufEngine *e, double p) {
  int n = e->len;
  const float *b = e->buf;
  int i1 = (int)p;                                   /* p is not negative, so this rounds down, as floor() would */
  /* The curve is worked out in float, as the samples are stored: the fraction needs no more than float's seven digits, and
     the Daisy's processor does float arithmetic in about half the time of double (eight voices do this every sample). */
  float f = (float)(p - i1);
  int i0 = i1 == 0 ? n - 1 : i1 - 1, i2 = i1 + 1 >= n ? i1 + 1 - n : i1 + 1, i3 = i2 + 1 >= n ? i2 + 1 - n : i2 + 1;
  float y0 = b[i0], y1 = b[i1], y2 = b[i2], y3 = b[i3];
  float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2 * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
  return ((c3 * f + c2) * f + c1) * f + y1;
}

/* Skip the unused window at either end of GWIN. A playing grain always has 0 < rem <= tot,
   so the distance to the nearer end is already nonnegative. */
static double grain_window(const BufEngine *e, const BufVoice *o) {
  double mix = e->c.win, hann = 0;
  if (mix != 0) {
    double ph = 1 - o->rem * o->inv_tot;
    hann = 0.5 - 0.5 * fez_cos2pi(ph);
    if (mix == 1) return hann;
  }
  double elapsed = o->tot - o->rem;
  double edge = (elapsed < o->rem ? elapsed : o->rem) * e->inv_declick;
  if (edge > 1) edge = 1;
  return mix * hann + (1 - mix) * edge;
}

static double read_voices(BufEngine *e) {
  if (e->asleep == (1u << BUF_VOICES) - 1) return 0;
  const BufCfg *c = &e->c;
  double sum = 0;
  for (int k = 0; k < BUF_VOICES; k++) {
    if ((e->asleep >> k) & 1) continue;                        /* silent: see below. A test of one bit costs next to nothing */
    BufVoice *o = &e->vo[k];
    double lt = c->v[k].lvl * (1.0 / 32767.0);     /* a multiply, not a divide: this runs 8 times a sample */
    /* A silent voice that is staying silent (level 0 and faded out, and not a grain in mid-play) is put to sleep: skipped
       until a level or a trigger wakes it. That is the common case: most patches leave most voices off. The faded level is
       let go to exactly 0 rather than decaying on for seconds far below anything heard. */
    if (lt == 0 && o->lvl_s < 1e-4 && (c->v[k].len == 0 || !o->on)) {
      o->lvl_s = 0; o->env = 0;
      if (c->v[k].len == 0) o->started = 0;
      e->asleep |= 1u << k;
      continue;
    }
    /* flush: decaying toward 0 it would otherwise end as a "denormal", a tiny number that is very slow on Intel chips */
    o->lvl_s = flush_denormal(o->lvl_s + (lt - o->lvl_s) * e->k_lvl);
    if (c->v[k].len == 0) {                                    /* continuous voice: a delay tap, or a free-running loop */
      if (lt == 0 && o->lvl_s < 1e-4) { o->started = 0; o->env = 0; continue; }
      double p;
      if (c->v[k].flags & 1) {                                 /* REL: a delay tap that sits POS behind the head */
        double tgt = e->tap_target[k];
        if (!o->started) { o->off_s = tgt; o->started = 1; }
        o->off_s += (tgt - o->off_s) * e->k_off;               /* glide to the new delay time */
        o->pos = wrap(e, e->wp - o->off_s);
        p = o->pos;
      } else {                                                 /* free-running loop of the buffer */
        if (!o->started) { o->pos = start_pos(e, k); o->started = 1; }
        p = o->pos; o->pos = wrap(e, o->pos + e->ratio[k]);
      }
      o->env = 1;
      sum += read_at(e, p) * o->lvl_s;
    } else if (o->on) {                                        /* grain: windowed one-shot, optionally looping */
      double w = grain_window(e, o);
      if (o->kill > 0) w *= o->kill * e->inv_declick;          /* retriggered: fading out, 1 down to 0 */
      /* Near the write head the tape holds a seam: new sound on one side, old on the other. A grain reading across it would
         click, whatever its window. So it fades out as it nears the head and back in as it leaves. A frozen tape has no seam. */
      if (e->state != 0) {
        float d = fabsf((float)o->pos - (float)e->wp);       /* float: much faster than double on the Daisy; whole samples fit exactly */
        if (d > 0.5f * (float)e->len) d = (float)e->len - d;   /* the shorter way round the circle */
        if (d < (float)e->duck) w *= d * (float)e->inv_duck;
      }
      o->env = w;
      sum += read_at(e, o->pos) * w * o->lvl_s;
      o->pos = wrap(e, o->pos + e->ratio[k]);
      if (--o->rem <= 0) {
        if (c->v[k].flags & 8) { o->rem = o->tot; o->pos = start_pos(e, k); }   /* LOOP: start over */
        else { o->on = 0; o->env = 0; }
      }
      if (o->kill > 0 && (!o->on || --o->kill == 0)) grain_start(e, k);   /* fade done (or grain ended): the retrigger starts */
    } else o->env = 0;
  }
  return sum;
}

double buf_process(BufEngine *e, double x) {
  const BufCfg *c = &e->c;
  double sum = read_voices(e);  /* even with all voices asleep, recording and the head keep going */
  if (e->state != 0) {                                         /* the head writes unless frozen */
    /* The DC blocker sits on the feedback alone: round the loop an offset could otherwise grow until the soft clip below
       pins it, the tape full of -1s. The input is written untouched, so a recording is exact. */
    double w = x * c->bin + dc_block(&e->dc, sum) * c->fb;     /* what is to be written */
    /* KEEP (BWKP): how much of what the tape already holds under the head stays, added to the new sound. 0 = an overwrite,
       full = sound on sound: the old is kept whole and the new laid over it. BIN sets how loud the new layer goes in, so
       the two together make the blend. */
    w += e->buf[e->wp] * c->keep;
    /* Soft clip every write: above 0.8 the signal bends toward 1.0. Feedback is not only BWFB and BWKP: the buffer can
       also loop back to itself through the gate (MIXBP into the gate, and BWSRC 0 taking the gate's output), so the clip
       must not depend on either. Without it that loop grows to infinity, and then NaN, which sticks in the filters.
       ponytail: at full keep a sample above 0.8 is clipped again on every pass, so loud parts of a kept loop sink slowly
       toward 0.8; below 0.8 nothing changes. */
    double a = fabs(w);
    if (a > 0.8) w = (w < 0 ? -1 : 1) * (0.8 + 0.2 * fez_tanh((a - 0.8) * 5.0));
    e->buf[e->wp] = (float)w;
    if (e->state == 2 && --e->rec_left <= 0) e->state = 0;
  }
  if (++e->wp >= e->len) e->wp = 0;
  return sum;
}
