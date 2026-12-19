/* Draws the desktop UI to PPM files without a window: ./deskshot PATCH WIDTH HEIGHT OUTPREFIX [TAB [FXPAGE]]
   One picture per layout, after sending a few key presses. For checking layouts at a given screen size. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "desk.h"
#include "wordpick.h"

static FezSynth synth;
static Desk desk;
static float ring[2 * SCOPE_RING];
static unsigned head;

static void dump(const char *prefix, const char *name, uint32_t *px, int w, int h) {
  char path[256];
  snprintf(path, sizeof path, "%s_%s.ppm", prefix, name);
  FILE *f = fopen(path, "wb");
  if (!f) return;
  fprintf(f, "P6\n%d %d\n255\n", w, h);
  for (int i = 0; i < w * h; i++) {
    unsigned char c[3] = {(unsigned char)(px[i] >> 16), (unsigned char)(px[i] >> 8), (unsigned char)px[i]};
    fwrite(c, 1, 3, f);
  }
  fclose(f);
}

int main(int argc, char **argv) {
  int patch = argc > 1 ? atoi(argv[1]) : 1, w = argc > 2 ? atoi(argv[2]) : 1024, h = argc > 3 ? atoi(argv[3]) : 600;
  const char *prefix = argc > 4 ? argv[4] : "desk";
  {
    const char *e = getenv("FEZ_MONO");
    if (e) gfx_mono = e[0] == 'a' ? 1 : e[0] == 'g' ? 2 : 0;
  }
  fez_init(&synth, 1);
  fez_load_patch(&synth, patch - 1);
  desk_init(&desk, &synth);
  desk_patches_loaded_example(&desk, patch - 1);
  desk_reload_editor(&desk);
  desk.pat.sub = SUB_EXAMPLES;
  desk.pat.sel[SUB_EXAMPLES] = patch - 1;
  desk.scope = ring;
  desk.scope_head = &head;
  uint32_t *px = malloc((size_t)w * h * sizeof *px);
  desk_set_canvas(&desk, px, w, h);
  /* optional: which tab the first tile that can change shows (layout 3's scope strip is fixed), and that tile has the focus */
  int shown[DESK_LAYOUTS] = {0};
  for (int l = 0; l < DESK_LAYOUTS; l++)
    while ((desk.layouts[l].fixed >> shown[l]) & 1) shown[l]++;
  if (argc > 5)
    for (int l = 0; l < DESK_LAYOUTS; l++) desk.layouts[l].tab[shown[l]] = atoi(argv[5]);
  if (argc > 6)
    desk.fx.sub = desk.dev.sub = desk.bf.page =
        atoi(argv[6]); /* optional: which page the FX, DEVICES and BUFFER tabs show */

  static float out[2 * 480];
  for (int i = 0; i < 200; i++) { /* two seconds of audio, copied into the scope ring as main.c does */
    fez_render_stereo(&synth, out, 480);
    for (int k = 0; k < 480; k++) {
      unsigned slot = (head + (unsigned)k) & (SCOPE_RING - 1);
      ring[2 * slot] = out[2 * k];
      ring[2 * slot + 1] = out[2 * k + 1];
    }
    head += 480;
    desk.peak = 0.3f;
  }
  desk.now_ms = 1000;
  /* FEZ_SHOT_CLEAN=1 leaves the editor as the patch has it (for the manual); otherwise a half-typed word shows the completion popup */
  if (desk.layouts[0].tab[0] == TAB_EDITOR && !getenv("FEZ_SHOT_CLEAN")) {
    desk.ed.cursor = (int)strlen(desk.ed.text[0]);
    desk_text(&desk, '\n');
    desk_text(&desk, 'C');
    desk_text(&desk, 'U');
  } /* a half-typed word, so the completion popup shows */
  desk.ed.last_key_ms = 999;
  if (getenv("FEZ_SHOT_SAVE")) {
    snprintf(desk.pat.dir, sizeof desk.pat.dir, "/tmp/fez_shot_none");
    desk_patches_begin_save(&desk);
  }                                                   /* PATCHES with the save prompt open */
  if (getenv("FEZ_SHOT_NOROUTES")) synth.nroutes = 0; /* MATRIX with no routes */
  if (getenv(
          "FEZ_SHOT_PITCH")) { /* MATRIX with a gentle vibrato (LFO to PITCH, +0.25 st) above a percent route (LFO to CUTOFF, 40%) */
    synth.nroutes = 0;
    synth.routes[synth.nroutes].src = 1;
    synth.routes[synth.nroutes].dst = REG_PITCH;
    synth.routes[synth.nroutes++].w = 64;
    synth.routes[synth.nroutes].src = 1;
    synth.routes[synth.nroutes].dst = REG_CUTOFF;
    synth.routes[synth.nroutes++].w = 13107;
    desk.mtx.row = 0;
    desk.mtx.cell = 2;
  }
  if (getenv("FEZ_SHOT_TYPE")) { /* CTRL with a value half typed on REL: "1.5s" */
    for (int i = 0; i < desk.ncrow; i++)
      if (desk.crow[i] >= 0 && desk.regs[desk.crow[i]].addr == REG_REL) desk.vl.sel = i;
    for (const char *c = "1.5s"; *c; c++) desk_text(&desk, *c);
  }
  if (getenv("FEZ_SHOT_ERROR"))
    snprintf(
        desk.ed.text[desk.ed.blk], BLOCK_SRC_MAX,
        "255 RND GTRIG !\n1 SUPERCALIFRAGILISTICEXPIALIDOCIOUS CASTEP !\n"); /* a block that will not compile, a long message */
  if (getenv("FEZ_SHOT_TRIG")) { /* Ctrl+B's pop-up (block), or a source's blocks (source) */
    if (!strcmp(getenv("FEZ_SHOT_TRIG"), "source")) trigpick_open_source(&desk, REG_PBLK0);
    else trigpick_open_block(&desk, desk.ed.blk);
  }
  if (getenv("FEZ_SHOT_SETUP")) {
    desk_setup_open(&desk);
    for (int i = atoi(getenv("FEZ_SHOT_SETUP")); i > 0; i--) desk_key(&desk, KEY_TAB, 0);
  }                                           /* the F2 setup page, on this tab (0..3) */
  if (getenv("FEZ_SHOT_HELP")) desk.help = 1; /* the F1 help page */
  if (getenv("FEZ_SHOT_PICK")) {
    desk.mtx.row = 0;
    desk.mtx.cell = 0;
    tab_matrix_key(&desk, KEY_ENTER, 0);
  } /* MATRIX with its source list open */
  printf("scale %d, layout tiles: ", desk.scale);
  for (int l = 0; l < DESK_LAYOUTS; l++) {
    desk.focus = shown[desk.layout];
    desk_draw(&desk);
    if (getenv("FEZ_SHOT_PALETTE")) {
      static WordPick pick;
      wordpick_init(&pick, &desk);
      pick.open = 1;
      wordpick_desk_draw(&pick);
    }                                               /* the F3 palette open */
    if (getenv("FEZ_GLOW")) gfx_phosphor(&desk.cv); /* one frame: shows the halo, not the trail */
    static const char *names[] = {"layout1", "layout2", "layout3", "layout4", "layout5"};
    dump(prefix, names[l], px, w, h);
    desk_key(&desk, KEY_TAB, MOD_CTRL); /* next layout */
  }
  printf("done\n");
  return 0;
}
