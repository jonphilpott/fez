/* The tablet's touch deck: the layouts fit, the labels fit, and fingers do what they should. */
#include <stdio.h>
#include <string.h>
#include "touch.h"
#include "test.h"

static FezSynth s;
static Desk d;
static Pad pad;
static Touch t;
static uint32_t px[640 * 960]; /* the biggest picture tested: a Surface Go 2 at 2 */

/* The first control of a kind and number on the open page, and its middle in picture pixels. */
/* The chips on the editor's first row, found in the picture rather than worked out from their sizes: along the row of their top
   borders, a lit run wider than the gap cursor (a bar 2 scale pixels wide) is a chip. Fills the middle of each; returns how many. */
static int chip_middles(int *mid, int max) {
  int n = 0, run = -1, y = d.ed.chip_y, end = d.ed.chip_x + d.ed.chip_w;
  for (int x = d.ed.chip_x; x <= end; x++) {
    int lit = x < end && x < d.cv.w && (d.cv.px[y * d.cv.w + x] & 0xffffff) != 0;
    if (lit && run < 0) run = x;
    if (!lit && run >= 0) {
      if (x - run > 3 * d.scale && n < max) mid[n++] = (run + x) / 2;
      run = -1;
    }
  }
  return n;
}

static TouchCtl find_ctl(CtlKind kind, int arg, int *x, int *y) {
  TouchCtl c[TOUCH_CTLS];
  int n = touch_layout(&t, touch_page(&t), c);
  for (int i = 0; i < n; i++)
    if (c[i].kind == kind && c[i].arg == arg) {
      *x = c[i].x + c[i].w / 2;
      *y = t.top + c[i].y + c[i].h / 2;
      return c[i];
    }
  CHECK(0, "touch: no such control");
  *x = *y = 0;
  return c[0];
}

static void check_page(int page) {
  TouchCtl c[TOUCH_CTLS];
  int n = touch_layout(&t, page, c);
  for (int i = 0; i < n; i++) {
    CHECK(c[i].x >= 0 && c[i].y >= 0 && c[i].x + c[i].w <= t.cv.w && c[i].y + c[i].h <= t.cv.h,
          "touch: a control is outside the deck");
    for (int j = 0; j < i; j++)
      CHECK(c[i].x >= c[j].x + c[j].w || c[j].x >= c[i].x + c[i].w || c[i].y >= c[j].y + c[j].h || c[j].y >= c[i].y + c[i].h,
            "touch: two controls overlap");
    for (t.bank = 0; t.bank < 2; t.bank++) { /* each line of each label, at the size it is drawn */
      const char *label = touch_label(&t, &c[i]);
      int scale = c[i].kind == CTL_PAD ? 2 : 1;
      while (*label) {
        int len = (int)strcspn(label, "\n");
        CHECK(len * GFX_CELL_W * scale <= c[i].w - 2, "touch: a label is wider than its button");
        label += len + (label[len] == '\n');
      }
    }
    t.bank = 0;
  }
}

/* Every page, with the deck as each screen (and each DEVICES page) makes it. */
static void check_layouts(int w, int h) {
  touch_set_canvas(&t, px, w, h);
  for (int tab = 0; tab < TAB_COUNT; tab++)
    for (int sub = 0; sub < (tab == TAB_DEVICES ? DEV_PAGES : 1); sub++) {
      pad_goto(&pad, tab);
      d.dev.sub = sub;
      t.page = DECK_EDIT;
      touch_tick(&t);
      check_page(DECK_EDIT);
      for (t.drop = DROP_PAGES; t.drop <= DROP_QUIT; t.drop++) check_page(DECK_EDIT);
      t.drop = 0;
      t.page = DECK_PLAY;
      touch_tick(&t);
      check_page(DECK_PLAY);
    }
  /* the editor's deck with every word list, register group and octave */
  pad_goto(&pad, TAB_EDITOR);
  t.page = DECK_EDIT;
  touch_tick(&t);
  CHECK(touch_coding(&t), "touch: the editor has its own deck");
  /* the last controls added (APPLY and RUN) are there on every list and group: none fell off the end of the table */
  for (t.list = 0; t.list < PICK_LISTS; t.list++)
    for (t.group = 0; t.group < (t.list == PT_REGS ? wordpick_reg_groups(&pad.pick) : 1); t.group++) {
      TouchCtl c[TOUCH_CTLS];
      int n = touch_layout(&t, DECK_EDIT, c), apply = 0, run = 0;
      for (int i = 0; i < n; i++) {
        apply |= c[i].kind == CTL_BUTTON && c[i].arg == BTN_X;
        run |= c[i].kind == CTL_GO;
      }
      CHECK(apply && run && n < TOUCH_CTLS, "touch: the editor deck has room for every control");
    }
  for (t.list = 0; t.list < PICK_LISTS; t.list++)
    for (t.group = 0; t.group < (t.list == PT_REGS ? wordpick_reg_groups(&pad.pick) : 1); t.group++)
      for (t.octave = 1; t.octave <= (t.list == PT_NOTES ? 5 : 1); t.octave++) check_page(DECK_EDIT);
  for (t.drop = DROP_PAGES; t.drop <= DROP_QUIT; t.drop++) check_page(DECK_EDIT);
  t.drop = 0;
  t.list = PT_STACK;
  t.group = 0;
  t.octave = 3;
  t.page = DECK_PLAY;
  touch_tick(&t);
  d.dev.sub = 0;
  pad_goto(&pad, TAB_EDITOR);
}

/* The DAP (fez --dap): the handheld's screens over the handheld's buttons. */
static void test_dap(void) {
  fez_init(&s, 1);
  desk_init(&d, &s);
  desk_set_handheld(&d);
  pad_init(&pad, &d);
  touch_init_dap(&t, &d, &pad);

  /* the picture's size */
  int w, h, x, y, x2, y2;
  dap_size(720, 1280, &w, &h);
  CHECK(w == 360 && h == 640, "dap: 720x1280 is 2x");
  dap_size(1080, 1920, &w, &h);
  CHECK(w == 270 && h == 480, "dap: 1080x1920 is 4x");
  dap_size(1280, 720, &w, &h);
  CHECK(w == 540 && h == 720, "dap: a wide window gets an upright picture");
  dap_size(256, 400, &w, &h);
  CHECK(w == 256 && h == 400, "dap: the smallest window");

  /* every screen's buttons fit, and all of them are always there */
  static const int SIZE[4][2] = {
      {256, 400},
      {270, 480},
      {360, 720},
      {360, 640}
  };
  for (int i = 0; i < 4; i++) {
    touch_set_canvas(&t, px, SIZE[i][0], SIZE[i][1]);
    for (int tab = 0; tab < TAB_COUNT; tab++) {
      if (!desk_tab_shown(&d, tab)) continue;
      TouchCtl c[TOUCH_CTLS];
      pad_goto(&pad, tab);
      touch_tick(&t);
      CHECK(touch_page(&t) == DECK_DAP && touch_layout(&t, DECK_DAP, c) == BTN_VOLU,
            "dap: a button for each but the volume");
      check_page(DECK_DAP);
    }
    CHECK(t.top >= 192, "dap: the screen has the handheld's height");
  }
  CHECK(t.top == 360, "dap: the screen is square on a 720x1280 player");

  /* the screen buttons, and the tab bar tapped */
  pad_goto(&pad, TAB_EDITOR);
  find_ctl(CTL_BUTTON, BTN_R1, &x, &y);
  touch_down(&t, 1, x, y);
  touch_up(&t, 1);
  CHECK(d.layouts[LAYOUT_HAND].tab[0] == TAB_PATCHES, "dap: SCREEN > is the next screen");
  desk_draw(&d);
  CHECK(d.bar.n > 2, "dap: the handheld's tab bar is there");
  touch_down(&t, 1, (d.bar.x0[2] + d.bar.x1[2]) / 2, d.bar.y + 1);
  touch_up(&t, 1);
  CHECK(d.layouts[LAYOUT_HAND].tab[0] == d.bar.tab[2], "dap: a tab's name goes to it");

  /* the D-pad: a thumb rolls from arrow to arrow, and off the edge; its corners work and its middle does not */
  find_ctl(CTL_BUTTON, BTN_UP, &x, &y);
  touch_down(&t, 1, x, y);
  CHECK(pad.held == 1u << BTN_UP, "dap: up is held");
  find_ctl(CTL_BUTTON, BTN_RIGHT, &x2, &y2);
  touch_move(&t, 1, x2, y2);
  CHECK(pad.held == 1u << BTN_RIGHT, "dap: rolling to right lets go of up");
  touch_move(&t, 1, x, y2);
  CHECK(pad.held == 1u << BTN_RIGHT, "dap: the middle keeps the arrow");
  touch_move(&t, 1, x, t.h + 50);
  CHECK(pad.held == 1u << BTN_DOWN, "dap: straying below is still down");
  touch_up(&t, 1);
  CHECK(pad.held == 0, "dap: lifting lets go");
  touch_down(&t, 1, x, y2);
  CHECK(pad.held == 0, "dap: landing in the middle does nothing");
  touch_up(&t, 1);
  touch_down(&t, 1, x2, y); /* the corner above right and right of up: one of the two */
  CHECK(pad.held == 1u << BTN_UP || pad.held == 1u << BTN_RIGHT, "dap: a corner is an arrow");
  touch_up(&t, 1);
  /* two fingers: Y held is still held while the other thumb rolls */
  int yx, yy;
  find_ctl(CTL_BUTTON, BTN_Y, &yx, &yy);
  touch_down(&t, 2, yx, yy);
  touch_down(&t, 1, x, y);
  touch_move(&t, 1, x2, y2);
  touch_move(&t, 2, x2, y2); /* a finger on another button does not roll onto the D-pad */
  CHECK(pad.held == (1u << BTN_Y | 1u << BTN_RIGHT), "dap: Y and an arrow together");
  touch_release_all(&t);
  CHECK(pad.held == 0, "dap: all let go");

  /* the menu is the handheld's, without the swap of buttons it does not have */
  find_ctl(CTL_BUTTON, BTN_MENU, &x, &y);
  touch_down(&t, 1, x, y);
  touch_up(&t, 1);
  CHECK(pad_overlay(&pad), "dap: MENU opens the menu");
  touch_down(&t, 1, x, y);
  touch_up(&t, 1);
  CHECK(!pad_overlay(&pad), "dap: and closes it");
  for (int i = 0; i < pad_menu_count(&pad); i++) CHECK(!strstr(pad_menu_label(&pad, i), "Swap A/B"), "dap: no A/B swap");

  /* the trigger pop-up is on the screen, driven by the buttons: a finger on the screen leaves it alone */
  pad_goto(&pad, TAB_EDITOR);
  trigpick_open_block(&d, 0);
  touch_down(&t, 1, t.w / 2, t.top / 2);
  touch_up(&t, 1);
  CHECK(d.tp.mode == TP_BLOCK, "dap: a tap does not close the trigger pop-up");
  find_ctl(CTL_BUTTON, BTN_B, &x, &y);
  touch_down(&t, 1, x, y);
  touch_up(&t, 1);
  CHECK(d.tp.mode == TP_CLOSED, "dap: B does");

  /* STICKS: the circle plays while the D-pad moves through the settings */
  pad_goto(&pad, TAB_STICKS);
  touch_tick(&t);
  desk_draw(&d);
  CHECK(d.circle_r > 0, "dap: the circle is on the screen");
  touch_down(&t, 1, d.circle_x + d.circle_r / 2, d.circle_y);
  CHECK(t.finger[0].has && t.finger[0].ctl.kind == CTL_CIRCLE, "dap: a finger plays the circle");
  find_ctl(CTL_BUTTON, BTN_DOWN, &x, &y);
  touch_down(&t, 2, x, y);
  CHECK(!d.stick.dpad, "dap: the D-pad does not play");
  touch_release_all(&t);
}

void test_touch(void) {
  test_dap();
  fez_init(&s, 1);
  desk_init(&d, &s);
  desk_set_handheld(&d);
  pad_init(&pad, &d);
  touch_init(&t, &d, &pad);
  CHECK(t.page == DECK_EDIT, "touch: the deck opens on EDIT");

  /* the picture's size on the two tablets and in a desktop window */
  int w, h;
  touch_size(1280, 1920, 0, &w, &h);
  CHECK(w == 640 && h == 960, "touch: Surface Go 2 is 2x");
  touch_size(1920, 1280, 0, &w, &h);
  CHECK(w == 960 && h == 640, "touch: Surface Go 2 on its side is 2x too");
  touch_size(1200, 1920, 0, &w, &h);
  CHECK(w == 600 && h == 960, "touch: FZ-G1 is 2x");
  touch_size(800, 1200, 0, &w, &h);
  CHECK(w == 800 && h == 1200, "touch: an 800x1200 window shows 800x1200 at 1, not 400x600 at 1.5");
  touch_size(400, 600, 0, &w, &h);
  CHECK(w == 400 && h == 600, "touch: the smallest window is 400x600 at 1");
  /* large text: one scale more, while the picture stays at least 400 by 600 */
  touch_size(1280, 1920, 1, &w, &h);
  CHECK(w == 426 && h == 640, "touch: large text on a Surface Go 2 is 3x");
  touch_size(1920, 1280, 1, &w, &h);
  CHECK(w == 640 && h == 426, "touch: and on its side");
  touch_size(1200, 1920, 1, &w, &h);
  CHECK(w == 400 && h == 640, "touch: large text on an FZ-G1 is 3x");
  touch_size(600, 900, 1, &w, &h);
  CHECK(w == 600 && h == 900, "touch: large text that would not fit stays at 1");

  check_layouts(400, 600); /* the smallest: labels are tightest here */
  check_layouts(640, 426); /* large text, on its side: the shortest deck */
  check_layouts(600, 960);
  check_layouts(640, 960); /* (last: the tests below are on the Surface's picture) */

  /* two fingers at once: one holds a pad while the other moves a slider */
  int x, y, sx, sy;
  find_ctl(CTL_PAD, 1, &x, &y);
  s.trig = 0;
  touch_down(&t, 1, x, y);
  CHECK(s.trig == 2u, "touch: pad 1 triggers block 1");
  TouchCtl sl = find_ctl(CTL_SLIDER, 2, &sx, &sy);
  touch_down(&t, 2, sx, sy);
  touch_move(&t, 2, sx, 0);
  CHECK(fez_reg_read(&s, REG_MP2) == 32767, "touch: a slider pushed past the top is full");
  touch_move(&t, 2, x, 5000); /* far off to the side and below: it keeps its slider */
  CHECK(fez_reg_read(&s, REG_MP2) == 0, "touch: a finger keeps the slider it landed on");
  touch_move(&t, 1, sx, t.top + sl.y);
  CHECK(fez_reg_read(&s, REG_MP2) == 0, "touch: the pad's finger does not move the slider it strays onto");
  CHECK(t.finger[0].has && t.finger[1].has, "touch: both fingers are held");
  touch_up(&t, 1);
  touch_up(&t, 2);

  /* the bank button: the same slider is MP10 */
  find_ctl(CTL_BANK, 0, &x, &y);
  touch_down(&t, 1, x, y);
  touch_up(&t, 1);
  find_ctl(CTL_SLIDER, 2, &x, &y);
  touch_down(&t, 1, x, t.top + sl.y);
  touch_up(&t, 1);
  CHECK(fez_reg_read(&s, REG_MP10) == 32767 && fez_reg_read(&s, REG_MP2) == 0, "touch: bank 2 moves MP8..15");

  /* the EDIT deck: a screen button, the D-pad held (it repeats through pad_tick), and the menu taking over the deck */
  pad_goto(&pad, TAB_PATCHES); /* (the editor's deck has no screen buttons) */
  t.page = DECK_EDIT;
  touch_tick(&t);
  find_ctl(CTL_DROP, 0, &x, &y);
  touch_down(&t, 1, x, y);
  touch_up(&t, 1);
  find_ctl(CTL_SCREEN, TAB_CTRL, &x, &y);
  touch_down(&t, 1, x, y);
  touch_up(&t, 1);
  CHECK(d.layouts[d.layout].tab[0] == TAB_CTRL && !t.drop, "touch: the PAGE list shows a screen");
  find_ctl(CTL_BUTTON, BTN_DOWN, &x, &y);
  int row = d.vl.sel;
  touch_down(&t, 1, x, y);
  touch_down(&t, 2, x, y);
  for (int i = 0; i < 40; i++) {
    desk_tick(&d, 20);
    pad_tick(&pad);
  }
  CHECK(d.vl.sel > row + 3, "touch: a held button repeats");
  touch_up(&t, 1);
  CHECK(pad.held & (1u << BTN_DOWN), "touch: the second finger still holds the button");
  touch_up(&t, 2);
  CHECK(pad.held == 0, "touch: the button comes up with the last finger");
  t.page = DECK_PLAY;
  pad_button(&pad, BTN_MENU, 1);
  pad_button(&pad, BTN_MENU, 0);
  CHECK(touch_page(&t) == DECK_EDIT, "touch: the menu brings up the EDIT deck");
  find_ctl(CTL_BUTTON, BTN_B, &x, &y);
  touch_down(&t, 1, x, y);
  touch_up(&t, 1);
  CHECK(touch_page(&t) == DECK_PLAY, "touch: B closes the menu and the PLAY deck returns");

  /* the editor's deck: words go in, a number is keyed, and SELECT does not start a new line when let go */
#define TAP(kind, arg)                                                                                                      \
  do {                                                                                                                      \
    find_ctl(kind, arg, &x, &y);                                                                                            \
    touch_down(&t, 1, x, y);                                                                                                \
    touch_up(&t, 1);                                                                                                        \
  } while (0)
  pad_goto(&pad, TAB_EDITOR);
  t.page = DECK_EDIT;
  touch_tick(&t);
  CHECK(d.cv.h == 480 && t.cv.h == 480, "touch: the editor splits the picture in half");
  d.ed.text[d.ed.blk][0] = '\0';
  d.ed.cursor = 0;
  d.ed.anchor = -1;
  TAP(CTL_LIST, PT_NUMS);
  TAP(CTL_KEY, 4);
  TAP(CTL_KEY, 0);
  TAP(CTL_KEY, 0);
  TAP(CTL_KEY, 0);
  TAP(CTL_KEY, KEY_PUT);
  TAP(CTL_KEY, 9);
  TAP(CTL_KEY, 9);
  TAP(CTL_KEY, 9);
  TAP(CTL_KEY, 9);
  TAP(CTL_KEY, 9);
  CHECK(t.number == 32767, "touch: a keyed number stops at 32767");
  TAP(CTL_KEY, 9);
  TAP(CTL_KEY, KEY_RUB);
  CHECK(t.number == 3276, "touch: one DEL takes off a digit, however many keys went past 32767");
  TAP(CTL_KEY, KEY_RUB);
  TAP(CTL_KEY, KEY_RUB);
  TAP(CTL_KEY, KEY_RUB);
  TAP(CTL_KEY, KEY_RUB);
  CHECK(!t.keyed && t.number == 0, "touch: rubbed out to nothing");
  TAP(CTL_KEY, 9);
  TAP(CTL_KEY, 9);
  TAP(CTL_KEY, 9);
  TAP(CTL_KEY, 9);
  TAP(CTL_KEY, 9);
  TAP(CTL_LIST, PT_NOTES);
  TAP(CTL_OCTAVE, 4);
  TAP(CTL_NOTE, 1);
  TAP(CTL_LIST, PT_REGS);
  {
    int first, count, g = 2;
    wordpick_reg_group(&pad.pick, g, &first, &count);
    TAP(CTL_GROUP, g);
    TAP(CTL_REG, first);
  }
  TAP(CTL_TOKEN, 1);
  CHECK(!strncmp(d.ed.text[d.ed.blk], "4000 C#4 PITCH !", 16), "touch: the editor deck puts words in");
  char before[BLOCK_SRC_MAX];
  snprintf(before, sizeof before, "%s", d.ed.text[d.ed.blk]);
  TAP(CTL_SHIFT, 0);
  CHECK(!strcmp(before, d.ed.text[d.ed.blk]) && pad.held == 0, "touch: SELECT alone changes nothing");
  find_ctl(CTL_SHIFT, 0, &x, &y);
  touch_down(&t, 2, x, y);
  TAP(CTL_BUTTON, BTN_LEFT);
  touch_up(&t, 2);
  CHECK(d.ed.anchor >= 0, "touch: SELECT held with an arrow selects");
  d.ed.anchor = -1;
  TAP(CTL_UNDO, 0);
  CHECK(strcmp(before, d.ed.text[d.ed.blk]), "touch: UNDO takes a change back");
  TAP(CTL_DROP, 0);
  CHECK(t.drop, "touch: PAGE opens its list");
  touch_down(&t, 1, 5, t.top + t.cv.h - 5);
  touch_up(&t, 1);
  CHECK(!t.drop, "touch: a touch beside the list closes it");
  TAP(CTL_DROP, 0);
  TAP(CTL_SCREEN, 100 + DEV_CELLULAR);
  CHECK(d.layouts[d.layout].tab[0] == TAB_DEVICES && d.dev.sub == DEV_CELLULAR,
        "touch: PAGE goes straight to a DEVICES page");
  TAP(CTL_DROP, 0);
  TAP(CTL_SCREEN, TAB_CTRL);
  CHECK(!t.drop && d.layouts[d.layout].tab[0] == TAB_CTRL, "touch: the PAGE list goes to a screen");
  /* the menu: a checkbox stays open and ticks; an action closes it; the handheld's own menu never opens */
  pad_goto(&pad, TAB_EDITOR);
  t.page = DECK_EDIT;
  touch_tick(&t);
  TAP(CTL_DROP, 0);
  TAP(CTL_SCREEN, -1);
  CHECK(t.drop == DROP_MENU && !pad_overlay(&pad), "touch: MENU opens on the deck");
  {
    int undo = 0;
    for (int i = 0; i < pad_menu_count(&pad); i++) {
      CHECK(!strstr(pad_menu_label(&pad, i), "Runs on"),
            "touch: no Runs on rows in the tablet's menu (the deck's RUNS ON does it)");
      if (!strcmp(pad_menu_label(&pad, i), "Undo")) undo = i;
    }
    TAP(CTL_MENU, undo);
    CHECK(t.drop == DROP_NONE && !pad_overlay(&pad), "touch: a menu action closes the menu");
  }
  /* Patches: New blank patch is listed once */
  pad_goto(&pad, TAB_PATCHES);
  {
    int news = 0;
    for (int i = 0; i < pad_menu_count(&pad); i++) news += !strcmp(pad_menu_label(&pad, i), "New blank patch");
    CHECK(news == 1, "touch: New blank patch is in the Patches menu once");
  }
  pad_goto(&pad, TAB_EDITOR);
  touch_tick(&t);

  /* the editor's menu has no Reference (it opens the handheld's palette); Text toggles large text and stays open */
  TAP(CTL_DROP, 0);
  TAP(CTL_SCREEN, -1);
  {
    int text = -1;
    for (int i = 0; i < pad_menu_count(&pad); i++) {
      CHECK(strcmp(pad_menu_label(&pad, i), "Reference"), "touch: no Reference on the tablet");
      if (!strncmp(pad_menu_label(&pad, i), "Text: ", 6)) text = i;
    }
    CHECK(text >= 0 && !d.setup.big_text, "touch: the menu has Text");
    TAP(CTL_MENU, text);
    CHECK(d.setup.big_text && t.drop == DROP_MENU && !strcmp(pad_menu_label(&pad, text), "Text: large"),
          "touch: Text makes it large and stays");
    TAP(CTL_MENU, text);
    CHECK(!d.setup.big_text, "touch: and back");

    /* Full screen only asks: main.c changes the window, then sets d.fullscreen, which ticks the box */
    int full = -1;
    for (int i = 0; i < pad_menu_count(&pad); i++)
      if (!strcmp(pad_menu_label(&pad, i), "[ ] Full screen")) full = i;
    CHECK(full >= 0 && !d.full_toggle, "touch: the menu has Full screen");
    TAP(CTL_MENU, full);
    CHECK(d.full_toggle && t.drop == DROP_MENU, "touch: Full screen asks main.c and stays");
    d.full_toggle = 0;
    d.fullscreen = 1;
    CHECK(!strcmp(pad_menu_label(&pad, full), "[x] Full screen"), "touch: its box is ticked while full screen");
    d.fullscreen = 0;
  }
  TAP(CTL_DROP, 0);

  /* Setup from the menu: the deck drives it; F1 and F2 work from a keyboard */
  TAP(CTL_DROP, 0);
  TAP(CTL_SCREEN, -1);
  for (int i = 0; i < pad_menu_count(&pad); i++)
    if (!strcmp(pad_menu_label(&pad, i), "Setup")) {
      TAP(CTL_MENU, i);
      break;
    }
  touch_tick(&t);
  CHECK(d.setup_open && touch_page(&t) == DECK_EDIT, "touch: the menu opens setup");
  check_page(DECK_EDIT);
  {
    int row = d.setup_row, mono = d.setup.mono;
    TAP(CTL_BUTTON, BTN_RIGHT);
    CHECK(d.setup.mono != mono, "touch: Right changes the theme");
    d.setup.mono = mono;
    TAP(CTL_BUTTON, BTN_DOWN);
    TAP(CTL_BUTTON, BTN_DOWN); /* the glow row, */
    TAP(CTL_BUTTON, BTN_DOWN); /* the backdrop row, then past the text size and layout rows */
    CHECK(d.setup_row == row + 5, "touch: setup skips the text size and layout rows");
    TAP(CTL_BUTTON, BTN_R2);
    CHECK(d.setup_row > row + 5, "touch: NEXT changes the setup tab");
    TAP(CTL_BUTTON, BTN_B);
    CHECK(!d.setup_open, "touch: B closes setup");
  }
  touch_tick(&t);
  desk_key(&d, KEY_F1, 0);
  CHECK(d.help && pad_overlay(&pad), "touch: F1 opens help");
  touch_tick(&t);
  TAP(CTL_BUTTON, BTN_B);
  CHECK(!d.help, "touch: B closes help");
  desk_key(&d, KEY_F2, 0);
  CHECK(d.setup_open, "touch: F2 opens setup");
  desk_key(&d, KEY_F2, 0);
  touch_tick(&t);

  /* the speed test leaves the menu open, to show its score */
  TAP(CTL_DROP, 0);
  TAP(CTL_SCREEN, -1);
  for (int i = 0; i < pad_menu_count(&pad); i++)
    if (!strncmp(pad_menu_label(&pad, i), "Speed test", 10)) {
      TAP(CTL_MENU, i);
      break;
    }
  CHECK(d.bench_req == 1 && t.drop == DROP_MENU, "touch: the speed test keeps the menu open");
  d.bench_req = 0;
  TAP(CTL_DROP, 0);

  /* Quit asks first, and the menu has no Button help */
  TAP(CTL_DROP, 0);
  TAP(CTL_SCREEN, -1);
  {
    int quit = -1;
    for (int i = 0; i < pad_menu_count(&pad); i++) {
      CHECK(strcmp(pad_menu_label(&pad, i), "Button help"), "touch: no button help on the tablet");
      CHECK(!strstr(pad_menu_label(&pad, i), "Swap A/B"), "touch: no A/B swap on the tablet");
      if (pad_menu_is_quit(&pad, i)) quit = i;
    }
    CHECK(quit >= 0 && !strcmp(pad_menu_label(&pad, quit), "Quit"), "touch: the menu has Quit");
    TAP(CTL_MENU, quit);
    CHECK(!d.quit && t.drop == DROP_QUIT, "touch: Quit asks first");
    TAP(CTL_QUIT, 0);
    CHECK(!d.quit && t.drop == DROP_NONE, "touch: NO stays");
    TAP(CTL_DROP, 0);
    TAP(CTL_SCREEN, -1);
    TAP(CTL_MENU, quit);
    TAP(CTL_QUIT, 1);
    CHECK(d.quit, "touch: YES quits");
    d.quit = 0;
  }
  t.page = DECK_PLAY;
  t.list = PT_STACK;
  touch_tick(&t);
#undef TAP

  /* STICKS: a finger in the circle plays; lifting lets go */
  pad_goto(&pad, TAB_STICKS);
  t.page = DECK_PLAY;
  touch_tick(&t);
  desk_draw(&d);
  CHECK(d.circle_r > 20 && d.circle_y + d.circle_r <= t.top, "touch: the circle is on the screen");
  {
    int cx = d.circle_x, cy = d.circle_y, r = d.circle_r;
    touch_down(&t, 1, cx + r / 2, cy - r / 2);
    CHECK(d.stick.dir == 1 && s.gate_hold, "touch: up and right plays degree 1");
    touch_move(&t, 1, cx, cy + 3 * r);
    CHECK(d.stick.dir == 4 && d.stick.y == -32767, "touch: dragged outside, a full push down");
    find_ctl(CTL_PAD, 0, &x, &y);
    s.trig = 0;
    touch_down(&t, 2, x, y);
    touch_up(&t, 2);
    CHECK((s.trig & 1u) && s.gate_hold, "touch: a pad while the circle is held");
    touch_up(&t, 1);
    CHECK(!s.gate_hold && !play_stick_active(&d.stick), "touch: lifting lets the note go");
    touch_down(&t, 1, cx, cy - r / 2); /* the screen changes under the finger (a gamepad's R1) */
    d.layouts[d.layout].tab[0] = TAB_CTRL;
    desk_tick(&d, 20);
    touch_tick(&t);
    touch_move(&t, 1, cx + r / 2, cy);
    CHECK(!s.gate_hold && !t.finger[0].has, "touch: the circle's finger lets go when STICKS goes");
    touch_up(&t, 1);
    d.layouts[d.layout].tab[0] = TAB_STICKS;
    touch_tick(&t);
    desk_draw(&d);
    t.page = DECK_EDIT;
    touch_tick(&t);
    {
      int ax, ay, bx, by, cx2, cy2, dx, dy;
      find_ctl(CTL_BUTTON, BTN_A, &ax, &ay);
      find_ctl(CTL_BUTTON, BTN_B, &bx, &by);
      find_ctl(CTL_BUTTON, BTN_X, &cx2, &cy2);
      find_ctl(CTL_BUTTON, BTN_Y, &dx, &dy);
      CHECK(ay < by && by < cy2 && bx > ax && ax == cx2 && dx < ax && dy == by,
            "touch: on STICKS P0..P3 go clockwise from the top");
    }
    int sel = d.dev.sel[DEV_STICK];
    find_ctl(CTL_BUTTON, BTN_DOWN, &x, &y);
    touch_down(&t, 1, x, y);
    CHECK(d.dev.sel[DEV_STICK] == sel + 1 && !s.gate_hold,
          "touch: on STICKS the D-pad edits the settings and plays nothing");
    touch_up(&t, 1);
    t.page = DECK_PLAY;
    touch_tick(&t);
    desk_draw(&d);
    touch_down(&t, 1, cx + r - 1, cy + r - 1);
    CHECK(!s.gate_hold && !t.finger[0].has, "touch: the corner outside the circle is silent");
    touch_up(&t, 1);
  }

  /* RUN applies the block and runs it once */
  pad_goto(&pad, TAB_EDITOR);
  t.page = DECK_EDIT;
  touch_tick(&t);
  snprintf(d.ed.text[d.ed.blk], BLOCK_SRC_MAX, "123 S0 !");
  d.ed.cursor = 8;
  d.ed.anchor = -1;
  find_ctl(CTL_GO, 0, &x, &y);
  touch_down(&t, 1, x, y);
  touch_up(&t, 1);
  fez_tick(&s, 5);
  CHECK(fez_reg_read(&s, REG_S0) == 123, "touch: RUN applies and runs the block");

  /* a finger on the screen's chips: a chip is selected, the same chip again moves to the gap after it, empty space finds the nearest gap */
  pad_goto(&pad, TAB_EDITOR);
  t.page = DECK_EDIT;
  touch_tick(&t);
  snprintf(d.ed.text[d.ed.blk], BLOCK_SRC_MAX, "1 2 3");
  d.ed.cursor = 0;
  d.ed.anchor = -1;
  d.ed.chip_on = 0;
  desk_draw(&d);
  {
    int mid[8], cy = d.ed.chip_y + d.ed.chip_pitch / 2;
    CHECK(chip_middles(mid, 8) == 3, "touch: three chips drawn on the first row");
    touch_down(&t, 1, mid[0], cy);
    touch_up(&t, 1);
    CHECK(d.ed.cursor == 1 && d.ed.chip_on, "touch: a finger on a chip selects it");
    touch_down(&t, 1, mid[0], cy);
    touch_up(&t, 1);
    CHECK(d.ed.cursor == 1 && !d.ed.chip_on, "touch: the same chip again moves to the gap after it");
    touch_down(&t, 1, mid[1], cy);
    touch_up(&t, 1);
    CHECK(d.ed.cursor == 3 && d.ed.chip_on, "touch: another chip is selected");
    touch_down(&t, 1, d.ed.chip_x + d.ed.chip_w - 4, cy);
    touch_up(&t, 1);
    CHECK(d.ed.cursor == 5 && !d.ed.chip_on, "touch: empty space on the row finds the gap nearest to it");
    touch_down(&t, 1, d.ed.grid_x + 3 * d.ed.grid_pitch + 2, d.ed.grid_y + 2);
    touch_up(&t, 1);
    CHECK(d.ed.blk == 3, "touch: a finger on a cell of the block grid picks that block");
    touch_down(&t, 1, d.ed.grid_x + 10 * d.ed.grid_pitch + 2, d.ed.grid_y + d.ed.grid_h - 1);
    touch_up(&t, 1);
    CHECK(d.ed.blk == 10, "touch: and the whole band under the cells counts, not only the cells");
  }

  /* the scope's strip, and the screen taking fingers: a CTRL row and its bar, the patch lists */
  pad_goto(&pad, TAB_EDITOR);
  t.page = DECK_EDIT;
  touch_tick(&t);
  desk_draw(&d);
  CHECK(d.layouts[d.layout].tab[1] == TAB_SCOPE && d.rect[1].y == 0 && d.rect[0].y == d.rect[1].h,
        "touch: the scope has a strip over the screen");
  CHECK(!desk_tab_shown(&d, TAB_SCOPE), "touch: so there is no SCOPE screen");
  touch_set_canvas(&t, px, 960, 640);
  touch_tick(&t); /* on its side: a column on the right, full height, text still at 1 */
  CHECK(d.rect[1].x == d.rect[0].w && d.rect[1].y == 0 && d.rect[1].h == d.rect[0].h && d.scale == 1,
        "touch: on its side the scope is a column");
  touch_set_canvas(&t, px, 640, 960);
  touch_tick(&t);
  desk_draw(&d);
  /* the scope's list of changes: a register written shows; the LFO, which moves by itself, does not; a patch load is not listed */
  {
    int cut = -1, lfo = -1, fold = -1;
    for (int i = 0; i < d.nregs; i++) {
      if (d.regs[i].addr == REG_CUTOFF) cut = i;
      if (d.regs[i].addr == REG_LFO) lfo = i;
      if (d.regs[i].addr == REG_FOLD) fold = i;
    }
    desk_tick(&d, 20);
    regview_write(&s, REG_CUTOFF, fez_reg_read(&s, REG_CUTOFF) ^ 1024);
    fez_tick(&s, 5);
    desk_tick(&d, 20);
    CHECK(d.chg.at[cut] > 0 && d.chg.at[lfo] == 0, "touch: the scope lists a changed register, not the LFO");
    desk_patches_loaded_example(&d, 0);
    desk_reload_editor(&d);
    d.chg.at[fold] = 0;
    desk_tick(&d, 20);
    CHECK(d.chg.at[fold] == 0, "touch: a patch load is not listed as changes");
  }
  CHECK(d.bar.n == 0, "touch: no tab bar on the tablet (PAGE changes screen)");
  pad_goto(&pad, TAB_CTRL);
  touch_tick(&t);
  desk_draw(&d);
  {
    int r = 0, row = -1;
    for (; r < d.list.rows && row < 0; r++) { /* the first row on show with a bar */
      int c = d.crow[d.list.top + r];
      const char *const *names;
      if (c >= 0 && !d.regs[c].ro && !d.regs[c].wo && !d.regs[c].is_signed && !fez_is_trigger_set(d.regs[c].addr) &&
          !regview_choices(d.regs[c].addr, &names))
        row = d.list.top + r;
    }
    int a = d.regs[d.crow[row]].addr, from = fez_reg_read(&s, a);
    int ty = d.list.y + (row - d.list.top) * d.list.rh + d.list.rh / 2, tx = d.list.x + d.list.bar_w / 2;
    touch_down(&t, 1, tx, ty);
    CHECK(d.vl.sel == row && fez_reg_read(&s, a) == from, "touch: a finger on a CTRL row picks it and changes nothing");
    touch_move(&t, 1, tx + 2, ty);
    CHECK(fez_reg_read(&s, a) == from, "touch: a little wobble changes nothing");
    touch_move(&t, 1, tx - d.list.bar_w, ty);
    CHECK(fez_reg_read(&s, a) == 0, "touch: dragged a bar's width left, the value is 0");
    touch_up(&t, 1);
    touch_move(&t, 1, tx + d.list.bar_w, ty);
    CHECK(fez_reg_read(&s, a) == 0, "touch: after lifting, nothing follows");
  }
  pad_goto(&pad, TAB_PATCHES);
  desk_reload_editor(&d);
  d.pat.sub = SUB_MINE;
  touch_tick(&t);
  desk_draw(&d);
  {
    int hx = d.pat.tabs.x0[1] + 2, hy = d.pat.tabs.y + d.pat.tabs.h / 2; /* the EXAMPLES sub-tab */
    touch_down(&t, 1, hx, hy);
    touch_up(&t, 1);
    CHECK(d.pat.sub == SUB_EXAMPLES, "touch: EXAMPLES on the header shows them");
    desk_draw(&d);
    int y2 = d.list.y + 2 * d.list.rh + 1, want = d.list.top + 2;
    touch_down(&t, 1, d.list.x + 10, y2);
    touch_up(&t, 1);
    CHECK(d.pat.sel[SUB_EXAMPLES] == want && !d.loaded_user, "touch: a finger on a patch picks it");
    char was[PATCH_NAME_MAX];
    snprintf(was, sizeof was, "%s", d.loaded_name);
    desk_draw(&d);
    touch_down(&t, 1, d.list.x + 10, d.list.y + (want - d.list.top) * d.list.rh + 1);
    touch_up(&t, 1);
    CHECK(strcmp(was, d.loaded_name) != 0, "touch: the picked patch again loads it");
  }
  /* SEQ: a row picks its step, its box switches it, a drag along the bar moves the note in whole semitones */
  pad_goto(&pad, TAB_SEQ);
  s.mem[REG_SQLEN] = 8;
  s.mem[REG_SQEN] = 255;
  s.mem[REG_SQ0 + 2] = 15360;
  touch_tick(&t);
  desk_draw(&d);
  {
    Hit box = d.seq.step[2][0], bar = d.seq.step[2][1];
    int ty = box.y + box.h / 2, on_x = box.x + box.w / 2, bar_x = bar.x + 2;
    touch_down(&t, 1, on_x, ty);
    touch_up(&t, 1);
    CHECK(d.seq.sel == 2 && s.mem[REG_SQEN] == (255 ^ 4),
          "touch: SEQ, a finger on a step's box picks the step and switches it off");
    touch_down(&t, 1, bar_x, ty);
    CHECK(s.mem[REG_SQ0 + 2] == 15360, "touch: SEQ, landing on the bar changes nothing");
    touch_move(&t, 1, bar_x + bar.w / 48 * 2 + 1, ty); /* about two semitones' worth (the bar is 48) */
    CHECK(s.mem[REG_SQ0 + 2] == 15360 + 2 * 256, "touch: SEQ, a drag moves the note two whole semitones");
    touch_up(&t, 1);
    s.mem[REG_SQDRV] = 3;
    touch_down(&t, 1, d.seq.pitch.x + 2, d.seq.pitch.y + 2);
    touch_up(&t, 1);
    CHECK(s.mem[REG_SQDRV] == 2, "touch: SEQ, a finger on the PITCH box switches pitch driving off");
    touch_down(&t, 1, d.seq.len.x + 1, d.seq.len.y + d.seq.len.h / 2);
    touch_move(&t, 1, d.seq.len.x + 1 - d.seq.len.w, d.seq.len.y + d.seq.len.h / 2);
    CHECK(s.mem[REG_SQLEN] == 1, "touch: SEQ, a drag left along LENGTH shortens the loop to one step");
    s.mem[REG_SQLEN] = 8;
    touch_up(&t, 1);
  }
  /* PULSERS: a finger on a TM cell toggles that pulser's bit in TMPUL, one on a block cell its block, and a drag along the rate
     bar sets the rate; the keys keep Left/Right within a line and Up/Down come back to the column they left */
  pad_goto(&pad, TAB_PULSERS);
  fez_load_patch(&s, 0);
  s.mem[REG_TMPUL] = 0;
  s.mem[REG_PBLK0 + 1] = 0;
  s.mem[REG_PRATE0 + 3] = 120;
  touch_tick(&t);
  desk_draw(&d);
  {
    Hit tm = d.pul.line[5].cell[2]; /* line 5 is TM; its third cell is P2 */
    touch_down(&t, 1, tm.x + tm.w / 2, tm.y + tm.h / 2);
    touch_up(&t, 1);
    CHECK(s.mem[REG_TMPUL] == 4 && d.pul.row == 5 && d.pul.field == 2,
          "touch: PULSERS, a finger on TM's P2 cell sets its bit in TMPUL");
    Hit b5 = d.pul.line[8].cell[5]; /* line 8 is P1's blocks; cell 5 is block 5 */
    touch_down(&t, 1, b5.x + b5.w / 2, b5.y + b5.h / 2);
    touch_up(&t, 1);
    CHECK(s.mem[REG_PBLK0 + 1] == 1 << 5 && d.pul.row == 8, "touch: PULSERS, a finger on P1's block 5 puts it in PBLK1");
    Hit bar = d.pul.line[3].cell[1]; /* P3's rate bar */
    int bar_x = bar.x + 2, ty = bar.y + bar.h / 2;
    touch_down(&t, 1, bar_x, ty);
    CHECK(s.mem[REG_PRATE0 + 3] == 120, "touch: PULSERS, landing on the rate bar changes nothing");
    touch_move(&t, 1, bar_x + bar.w, ty);
    CHECK(s.mem[REG_PRATE0 + 3] == 600, "touch: PULSERS, a bar's width right is the top rate");
    touch_up(&t, 1);
    d.pul.row = 0;
    d.pul.field = 1;
    desk_key(&d, KEY_RIGHT, 0); /* RATE, then Right: round to RUN, not onto another line */
    CHECK(d.pul.row == 0 && d.pul.field == 0, "PULSERS: Right from RATE goes round to RUN");
    d.pul.row = 3;
    d.pul.field = 1;
    desk_key(&d, KEY_DOWN, 0);
    CHECK(d.pul.row == 4, "PULSERS: Down from P3's line goes to the clocks");
    desk_key(&d, KEY_UP, 0);
    CHECK(d.pul.row == 3 && d.pul.field == 1, "PULSERS: Up again comes back to RATE");
  }
  /* MATRIX: a row picks the route and cell, the same cell again opens its list, a tap in the list picks and a second
     chooses; a drag along the bar sets the weight */
  pad_goto(&pad, TAB_MATRIX);
  fez_load_patch(&s, 0);
  desk_reload_editor(&d);
  touch_tick(&t);
  desk_draw(&d);
  if (s.nroutes > 0) {
    int ty = d.list.y + d.list.rh / 2 - d.list.top * d.list.rh, src_x = d.mtx.dst_x[0] - 2 * d.list.cw;
    s.routes[0].w = 1000;
    d.mtx.row = 1;
    d.mtx.cell = 1;
    touch_down(&t, 1, src_x, ty);
    touch_up(&t, 1);
    CHECK(d.mtx.row == 0 && d.mtx.cell == 0 && d.mtx.mode == MTX_NORMAL,
          "touch: MATRIX, a finger picks the route and its SOURCE");
    touch_down(&t, 1, src_x, ty);
    touch_up(&t, 1);
    CHECK(d.mtx.mode == MTX_PICK_SRC, "touch: MATRIX, SOURCE again opens the list of sources");
    desk_draw(&d);
    int was = d.mtx.psel, r = 0;
    for (; r < d.list.rows; r++) { /* an entry other than the selected one */
      int y = d.list.y + r * d.list.rh + 1;
      touch_down(&t, 1, d.list.x + 2, y);
      touch_up(&t, 1);
      if (d.mtx.psel != was) break;
    }
    CHECK(d.mtx.psel != was && d.mtx.mode == MTX_PICK_SRC, "touch: MATRIX, a tap in the list picks an entry");
    int chosen = d.mtx.psel + 1; /* (sources start at 1, the list at 0, unfiltered) */
    touch_down(&t, 1, d.list.x + 2, d.list.y + r * d.list.rh + 1);
    touch_up(&t, 1);
    CHECK(d.mtx.mode == MTX_NORMAL && s.routes[0].src == chosen, "touch: MATRIX, the picked entry again chooses it");
    desk_draw(&d);
    int bar_x = d.mtx.bar_x + 2 * d.list.cw;
    ty = d.list.y + (0 - d.list.top) * d.list.rh + d.list.rh / 2;
    touch_down(&t, 1, bar_x, ty);
    CHECK(s.routes[0].w == 1000 && d.mtx.cell == 2, "touch: MATRIX, landing on the bar picks WEIGHT and changes nothing");
    touch_move(&t, 1, bar_x - d.list.bar_w, ty);
    CHECK(s.routes[0].w == -32767, "touch: MATRIX, a bar's width left is the most negative weight");
    touch_up(&t, 1);
    /* the bar is drawn at the cube root of the weight and the finger follows it: from 0, a quarter of the way to the right end
       (x = 0.25) is 32767 x 0.25^3, a small weight, so a gentle vibrato has room in the middle of the bar */
    s.routes[0].w = 0;
    touch_down(&t, 1, bar_x, ty);
    touch_move(&t, 1, bar_x + d.list.bar_w / 8, ty);
    CHECK(s.routes[0].w >= 440 && s.routes[0].w <= 580,
          "touch: MATRIX, a drag to a quarter of the bar is a small weight (about 512)");
    touch_up(&t, 1);
    /* typing and stepping a weight in its destination's units: semitones on a pitch route */
    s.routes[0].dst = REG_PITCH;
    d.mtx.row = 0;
    d.mtx.cell = 2;
    d.mtx.mode = MTX_NORMAL;
    desk_text(&d, '0');
    desk_text(&d, '.');
    desk_text(&d, '2');
    desk_text(&d, '5');
    desk_key(&d, KEY_ENTER, 0);
    CHECK(s.routes[0].w == 64, "MATRIX: typing 0.25 on a pitch route is raw 64 (a quarter of a semitone)");
    s.routes[0].dst = REG_CUTOFF;
    desk_text(&d, '5');
    desk_text(&d, '0');
    desk_key(&d, KEY_ENTER, 0);
    CHECK(s.routes[0].w == 16384, "MATRIX: typing 50 on another route is 50%");
    s.routes[0].w = 0;
    d.mtx.mode = MTX_ADJUST;
    for (int k = 0; k < 20; k++) desk_key(&d, KEY_RIGHT, 0);
    CHECK(s.routes[0].w > 50 && s.routes[0].w < 400,
          "MATRIX: Left/Right steps grow with the weight, so a gentle weight is reachable");
    d.mtx.mode = MTX_NORMAL;
    /* "+ ADD": a first tap picks the row, a second adds a route and opens its list of sources; a tap outside the list gives up */
    desk_draw(&d);
    int nr = s.nroutes, add_y = d.list.y + (nr - d.list.top) * d.list.rh + d.list.rh / 2;
    touch_down(&t, 1, d.list.x + 2, add_y);
    touch_up(&t, 1);
    CHECK(d.mtx.row == nr && s.nroutes == nr, "touch: MATRIX, a finger picks the + ADD row");
    touch_down(&t, 1, d.list.x + 2, add_y);
    touch_up(&t, 1);
    CHECK(s.nroutes == nr + 1 && d.mtx.mode == MTX_PICK_SRC && d.mtx.adding,
          "touch: MATRIX, + ADD again adds a route and opens its sources");
    desk_draw(&d);
    touch_down(&t, 1, d.list.x - 3, d.list.y);
    touch_up(&t, 1);
    CHECK(s.nroutes == nr && d.mtx.mode == MTX_NORMAL, "touch: MATRIX, a tap outside the list gives up the new route");
  } else CHECK(0, "touch: example 0 has a route to test MATRIX with");
  /* a screen with no actions leaves their row and its dead buttons out, so its deck is shorter */
  pad_goto(&pad, TAB_DEVICES);
  d.dev.sub = DEV_CELLULAR;
  t.page = DECK_EDIT;
  touch_tick(&t);
  {
    int tall = t.cv.h;
    d.dev.sub = DEV_QUANTISER;
    touch_tick(&t);
    TouchCtl c[TOUCH_CTLS];
    int n = touch_layout(&t, DECK_EDIT, c), dead = 0;
    for (int i = 0; i < n; i++) dead |= c[i].kind == CTL_ACTION || (c[i].kind == CTL_BUTTON && c[i].arg == BTN_B);
    CHECK(!dead && t.cv.h < tall, "touch: no action row or dead buttons on QUANTISER, and a shorter deck");
  }
  /* LORENZ and CELLULAR have a BLOCKS button in their action row: it opens the trigger pop-up on their set */
  {
    static const struct {
      int sub, reg;
    } PAGES_WITH_SETS[] = {
        {DEV_LORENZ,   REG_LZBLK},
        {DEV_CELLULAR, REG_CABLK}
    };
    for (int k = 0; k < 2; k++) {
      d.dev.sub = PAGES_WITH_SETS[k].sub;
      touch_tick(&t);
      TouchCtl c[TOUCH_CTLS];
      int n = touch_layout(&t, DECK_EDIT, c), found = -1;
      for (int i = 0; i < n; i++)
        if (c[i].kind == CTL_ACTION && !strcmp(touch_label(&t, &c[i]), "BLOCKS")) found = i;
      CHECK(found >= 0, "touch: a BLOCKS button in the action row");
      if (found < 0) continue;
      touch_down(&t, 1, c[found].x + c[found].w / 2, t.top + c[found].y + c[found].h / 2);
      touch_up(&t, 1);
      touch_tick(&t);
      CHECK(d.tp.mode == TP_SOURCE && d.tp.target == PAGES_WITH_SETS[k].reg && trigpick_cells(&d) == 16,
            "touch: BLOCKS opens the page's set, sixteen boxes");
      trigpick_close(&d);
    }
  }
  d.dev.sub = 0;

  /* the editor deck's TRIGGERS button opens the trigger pop-up as a row of boxes just above itself, on the deck; the rest of
     the deck stays as it was. A box ticks its source for this block and the row stays; the button closes it again. */
  pad_goto(&pad, TAB_EDITOR);
  t.page = DECK_EDIT;
  touch_tick(&t);
  {
    TouchCtl c = find_ctl(CTL_RUNS, 0, &x, &y);
    CHECK(!strcmp(touch_label(&t, &c), "TRIGGERS"), "touch: the editor has a TRIGGERS button");
    touch_down(&t, 1, x, y);
    touch_up(&t, 1);
    touch_tick(&t);
    CHECK(d.tp.mode == TP_BLOCK && d.tp.target == d.ed.blk && touch_coding(&t),
          "touch: it opens the pop-up for this block, and the editor's deck stays");
    for (t.list = 0; t.list < PICK_LISTS; t.list++) check_page(DECK_EDIT); /* (the row fits, and overlaps nothing) */
    t.list = PT_STACK;
    int was = fez_block_sources(&s, d.ed.blk), bx, by;
    TouchCtl ca = find_ctl(CTL_TRIG, 4, &bx, &by);
    CHECK(!strcmp(touch_label(&t, &ca), "CA") && by < y, "touch: the row is above the button, CA its fifth box");
    touch_down(&t, 1, bx, by);
    touch_up(&t, 1);
    CHECK(fez_block_sources(&s, d.ed.blk) == (was ^ 16) && d.tp.mode == TP_BLOCK,
          "touch: a box ticks its source for this block, and the row stays");
    find_ctl(CTL_TRIG, 10, &bx, &by);
    touch_down(&t, 1, bx, by);
    touch_up(&t, 1);
    CHECK(fez_block_sources(&s, d.ed.blk) == (was ^ 16 ^ 1024), "touch: the last box is PAD3");
    touch_down(&t, 1, bx, by);
    touch_up(&t, 1);
    find_ctl(CTL_TRIG, 4, &bx, &by);
    touch_down(&t, 1, bx, by);
    touch_up(&t, 1);
    CHECK(fez_block_sources(&s, d.ed.blk) == was, "touch: tapped again, they untick");
    touch_down(&t, 1, x, y);
    touch_up(&t, 1);
    CHECK(d.tp.mode == TP_CLOSED, "touch: the button closes the row again");
  }

  /* the CELLULAR page: A on its BLOCKS setting opens a row of sixteen blocks on the deck, in place of the pads; a finger on
     the screen closes it */
  pad_goto(&pad, TAB_DEVICES);
  d.dev.sub = DEV_CELLULAR;
  t.page = DECK_EDIT;
  touch_tick(&t);
  {
    int row = -1, n;
    const Setting *st = settings_of(&d, DEV_CELLULAR, &n);
    for (int i = 0; i < n; i++)
      if (st[i].addr == REG_CABLK) row = i;
    d.dev.sel[DEV_CELLULAR] = row;
    s.mem[REG_CABLK] = 0;
    int ax, ay;
    find_ctl(CTL_BUTTON, BTN_A, &ax, &ay);
    touch_down(&t, 1, ax, ay);
    touch_up(&t, 1);
    touch_tick(&t);
    CHECK(d.tp.mode == TP_SOURCE && d.tp.target == REG_CABLK, "touch: A on CELLULAR's BLOCKS opens its pop-up");
    check_page(DECK_EDIT);
    int bx, by;
    TouchCtl b15 = find_ctl(CTL_TRIG, 15, &bx, &by);
    CHECK(!strcmp(touch_label(&t, &b15), "BF"), "touch: the row has sixteen boxes, B0 to BF");
    touch_down(&t, 1, bx, by);
    touch_up(&t, 1);
    find_ctl(CTL_TRIG, 1, &bx, &by);
    touch_down(&t, 1, bx, by);
    touch_up(&t, 1);
    CHECK((s.mem[REG_CABLK] & 0xffff) == 0x8002 && d.tp.mode == TP_SOURCE, "touch: BF and B1 ticked: CABLK is 0x8002");
    char hex[16];
    regview_fmt_blocks(hex, sizeof hex, s.mem[REG_CABLK]);
    CHECK(!strcmp(hex, "0x8002"), "a set shows as four hex digits");
    desk_draw(&d);
    touch_down(&t, 1, d.cv.w / 2, t.top / 2);
    touch_up(&t, 1);
    CHECK(d.tp.mode == TP_CLOSED && (s.mem[REG_CABLK] & 0xffff) == 0x8002,
          "touch: a finger on the screen closes it, and changes nothing");
    s.mem[REG_CABLK] = 0;
    d.dev.sub = 0;
  }

  /* a keyboard: the editor moves by character and is typed into; a touch goes back to words */
  pad_goto(&pad, TAB_EDITOR);
  t.page = DECK_EDIT;
  touch_tick(&t);
  snprintf(d.ed.text[d.ed.blk], BLOCK_SRC_MAX, "100 CUTOFF !");
  d.ed.cursor = 10;
  d.ed.anchor = -1;
  d.typing = 1;
  desk_key(&d, KEY_LEFT, 0);
  CHECK(d.ed.cursor == 9, "touch: with a keyboard Left moves one character");
  desk_text(&d, 'X');
  CHECK(!strcmp(d.ed.text[d.ed.blk], "100 CUTOFXF !"), "touch: typing goes in at the cursor");
  desk_key(&d, KEY_TAB, MOD_CTRL);
  desk_key(&d, '=', MOD_CTRL);
  CHECK(d.layout == LAYOUT_HAND && d.scale == 1, "touch: no other layouts or sizes");
  touch_down(&t, 1, 0, 0);
  touch_up(&t, 1);
  CHECK(!d.typing && d.ed.cursor == 11, "touch: a touch snaps the cursor to the word's end");

  /* the DEVICES pages each offer only their own actions */
  const char *labels[8];
  pad_goto(&pad, TAB_DEVICES);
  d.dev.sub = DEV_CELLULAR;
  CHECK(pad_deck_actions(&pad, labels, 8) == 3 && !strcmp(labels[2], "BLOCKS"),
        "touch: cellular has three actions, the last BLOCKS");
  d.dev.sub = DEV_TURING;
  CHECK(pad_deck_actions(&pad, labels, 8) == 1, "touch: Turing has one action");
  d.dev.sub = DEV_LORENZ;
  CHECK(pad_deck_actions(&pad, labels, 8) == 1 && !strcmp(labels[0], "BLOCKS"), "touch: Lorenz has one, BLOCKS");
  d.dev.sub = DEV_QUANTISER;
  CHECK(pad_deck_actions(&pad, labels, 8) == 0, "touch: the quantiser has none");

  /* a long run of random fingers on both pages leaves nothing held once they all lift */
  unsigned r = 12345;
  for (int i = 0; i < 20000; i++) {
    r = r * 1103515245u + 12345u;
    int id = (int)(r >> 8) % 12, what = (int)(r >> 16) % 4;
    if (i % 7 == 0) {
      desk_tick(&d, 20);
      pad_tick(&pad);
      touch_tick(&t);
    }
    if (i % 5000 == 2500) {
      touch_release_all(&t);
      pad_goto(&pad, TAB_STICKS);
      t.page = DECK_PLAY;
      touch_tick(&t);
      desk_draw(&d);
    } /* and on STICKS */
    if (i % 5000 == 0) {
      touch_release_all(&t);
      pad_goto(&pad, TAB_EDITOR);
      t.page = DECK_EDIT;
      touch_tick(&t);
    } /* time on the editor's deck too */
    r = r * 1103515245u + 12345u;
    x = (int)(r >> 8) % t.w;
    y = (int)(r >> 20) % t.h;
    if (what == 0) touch_down(&t, id, x, y);
    else if (what == 1) touch_up(&t, id);
    else if (what == 2) touch_move(&t, id, x, y);
    else if (i % 97 == 0) touch_release_all(&t);
  }
  for (int id = 0; id < 12; id++) touch_up(&t, id);
  desk_tick(&d, 20);
  for (int i = 0; i < TOUCH_FINGERS; i++) CHECK(!t.finger[i].down && !t.finger[i].has, "touch: a finger is still held");
  CHECK(pad.held == 0, "touch: a button is still held");
  CHECK(!s.gate_hold, "touch: a note is still sounding");
  CHECK(!d.stick.dpad, "touch: the D-pad is still playing");
  for (int i = 0; i < 500; i++) desk_tick(&d, 20); /* longer than the slowest swell takes to close */
  CHECK(d.stick.note < 0 && fez_reg_read(&s, REG_LPG) == 0, "touch: the stick is still playing");
}
