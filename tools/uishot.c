/* Draws the UI toolkit's test page (desk/uitest.c) to PPM pictures, with no window: build/uishot [OUTPREFIX]
   One picture per screen and theme: the desktop at text scales 1, 2 and 3, and the handheld (256x192), each in white,
   amber and green. Names are OUTPREFIX_<screen>_<theme>.ppm (OUTPREFIX defaults to build/uishot). */
#include <stdio.h>
#include <stdlib.h>
#include "desk.h"

static FezSynth synth;
static Desk desk;

static void dump(const char *path, const Canvas *c) {
  FILE *f = fopen(path, "wb");
  if (!f) {
    perror(path);
    return;
  }
  fprintf(f, "P6\n%d %d\n255\n", c->w, c->h);
  for (int i = 0; i < c->w * c->h; i++) {
    unsigned char px[3] = {(unsigned char)(c->px[i] >> 16), (unsigned char)(c->px[i] >> 8), (unsigned char)c->px[i]};
    fwrite(px, 1, 3, f);
  }
  fclose(f);
}

int main(int argc, char **argv) {
  const char *prefix = argc > 1 ? argv[1] : "build/uishot";
  static const struct {
    const char *name;
    int w, h, scale, handheld;
  } SCREENS[] = {
      {"s1",   640,  400, 1, 0},
      {"s2",   1024, 600, 2, 0},
      {"s3",   1536, 900, 3, 0},
      {"hand", 256,  192, 1, 1},
      {"tall", 800,  760, 1, 0},
  };
  static const char *const THEMES[] = {"white", "amber", "green"}; /* gfx_mono 0, 1, 2 */
  fez_init(&synth, 1);
  for (int k = 0; k < 5; k++) {
    desk_init(&desk, &synth);
    desk.uitest = 1;
    uint32_t *px = malloc((size_t)SCREENS[k].w * SCREENS[k].h * sizeof *px);
    if (!px) return 1;
    desk_set_canvas(&desk, px, SCREENS[k].w, SCREENS[k].h);
    if (SCREENS[k].handheld) desk_set_handheld(&desk);
    desk_set_scale(&desk, SCREENS[k].scale);
    for (int t = 0; t < 3; t++) {
      gfx_mono = t;
      desk_draw(&desk);
      char path[256];
      snprintf(path, sizeof path, "%s_%s_%s.ppm", prefix, SCREENS[k].name, THEMES[t]);
      dump(path, &desk.cv);
    }
    free(px);
  }
  printf("uishot: %s_*.ppm\n", prefix);
  return 0;
}
