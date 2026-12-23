/* Draws every handheld (Brick) screen to a PPM file without a window: ./padshot PATCH OUTPREFIX [W H]
   PATCH is a built-in example, 1 and up, or a saved patch (a name ending in .fez). FEZ_SHOT_BLOCK=n shows block n in the editor.
   One picture per screen, then the menu, the palette, the patch-name picker and the help page. Buttons are pressed
   through the Pad, exactly as the real device's would be. For checking the 256x192 layouts. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pad.h"

static int W = 256, H = 192; /* the picture: the Brick's, unless a size is given */

static FezSynth synth;
static Desk desk;
static Pad pad;
static float ring[2 * SCOPE_RING];
static unsigned head;
static uint32_t px[1024 * 768];

static void dump(const char *prefix, const char *name) {
  desk_tick(&desk, 16);
  pad_tick(&pad);
  desk_draw(&desk);
  pad_draw(&pad);
  char path[256];
  snprintf(path, sizeof path, "%s_%s.ppm", prefix, name);
  FILE *f = fopen(path, "wb");
  if (!f) return;
  fprintf(f, "P6\n%d %d\n255\n", W, H);
  for (int i = 0; i < W * H; i++) {
    unsigned char c[3] = {(unsigned char)(px[i] >> 16), (unsigned char)(px[i] >> 8), (unsigned char)px[i]};
    fwrite(c, 1, 3, f);
  }
  fclose(f);
}

static void tap(Button b) {
  pad_button(&pad, b, 1);
  pad_button(&pad, b, 0);
  desk.now_ms += 1000;
} /* the clock moves on so a repeat never fires */

int main(int argc, char **argv) {
  {
    const char *e = getenv("FEZ_MONO");
    if (e) gfx_mono = e[0] == 'a' ? 1 : e[0] == 'g' ? 2 : 0;
  }
  int patch = argc > 1 ? atoi(argv[1]) : 1;
  const char *prefix = argc > 2 ? argv[2] : "pad";
  if (argc > 4) {
    W = atoi(argv[3]);
    H = atoi(argv[4]);
  } /* another screen's picture, e.g. 360 240 */
  if (W < 256 || H < 192 || W * H > 1024 * 768) {
    fprintf(stderr, "size: at least 256x192, at most 1024x768 pixels\n");
    return 1;
  }
  fez_init(&synth, 1);
  desk_init(&desk, &synth);
  if (argc > 1 && strstr(argv[1], ".fez")) {
    desk_patches_load_path(&desk, argv[1]);
    patch = 1; /* the PATCHES screen still needs a row to show */
  } else desk_patches_loaded_example(&desk, patch - 1);
  desk_reload_editor(&desk);
  desk.pat.sub = SUB_EXAMPLES;
  desk.pat.sel[SUB_EXAMPLES] = patch - 1;
  desk.scope = ring;
  desk.scope_head = &head;
  snprintf(desk.pat.dir, sizeof desk.pat.dir, "%s/",
           getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp"); /* so the Save picker opens */
  desk_set_canvas(&desk, px, W, H);
  desk_set_handheld(&desk);
  pad_init(&pad, &desk);
  fez_reg_write(&synth, REG_SPRWID, 32767); /* a wide spring, so the two lanes of the scope differ */
  static float out[2 * 480];
  for (int i = 0; i < 200; i++) {
    fez_render_stereo(&synth, out, 480);
    for (int k = 0; k < 480; k++) {
      unsigned slot = (head + (unsigned)k) & (SCOPE_RING - 1);
      ring[2 * slot] = out[2 * k];
      ring[2 * slot + 1] = out[2 * k + 1];
    }
    head += 480;
    desk.peak = 0.3f;
  }
  if (getenv("FEZ_SHOT_PITCH")) { /* MATRIX with a gentle vibrato above a percent route */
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
  desk.cpu = 0.35f;
  desk.cpu_peak = 0.5f;
  desk.now_ms = 1000;
  static const char *names[TAB_COUNT] = {"editor", "patches", "ctrl", "devices", "fx",     "buffer", "pulsers",
                                         "seq",    "matrix",  "keys", "play",    "sticks", "scope"};
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;
  {
    const char *e = getenv("FEZ_SHOT_BLOCK"); /* R2 is the next block */
    for (int k = 0; e && k < atoi(e); k++) tap(BTN_R2);
  }
  tap(BTN_DOWN);
  tap(BTN_RIGHT);
  tap(BTN_RIGHT); /* the editor: a chip of the second line selected */
  {
    const char *e = getenv("FEZ_SHOT_TAPS");
    for (int k = 0; e && k < atoi(e); k++) tap(BTN_RIGHT);
  } /* more Rights: the cursor on a word, to see its help */
  for (int i = 0; i < TAB_COUNT - 2; i++) { /* R1 walks the screens, as on the device (there is no KEYS or PLAY screen) */
    int t = desk.layouts[LAYOUT_HAND].tab[0];
    if (t == TAB_STICKS) {
      pad_stick(&pad, 0, 26000);
      pad_stick(&pad, 1, -26000);
    } /* the left stick pushed up and right: degree 1 lit */
    char n[32];
    snprintf(n, sizeof n, "%02d_%s", t, names[t]);
    dump(prefix, n);
    if (t == TAB_STICKS) {
      pad_stick(&pad, 0, 0);
      pad_stick(&pad, 1, 0);
    }
    tap(BTN_R1);
  }
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR; /* the editor with a block that will not compile: a long message */
  {
    char keep[BLOCK_SRC_MAX];
    snprintf(keep, sizeof keep, "%s", desk.ed.text[desk.ed.blk]);
    snprintf(desk.ed.text[desk.ed.blk], BLOCK_SRC_MAX, "255 RND GTRIG !\n1 SUPERCALIFRAGILISTICEXPIALIDOCIOUS CASTEP !\n");
    dump(prefix, "00b_editor_error");
    snprintf(desk.ed.text[desk.ed.blk], BLOCK_SRC_MAX, "%s", keep);
  }
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_DEVICES; /* every page of the Devices tab (R2 is the next page) */
  for (int p = 1; p < DEV_PAGES; p++) {
    static const char *const pages[] = {"lorenz", "cellular", "turing", "quantiser"};
    tap(BTN_R2);
    char n[32];
    snprintf(n, sizeof n, "03%c_%s", 'a' + p, pages[p]);
    if (p == DEV_CELLULAR)
      for (int k = 0; k < 14; k++) {
        tap(BTN_X);
        fez_render_stereo(&synth, out, 480);
        desk_tick(&desk, 16);
      } /* step the automaton so the picture has a history */
    dump(prefix, n);
  }
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_FX;
  desk.fx.sub = FX_DELAY; /* the FX tab's other pages (R2 is the next page) */
  tap(BTN_R2);
  dump(prefix, "04b_spring");
  tap(BTN_R2);
  dump(prefix, "04c_level");
  tap(BTN_R2);
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_BUFFER; /* the Buffer tab's VOICES page (R2), then back to TAPE */
  tap(BTN_R2);
  dump(prefix, "05b_voices");
  tap(BTN_L2);
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;
  tap(BTN_A);
  dump(prefix, "10_palette"); /* A in the editor opens the palette */
  tap(BTN_R2);
  tap(BTN_R2);
  tap(BTN_R2);
  tap(BTN_R2);
  tap(BTN_R2);
  tap(BTN_R2);
  dump(prefix, "11_palette_notes");
  tap(BTN_R2);
  tap(BTN_R2);
  dump(prefix, "11b_palette_regs");
  for (int i = 0; i < 6; i++) tap(BTN_DOWN);
  dump(prefix, "11c_palette_regs_down");
  tap(BTN_B);
  tap(BTN_MENU);
  for (int i = 0; i < 8; i++) tap(BTN_DOWN);
  tap(BTN_A); /* the editor menu's Reference: the palette with help */
  tap(BTN_R2);
  tap(BTN_R2);
  for (int i = 0; i < 13; i++) tap(BTN_RIGHT);
  dump(prefix, "11d_palette_reference"); /* the picture in the manual (it lands on STACK, DROP) */
  tap(BTN_B);
  tap(BTN_A);
  for (int i = 0; i < 10 && pad.pick.list != 7; i++)
    tap(BTN_R2); /* the palette's NUMS page (the 8th list): the number dial */
  for (int i = 0; i < 7; i++) { tap(BTN_LEFT); }
  tap(BTN_DOWN);
  tap(BTN_DOWN); /* into the fractions column, on .5 */
  dump(prefix, "11e_number");
  tap(BTN_B);
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_CTRL;
  for (int i = 0; i < 8; i++) tap(BTN_DOWN);
  tap(BTN_MENU);
  tap(BTN_A);
  dump(prefix, "11f_ctrl_dial"); /* CTRL's Set value: the dial on a register */
  tap(BTN_B);
  for (int r = 0; r < desk.ncrow; r++)
    if (desk.crow[r] >= 0 && desk.regs[desk.crow[r]].addr == REG_PBLK0)
      desk.vl.sel = r; /* CTRL scrolled: the middle of the list (a set of blocks), then the last row */
  synth.mem[REG_PBLK0] = 0x0105;
  synth.mem[REG_CABLK] = (int16_t)0x8010;
  dump(prefix, "02b_ctrl_middle");
  desk.vl.sel = desk.ncrow - 1;
  dump(prefix, "02c_ctrl_end");
  desk.vl.sel = 1;
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;
  tap(BTN_MENU);
  dump(prefix, "12_menu");                    /* opens on the editor's actions */
  for (int i = 0; i < TRIG_SOURCE_COUNT; i++) /* nothing triggers block 0, so the two ticks below are the only ones */
    synth.mem[TRIG_SOURCE_TABLE[i].addr] = (int16_t)(synth.mem[TRIG_SOURCE_TABLE[i].addr] & ~1);
  for (int i = 0; i < 9; i++) { tap(BTN_DOWN); }
  dump(prefix, "12b_actions"); /* on "Triggered by..." */
  tap(BTN_A);
  tap(BTN_A);
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  tap(BTN_A);
  dump(prefix, "12d_trigger"); /* the pop-up: P0 and P2 ticked */
  tap(BTN_B);
  tap(BTN_MENU);
  tap(BTN_RIGHT);
  dump(prefix, "12c_menu_main"); /* the MENU tab */
  tap(BTN_A);
  dump(prefix, "13_goto");
  tap(BTN_B);
  tap(BTN_B);
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_PATCHES;
  tap(BTN_X);
  dump(prefix, "14_name");
  tap(BTN_Y);
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_MATRIX;
  desk.mtx.row = 0;
  desk.mtx.cell = 0; /* MATRIX with its source list open */
  tap(BTN_A);
  dump(prefix, "08b_matrix_pick");
  tap(BTN_B);
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_PATCHES;
  tap(BTN_MENU);
  tap(BTN_RIGHT);
  tap(BTN_DOWN);
  tap(BTN_A);
  dump(prefix, "16_confirm"); /* MENU tab, second row: New blank patch */
  tap(BTN_B);
  tap(BTN_MENU);
  tap(BTN_RIGHT);
  for (int i = 0; i < 9; i++) tap(BTN_DOWN);
  tap(BTN_A);
  dump(prefix, "15_help"); /* MENU tab: Button help */
  tap(BTN_B);
  tap(BTN_B);             /* close the help and the menu */
  desk_setup_open(&desk); /* the setup page, each of its four tabs */
  for (int t = 0; t < 4; t++) {
    char n[32];
    snprintf(n, sizeof n, "18%c_setup", 'a' + t);
    dump(prefix, n);
    desk_key(&desk, KEY_TAB, 0);
  }
  desk.setup_open = 0;
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;
  for (int i = 0; i < 30; i++) tap(BTN_DOWN); /* the cursor at the bottom: the palette must move to the top, clear of it */
  for (int i = 0; i < 8; i++) tap(BTN_Y);     /* (a tap of Y alone breaks the line: blank lines push the cursor down) */
  tap(BTN_A);
  dump(prefix, "17_palette_low");
  printf("done\n");
  return 0;
}
