/* Draws the tablet UI (fez --tablet) to PPM files without a window: ./tabshot PATCH OUTPREFIX [W H [dap]]
   The PLAY deck, the EDIT deck on each screen, and the menu. W H is the picture, by default 640x960 (a Surface Go 2 at 2x); 600 960 is the FZ-G1.
   With dap: the DAP UI (fez --dap) instead, every screen and pop-up; 360 640 is a 720x1280 player at 2x. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "touch.h"

static FezSynth synth;
static Desk desk;
static Pad pad;
static Touch touch;
static float ring[2 * SCOPE_RING];
static unsigned head;
static uint32_t px[1024 * 1024];

static void shot(const char *prefix, const char *name) {
  touch_tick(&touch);
  int w = touch.w, h = touch.h;
  desk_tick(&desk, 16);
  pad_tick(&pad);
  touch_tick(&touch);
  desk_draw(&desk);
  pad_draw(&pad);
  touch_draw(&touch);
  char path[256];
  snprintf(path, sizeof path, "%s_%s.ppm", prefix, name);
  FILE *f = fopen(path, "wb");
  if (!f) {
    perror(path);
    exit(1);
  }
  fprintf(f, "P6\n%d %d\n255\n", w, h);
  for (int i = 0; i < w * h; i++) {
    unsigned char c[3] = {(unsigned char)(px[i] >> 16), (unsigned char)(px[i] >> 8), (unsigned char)px[i]};
    fwrite(c, 1, 3, f);
  }
  fclose(f);
}

static const char *const SCREENS[TAB_COUNT] = {"editor", "patches", "ctrl", "devices", "fx",     "buffer", "pulsers",
                                               "seq",    "matrix",  "keys", "play",    "sticks", "scope"};

static void tap(Button b) {
  pad_button(&pad, b, 1);
  pad_button(&pad, b, 0);
}

/* The DAP: each screen, then the pop-ups, reached with the buttons as a player's owner would. */
static void dap_shots(const char *prefix) {
  for (int tab = 0; tab < TAB_COUNT; tab++) {
    if (!desk_tab_shown(&desk, tab)) continue;
    pad_goto(&pad, tab);
    shot(prefix, SCREENS[tab]);
  }
  pad_goto(&pad, TAB_EDITOR);
  tap(BTN_A);
  shot(prefix, "words");
  tap(BTN_B);
  trigpick_open_block(&desk, desk.ed.blk);
  shot(prefix, "triggers");
  trigpick_close(&desk);
  tap(BTN_MENU);
  shot(prefix, "menu_editor");
  tap(BTN_R1);
  shot(prefix, "menu");
  tap(BTN_B);
  pad_goto(&pad, TAB_PATCHES);
  snprintf(desk.pat.dir, sizeof desk.pat.dir, "./"); /* saving needs a folder; nothing is written, only the name asked */
  tap(BTN_X);
  shot(prefix, "naming");
}

int main(int argc, char **argv) {
  int patch = argc > 1 ? atoi(argv[1]) : 1;
  const char *prefix = argc > 2 ? argv[2] : "tab";
  int w = argc > 4 ? atoi(argv[3]) : 640, h = argc > 4 ? atoi(argv[4]) : 960;
  int dap = argc > 5 && !strcmp(argv[5], "dap");
  if (dap && (w < 256 || h < 400 || w > 1024 || h > 1024)) {
    fprintf(stderr, "size: 256x400 to 1024x1024\n");
    return 1;
  }
  if (!dap && ((w < h ? w < 400 || h < 600 : w < 600 || h < 400) || w > 1024 || h > 1024)) {
    fprintf(stderr, "size: 400x600 (or 600x400) to 1024x1024\n");
    return 1;
  }
  {
    const char *e = getenv("FEZ_MONO");
    if (e) gfx_mono = e[0] == 'a' ? 1 : e[0] == 'g' ? 2 : 0;
  }
  fez_init(&synth, 1);
  desk_init(&desk, &synth);
  desk_patches_loaded_example(&desk, patch - 1);
  desk_reload_editor(&desk);
  desk.scope = ring;
  desk.scope_head = &head;
  desk_set_handheld(&desk);
  pad_init(&pad, &desk);
  if (dap) touch_init_dap(&touch, &desk, &pad);
  else touch_init(&touch, &desk, &pad);
  touch_set_canvas(&touch, px, w, h);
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
  desk.cpu = 0.35f;
  desk.cpu_peak = 0.5f;
  desk.now_ms = 1000;
  desk.layouts[LAYOUT_HAND].tab[0] = TAB_CTRL;
  static const int POTS[8] = {16000, 22000, 8000, 19000, 12000, 26000, 5000, 15000}; /* so the sliders show something */
  for (int i = 0; i < 8; i++) fez_set_pot(&synth, i, POTS[i]);
  if (dap) {
    dap_shots(prefix);
    printf("done\n");
    return 0;
  }
  touch.page = DECK_PLAY;
  shot(prefix, "play");
  touch.page = DECK_EDIT;
  for (int tab = 0; tab < TAB_COUNT; tab++) {
    if (!desk_tab_shown(&desk, tab)) continue;
    pad_goto(&pad, tab);
    shot(prefix, SCREENS[tab]);
  }
  static const char *const LISTS[PICK_LISTS] = {"stack", "maths", "chance", "logic", "memory",
                                                "flow",  "notes", "nums",   "regs",  "scratch"};
  pad_goto(&pad, TAB_EDITOR);
  for (touch.list = 0; touch.list < PICK_LISTS; touch.list++) shot(prefix, LISTS[touch.list]);
  touch.list = PT_REGS;
  touch.group = 13;
  shot(prefix, "regs_grains");
  touch.list = PT_STACK;
  touch.group = 0;
  trigpick_open_block(&desk, desk.ed.blk);
  shot(prefix, "triggers");
  trigpick_close(&desk); /* TRIGGERS: the row of sources over the button */
  touch.drop = DROP_PAGES;
  shot(prefix, "drop");
  touch.drop = DROP_MENU;
  shot(prefix, "touchmenu_editor");
  touch.drop = 0;
  static const char *const DEVS[] = {"lorenz", "cellular", "turing", "quantiser"};
  pad_goto(&pad, TAB_DEVICES);
  for (desk.dev.sub = 0; desk.dev.sub < DEV_PAGES; desk.dev.sub++) shot(prefix, DEVS[desk.dev.sub]);
  desk.dev.sub = DEV_CELLULAR;
  touch.drop = DROP_PAGES;
  shot(prefix, "drop_cellular");
  touch.drop = 0;
  {
    int n;
    const Setting *st = settings_of(&desk, DEV_CELLULAR, &n); /* its BLOCKS setting, and the row of sixteen A opens */
    for (int i = 0; i < n; i++)
      if (st[i].addr == REG_CABLK) desk.dev.sel[DEV_CELLULAR] = i;
  }
  trigpick_open_source(&desk, REG_CABLK);
  shot(prefix, "cellular_blocks");
  trigpick_close(&desk);
  desk.dev.sel[DEV_CELLULAR] = 0;
  pad_goto(&pad, TAB_FX); /* the FX tab's other pages */
  desk.fx.sub = FX_SPRING;
  shot(prefix, "fx_spring");
  desk.fx.sub = FX_LEVEL;
  shot(prefix, "fx_level");
  desk.fx.sub = FX_DELAY;
  pad_goto(&pad, TAB_STICKS);
  shot(prefix, "circle"); /* (drawn once, so the circle's place is known) */
  touch_down(&touch, 1, desk.circle_x + desk.circle_r / 2, desk.circle_y - desk.circle_r / 2);
  shot(prefix, "circle_played");
  touch_up(&touch, 1);
  pad_goto(&pad, TAB_PATCHES);
  touch.drop = DROP_MENU;
  shot(prefix, "touchmenu_patches");
  touch.drop = 0;
  pad_goto(&pad, TAB_CTRL);
  touch.drop = DROP_MENU;
  shot(prefix, "touchmenu_ctrl");
  touch.drop = DROP_QUIT;
  shot(prefix, "quit");
  touch.drop = 0;
  desk_setup_open(&desk);
  shot(prefix, "setup");
  desk.setup_open = 0;
  pad_button(&pad, BTN_MENU, 1);
  pad_button(&pad, BTN_MENU, 0);
  shot(prefix, "menu");
  printf("done\n");
  return 0;
}
