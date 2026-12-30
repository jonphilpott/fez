/* Audio tests for the stereo spring. These do not judge how it sounds (only ears can); they catch the failures a machine can see:
   a mono spring that was meant to be stereo, a wide one that is not, loops that grow without bound, NaN. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fez.h"
#include "test.h"
#include "regview.h"
#include "scales.h"
#include "buf.h"
#include "reg_names.h"

static FezSynth s;
static float lr[2 * 4800];

/* The treble (energy of the second difference) of a full-wet delay carrying nothing but its own tape hiss. */
static double hiss_treble(int freeze) {
  fez_init(&s, 1);
  fez_reg_write(&s, REG_DLYMIX, 32767);
  fez_reg_write(&s, REG_DLYNZ, 32767);
  fez_reg_write(&s, REG_DLYLP, 16000);
  for (int i = 0; i < 20; i++) fez_render_stereo(&s, lr, 4800); /* 2 s: the hiss is on the tape */
  if (freeze) fez_reg_write(&s, REG_DLYFRZ, 32767);
  double sum = 0;
  for (int i = 0; i < 10; i++) {
    fez_render_stereo(&s, lr, 4800);
    for (int k = 2; k < 4800; k++) {
      double d = lr[2 * k] - 2.0 * lr[2 * k - 2] + lr[2 * k - 4];
      sum += d * d;
    }
  }
  return sum;
}

/* Set up a plain voice into the spring only: no tape delay echo, the spring wet and its feedback as given. */
static void spring_patch(int sprmix, int sprdec, int sprwid) {
  fez_init(&s, 1);
  fez_load_blank(&s); /* nothing playing but the note each test plays, so a tail can be measured */
  fez_reg_write(&s, REG_MIXCX, 20000);
  fez_reg_write(&s, REG_CUTOFF, 32767);
  fez_reg_write(&s, REG_FOLD, 0);
  fez_reg_write(&s, REG_FMAMT, 0);
  fez_reg_write(&s, REG_ATK, 0);
  fez_reg_write(&s, REG_REL, 24000);
  fez_reg_write(&s, REG_DLYMIX, 0);
  fez_reg_write(&s, REG_DLYIN, 0);
  fez_reg_write(&s, REG_SPRMIX, sprmix);
  fez_reg_write(&s, REG_SPRDEC, sprdec);
  fez_reg_write(&s, REG_SPRWID, sprwid);
}

/* Play a note for `blocks` blocks of 4800 frames; report the largest left-right difference, the peak, and whether anything was NaN. */
static void run(int blocks, double *diff, double *peak, int *bad) {
  *diff = *peak = 0;
  *bad = 0;
  fez_note_on(&s, 57);
  for (int b = 0; b < blocks; b++) {
    if (b == 4) fez_note_off(&s, 57); /* let the spring ring on its own after the note */
    fez_render_stereo(&s, lr, 4800);
    for (int i = 0; i < 4800; i++) {
      double l = lr[2 * i], r = lr[2 * i + 1];
      if (s.audio.nan_count) *bad = 1; /* the core silences NaN, but counts it */
      if (fabs(l - r) > *diff) *diff = fabs(l - r);
      if (fabs(l) > *peak) *peak = fabs(l);
      if (fabs(r) > *peak) *peak = fabs(r);
    }
  }
}

/* The loudest sample of one more second with no note: what is left of a tail. */
static void run_tail(double *peak) {
  *peak = 0;
  for (int b = 0; b < 10; b++) {
    fez_render_stereo(&s, lr, 4800);
    for (int i = 0; i < 2 * 4800; i++)
      if (fabs(lr[i]) > *peak) *peak = fabs(lr[i]);
  }
}

static double gate_peak_from(int level, int fire, int blocks, int from);
static double gate_peak(int level, int fire, int blocks) { return gate_peak_from(level, fire, blocks, blocks - 2); }
/* The loudest sample in `blocks` blocks of 4800 frames, after the voice has been set up and (optionally) the gate fired once. */
static double gate_peak_from(int level, int fire, int blocks, int from) {
  fez_init(&s, 1);
  fez_load_blank(&s);
  fez_reg_write(&s, REG_MIXCX, 20000);
  fez_reg_write(&s, REG_CUTOFF, 32767);
  fez_reg_write(&s, REG_FOLD, 0);
  fez_reg_write(&s, REG_FMAMT, 0);
  fez_reg_write(&s, REG_DLYMIX, 0);
  fez_reg_write(&s, REG_SPRMIX, 0);
  fez_reg_write(&s, REG_ATK, 0);
  fez_reg_write(&s, REG_REL, 4000); /* a short envelope, so a fired gate has faded before the end */
  fez_reg_write(&s, REG_LPG, level);
  if (fire) fez_reg_write(&s, REG_GATE, 1);
  double peak = 0;
  for (int b = 0; b < blocks; b++) {
    fez_render_stereo(&s, lr, 4800);
    if (b < from)
      continue; /* the last two blocks are measured once any fired envelope is long gone; the first two catch the envelope */
    for (int i = 0; i < 4800; i++) {
      double l = fabs(lr[2 * i]);
      if (l > peak) peak = l;
    }
  }
  return peak;
}

/* The tape's wobble: how far the delay's read point moves (rms, in samples) over `seconds` of audio, with DLYWOB at full and the
   delay `delay_sec` long. It is read from the ramp begin_chunk sets once a chunk, so each call to fez_render is one chunk. */
static double wobble_rms(double delay_sec, double seconds) {
  static float one[CHUNK];
  fez_init(&s, 5);
  fez_load_blank(&s);
  fez_reg_write(&s, REG_DLYWOB, 32767);
  fez_reg_write(&s, REG_DLYTIME, (int)(delay_sec / 12.0 * 32767 + 0.5));
  fez_reg_write(&s, REG_DLYMIX, 16000);
  double sum2 = 0;
  long n = 0;
  for (long c = 0; c < (long)(seconds * FEZ_SAMPLE_RATE / CHUNK); c++) {
    fez_render(&s, one, CHUNK);
    if (c > 5 * FEZ_SAMPLE_RATE / CHUNK) {
      sum2 += s.audio.wow_flt.cur * s.audio.wow_flt.cur;
      n++;
    } /* skip the first 5 s: the total is still building */
  }
  return sqrt(sum2 / n);
}

void test_audio(void) {
  double diff, peak;
  int bad;

  /* The buffer's feedback cannot latch onto a constant: a steady offset in, full feedback, a tap reading it back. Without
     the DC blocker the tape climbs until the soft clip pins it near 1. */
  {
    static BufEngine e;
    static float store[BUF_SAMPLES];
    buf_init(&e, store);
    BufCfg c = e.c;
    /* Sleeping readers must leave the write head and the one-shot countdown running. */
    buf_process(&e, 0);
    buf_record(&e);
    int left = e.rec_left;
    buf_process(&e, 0.25);
    CHECK(e.wp == 2 && store[1] == 0.25f && e.rec_left == left - 1, "recording advances with every reader asleep");

    /* Wake a tap, shorten the tape, then move the tap to the opposite end. The target
       follows each change but the read head still glides one sample at a time. */
    c.v[0].lvl = 32767;
    c.v[0].flags = 1;
    c.v[0].pos = 32767;
    buf_set_cfg(&e, &c);
    buf_process(&e, 0);
    CHECK(e.vo[0].off_s == e.len - 2, "a level wakes a tap at the far limit");
    double old = e.vo[0].off_s;
    c.ms = 100;
    buf_set_cfg(&e, &c);
    buf_process(&e, 0);
    CHECK(e.vo[0].off_s == old + (e.len - 2 - old) * e.k_off, "a tape resize updates the tap target");
    old = e.vo[0].off_s;
    c.v[0].pos = 0;
    buf_set_cfg(&e, &c);
    buf_process(&e, 0);
    CHECK(e.vo[0].off_s == old + (2 - old) * e.k_off, "a tap glides toward the near limit");

    /* Measure the same point in a grain with each window and their halfway mix. */
    double level[3];
    c.v[0].len = 20;
    c.v[0].flags = 0;
    c.v[0].pos = 16000; /* a grain well away from the write head (which is ducked) */
    for (int i = 0; i < 3; i++) {
      c.win = i * 0.5;
      buf_set_cfg(&e, &c);
      buf_stop(&e, 1); /* a grain still playing would fade out first, not restart */
      buf_trig(&e, 1);
      for (int j = 0; j <= FEZ_SAMPLE_RATE / 1000; j++) buf_process(&e, 0);
      level[i] = e.vo[0].env;
    }
    CHECK(level[0] == 0.5 && level[2] > 0 && level[2] < 0.1, "rectangular fade and Hann window at 1 ms");
    CHECK(level[1] == (level[0] + level[2]) * 0.5, "the halfway grain window blends both endpoints");

    /* A grain right at the write head is ducked: silent there, full level well away. */
    c.win = 1;
    c.v[0].pos = 0;
    e.wp = 0;
    buf_set_cfg(&e, &c);
    buf_stop(&e, 1);
    buf_trig(&e, 1);
    for (int j = 0; j < 200; j++) buf_process(&e, 0); /* same speed as the head: it stays beside it, window well open */
    CHECK(e.vo[0].env < 0.01, "a grain beside the write head is ducked");
    c.v[0].pos = 16000;

    /* Retriggering a playing grain fades it out over the declick time, then restarts it: no one-sample jump. */
    c.win = 1;
    buf_set_cfg(&e, &c);
    buf_stop(&e, 1);
    buf_trig(&e, 1);
    for (int j = 0; j < 500; j++) buf_process(&e, 0);
    double before = e.vo[0].env, rem_before = e.vo[0].rem;
    buf_trig(&e, 1);
    buf_process(&e, 0);
    CHECK(e.vo[0].rem < rem_before && fabs(e.vo[0].env - before) < 0.05, "a retrigger fades the playing grain, no jump");
    for (int j = 0; j < (int)e.declick + 2; j++) buf_process(&e, 0);
    CHECK(e.vo[0].on && e.vo[0].rem > e.vo[0].tot - e.declick - 4 && e.vo[0].kill == 0,
          "then the grain restarts from its start");

    buf_init(&e, store);
    c = e.c;
    c.ms = 100;
    c.fb = 1;
    c.v[0].flags = 1;
    c.v[0].pos = 16384;
    c.v[0].lvl = 32767;
    c.v[0].len = 0;
    buf_set_cfg(&e, &c);
    double worst = 0;
    for (int i = 0; i < 2 * FEZ_SAMPLE_RATE; i++) buf_process(&e, 0.05);
    for (int i = 0; i < e.len; i++) worst = fmax(worst, fabs(e.buf[i]));
    CHECK(worst < 0.2, "buffer feedback does not build a DC offset up to full scale");
  }

  /* LPG has its own small vactrol: a jump written by a block opens over a few ms and closes more slowly, never at once */
  {
    static float buf[2 * 4800];
    fez_init(&s, 1);
    fez_load_blank(&s);
    fez_reg_write(&s, REG_LPG, 32767);
    fez_render_stereo(&s, buf, 48); /* 1 ms */
    double one_ms = s.audio.gate.hold;
    fez_render_stereo(&s, buf, 1440); /* 31 ms in all */
    double open = s.audio.gate.hold;
    fez_reg_write(&s, REG_LPG, 0);
    fez_render_stereo(&s, buf, 1440); /* 30 ms later */
    CHECK(one_ms < 0.3 && open > 0.99 && s.audio.gate.hold > 0.4 && s.audio.gate.hold < 0.7,
          "LPG opens in a few ms and closes over tens of ms");
  }

  /* A one-shot writes over BWLEN of the tape from where the head is, and keeps the rest (it used to empty the whole tape
     and start from the top) */
  {
    static float buf[2 * 4800];
    fez_init(&s, 1);
    fez_load_blank(&s);
    fez_reg_write(&s, REG_BUFMS, 100);
    fez_reg_write(&s, REG_BWSRC, 1);                              /* the raw oscillator, a drone */
    for (int i = 0; i < 4; i++) fez_render_stereo(&s, buf, 4800); /* 0.4 s: the 0.1 s tape (4800 samples) is full of it */
    fez_render_stereo(&s, buf, 1200); /* then a quarter more, so the head is not near the start */
    const BufEngine *b = &s.audio.buf;
    int start = b->wp, full = 1;
    for (int i = 0; i < b->len; i++) full &= b->buf[i] != 0;
    fez_reg_write(&s, REG_BIN, 0);
    fez_reg_write(&s, REG_BWLEN, 16384); /* record silence over half the tape */
    fez_reg_write(&s, REG_BWTRIG, 1);
    for (int i = 0; i < 4; i++) fez_render_stereo(&s, buf, 4800);
    int silent = 1, kept = 1, margin = 40; /* the event lands at the next chunk: allow a few samples */
    for (int k = margin; k < b->len / 2 - margin; k++) silent &= b->buf[(start + k) % b->len] == 0;
    for (int k = b->len / 2 + margin; k < b->len - margin; k++) kept &= b->buf[(start + k) % b->len] != 0;
    CHECK(start != 0 && full && silent && kept, "a one-shot overwrites the stretch after the head and leaves the rest");
    /* After the one-shot the head is frozen though BWMODE still says 1. Writing 1 again must start it: it used to follow only a
       change of value, so the head stayed frozen and BWSTAT said it ran. */
    CHECK(s.mem[REG_BWMODE] == 1 && b->state == 0 && fez_reg_read(&s, REG_BWSTAT) == 0,
          "after a one-shot the head is frozen");
    fez_reg_write(&s, REG_BWMODE, 1);
    fez_render_stereo(&s, buf, 480);
    CHECK(b->state == 1 && fez_reg_read(&s, REG_BWSTAT) == 1, "1 BWMODE ! after a one-shot starts the head again");
  }

  /* BWPOS is where the write head really is. It used to be counted apart from the head, and the two came apart when the tape
     was emptied or its length changed. */
  {
    static float buf[4800];
    const BufEngine *b = &s.audio.buf;
    fez_init(&s, 1);
    for (int i = 0; i < 11; i++) fez_render(&s, buf, 4800);
    fez_clear_buffer(&s);
    fez_render(&s, buf, 4800);
    CHECK(b->wp > 0 && abs(fez_reg_read(&s, REG_BWPOS) - (int)(32767.0 * b->wp / b->len)) <= 1,
          "BWPOS follows the head after the tape is emptied");
    fez_reg_write(&s, REG_BUFMS, 3000);
    for (int i = 0; i < 7; i++) fez_render(&s, buf, 4800);
    CHECK(b->len == 144000 && abs(fez_reg_read(&s, REG_BWPOS) - (int)(32767.0 * b->wp / b->len)) <= 1,
          "BWPOS follows the head after the tape's length changes");
  }

  /* The mod voice's own lowpass gate: shut until MDGATE pings it or MDLPG holds it, and independent of the main voice */
  {
    static float buf[48000];
    double peak[3], tail = 0; /* shut; pinged; held */
    int env_moved = 0;
    for (int k = 0; k < 3; k++) {
      fez_init(&s, 1);
      fez_load_blank(&s);
      fez_reg_write(&s, REG_MDLVL, 32767);
      fez_reg_write(&s, REG_MDREL, 4000);
      if (k == 1) fez_reg_write(&s, REG_MDGATE, 1);
      if (k == 2) fez_reg_write(&s, REG_MDLPG, 32767);
      fez_render(&s, buf, 48000);
      peak[k] = 0;
      for (int i = 0; i < 48000; i++) peak[k] = fmax(peak[k], fabsf(buf[i]));
      if (k == 1)
        for (int i = 43200; i < 48000; i++) tail = fmax(tail, fabsf(buf[i]));
      env_moved |= fez_reg_read(&s, REG_ENV) != 0 || s.audio.gate.yf > 0;
    }
    CHECK(peak[0] < 1e-4, "mod voice: its gate is shut with no MDGATE and MDLPG 0");
    CHECK(peak[1] > 0.05 && tail < 0.01, "mod voice: MDGATE pings it, and it dies away");
    CHECK(peak[2] > 0.05, "mod voice: MDLPG holds it open");
    CHECK(!env_moved, "MDGATE fires neither ENV nor the main voice's gate");
  }

  /* A patch load ends the last patch's gate: with a long attack, the gate used to go on opening in the new patch */
  {
    static float buf[4800];
    fez_init(&s, 1);
    fez_reg_write(&s, REG_ATK, 32767);
    fez_reg_write(&s, REG_GATE, 1);
    for (int i = 0; i < 3; i++) fez_render(&s, buf, 4800);
    CHECK(s.audio.gate.led_left > 0, "a long attack is still opening the gate");
    fez_load_blank(&s);
    float loudest = 0;
    for (int i = 0; i < 10; i++) {
      fez_render(&s, buf, 4800);
      for (int k = 0; k < 4800; k++) loudest = fmaxf(loudest, fabsf(buf[k]));
    }
    CHECK(loudest < 1e-6f, "a patch loaded during a gate starts silent");
  }

  /* BWKP (keep) is the level of the old tape under the head, added to the new sound: 0 overwrites, full with nothing new
     leaves the tape as it was (below 0.8, where the soft clip does nothing), and full with a loud input stays bounded */
  {
    static float buf[2 * 4800], a[4800];
    fez_init(&s, 1);
    fez_load_blank(&s);
    fez_reg_write(&s, REG_BUFMS, 100);
    fez_reg_write(&s, REG_BWSRC, 1);
    fez_reg_write(&s, REG_BIN, 16384);
    for (int i = 0; i < 4; i++) fez_render_stereo(&s, buf, 4800); /* the tape holds a drone at half level */
    fez_reg_write(&s, REG_BWMODE, 0);                             /* freeze the head, and look at the tape */
    fez_render_stereo(&s, buf, 480);
    const BufEngine *e = &s.audio.buf;
    for (int i = 0; i < e->len && i < 4800; i++) a[i] = e->buf[i];
    fez_reg_write(&s, REG_BWKP, 32767);
    fez_reg_write(&s, REG_BIN, 0); /* full keep; the new sound is silence */
    fez_reg_write(&s, REG_BWMODE, 1);
    for (int i = 0; i < 4; i++) fez_render_stereo(&s, buf, 4800);
    int same = 1;
    for (int i = 0; i < e->len && i < 4800; i++) same &= e->buf[i] == a[i];
    CHECK(same, "BWKP at full, BIN 0: the tape is exactly as it was");
    fez_reg_write(&s, REG_BIN, 32767); /* sound on sound, full level, many passes */
    for (int i = 0; i < 40; i++) fez_render_stereo(&s, buf, 4800);
    float peak = 0;
    for (int i = 0; i < e->len; i++) peak = fmaxf(peak, fabsf(e->buf[i]));
    CHECK(peak > 0.8f && peak < 1.0f, "BWKP at full with a loud input: the layers pile up but stay below 1");
    fez_reg_write(&s, REG_BIN, 0);
    fez_reg_write(&s, REG_BWKP, 0); /* no keep: the silence overwrites */
    for (int i = 0; i < 4; i++) fez_render_stereo(&s, buf, 4800);
    int silent = 1;
    for (int i = 0; i < e->len; i++) silent &= e->buf[i] == 0;
    CHECK(silent, "BWKP at 0 overwrites the tape (silence in, silence out)");
  }

  /* MDTRACK: off, MDPITCH is the mod oscillator's own pitch; on, an interval above PITCH (C4 none, G4 a fifth) */
  {
    static float buf[2 * 4800];
    fez_init(&s, 1);
    fez_load_blank(&s);
    fez_reg_write(&s, REG_PITCH, 69 * 256);
    fez_reg_write(&s, REG_MDPITCH, 67 * 256); /* A4; G4 */
    fez_render_stereo(&s, buf, 4800);
    CHECK(fabs(s.audio.f_md - pitch_hz(67 * 256)) < 0.01, "MDTRACK off: the mod oscillator plays MDPITCH itself (G4)");
    fez_reg_write(&s, REG_MDTRACK, 32767);
    for (int i = 0; i < 10; i++) fez_render_stereo(&s, buf, 4800);
    CHECK(fabs(s.audio.f_md - pitch_hz((69 + 7) * 256)) < 0.01, "MDTRACK on: G4 means a fifth above PITCH (A4 to E5)");
    fez_reg_write(&s, REG_PITCH, 57 * 256); /* A3: the mod oscillator follows */
    for (int i = 0; i < 20; i++) fez_render_stereo(&s, buf, 4800);
    CHECK(fabs(s.audio.f_md - pitch_hz((57 + 7) * 256)) < 0.05, "MDTRACK on: it follows PITCH (A3 to E4)");
    char t[16];
    regview_fmt_interval(t, sizeof t, 67 * 256);
    char u[16];
    regview_fmt_interval(u, sizeof u, 48 * 256);
    CHECK(!strcmp(t, "+7st") && !strcmp(u, "-12st"), "the interval reads +7st for G4 and -12st for C3");
  }

  spring_patch(0, 16000, 32767); /* spring off: the two ears carry the very same signal */
  run(8, &diff, &peak, &bad);
  CHECK(diff == 0 && peak > 0.01, "with the spring off, left equals right");

  spring_patch(20000, 16000, 0); /* spring on, width 0: still mono, exactly */
  run(8, &diff, &peak, &bad);
  CHECK(diff == 0 && peak > 0.01, "width 0 gives a mono spring (left equals right)");

  spring_patch(20000, 16000, 32767); /* spring on, width full: two different signals */
  run(8, &diff, &peak, &bad);
  CHECK(diff > 0.005, "full width gives a stereo spring (the ears differ)");

  /* the mono mix is the same sound as the stereo one: fez_render is (left + right) / 2 */
  {
    static float mono[4800];
    static FezSynth t;
    spring_patch(20000, 16000, 32767);
    fez_note_on(&s, 57);
    t = s; /* a copy of the whole synth, so both start in the same state */
    fez_render_stereo(&s, lr, 4800);
    fez_render(&t, mono, 4800);
    double worst = 0;
    for (int i = 0; i < 4800; i++) {
      double d = fabs(mono[i] - 0.5 * (lr[2 * i] + lr[2 * i + 1]));
      if (d > worst) worst = d;
    }
    CHECK(worst < 1e-6, "fez_render is the mono mix of fez_render_stereo");
  }

  /* the loops must stay bounded and finite at their worst settings: feedback full, wet full, width full, a loud note held then released.
     The two tanks feed each other, so this is the case that could run away. */
  spring_patch(32767, 32767, 32767);
  fez_reg_write(&s, REG_MIXCX, 32767);
  run(100, &diff, &peak, &bad); /* 10 seconds */
  CHECK(!bad && peak <= 1.0, "spring at maximum settings stays finite and within full scale");
  for (int tone = 0; tone <= 32767; tone += 32767) { /* both ends of SPRTONE: the old spring, and full diffusion */
    spring_patch(32767, 32767, 32767);
    fez_reg_write(&s, REG_MIXCX, 32767);
    fez_reg_write(&s, REG_SPRTONE, tone);
    run(100, &diff, &peak, &bad);
    CHECK(!bad && peak <= 1.0, tone ? "full SPRTONE at maximum feedback stays finite and within full scale"
                                    : "SPRTONE 0 at maximum feedback likewise");
  }
  /* Fezverb (SPRTYPE on): the same worst case at both sizes, then stereo at full width and mono at none */
  for (int tone = 0; tone <= 32767; tone += 32767) {
    spring_patch(32767, 32767, 32767);
    fez_reg_write(&s, REG_MIXCX, 32767);
    fez_reg_write(&s, REG_SPRTONE, tone);
    fez_reg_write(&s, REG_SPRTYPE, 32767);
    run(100, &diff, &peak, &bad);
    CHECK(!bad && peak <= 1.0, "Fezverb at maximum feedback stays finite and within full scale");
    run_tail(&peak);
    CHECK(peak < 0.001, "and its tail dies away (no feedback runs away round the combs)");
  }
  spring_patch(20000, 16000, 32767);
  fez_reg_write(&s, REG_SPRTYPE, 32767);
  run(10, &diff, &peak, &bad);
  CHECK(diff > 0.005, "Fezverb at full width is stereo (the ears differ)");
  spring_patch(20000, 16000, 0);
  fez_reg_write(&s, REG_SPRTYPE, 32767);
  run(10, &diff, &peak, &bad);
  CHECK(diff == 0 && peak > 0.01, "Fezverb at width 0 is mono (left equals right)");

  /* a patch load empties the spring tails in both tanks. A short release means the voice itself is silent soon after the note
     ends, so anything still heard before the load is the spring ringing, and anything heard after it would be a tail left behind. */
  spring_patch(32767, 32767, 32767);
  fez_reg_write(&s, REG_REL, 0);
  run(8, &diff, &peak, &bad);
  CHECK(peak > 0.05, "the spring is still ringing after the note has ended");
  fez_load_blank(&s);
  fez_reg_write(&s, REG_SPRMIX, 32767);
  fez_render_stereo(&s, lr, 4800); /* the clear is delivered on the next 5 ms control tick: let it land */
  fez_render_stereo(&s, lr, 4800);
  {
    double quiet = 0;
    for (int i = 0; i < 2 * 4800; i++)
      if (fabs(lr[i]) > quiet) quiet = fabs(lr[i]);
    CHECK(quiet < 0.02, "a patch load empties both spring tanks");
  }

  /* The buffer looping back to itself through the gate (MIXBP into the gate, BWSRC 0 taking the gate's output) with BWFB at 0:
     this second feedback path once grew to NaN, which stuck in the gate's filter and silenced the synth until a restart. */
  fez_init(&s, 1);
  fez_load_blank(&s);
  fez_reg_write(&s, REG_MIXCX, 32767);
  fez_reg_write(&s, REG_LPG, 32767);
  fez_reg_write(&s, REG_BWSRC, 0);
  fez_reg_write(&s, REG_BWMODE, 1);
  fez_reg_write(&s, REG_BIN, 32767);
  fez_reg_write(&s, REG_BWFB, 0);
  fez_reg_write(&s, REG_MIXBP, 32767);
  fez_reg_write(&s, REG_GLVL0, 32767);
  fez_reg_write(&s, REG_GPOS0, 300);
  fez_reg_write(&s, REG_GFLG0, 1);
  fez_reg_write(&s, REG_GLVL1, 32767);
  fez_reg_write(&s, REG_GPOS1, 500);
  fez_reg_write(&s, REG_GFLG1, 1);
  for (int b = 0; b < 100; b++) fez_render_stereo(&s, lr, 4800); /* 10 seconds */
  CHECK(s.audio.nan_count == 0, "the buffer looping through the gate stays finite");

  /* What the tape holds for each BWSRC, with MIXCX 0, MDLVL 0 and the main gate shut (no envelope, LPG 0): you hear nothing,
     but 1 and 2 are taken before those levels and before the gate, so they still record. */
  for (int src = 0; src <= 3; src++) {
    fez_init(&s, 1);
    fez_load_blank(&s);
    fez_reg_write(&s, REG_MIXCX, 0);
    fez_reg_write(&s, REG_MDLVL, 0);
    fez_reg_write(&s, REG_MDLPG, 32767); /* the mod voice's own gate is before the tap, unlike its level */
    fez_reg_write(&s, REG_BUFMS, 100);
    fez_reg_write(&s, REG_BWSRC, src);
    for (int b = 0; b < 4; b++) fez_render_stereo(&s, lr, 4800);
    double peak = 0;
    for (int i = 0; i < s.audio.buf.len; i++)
      if (fabs(s.audio.buf.buf[i]) > peak) peak = fabs(s.audio.buf.buf[i]);
    if (src == 0) CHECK(peak < 1e-6, "BWSRC 0, the voice after the gate: the gate is shut, so the tape is silent");
    if (src == 1) CHECK(peak > 0.5, "BWSRC 1, the raw oscillator: recorded at full level with MIXCX 0 and the gate shut");
    if (src == 2) CHECK(peak > 0.05, "BWSRC 2, the mod voice before MDLVL: recorded with MDLVL 0");
    if (src == 3) CHECK(peak < 1e-6, "BWSRC 3, the mixer: MIXCX 0 (and MIXMD, MIXNZ 0) leave it silent, so the tape is");
  }

  /* LPG: the gate is open by this much plus whatever the envelope adds */
  CHECK(gate_peak(0, 0, 12) < 0.001, "LPG 0 and no envelope: the gate is shut and the voice is silent");
  CHECK(gate_peak(32767, 0, 12) > 0.02, "LPG full: the gate stays open and the voice drones with no envelope");
  double half = gate_peak(14000, 0, 12), more = gate_peak(30000, 0, 12);
  CHECK(half > 0.001 && more > half, "a higher LPG is louder (and brighter)");
  CHECK(gate_peak(0, 1, 12) < 0.001, "a fired envelope alone has faded to silence by the end of the test");
  CHECK(gate_peak_from(14000, 1, 12, 0) > gate_peak_from(14000, 0, 12, 0) * 1.3,
        "the envelope adds to LPG: a fired gate is louder than the level alone");

  /* freezing must not uncover the hiss: the frozen loop is still heard through the echo lowpass */
  CHECK(hiss_treble(1) < 2 * hiss_treble(0), "a frozen delay is no hissier than a running one");

  /* tape wobble: the read point moves by how far the tape strayed in one delay, so a short echo hardly wobbles and a long one does */
  double w_short = wobble_rms(0.02, 40), w_long = wobble_rms(3.0, 40);
  CHECK(w_short > 0, "the wobble moves the read point");
  CHECK(w_long > 8 * w_short, "a 3 s delay wobbles much more than a 20 ms one (the tape has had time to stray)");
}
