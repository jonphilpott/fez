/* Renders the manual's sound clips to WAV files, by playing the code printed in the manual itself (no sound card).

     build/clips CUES OUT_DIR CHAPTER.html ...       (tools/clips.sh runs it, then turns the WAVs into docs/audio/NAME.mp3)

   CUES is docs/audio/clips.txt: a list of steps, one to a line, in order. It holds no patch code. It names a code box in a
   chapter by the id of the heading above it, and the code is read from there, so a clip always plays what the page shows.

     new                     start from a blank patch (its random numbers always come out the same)
     recipe HEADING          new, then every box under the heading goes into the block its first line names ("\ block 1 ...")
                             and block 0 runs once
     code BLOCK HEADING N    the Nth box under the heading (from 1) becomes the block
     add BLOCK HEADING N     the same, but the box goes on the end of what the block already holds
     run BLOCK               run a block once
     do CODE                 compile and run one line of code (what a reader does with a tick box or a slider)
     on P / off P            switch a pulser on or off
     pad N                   press a pad
     play SECONDS            let time pass
     glide POT VALUE SECONDS let time pass while a pot moves to a value
     key NOTE SECONDS        let time pass with a key held down (a MIDI note number: 60 is middle C)
     clip NAME / end         write everything heard between the two to OUT_DIR/NAME.wav, faded out at the end

   The patch carries on from one clip to the next until a `new` or a `recipe`, as it does for someone following the lessons.
   A mistake in the list, a block that halts, and a clip that is silent or clips all stop the program with a message. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fez.h"

#define SCRATCH_BLOCK 15                      /* `do` borrows this block; no lesson or recipe uses it */
#define TICK_FRAMES   (FEZ_SAMPLE_RATE / 200) /* render one 5 ms tick at a time */
#define CLIP_SECONDS  60                      /* the longest clip */
#define FADE_IN       0.01                    /* seconds: a clip may start in the middle of a sound, which would click */
#define FADE_OUT      1.5

static FezSynth synth;
static char *pages; /* every chapter, one after another */
static int line_no; /* the line of the cue list being carried out, for messages */

static float clip[CLIP_SECONDS * FEZ_SAMPLE_RATE * 2]; /* left, right, left, right ... */
static int clip_frames, recording;

static void fail(const char *what, const char *detail) {
  fprintf(stderr, "clips: line %d: %s%s\n", line_no, what, detail);
  exit(1);
}

/* ---------------------------------------------------------------- the chapters */

/* Add a file to the end of `pages`. */
static void read_page(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) fail("cannot open ", path);
  fseek(f, 0, SEEK_END);
  size_t size = (size_t)ftell(f), had = pages ? strlen(pages) : 0;
  rewind(f);
  pages = realloc(pages, had + size + 1);
  if (!pages || fread(pages + had, 1, size, f) != size) fail("cannot read ", path);
  pages[had + size] = '\0';
  fclose(f);
}

/* Copy the Nth code box under a heading into `code`. Returns 0 if there are fewer. The section ends at the next <h3. */
static int find_box(const char *heading, int n, char *code, size_t cap) {
  static const char OPEN[] = "<pre class=\"fez\">";
  char key[80];
  snprintf(key, sizeof key, "<h3 id=\"%s\"", heading);
  const char *at = strstr(pages, key);
  if (!at) fail("no such heading: ", heading);
  const char *end = strstr(at + 1, "<h3 ");
  for (int i = 0; i < n; i++) {
    at = strstr(at + 1, OPEN);
    if (!at || (end && at > end)) return 0;
  }
  at += sizeof OPEN - 1;
  const char *close = strstr(at, "</pre>");
  if (!close || (size_t)(close - at) >= cap) fail("a code box is not closed, or too long, under ", heading);
  memcpy(code, at, (size_t)(close - at));
  code[close - at] = '\0';
  return 1;
}

/* ---------------------------------------------------------------- playing */

static void set_block(int b, const char *code) {
  if (b < 0 || b >= NUM_BLOCKS) fail("no such block", "");
  vm_set_block(&synth.vm, b, code);
  if (!synth.vm.blocks[b].c.ok) fail("does not compile: ", synth.vm.blocks[b].c.err);
}

static void check_blocks(void) {
  for (int b = 0; b < NUM_BLOCKS; b++)
    if (synth.vm.blocks[b].halted || synth.vm.blocks[b].fault) fail("a block halted or faulted", "");
}

static void play(double seconds) {
  float x[TICK_FRAMES * 2];
  int ticks = (int)(seconds * 200 + 0.5);
  for (int t = 0; t < ticks; t++) {
    fez_render_stereo(&synth, x, TICK_FRAMES);
    if (!recording) continue;
    if (clip_frames + TICK_FRAMES > CLIP_SECONDS * FEZ_SAMPLE_RATE) fail("the clip is too long", "");
    memcpy(clip + 2 * clip_frames, x, sizeof x);
    clip_frames += TICK_FRAMES;
  }
  check_blocks();
}

static void glide(int pot, int target, double seconds) {
  int from = fez_reg_read(&synth, REG_MP0 + pot), steps = (int)(seconds * 200 + 0.5);
  for (int i = 1; i <= steps; i++) {
    fez_set_pot(&synth, pot, from + (int)((double)(target - from) * i / steps));
    play(0.005);
  }
}

static void run_line(const char *code) {
  set_block(SCRATCH_BLOCK, code);
  vm_run_block(&synth.vm, SCRATCH_BLOCK);
  check_blocks();
  set_block(SCRATCH_BLOCK, "");
}

static void load_recipe(const char *heading) {
  char code[4096];
  fez_init(&synth, 12345);
  for (int n = 1; find_box(heading, n, code, sizeof code); n++) {
    int b;
    if (sscanf(code, "\\ block %d", &b) != 1) fail("a box does not start with its block number, under ", heading);
    set_block(b, code);
  }
  vm_run_block(&synth.vm, 0);
}

/* ---------------------------------------------------------------- the WAV file */

/* A number as bytes, lowest first, as WAV files want them on every machine. */
static void put(FILE *f, unsigned long v, int bytes) {
  for (int i = 0; i < bytes; i++) fputc((int)(v >> (8 * i) & 255), f);
}

static void write_clip(const char *dir, const char *name) {
  char path[256];
  double peak = 0, sum = 0;
  snprintf(path, sizeof path, "%s/%s.wav", dir, name);
  FILE *f = fopen(path, "wb");
  if (!f) fail("cannot write ", path);
  unsigned long bytes = (unsigned long)clip_frames * 4; /* two channels of 16 bits */
  fputs("RIFF", f);
  put(f, 36 + bytes, 4);
  fputs("WAVEfmt ", f);
  put(f, 16, 4); /* the size of this part */
  put(f, 1, 2);  /* plain samples */
  put(f, 2, 2);  /* channels */
  put(f, FEZ_SAMPLE_RATE, 4);
  put(f, FEZ_SAMPLE_RATE * 4, 4); /* bytes a second */
  put(f, 4, 2);                   /* bytes a frame */
  put(f, 16, 2);                  /* bits a sample */
  fputs("data", f);
  put(f, bytes, 4);
  for (int i = 0; i < clip_frames; i++) {
    double since = (double)i / FEZ_SAMPLE_RATE, left = (double)(clip_frames - i) / FEZ_SAMPLE_RATE;
    double fade = fmin(1.0, since / FADE_IN) * fmin(1.0, left / FADE_OUT);
    for (int ch = 0; ch < 2; ch++) {
      double v = clip[2 * i + ch];
      peak = fmax(peak, fabs(v));
      sum += v * v;
      put(f, (unsigned long)lrint(fmax(-1, fmin(1, v * fade)) * 32767) & 0xffff, 2);
    }
  }
  fclose(f);
  double rms = clip_frames ? sqrt(sum / (2.0 * clip_frames)) : 0;
  printf("%-18s %5.1f s  peak %.3f  rms %.4f\n", name, (double)clip_frames / FEZ_SAMPLE_RATE, peak, rms);
  if (rms < 0.001) fail("silent: ", name);
  if (peak >= 0.999 || synth.audio.nan_count) fail("clipping or NaN: ", name);
}

/* ---------------------------------------------------------------- the cue list */

int main(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "usage: clips CUES OUT_DIR CHAPTER.html ...\n");
    return 1;
  }
  for (int i = 3; i < argc; i++) read_page(argv[i]);
  FILE *cues = fopen(argv[1], "r");
  if (!cues) fail("cannot open ", argv[1]);
  static char held[NUM_BLOCKS][8192]; /* the text of each block, for `add` */
  char line[256], word[64], name[64] = "", code[4096];
  int a, n;
  double s, v;
  fez_init(&synth, 12345);
  while (fgets(line, sizeof line, cues)) {
    line_no++;
    line[strcspn(line, "#\r\n")] = '\0'; /* a # starts a comment (no cue needs a sharp: notes are numbers here) */
    if (sscanf(line, "%63s", word) != 1) continue;
    if (strcmp(word, "new") == 0) {
      fez_init(&synth, 12345);
      memset(held, 0, sizeof held);
    } else if (sscanf(line, " recipe %63s", word) == 1) load_recipe(word);
    else if (sscanf(line, " code %d %63s %d", &a, word, &n) == 3 || sscanf(line, " add %d %63s %d", &a, word, &n) == 3) {
      if (a < 0 || a >= NUM_BLOCKS || !find_box(word, n, code, sizeof code)) fail("no such block or box: ", line);
      if (strstr(line, "code") == line) held[a][0] = '\0';
      size_t used = strlen(held[a]);
      snprintf(held[a] + used, sizeof held[a] - used, "%s\n", code);
      set_block(a, held[a]);
    } else if (sscanf(line, " run %d", &a) == 1 && a >= 0 && a < NUM_BLOCKS) vm_run_block(&synth.vm, a);
    else if (strncmp(line, "do ", 3) == 0) run_line(line + 3);
    else if (sscanf(line, " on %d", &a) == 1 && a >= 0 && a < NUM_PULSERS) synth.pulsers[a].on = 1;
    else if (sscanf(line, " off %d", &a) == 1 && a >= 0 && a < NUM_PULSERS) synth.pulsers[a].on = 0;
    else if (sscanf(line, " pad %d", &a) == 1) fez_pad(&synth, a);
    else if (sscanf(line, " play %lf", &s) == 1) play(s);
    else if (sscanf(line, " glide %d %lf %lf", &a, &v, &s) == 3 && a >= 0 && a < 16) glide(a, (int)v, s);
    else if (sscanf(line, " key %d %lf", &a, &s) == 2) {
      fez_note_on(&synth, a);
      play(s);
      fez_note_off(&synth, a);
    } else if (sscanf(line, " clip %63s", name) == 1) {
      recording = 1;
      clip_frames = 0;
    } else if (strcmp(word, "end") == 0 && recording) {
      write_clip(argv[2], name);
      recording = 0;
    } else fail("not understood: ", line);
  }
  if (recording) fail("no end to the clip ", name);
  fclose(cues);
  free(pages);
  return 0;
}
