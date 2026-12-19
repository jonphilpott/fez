/* How long the screens take to draw, without a window: ./drawbench [FRAMES]
   For the handheld (256x192, every screen) and the desktop (1024x600, every layout) it draws FRAMES pictures of each
   (default 300) and prints the average time of one frame, in microseconds (millionths of a second), for two stages:
     draw   the screen itself (desk_draw, and on the handheld pad_draw)
     glow   the phosphor glow (gfx_phosphor), which runs only when the glow setting is on
   A frame at 60 frames a second has 16667 microseconds, and the sound needs most of the machine, so drawing should stay a
   small part of that. Run it on the machine you care about: `make drawbench && build/drawbench` here, or `make
   dist/drawbench` inside the Brick's build container (brick/build.sh builds it) and run dist/drawbench on the handheld.
   The clock is clock_gettime (POSIX), the one OS call here: tools may use one, the core and the screens may not. */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include "pad.h"

static FezSynth synth, view;
static float display_scope[2 * SCOPE_RING];
static Desk desk;
static Pad pad;
static float ring[2 * SCOPE_RING];
static unsigned head;
static uint32_t px[1024 * 600];

static double now_us(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

/* Times `frames` frames of one screen and prints a row: the average draw time and glow time of a frame. */
static void bench(const char *name, int handheld, int frames) {
  double draw = 0, glow = 0;
  for (int i = 0; i < frames; i++) {
    desk.now_ms += 16;
    desk_tick(&desk, 16); /* the clock moves on, so what animates changes */
    if (handheld) pad_tick(&pad);
    double t0 = now_us();
    desk_snapshot(&view, &synth);
    memcpy(display_scope, ring, sizeof display_scope);
    desk.scope = display_scope;
    desk.synth = &view;
    desk_draw(&desk);
    if (handheld) pad_draw(&pad);
    desk.synth = &synth;
    double t1 = now_us();
    gfx_phosphor(&desk.cv);
    double t2 = now_us();
    draw += t1 - t0;
    glow += t2 - t1;
  }
  printf("  %-10s %8.0f %8.0f\n", name, draw / frames, glow / frames);
}

int main(int argc, char **argv) {
  int frames = argc > 1 ? atoi(argv[1]) : 300;
  if (frames < 1) frames = 1;
  /* 1) a patch that is playing, and a scope ring full of its sound, so the moving pictures have something to draw */
  fez_init(&synth, 1);
  desk_init(&desk, &synth);
  desk_patches_loaded_example(&desk, 0);
  desk_reload_editor(&desk);
  desk.scope = ring;
  desk.scope_head = &head;
  static float out[2 * 480];
  for (int i = 0; i < 200; i++) {
    fez_render_stereo(&synth, out, 480);
    for (int k = 0; k < 480; k++) {
      unsigned slot = (head + (unsigned)k) & (SCOPE_RING - 1);
      ring[2 * slot] = out[2 * k];
      ring[2 * slot + 1] = out[2 * k + 1];
    }
    head += 480;
  }
  desk.now_ms = 1000;
  printf("microseconds per frame, %d frames each (a frame at 60 fps is 16667)\n", frames);

  /* 2) the handheld: every screen at 256x192 */
  printf("handheld 256x192      draw     glow\n");
  desk_set_canvas(&desk, px, 256, 192);
  desk_set_handheld(&desk);
  pad_init(&pad, &desk);
  static const char *names[TAB_COUNT] = {"editor", "patches", "ctrl", "devices", "fx",     "buffer", "pulsers",
                                         "seq",    "matrix",  "keys", "play",    "sticks", "scope"};
  for (int t = 0; t < TAB_COUNT; t++) {
    if (t == TAB_KEYS) continue; /* KEYS is desktop only */
    desk.layouts[desk.layout].tab[desk.focus] = t;
    bench(names[t], 1, frames);
  }

  /* 3) the desktop: every layout at 1024x600, its tiles as they start */
  printf("desktop 1024x600      draw     glow\n");
  desk_init(&desk, &synth);
  desk_patches_loaded_example(&desk, 0);
  desk_reload_editor(&desk);
  desk.scope = ring;
  desk.scope_head = &head;
  desk.now_ms = 1000;
  desk_set_canvas(&desk, px, 1024, 600);
  for (int l = 0; l < DESK_LAYOUTS; l++) {
    char name[16];
    snprintf(name, sizeof name, "layout %d", l + 1);
    desk_set_layout(&desk, l);
    bench(name, 0, frames);
  }
  return 0;
}
