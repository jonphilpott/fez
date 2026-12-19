/* Makes the 30 second portrait demo video (1080x1920, for Instagram): ./demo OUT_DIR [audio]
   It plays a scripted performance on the real synth and the real desktop UI, offline and in lockstep: for every video frame it
   renders the matching 1/30 s of audio, types the next few characters into the editor, and draws the screen. Nothing is faked:
   what you see typed is what makes the sound, and the tiles show the live state.
   Output in OUT_DIR: frames go straight to ffmpeg (video.mp4), audio.wav is written at the end, and ffmpeg joins them (demo.mp4).
   `./demo OUT_DIR audio` skips the pictures (fast) and prints the level of each second, for tuning the music.

   The timeline is a list of steps (see add_*): each has a time in seconds. Typing is spread over time at a given speed. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "desk.h"
#include "wavrec.h"
#include "tables.h"

#define W       1080
#define H       1920
#define FPS     30
#define SECONDS 30
#define FRAMES  (FPS * SECONDS)
#define SIDE_X  60  /* the tiles stop this far from each side (56 per mille of 1080 below) */
#define TOP_Y   170 /* the tiles start here: Instagram puts its own controls over the top 10 percent or so */
#define BAND_Y                                                                                                              \
  1560 /* the caption band starts here: Instagram covers roughly the bottom 20 percent (y > 1536) with the profile name */
#define SCOPE_GAIN 5.0f                    /* display gain for the scope tile (the sound is untouched) */
#define SPF        (FEZ_SAMPLE_RATE / FPS) /* audio samples per video frame: 1600 at 48 kHz */

static FezSynth synth;
static Desk desk;
static float ring[2 * SCOPE_RING];
static unsigned head;
static uint32_t px[W * H];
static float audio[2 * SPF * FRAMES];

/* ---- the piece: every register that shapes the sound is here, set before the performance starts. Nothing is audible until the
   typed code runs (no pulser fires, the drone and the buffer return are at zero), so the screen and the sound arrive together. ---- */
static const char *PIECE =
    "FEZ PATCH 1\n"
    "name Demo\n"
    "level 16384\n"
    "reg PITCH 15360\n"
    /* a soft sine: no FM, little folding, a long attack and a very long release (about 3.5 s) */
    "reg FOLD 1500\n"
    "reg CUTOFF 12000\n"
    "reg ATK 21592\n"
    "reg REL 32000\n"
    "reg LFORATE 10091\n"
    "reg FMAMT 0\n"
    "reg CXBLEND 0\n"
    "reg MIXCX 14000\n"
    /* a roomy, dark delay loop of about 1.8 s, and a long spring */
    "reg DLYTIME 5000\n"
    "reg DLYFB 11000\n"
    "reg DLYMIX 6000\n"
    "reg DLYLP 18000\n"
    "reg SPRMIX 14000\n"
    "reg SPRDEC 24000\n"
    /* the mod voice is a dark bed of noise, silent until the drone line is typed */
    "reg MDNZ 32767\n"
    "reg MDCUT 9000\n"
    "reg MDLVL 0\n"
    /* the buffer: 8 s long, four read voices at unrelated distances behind the write head, silent until its return is raised */
    "reg MIXBF 0\n"
    "reg BWFB 12000\n"
    "reg BWSRC 1\n"
    "reg BUFMS 8000\n"
    "reg GPOS0 11877\n"
    "reg GPOS1 17611\n"
    "reg GPOS2 24984\n"
    "reg GPOS3 31535\n"
    "reg GLVL0 11000\n"
    "reg GLVL1 11000\n"
    "reg GLVL2 11000\n"
    "reg GLVL3 11000\n"
    "reg GFLG0 1\n"
    "reg GFLG1 1\n"
    "reg GFLG2 1\n"
    "reg GFLG3 1\n"
    "lz 4000 15300 4\n";

/* ---- the timeline ---- */
enum { S_BLOCK, S_TYPE, S_APPLY, S_RUN, S_TAB, S_DEVPAGE, S_PULSER, S_REG, S_CAPTION, S_PULSERON };
typedef struct {
  double t;
  int kind;
  int a, b;
  const char *s;
  double cps;
} Step;
static Step steps[200];
static int nsteps;
static int done[200];

static void add(double t, int kind, int a, int b, const char *s, double cps) {
  steps[nsteps] = (Step){t, kind, a, b, s, cps};
  nsteps++;
}
/* Type `text` into block `blk` starting at t, then apply it. Returns the time when applied (so the next step can follow). */
static double add_typed(double t, int blk, const char *text, double cps) {
  add(t, S_BLOCK, blk, 0, NULL, 0);
  add(t, S_TYPE, 0, 0, text, cps);
  double end = t + (double)strlen(text) / cps + 0.35;
  add(end, S_APPLY, 0, 0, NULL, 0);
  return end;
}

/* the typist: one string being spread over time */
static const char *typing;
static double type_t0, type_cps;
static int typed_n;

static const char *caption1;
static uint32_t ink = 0xffd21a; /* the caption colour: amber, or white in the randomtone reel */

/* the index of the Random Tone example, or -1 */
static int rtone_index(void) {
  for (int i = 0; i < PATCH_COUNT; i++)
    if (!strcmp(PATCH_TABLE[i].name, "Random Tone")) return i;
  return -1;
}

static void goto_block(int blk) {
  while (desk.ed.blk < blk) desk_key(&desk, '.', MOD_CTRL);
  while (desk.ed.blk > blk) desk_key(&desk, ',', MOD_CTRL);
}

static void do_step(const Step *s, double t) {
  switch (s->kind) {
  case S_BLOCK: goto_block(s->a); break;
  case S_TYPE:
    typing = s->s;
    type_t0 = t;
    type_cps = s->cps;
    typed_n = 0;
    break;
  case S_APPLY: desk_key(&desk, KEY_ENTER, MOD_CTRL); break; /* Ctrl+Enter: compile the block into the synth */
  case S_RUN: desk_key(&desk, 'r', MOD_CTRL); break;         /* Ctrl+R: run it once */
  case S_TAB: desk.layouts[0].tab[1] = s->a; break;
  case S_DEVPAGE: desk.dev.sub = s->a; break;
  case S_PULSER:
    synth.pulsers[s->a].on = 1;
    fez_reg_write(&synth, REG_PRATE0 + s->a, s->b);
    break;
  case S_PULSERON: synth.pulsers[s->a].on = 1; break;
  case S_REG: fez_reg_write(&synth, s->a, s->b); break;
  case S_CAPTION: caption1 = s->s; break;
  }
}

/* ---- captions, drawn over the bottom band ---- */
#define AMBER ink
#define DIM   0xb0b0b0
static void centre(int y, const char *s, int scale, uint32_t rgb) {
  int w = (int)strlen(s) * GFX_CELL_W * scale;
  gfx_text(&desk.cv, (W - w) / 2, y, s, scale, rgb);
}
static void draw_caption(double t) {
  gfx_fill(&desk.cv, 0, BAND_Y, W, H - BAND_Y, 0x000000);
  gfx_fill(&desk.cv, 0, BAND_Y, W, 2, 0x303030);
  if (t < 3.0) { /* the title */
    centre(BAND_Y + 22, "FEZ", 10, AMBER);
    centre(BAND_Y + 112, "Personal Sound Computer", 4, DIM);
  } else if (t >= 27.0) { /* the end: name and tag line */
    centre(BAND_Y + 14, "FEZ", 7, AMBER);
    centre(BAND_Y + 82, "a forth programmable", 4, DIM);
    centre(BAND_Y + 116, "virtual analog synth engine", 4, DIM);
  } else if (caption1) {
    centre(BAND_Y + 60, caption1, 5, AMBER);
  }
}

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: demo OUT_DIR [audio]\n");
    return 1;
  }
  const char *dir = argv[1];
  int audio_only = 0, grain = 0, rtone = 0, rtype = 0;
  const char *file = NULL; /* a saved patch to play as it is: ./demo OUT_DIR some.fez */
  for (int i = 2; i < argc; i++) {
    size_t n = strlen(argv[i]);
    if (!strcmp(argv[i], "audio")) audio_only = 1;
    if (!strcmp(argv[i], "grainkrell")) grain = 1;
    if (!strcmp(argv[i], "randomtype")) rtone = rtype = 1; /* the same patch, but its two blocks are typed out first */
    if (!strcmp(argv[i], "randomtone")) rtone = 1;         /* the Random Tone example, white ink, scope backdrop on */
    if (n > 4 && !strcmp(argv[i] + n - 4, ".fez")) file = argv[i];
  }
  char path[600];

  /* a patch file is read whole into memory, as the app does (patchfile_read takes text, not a file) */
  static char text[1 << 16];
  PatchInfo finfo;
  if (file) {
    FILE *fp = fopen(file, "rb");
    if (!fp) {
      perror(file);
      return 1;
    }
    size_t n = fread(text, 1, sizeof text - 1, fp);
    fclose(fp);
    text[n] = 0;
  }

  /* ---- the timeline ---- */
  const char *BELLS = "\\ a slow note\n5 RND 5 + 13 COLOUR C2 8 ST + + PITCH !\n1 GATE !";
  const char *LOOP = "\\ let the loop remember\n25000 DLYFB !\n20000 DLYMIX !";
  const char *CHAOS = "\\ a dark bed, moved by chaos\n13000 MDLVL !\nLZX MDCUT 9000 ROUTE\nLZZ CUTOFF 5000 ROUTE";
  const char *PAST = "\\ the past comes back\n20000 MIXBF !";
  if (file) {
    /* a saved patch: no typing, only a tour. Every 6 s the middle tile changes and the editor shows the next block;
       the caption is the patch's name (set after loading, below). */
    static const int TOUR[4][2] = {
        {TAB_BUFFER,  0           },
        {TAB_DEVICES, DEV_CELLULAR},
        {TAB_FX,      0           },
        {TAB_MATRIX,  0           }
    };
    for (int i = 0; i < 4; i++) {
      double t = 3.0 + 6.0 * i;
      add(i ? t : 0.0, S_TAB, TOUR[i][0], 0, NULL, 0);
      if (TOUR[i][0] == TAB_DEVICES) add(t, S_DEVPAGE, TOUR[i][1], 0, NULL, 0);
      add(i ? t : 0.0, S_BLOCK, i, 0, NULL, 0);
    }
  } else if (rtype) {
    /* Random Tone typed out: the patch's own two blocks are blanked in the editor, the voice registers are silenced, and the
       code is typed fast (the typing speed is CPS), each block applied and run when it is complete. A caption changes
       as each part of the code appears, found by where a marker line starts in the text. */
    static char blk0[BLOCK_SRC_MAX], blk1[BLOCK_SRC_MAX];
    snprintf(blk0, sizeof blk0, "%s", PATCH_TABLE[rtone_index()].blocks[0]);
    snprintf(blk1, sizeof blk1, "%s", PATCH_TABLE[rtone_index()].blocks[1]);
    const double CPS = 28;
    add(0.0, S_TAB, TAB_CTRL, 0, NULL, 0);
    double t = 3.0;
    add(t, S_CAPTION, 0, 0, "a loop rolls dice for eight settings", 0);
    double end = add_typed(t, 0, blk0, CPS);
    add(t + (double)(strstr(blk0, "\\ tweak") - blk0) / CPS, S_CAPTION, 0, 0, "and one more for drive", 0);
    add(end + 0.05, S_RUN, 0, 0, NULL, 0); /* the registers on the CTRL tab jump */
    add(end + 0.05, S_CAPTION, 0, 0, "every run is a new voice", 0);
    t = end + 1.2;
    add(t, S_CAPTION, 0, 0, "block 1 picks a note", 0);
    add(t, S_TAB, TAB_FX, 0, NULL, 0);
    end = add_typed(t, 1, blk1, CPS);
    add(t + (double)(strstr(blk1, "\\ setup") - blk1) / CPS, S_CAPTION, 0, 0, "then sets up the echo", 0);
    add(t + (double)(strstr(blk1, "\\ drone") - blk1) / CPS, S_CAPTION, 0, 0, "and a low drone", 0);
    add(end + 0.05, S_RUN, 0, 0, NULL, 0);
    add(end + 0.1, S_PULSERON, 1, 0, NULL, 0); /* pulser 1 (new voice) first, pulser 0 (the note) a beat later */
    add(end + 1.0, S_PULSERON, 0, 0, NULL, 0);
    add(end + 0.1, S_CAPTION, 0, 0, "now it plays itself", 0);
    add(end + 0.1, S_TAB, TAB_PULSERS, 0, NULL, 0);
  } else if (rtone) {
    /* Random Tone: loaded as it ships; the middle tile tours the screens while the editor shows its two blocks, so the viewer
       sees the registers jump on each new voice, with the scope backdrop moving behind everything */
    add(0.0, S_TAB, TAB_CTRL, 0, NULL, 0);
    add(3.0, S_CAPTION, 0, 0, "a new voice every two seconds", 0);
    add(3.0, S_BLOCK, 0, 0, NULL, 0);
    add(9.0, S_CAPTION, 0, 0, "a loop writes random values", 0);
    add(9.0, S_TAB, TAB_SCOPE, 0, NULL, 0);
    add(15.0, S_CAPTION, 0, 0, "then plays a note", 0);
    add(15.0, S_BLOCK, 1, 0, NULL, 0);
    add(15.0, S_TAB, TAB_FX, 0, NULL, 0);
    add(21.0, S_CAPTION, 0, 0, "over a drone and a smeared echo", 0);
    add(21.0, S_TAB, TAB_PULSERS, 0, NULL, 0);
  } else if (grain) {
    /* Grainkrell: the patch is loaded as it ships; the performance is only what the viewer should notice, in this order */
    add(0.0, S_TAB, TAB_BUFFER, 0, NULL, 0);
    add(0.0, S_REG, REG_LZRATE, 10000, NULL, 0);
    add(3.0, S_CAPTION, 0, 0, "a drone, written onto tape", 0);
    add(9.0, S_CAPTION, 0, 0, "chaos decides when a note comes", 0);
    add(9.0, S_TAB, TAB_DEVICES, 0, NULL, 0);
    add(9.0, S_DEVPAGE, DEV_LORENZ, 0, NULL, 0);
    add(15.0, S_CAPTION, 0, 0, "and the grains jump", 0);
    add(15.0, S_TAB, TAB_BUFFER, 0, NULL, 0);
    add(21.0, S_CAPTION, 0, 0, "ten seconds of echo smear it", 0);
    add(21.0, S_TAB, TAB_FX, 0, NULL, 0);
    add(25.0, S_TAB, TAB_MATRIX, 0, NULL, 0);
  } else {
    add(0.0, S_TAB, TAB_CTRL, 0, NULL, 0);
    add(3.0, S_CAPTION, 0, 0, "slow notes, written as code", 0);
    double t = add_typed(0.3, 0, BELLS, 34);     /* bells */
    add(t + 0.05, S_REG, REG_PBLK0, 1, NULL, 0); /* pulsers 0 and 2 both trigger block 0 */
    add(t + 0.05, S_REG, REG_PBLK2, 1, NULL, 0);
    add(t + 0.1, S_RUN, 0, 0, NULL, 0);     /* the first note at once; the pulsers carry on from there */
    add(t + 0.2, S_PULSER, 0, 40, NULL, 0); /* a note about every 1.5 s ... */
    add(t + 0.9, S_PULSER, 2, 28, NULL, 0); /* ... and another about every 2.1 s */
    add(9.0, S_CAPTION, 0, 0, "a tape loop that remembers", 0);
    add(9.0, S_TAB, TAB_FX, 0, NULL, 0);
    t = add_typed(9.3, 1, LOOP, 30);
    add(t + 0.05, S_RUN, 0, 0, NULL, 0);
    add(15.0, S_CAPTION, 0, 0, "chaos moves the filter", 0);
    add(15.0, S_TAB, TAB_DEVICES, 0, NULL, 0);
    add(15.0, S_DEVPAGE, DEV_LORENZ, 0, NULL, 0);
    t = add_typed(15.3, 2, CHAOS, 30);
    add(t + 0.05, S_RUN, 0, 0, NULL, 0);
    add(21.0, S_CAPTION, 0, 0, "the past comes back", 0);
    add(21.0, S_TAB, TAB_BUFFER, 0, NULL, 0);
    t = add_typed(21.3, 3, PAST, 30);
    add(t + 0.05, S_RUN, 0, 0, NULL, 0);
    add(25.0, S_TAB, TAB_MATRIX, 0, NULL, 0);
  }

  /* ---- set up the synth and the screen ---- */
  fez_init(&synth, 7);
  desk_init(&desk, &synth); /* desk_init starts from a blank patch, so the piece is loaded after it */
  char err[200];
  PatchInfo info;
  if (file) {
    if (patchfile_read(&synth, text, &finfo, err, sizeof err) != 0) {
      fprintf(stderr, "%s: %s\n", file, err);
      return 1;
    }
    add(3.0, S_CAPTION, 0, 0, finfo.name, 0);
  } else if (rtone) {
    int idx = rtone_index();
    if (idx < 0) {
      fprintf(stderr, "no Random Tone patch\n");
      return 1;
    }
    fez_load_patch(&synth, idx);
  } else if (grain) fez_load_patch(&synth, 11); /* 11 = Grainkrell, the last example */
  else if (patchfile_read(&synth, PIECE, &info, err, sizeof err) != 0) {
    fprintf(stderr, "piece: %s\n", err);
    return 1;
  }
  if (rtone) {
    desk.setup.mono = 0;
    desk.setup.backdrop = 1;
    ink = 0xffffff;
  }
  gfx_mono = desk.setup.mono; /* the ink the screens draw in (main.c does this from the saved setup) */
  desk.scope = ring;
  desk.scope_head = &head;
  desk_reload_editor(&desk);
  if (rtype) {
    /* start from nothing: empty editor blocks, no echo, no drone, and no pulsers until the code has been typed and run */
    desk.ed.text[0][0] = desk.ed.text[1][0] = 0;
    fez_reg_write(&synth, REG_MDLVL, 0);
    fez_reg_write(&synth, REG_DLYMIX, 0);
    fez_reg_write(&synth, REG_DLYFB, 0);
    fez_reg_write(&synth, REG_SPRMIX, 0);
    for (int i = 0; i < NUM_PULSERS; i++) synth.pulsers[i].on = 0;
  }
  desk_set_canvas(&desk, px, W, H);
  desk_set_scale(&desk, 5); /* big text: it is read on a phone */
  /* one portrait layout: the editor on top, a changing tile in the middle, the scope underneath */
  Layout *L = &desk.layouts[0];
  L->ntiles = 3;
  L->rect[0] = (Frac){56, 89, 944, 325};
  L->tab[0] = TAB_EDITOR;
  L->rect[1] = (Frac){56, 325, 944, 655};
  L->tab[1] = TAB_CTRL;
  L->rect[2] = (Frac){56, 655, 944, 807};
  L->tab[2] = TAB_SCOPE;
  if (rtone) { /* the backdrop is the scope here, so two tiles: a tall editor and a changing tile */
    L->ntiles = 2;
    L->rect[0] = (Frac){56, 89, 944, 470};
    L->rect[1] = (Frac){56, 470, 944, 807};
  }
  desk.layout = 0;
  desk.focus = 0;
  desk_set_canvas(&desk, px, W, H); /* again: lays the tiles out */
  if (!grain && !rtone && !file)
    for (int i = 0; i < NUM_PULSERS; i++) synth.pulsers[i].on = 0;
  desk.now_ms = 1000;

  FILE *vid = NULL;
  if (!audio_only) {
    snprintf(path, sizeof path,
             "ffmpeg -y -loglevel error -f rawvideo -pixel_format bgra -video_size %dx%d -framerate %d -i - "
             "-c:v libx264 -preset slow -crf 16 -pix_fmt yuv420p -movflags +faststart %s/video.mp4",
             W, H, FPS, dir);
    vid = popen(path, "w");
    if (!vid) {
      perror("ffmpeg");
      return 1;
    }
  }

  /* ---- play it ---- */
  for (int f = 0; f < FRAMES; f++) {
    double T = (double)f / FPS;
    for (int i = 0; i < nsteps; i++)
      if (!done[i] && steps[i].t <= T) {
        done[i] = 1;
        do_step(&steps[i], T);
      }
    if (typing) { /* feed the characters that are due */
      int want = (int)((T - type_t0) * type_cps), n = (int)strlen(typing);
      if (want > n) want = n;
      while (typed_n < want) {
        desk_text(&desk, typing[typed_n] == '\n' ? '\n' : typing[typed_n]);
        typed_n++;
      }
      if (typed_n >= n) typing = NULL;
    }
    float *out = audio + (size_t)f * 2 * SPF;
    fez_render_stereo(&synth, out, SPF);
    float pk = 0;
    for (int k = 0; k < SPF; k++) {
      unsigned slot = (head + (unsigned)k) & (SCOPE_RING - 1);
      ring[2 * slot] = out[2 * k] * SCOPE_GAIN;
      ring[2 * slot + 1] = out[2 * k + 1] * SCOPE_GAIN; /* the scope only: quiet music would draw a flat line */
      float a = fabsf(out[2 * k]);
      if (a > pk) pk = a;
    }
    head += SPF;
    desk.peak = pk;
    if (audio_only && grain) {
      static int sg;
      int g = synth.lz.x > 0;
      if (f && g != sg) printf("  lz x crosses zero at %.2f s\n", T);
      sg = g;
    }
    desk.now_ms += 1000.0 / FPS;
    desk.ed.last_key_ms = desk.now_ms; /* keep the editor's cursor solid while typing */
    desk_tick(&desk, 1000.0 / FPS);
    if (audio_only) {
      if (f % FPS == FPS - 1) {
        double s = 0;
        float mx = 0;
        for (int k = 0; k < SPF * FPS * 2; k++) {
          float a = audio[(size_t)(f - FPS + 1) * 2 * SPF + k];
          s += (double)a * a;
          if (fabsf(a) > mx) mx = fabsf(a);
        }
        printf("%2ds  rms %.3f  peak %.3f\n", (f + 1) / FPS, sqrt(s / (SPF * FPS * 2)), mx);
      }
      continue;
    }
    desk_draw(&desk);
    gfx_fill(&desk.cv, 0, 0, W, TOP_Y, 0x000000); /* keep the margins black */
    gfx_fill(&desk.cv, 0, 0, SIDE_X, H, 0x000000);
    gfx_fill(&desk.cv, W - SIDE_X, 0, SIDE_X, H, 0x000000);
    draw_caption(T);
    fwrite(px, sizeof px[0], (size_t)W * H, vid);
  }
  if (vid) pclose(vid);

  /* ---- the sound: fade the last 1.5 s, set the loudness, write the file, and join ---- */
  int total = SPF * FRAMES, fade = FEZ_SAMPLE_RATE * 3 / 2;
  for (int i = 0; i < fade; i++) {
    float g = (float)i / fade;
    g = 1 - g;
    for (int c = 0; c < 2; c++) audio[2 * (total - fade + i) + c] *= g;
  }
  /* loudness: phones are small and Instagram is loud, so aim for an overall RMS of 0.14 (about -17 dB) and let a soft clip
     (tanh) round off the bell transients that would otherwise stick out. */
  double sum = 0;
  int cnt = 0;
  for (int i = FEZ_SAMPLE_RATE * 2 * 3; i < total * 2; i++) {
    sum += (double)audio[i] * audio[i];
    cnt++;
  }
  float gain =
      (float)((grain ? 0.084 : 0.14) / sqrt(sum / cnt)); /* the Grainkrell reel is 40 percent quieter (Jon, 27 Nov 2026) */
  for (int i = 0; i < total * 2; i++) audio[i] = tanhf(audio[i] * gain);
  printf("rms gain %.2f\n", gain);
  snprintf(path, sizeof path, "%s/audio.wav", dir);
  WavRec wr; /* the app's own WAV writer (24-bit stereo) */
  if (wavrec_start(&wr, path, FEZ_SAMPLE_RATE) != 0 || wavrec_write(&wr, audio, total) != 0 || wavrec_stop(&wr) != 0) {
    perror(path);
    exit(1);
  }
  if (!audio_only) {
    snprintf(path, sizeof path,
             "ffmpeg -y -loglevel error -i %s/video.mp4 -i %s/audio.wav -c:v copy -c:a aac -b:a 192k -shortest %s/demo.mp4",
             dir, dir, dir);
    if (system(path) != 0) return 1;
    printf("wrote %s/demo.mp4\n", dir);
  }
  return 0;
}
