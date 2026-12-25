/* The tablet's touch deck, and the DAP's: see touch.h. */
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include "touch.h"
#include "ui.h"

/* ---------------------------------------------------------------- sizes */

#define DECK_W     250 /* the deck tables' units (see "the deck pages" below) */
#define DECK_H     144
#define EDIT_H     142 /* EDIT_PAGE's height, with its bottom row: the screen's actions (or the trigger pop-up) */
#define ACTION_ROW 20  /* that row takes this much, from y 120; a screen with none leaves it out, and the deck is shorter */
#define CODE_H     179 /* the editor's deck is taller (see "the editor's deck") */
#define DAP_H      195 /* the DAP's deck: what a square screen leaves of a 9:16 player's picture */

/* The picture is the screen divided by a scale: how many whole times 600 pixels fit in the screen's short side (2 on a
   1920x1280 or 1920x1200 tablet, either way up), and at least 1. 3, which 400x600 gave, made the text bigger than it needs
   to be and left the screens cramped (Jon, 11 Dec 2026). Whole numbers only, so every pixel of the font is the same size:
   at 1.5, every other pixel was drawn twice and the letters looked uneven. A window between one and two times 600 across
   therefore shows a bigger picture at 1, not the tablet's at 1.5.
   big (the menu's "Text: large", for anyone who finds the text too small): one scale more, if the picture still has 400
   pixels on its short side and 600 on its long one, the smallest the deck is laid out for (3 on the tablets: 426x640). */
int touch_scale(int screen_w, int screen_h, int big) {
  int shrt = screen_w < screen_h ? screen_w : screen_h, lng = screen_w < screen_h ? screen_h : screen_w;
  int scale = shrt / 600;
  if (scale < 1) scale = 1;
  if (big && shrt / (scale + 1) >= 400 && lng / (scale + 1) >= 600) scale++;
  return scale;
}

void touch_size(int screen_w, int screen_h, int big, int *w, int *h) {
  int scale = touch_scale(screen_w, screen_h, big);
  *w = screen_w / scale; /* rounded down, so the picture never needs more than the screen */
  *h = screen_h / scale;
  /* (only a window smaller than 400x600 either way up, which main.c does not allow) */
  int up = *w <= *h, sw = up ? 400 : 600, sh = up ? 600 : 400;
  if (*w < sw) *w = sw;
  if (*h < sh) *h = sh;
}

/* The DAP: the largest whole scale that leaves the handheld's 256 pixels across and 400 down (its 192, and a deck of about
   as much again). 720x1280 gives 360x640 at 2; 1080x1920 gives 270x480 at 4. A screen wider than 3:4 (only a
   desktop window: a player is held upright) gets a picture 3:4 of its height, with black either side. */
void dap_size(int screen_w, int screen_h, int *w, int *h) {
  int scale = screen_w / 256 < screen_h / 400 ? screen_w / 256 : screen_h / 400;
  if (scale < 1) scale = 1;
  *w = screen_w / scale;
  *h = screen_h / scale;
  if (*w > *h * 3 / 4) *w = *h * 3 / 4;
  if (*w < 256) *w = 256; /* (only a window smaller than 256x400, which main.c does not allow) */
  if (*h < 400) *h = 400;
}

static int cur_screen(const Touch *t) { return t->d->layouts[t->d->layout].tab[t->d->focus]; }

int touch_page(const Touch *t) {
  if (t->d->dap) return DECK_DAP;
  return pad_overlay(t->pad) || t->d->tp.mode != TP_CLOSED ? DECK_EDIT : t->page;
} /* (the trigger pop-up's boxes are on the EDIT deck) */
static int circle_live(const Touch *t);

int touch_coding(const Touch *t) {
  return touch_page(t) == DECK_EDIT && !pad_overlay(t->pad) && cur_screen(t) == TAB_EDITOR && !t->pad->pick.open;
}

static int deck_units(const Touch *t, int page);

/* The DAP's share: the screen is square and the deck has the rest, but never less than three quarters of the width, the
   least its buttons fit in (only a picture shorter than 4:7 needs that; its screen is then wider than it is high). */
static int dap_top(const Touch *t) {
  int deck = t->h - t->w, least = t->w * 3 / 4;
  return t->h - (deck > least ? deck : least);
}

/* Share the picture out: the editor's deck needs half of it, the others 40 percent, less when a row is left out
   (deck_units), so the screen gets what the deck does not use. */
static void fit(Touch *t) {
  if (!t->pixels) return;
  int top = t->d->dap         ? dap_top(t)
            : touch_coding(t) ? t->h / 2
                              : t->h - t->h * 40 * deck_units(t, touch_page(t)) / (100 * DECK_H);
  if (top == t->top && t->d->cv.px == t->pixels && t->d->cv.w == t->w && t->d->cv.h == top) return;
  t->top = top;
  /* The scope's tile (1; the DAP has none): a strip over the screen when the tablet is upright; turned on its side, a column on the right, as a
     strip would be too short for the waves to move (desk_set_canvas works the tiles' pixels out from these) */
  Layout *l = &t->d->layouts[LAYOUT_HAND];
  if (t->d->dap) l->rect[0] = (Frac){0, 0, 1000, 1000};
  else if (t->w > t->h) {
    l->rect[0] = (Frac){0, 0, 650, 1000};
    l->rect[1] = (Frac){650, 0, 1000, 1000};
  } else {
    l->rect[0] = (Frac){0, 180, 1000, 1000};
    l->rect[1] = (Frac){0, 0, 1000, 180};
  }
  desk_set_canvas(t->d, t->pixels, t->w, top);
  t->cv.px = t->pixels + (size_t)t->w * (size_t)top;
  t->cv.w = t->w;
  t->cv.h = t->h - top;
  gfx_unclip(&t->cv);
}

void touch_tick(Touch *t) {
  fit(t);
  if (!circle_live(t)) /* the screen changed under a finger on the circle */
    for (int i = 0; i < TOUCH_FINGERS; i++)
      if (t->finger[i].has && t->finger[i].ctl.kind == CTL_CIRCLE) t->finger[i].has = 0;
  if (touch_page(t) != DECK_EDIT || pad_overlay(t->pad)) t->drop = 0; /* e.g. a gamepad opened the menu */
  if (t->d->tp.mode != TP_CLOSED)
    t->drop = DROP_NONE; /* the trigger pop-up opened (a button, a key): its row replaces the list or menu */
  if (t->d->typing) {
    t->d->hint_override = NULL;
    return;
  } /* typing: the screen's own key hints */
  if (!pad_overlay(t->pad) && !t->pad->pick.open)
    t->d->hint_override = ""; /* the deck's buttons are labelled: the handheld's "X step" would say it twice */
  if (cur_screen(t) == TAB_STICKS && !pad_overlay(t->pad)) t->d->hint_override = "Drag in the circle to play";
}

/* ---------------------------------------------------------------- the deck pages */

/* Each page is one table, in its own units: a deck DECK_W wide and DECK_H high (defined at the top). touch_layout
   stretches it to the real deck. To move or resize a control, edit its row: drawing and touching follow. */

#define SLIDER(n, x) {CTL_SLIDER, n, x, 22, 27, 79}
#define TABS                                                                                                                \
  {CTL_PAGE, DECK_PLAY, 3, 4, 90, 15}, {CTL_PAGE, DECK_EDIT, 95, 4, 90, 15},                                                \
      {CTL_SAVE, 0, 187, 4, 60, 15} /* SAVE: no trip through PAGE and MENU */

static const TouchCtl PLAY_PAGE[] = {
    TABS,
    SLIDER(0, 3),
    SLIDER(1, 34),
    SLIDER(2, 65),
    SLIDER(3, 96),
    SLIDER(4, 127),
    SLIDER(5, 158),
    SLIDER(6, 189),
    SLIDER(7, 220),
    {CTL_PAD,     0, 3,   104, 39, 36},
    {CTL_PAD,     1, 44,  104, 39, 36},
    {CTL_PAD,     2, 85,  104, 39, 36},
    {CTL_PAD,     3, 126, 104, 39, 36},
    {CTL_GATE,    0, 168, 104, 38, 17},
    {CTL_BANK,    0, 208, 104, 39, 17},
    {CTL_MUTE,    0, 168, 123, 38, 17},
    {CTL_PULSERS, 0, 208, 123, 39, 17}
};

/* PAGE (the list of screens, see add_screens) at the top right; then the handheld's buttons: D-pad on the left, page and
   gate buttons, and A B X Y where the Brick has them; and along the bottom the screen's own actions (NEW ROW, FREEZE ...),
   as the editor's deck has its own buttons along its bottom. The pads are on PLAY. */
#define BUTTON(b, x, y, w) {CTL_BUTTON, b, x, y, w, 28}

static const TouchCtl EDIT_PAGE[] = {
    {CTL_PAGE,   DECK_PLAY, 3,   4,   78,  15},
    {CTL_PAGE,   DECK_EDIT, 83,  4,   78,  15},
    {CTL_SAVE,   0,         165, 4,   53,  15},
    {CTL_DROP,   0,         222, 4,   25,  15},
    BUTTON(BTN_UP, 28, 27, 24),           BUTTON(BTN_LEFT, 3, 57, 24),
    BUTTON(BTN_RIGHT, 53, 57, 24),       BUTTON(BTN_DOWN, 28, 87, 24),         BUTTON(BTN_R2, 84, 27, 38),
    BUTTON(BTN_START, 84, 57, 38),       BUTTON(BTN_L2, 84, 87, 38),           BUTTON(BTN_X, 168, 27, 39),
    BUTTON(BTN_Y, 127, 57, 40),          BUTTON(BTN_A, 208, 57, 39),           BUTTON(BTN_B, 168, 87, 39),
    {CTL_ACTION, 0,         3,   120, 244, 18}
}; /* one row, shared out between the screen's actions */

/* The DAP's deck: every button the handheld has (its volume keys aside: a player has its own). The previous and next screen
   and page along the top, the D-pad on the left, A B X Y where the handheld has them, and MENU, gate and mute along the
   bottom. A and Y meet under X and over B, which leaves all four wide enough for their captions. One unit is about a quarter
   of a millimetre on a 4.7 inch screen, so the D-pad's arrows are 9 mm each way. */
#define DAP_BUTTON(b, x, y, w, h) {CTL_BUTTON, b, x, y, w, h}

static const TouchCtl DAP_PAGE[] = {
    DAP_BUTTON(BTN_L1, 3, 3, 59, 28),      DAP_BUTTON(BTN_R1, 64, 3, 59, 28),      DAP_BUTTON(BTN_L2, 127, 3, 59, 28),
    DAP_BUTTON(BTN_R2, 188, 3, 59, 28),    DAP_BUTTON(BTN_UP, 43, 37, 38, 40),     DAP_BUTTON(BTN_LEFT, 3, 79, 38, 40),
    DAP_BUTTON(BTN_RIGHT, 83, 79, 38, 40), DAP_BUTTON(BTN_DOWN, 43, 121, 38, 40),  DAP_BUTTON(BTN_X, 160, 37, 57, 40),
    DAP_BUTTON(BTN_Y, 131, 79, 57, 40),    DAP_BUTTON(BTN_A, 190, 79, 57, 40),     DAP_BUTTON(BTN_B, 160, 121, 57, 40),
    DAP_BUTTON(BTN_MENU, 3, 167, 80, 26),  DAP_BUTTON(BTN_START, 85, 167, 80, 26), DAP_BUTTON(BTN_SELECT, 167, 167, 80, 26)};

static const struct {
  const TouchCtl *c;
  int n;
} PAGES[DECK_PAGES] = {
    {PLAY_PAGE, (int)(sizeof PLAY_PAGE / sizeof *PLAY_PAGE)},
    {EDIT_PAGE, (int)(sizeof EDIT_PAGE / sizeof *EDIT_PAGE)},
    {DAP_PAGE,  (int)(sizeof DAP_PAGE / sizeof *DAP_PAGE)  }
};

#define MAX_ROW 8 /* the most actions a screen may put in the row */

static void add(TouchCtl *out, int *n, CtlKind kind, int arg, int x, int y, int w, int h) {
  if (*n < TOUCH_CTLS) out[(*n)++] = (TouchCtl){kind, arg, x, y, w, h};
}

/* The PAGE list: every screen and MENU, in two columns on the right, where a right thumb rests. DEVICES is there as its
   four pages, each its own instrument, so CELLULAR is two taps from anywhere. height: the deck's, in table units. */
#define DEVICE_PAGE(page) (100 + (page)) /* a CTL_SCREEN's arg for a DEVICES page (a screen's is its TAB_, MENU's -1) */

static void add_screens(const Touch *t, TouchCtl *out, int *n, int height) {
  static const int GO[] = {TAB_EDITOR,
                           TAB_PATCHES,
                           TAB_CTRL,
                           DEVICE_PAGE(DEV_LORENZ),
                           DEVICE_PAGE(DEV_CELLULAR),
                           DEVICE_PAGE(DEV_TURING),
                           DEVICE_PAGE(DEV_QUANTISER),
                           TAB_FX,
                           TAB_BUFFER,
                           TAB_PULSERS,
                           TAB_SEQ,
                           TAB_MATRIX,
                           TAB_STICKS,
                           TAB_SCOPE,
                           -1};
  int go[sizeof GO / sizeof *GO], count = 0; /* the screens this tablet has (no SCOPE: it is always on show) */
  for (unsigned i = 0; i < sizeof GO / sizeof *GO; i++)
    if (GO[i] < 0 || GO[i] >= DEVICE_PAGE(0) || desk_tab_shown(t->d, GO[i])) go[count++] = GO[i];
  int step = (height - 23) / ((count + 1) / 2);
  for (int i = 0; i < count; i++) add(out, n, CTL_SCREEN, go[i], 125 + 62 * (i % 2), 23 + step * (i / 2), 60, step - 2);
}

/* Is a PAGE list entry the screen (and page) showing now? */
static int screen_here(const Touch *t, int arg) {
  if (arg >= DEVICE_PAGE(0)) return cur_screen(t) == TAB_DEVICES && t->d->dev.sub == arg - DEVICE_PAGE(0);
  return arg == cur_screen(t);
}

/* The menu, laid out like the PAGE list: two columns on the right while they are enough, three across the deck when
   there are more (the editor's). height: the deck's, in table units. */
static void add_menu(const Touch *t, TouchCtl *out, int *n, int height) {
  int count = pad_menu_count(t->pad), cols = count > 12 ? 3 : 2;
  int rows = (count + cols - 1) / cols, step = (height - 23) / rows;
  if (step > 26) step = 26;
  int left = cols == 2 ? 87 : 3, width = (247 - left + 2) / cols;
  for (int i = 0; i < count; i++)
    add(out, n, CTL_MENU, i, left + width * (i % cols), 23 + step * (i / cols), width - 2, step - 2);
}

/* "Quit?": a stray touch must not end the music. YES is on the left and high up, away from where the menu's Quit was,
   so a double tap cannot reach it. */
static void add_quit(TouchCtl *out, int *n) {
  add(out, n, CTL_QUIT, 2, 3, 24, 244, 20);
  add(out, n, CTL_QUIT, 1, 3, 48, 80, 34);
  add(out, n, CTL_QUIT, 0, 167, 48, 80, 34);
}

static int enabled(const Touch *t, const TouchCtl *c);

/* Does the EDIT deck have its bottom row: the screen's own actions, or the trigger pop-up's boxes in their place? A screen
   with neither leaves the row out, and the deck is shorter. */
static int bottom_row(const Touch *t) {
  const char *labels[MAX_ROW];
  return t->d->tp.mode != TP_CLOSED || pad_deck_actions(t->pad, labels, MAX_ROW) > 0;
}

/* The page's height in table units (touch_layout stretches them to the deck, fit gives the deck its share of the picture). */
static int deck_units(const Touch *t, int page) {
  if (page == DECK_DAP) return DAP_H;
  if (page == DECK_EDIT && touch_coding(t)) return CODE_H;
  if (page == DECK_EDIT) return bottom_row(t) ? EDIT_H : EDIT_H - ACTION_ROW;
  return DECK_H;
}

/* The trigger pop-up (trigpick.c), while it is open: a row of boxes across the deck from y0, h high, one per cell (sixteen
   blocks for a source, a source each for a block). What the row covers is left out, so nothing overlaps. */
static void add_trig_row(const Touch *t, TouchCtl *out, int *n, int y0, int h) {
  int count = trigpick_cells(t->d), kept = 0;
  if (!count) return;
  for (int i = 0; i < *n; i++)
    if (!(out[i].y + out[i].h > y0 - 2 && out[i].y < y0 + h + 2)) out[kept++] = out[i];
  *n = kept;
  for (int i = 0; i < count; i++) {
    int x = 3 + i * 244 / count, x1 = 3 + (i + 1) * 244 / count - 2;
    add(out, n, CTL_TRIG, i, x, y0, x1 - x, h);
  }
}

static int page_layout(const Touch *t, int page, TouchCtl *out) {
  const char *labels[MAX_ROW];
  int n = 0;
  for (int i = 0; i < PAGES[page].n; i++) {
    TouchCtl c = PAGES[page].c[i];
    /* with the PAGE list open, only the top row stays */
    if (page == DECK_EDIT && t->drop && c.kind != CTL_PAGE && c.kind != CTL_DROP) continue;
    if (c.kind == CTL_ACTION && (!bottom_row(t) || t->d->tp.mode != TP_CLOSED))
      continue; /* none, or the pop-up's boxes have the row */
    int parts = 1;
    if (c.kind == CTL_ACTION) parts = pad_deck_actions(t->pad, labels, MAX_ROW);
    for (int k = 0; k < (parts ? parts : 1); k++) {
      TouchCtl o = c;
      /* On STICKS the four are just the pads, so they go round like a clock: pad 0 top, 1 right, 2 bottom, 3 left.
         (The top place is normally X, the right A, the bottom B and the left Y.) */
      if (c.kind == CTL_BUTTON && cur_screen(t) == TAB_STICKS && !pad_overlay(t->pad)) {
        if (c.arg == BTN_X) o.arg = BTN_A;
        else if (c.arg == BTN_A) o.arg = BTN_B;
        else if (c.arg == BTN_B) o.arg = BTN_X;
      }
      if (c.kind == CTL_ACTION) {
        o.arg = parts ? k : -1;
        if (parts) {
          o.x = c.x + k * (c.w + 2) / parts;
          o.w = c.x + (k + 1) * (c.w + 2) / parts - 2 - o.x;
        }
      }
      /* a button that does nothing on this screen is left out (the DAP keeps its own in place, dim, as real ones would be) */
      if (page != DECK_DAP && o.kind == CTL_BUTTON && !enabled(t, &o)) continue;
      if (n < TOUCH_CTLS) out[n++] = o;
    }
  }
  if (page == DECK_EDIT && t->drop == DROP_PAGES) add_screens(t, out, &n, deck_units(t, page));
  if (page == DECK_EDIT && t->drop == DROP_MENU) add_menu(t, out, &n, deck_units(t, page));
  if (page == DECK_EDIT && t->drop == DROP_QUIT) add_quit(out, &n);
  if (page == DECK_EDIT)
    add_trig_row(t, out, &n, 120, 18); /* in the actions' row (a BLOCKS setting on DEVICES, a pad's set) */
  return n;
}

/* ---------------------------------------------------------------- the editor's deck

   The same idea in a deck CODE_H high (it gets more of the picture). The top and bottom rows are fixed; what is between
   them depends on the word list chosen, so it is worked out here from the palette's lists (pad.c). */
#define BODY_Y 41  /* the part that changes: from here ... */
#define BODY_H 110 /* ... this far down */

/* count controls of one kind, numbered from first, in a grid cols wide filling the width from y, each row at most h high. */
static void grid(TouchCtl *out, int *n, CtlKind kind, int first, int count, int cols, int y, int space, int h) {
  int rows = (count + cols - 1) / cols;
  if (rows * h > space) h = space / rows;
  for (int i = 0; i < count; i++) {
    int x = 3 + (i % cols) * 246 / cols, x1 = 3 + (i % cols + 1) * 246 / cols - 2;
    add(out, n, kind, first + i, x, y + (i / cols) * h, x1 - x, h - 2);
  }
}

static int code_layout(const Touch *t, TouchCtl *out) {
  int n = 0;
  /* 1) the top row */
  add(out, &n, CTL_PAGE, DECK_PLAY, 3, 4, 28, 15);
  add(out, &n, CTL_PAGE, DECK_EDIT, 33, 4, 28, 15);
  add(out, &n, CTL_BUTTON, BTN_L2, 63, 4, 28, 15);
  add(out, &n, CTL_BUTTON, BTN_R2, 93, 4, 28, 15);
  add(out, &n, CTL_UNDO, 0, 123, 4, 30, 15);
  add(out, &n, CTL_SAVE, 0, 155, 4, 30, 15);
  add(out, &n, CTL_BUTTON, BTN_START, 187, 4, 31, 15);
  add(out, &n, CTL_DROP, 0, 222, 4, 25, 15);
  /* the PAGE list or the menu takes the place of everything below */
  if (t->drop == DROP_PAGES) {
    add_screens(t, out, &n, CODE_H);
    return n;
  }
  if (t->drop == DROP_MENU) {
    add_menu(t, out, &n, CODE_H);
    return n;
  }
  if (t->drop == DROP_QUIT) {
    add_quit(out, &n);
    return n;
  }
  /* 2) the ten word lists */
  grid(out, &n, CTL_LIST, 0, PICK_LISTS, PICK_LISTS, 23, 16, 16);
  /* 3) what the chosen list holds */
  if (t->list == PT_NOTES) {
    static const int WHITE[7] = {0, 2, 4, 5, 7, 9, 11}, BLACK[5] = {1, 3, 6, 8, 10},
                     AFTER[5] = {1, 2, 4, 5, 6}; /* AFTER: white keys to its left */
    for (int i = 0; i < 5; i++) add(out, &n, CTL_OCTAVE, i + 1, 3 + 49 * i, BODY_Y, 48, 18);
    for (int i = 0; i < 5; i++) add(out, &n, CTL_NOTE, BLACK[i], 3 + 35 * AFTER[i] - 14, BODY_Y + 21, 26, 45);
    for (int i = 0; i < 7; i++) add(out, &n, CTL_NOTE, WHITE[i], 3 + 35 * i, BODY_Y + 68, 33, 42);
  } else if (t->list == PT_NUMS) {
    for (int i = 0; i < PICK_PRESETS; i++) add(out, &n, CTL_PRESET, i, 3 + 33 * (i / 4), BODY_Y + 28 * (i % 4), 31, 26);
    add(out, &n, CTL_NUMBER, 0, 105, BODY_Y, 142, 22);
    static const int PAD_KEYS[12] = {7, 8, 9, 4, 5, 6, 1, 2, 3, KEY_RUB, 0, KEY_PUT};
    for (int i = 0; i < 12; i++) add(out, &n, CTL_KEY, PAD_KEYS[i], 105 + 48 * (i % 3), BODY_Y + 24 + 22 * (i / 3), 46, 20);
  } else if (t->list == PT_REGS) {
    int groups = wordpick_reg_groups(&t->pad->pick), first, count;
    grid(out, &n, CTL_GROUP, 0, groups, 7, BODY_Y, 42, 14);
    wordpick_reg_group(&t->pad->pick, t->group, &first, &count);
    grid(out, &n, CTL_REG, first, count, count > 18 ? 8 : 6, BODY_Y + 44, BODY_H - 44 + 2,
         22); /* eight columns for the long groups */
  } else {
    int count = wordpick_list_count(&t->pad->pick, t->list), cols = t->list == PT_SCRATCH ? 8 : 6;
    grid(out, &n, CTL_WORD, 0, count, cols, BODY_Y, BODY_H, 40); /* short lists get taller buttons, not empty space */
  }
  /* 4) the bottom row; the register page has @ and ! where NEW LINE is */
  static const Button ARROWS[4] = {BTN_LEFT, BTN_UP, BTN_DOWN, BTN_RIGHT};
  for (int i = 0; i < 4; i++) add(out, &n, CTL_BUTTON, ARROWS[i], 3 + 19 * i, 155, 17, 20);
  add(out, &n, CTL_SHIFT, 0, 79, 155, 30, 20);
  add(out, &n, CTL_BUTTON, BTN_B, 111, 155, 28, 20);
  if (t->list == PT_REGS) {
    add(out, &n, CTL_TOKEN, 0, 141, 155, 14, 20);
    add(out, &n, CTL_TOKEN, 1, 157, 155, 14, 20);
  } else add(out, &n, CTL_NEWLINE, 0, 141, 155, 30, 20);
  add(out, &n, CTL_RUNS, 0, 173, 155, 28, 20);
  add(out, &n, CTL_BUTTON, BTN_X, 203, 155, 23, 20);
  add(out, &n, CTL_GO, 0, 228, 155, 19, 20);
  /* 5) the trigger pop-up's row (TRIGGERS: a box for each source, P0 to PAD3), just above the bottom row */
  add_trig_row(t, out, &n, 125, 26);
  return n;
}

int touch_layout(const Touch *t, int page, TouchCtl *out) {
  int coding = page == DECK_EDIT && touch_coding(t);
  int n = coding ? code_layout(t, out) : page_layout(t, page, out);
  /* From the tables' units to pixels. Both edges are scaled and the size taken from them, so rounding can never make two
     neighbours overlap. */
  int w = t->cv.w, h = t->cv.h, units = deck_units(t, page);
  for (int i = 0; i < n; i++) {
    TouchCtl *o = &out[i];
    int x1 = (o->x + o->w) * w / DECK_W, y1 = (o->y + o->h) * h / units;
    o->x = o->x * w / DECK_W;
    o->y = o->y * h / units;
    o->w = x1 - o->x;
    o->h = y1 - o->y;
  }
  return n;
}

/* Does the screen showing have pages, for L2 and R2 to change? */
static int has_pages(const Touch *t) {
  int tab = cur_screen(t);
  return tab == TAB_EDITOR || tab == TAB_PATCHES || tab == TAB_DEVICES || tab == TAB_FX || tab == TAB_BUFFER;
}

/* The DAP's buttons are the handheld's, so pad.c decides what a press does; this only says which would do nothing. */
static int dap_enabled(const Touch *t, Button b) {
  int popup = t->d->tp.mode != TP_CLOSED, overlay = pad_overlay(t->pad);
  switch (b) {
  case BTN_A:
  case BTN_B:
  case BTN_X:
  case BTN_Y: return pad_caption(t->pad, b) != NULL;
  case BTN_L2:
  case BTN_R2: return !popup && !overlay && (t->pad->pick.open || has_pages(t)); /* (the palette's lists are pages too) */
  case BTN_L1:
  case BTN_R1: return !popup && !t->pad->help; /* (in the menu they change its tab) */
  case BTN_START: return popup || !overlay;
  case BTN_SELECT: return !popup && !overlay;
  case BTN_MENU: return !popup;
  default: return 1; /* the D-pad */
  }
}

/* Whether a control does anything just now. One that does not is drawn dim, stays where it is and ignores fingers. */
static int enabled(const Touch *t, const TouchCtl *c) {
  int overlay = pad_overlay(t->pad);
  if (t->d->dap) return dap_enabled(t, (Button)c->arg);
  /* The trigger pop-up is open: only its boxes and the ways to close it work (TRIGGERS on the editor's deck, DONE on the
     others), so everything else is dim until it closes. A finger on the screen above the deck closes it too. */
  if (t->d->tp.mode != TP_CLOSED)
    return c->kind == CTL_TRIG || c->kind == CTL_RUNS || (c->kind == CTL_BUTTON && c->arg == BTN_B && !touch_coding(t));
  switch (c->kind) {
  case CTL_PAGE: return !overlay || c->arg == DECK_EDIT;
  case CTL_SCREEN: return !overlay;
  case CTL_MENU: return !overlay;
  case CTL_QUIT: return c->arg != 2 && !overlay;
  case CTL_SAVE: return !overlay;
  case CTL_DROP: return !overlay; /* B closes the menu, the help page and questions */
  case CTL_ACTION: return c->arg >= 0 && !overlay;
  case CTL_KEY: return c->arg != KEY_PUT || t->keyed > 0;
  case CTL_BUTTON:
    if (touch_coding(t)) return 1;
    if (c->arg >= BTN_A && c->arg <= BTN_Y) return pad_caption(t->pad, (Button)c->arg) != NULL;
    if (c->arg == BTN_L2 || c->arg == BTN_R2) { /* pages: only where there are some */
      if (t->d->setup_open) return 1;           /* the setup page's tabs */
      if (overlay) return 0;
      return has_pages(t);
    }
    return 1;
  default: return 1;
  }
}

const char *touch_label(const Touch *t, const TouchCtl *c) {
  static const char *const POTS[16] = {"MP0", "MP1", "MP2",  "MP3",  "MP4",  "MP5",  "MP6",  "MP7",
                                       "MP8", "MP9", "MP10", "MP11", "MP12", "MP13", "MP14", "MP15"};
  switch (c->kind) {
  case CTL_PAGE: return c->arg == DECK_PLAY ? "PLAY" : "EDIT";
  case CTL_SLIDER: return POTS[t->bank * 8 + c->arg];
  case CTL_PAD: { /* the block the pad triggers: "B0", "B3+", "--" */
    static char b[4][8];
    desk_pad_label(t->d->synth, c->arg, b[c->arg], sizeof b[c->arg]);
    return b[c->arg];
  }
  case CTL_GATE: return "GATE";
  case CTL_MUTE: return "MUTE";
  case CTL_BANK: return t->bank ? "BANK\nMP8-15" : "BANK\nMP0-7";
  case CTL_PULSERS: return desk_pulsers_running(t->d) ? "PULSERS\nON" : "PULSERS\nOFF";
  case CTL_CIRCLE:
  case CTL_DRAG: return "";
  case CTL_RUNS: return "TRIGGERS"; /* lit when something triggers the block (draw_button) */
  case CTL_TRIG: return trigpick_cell_name(t->d, c->arg);
  case CTL_SCREEN:
    return c->arg < 0                 ? "MENU"
           : c->arg >= DEVICE_PAGE(0) ? desk_device_name(c->arg - DEVICE_PAGE(0))
                                      : desk_tab_name(c->arg);
  case CTL_ACTION: {
    const char *labels[MAX_ROW];
    int n = pad_deck_actions(t->pad, labels, MAX_ROW);
    if (c->arg >= 0 && c->arg < n) return labels[c->arg];
    return cur_screen(t) == TAB_EDITOR ? "the editor's actions are under MENU" : "no extra actions on this screen";
  }
  case CTL_UNDO: return "UNDO";
  case CTL_SAVE: return "SAVE";
  case CTL_GO: return "RUN";
  case CTL_DROP: return "PAGE";
  case CTL_MENU: return pad_caps(pad_menu_label(t->pad, c->arg));
  case CTL_QUIT: return c->arg == 2 ? "QUIT FEZ? Unsaved changes are lost." : c->arg ? "YES, QUIT" : "NO";
  case CTL_LIST: return c->arg == PT_MEMORY ? "MEM" : wordpick_list_name(c->arg);
  case CTL_WORD: return wordpick_list_word(&t->pad->pick, t->list, c->arg);
  case CTL_GROUP: { /* the headings, but the first is far too long */
    const char *s = wordpick_reg_group_name(&t->pad->pick, c->arg);
    return strncmp(s, "LFO,", 4) ? s : "LFO/ENV";
  }
  case CTL_REG: return wordpick_list_word(&t->pad->pick, PT_REGS, c->arg);
  case CTL_OCTAVE: {
    static const char *const O[5] = {"OCTAVE 1", "OCTAVE 2", "OCTAVE 3", "OCTAVE 4", "OCTAVE 5"};
    return O[c->arg - 1];
  }
  case CTL_NOTE: return wordpick_list_word(&t->pad->pick, PT_NOTES, (t->octave - 1) * 12 + c->arg);
  case CTL_PRESET: return wordpick_preset(c->arg);
  case CTL_KEY: {
    static const char *const K[12] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "DEL", "PUT IN"};
    return K[c->arg];
  }
  case CTL_NUMBER: {
    static char b[8];
    if (!t->keyed) return "";
    snprintf(b, sizeof b, "%d", t->number);
    return b;
  }
  case CTL_SHIFT: return "SELECT\n(hold)";
  case CTL_NEWLINE: return "NEW LINE";
  case CTL_TOKEN: return c->arg ? "!" : "@";
  case CTL_BUTTON:
    if (touch_coding(t)) {
      if (c->arg == BTN_B) return "DELETE";
      if (c->arg == BTN_X) return "APPLY";
      if (c->arg == BTN_L2) return "< BLOCK";
      if (c->arg == BTN_R2) return "BLOCK >";
    }
    if (c->arg >= BTN_A && c->arg <= BTN_Y) {
      const char *s = pad_caption(t->pad, (Button)c->arg);
      return s ? s : "";
    }
    if (c->arg == BTN_START) return "GATE";
    if (c->arg == BTN_SELECT) return "MUTE";
    if (c->arg == BTN_MENU) return "MENU";
    if (c->arg == BTN_L1) return "< SCREEN";
    if (c->arg == BTN_R1) return "SCREEN >";
    if (t->d->dap && c->arg == BTN_L2) return "< PAGE";
    if (t->d->dap && c->arg == BTN_R2) return "PAGE >";
    if (c->arg == BTN_R2) return "NEXT >";
    if (c->arg == BTN_L2) return "< PREV";
    return ""; /* the D-pad has arrows, drawn by hand */
  }
  return "";
}

/* ---------------------------------------------------------------- fingers */

/* What both decks start with. */
static void init_deck(Touch *t, Desk *d, Pad *pad) {
  memset(t, 0, sizeof *t);
  t->d = d;
  t->pad = pad;
  pad->dpad_edits = 1; /* the STICKS circle plays, so the D-pad is free for the settings */
}

void touch_init_dap(Touch *t, Desk *d, Pad *pad) {
  init_deck(t, d, pad);
  d->dap = 1;
}

void touch_init(Touch *t, Desk *d, Pad *pad) {
  init_deck(t, d, pad);
  d->tablet = 1;
  /* The scope always on show, as layout 1 keeps it beside the editor on the desktop. It is tile 1, never focused, so every
     "current screen" (tab[focus]) is still tile 0's, and desk.c draws it without a tab bar. Where it goes: fit. */
  Layout *l = &d->layouts[LAYOUT_HAND];
  l->ntiles = 2;
  l->tab[1] = TAB_SCOPE;
  if (l->tab[0] == TAB_SCOPE) l->tab[0] = TAB_PATCHES;
  t->page = DECK_EDIT; /* the deck opens on EDIT (Jon, 8 Dec 2026) */
  t->list = PT_STACK;
  t->octave = 3;
}

void touch_set_canvas(Touch *t, uint32_t *pixels, int w, int h) {
  t->pixels = pixels;
  t->w = w;
  t->h = h;
  t->top = -1;
  fit(t);
}

/* A slider is set from where the finger is: the top of the control is full, the bottom is 0, like a MIDI knob. A finger
   that slides off the end stays with its slider and holds it at that end. */
static void slide(Touch *t, const TouchCtl *c, int y) {
  int from_bottom = c->y + c->h - 1 - (y - t->top);
  int value = fez_clamp(from_bottom * 32767 / (c->h > 1 ? c->h - 1 : 1), 0, 32767);
  fez_set_pot(t->d->synth, t->bank * 8 + c->arg, value);
}

static int held_down(const Touch *t, const TouchCtl *c) {
  for (int i = 0; i < TOUCH_FINGERS; i++)
    if (t->finger[i].has && t->finger[i].ctl.kind == c->kind && t->finger[i].ctl.arg == c->arg) return 1;
  return 0;
}

/* A finger leaves its control. A handheld button comes up only when no other finger is still on it. */
static void let_go(Touch *t, TouchFinger *f) {
  if (!f->has) return;
  f->has = 0;
  if (held_down(t, &f->ctl)) return;
  if (f->ctl.kind == CTL_BUTTON) pad_button(t->pad, (Button)f->ctl.arg, 0);
  if (f->ctl.kind == CTL_SHIFT) pad_shift(t->pad, 0);
  if (f->ctl.kind == CTL_CIRCLE && circle_live(t))
    tab_devices_stick(t->d, 0, 0); /* lifting sends the centre (elsewhere desk_tick has let go already) */
}

/* Every finger but the one on `c` leaves its control (it stays on the glass, holding nothing). */
static void release_others(Touch *t, const TouchCtl *c) {
  for (int i = 0; i < TOUCH_FINGERS; i++)
    if (t->finger[i].has && !(t->finger[i].ctl.kind == c->kind && t->finger[i].ctl.arg == c->arg)) let_go(t, &t->finger[i]);
}

/* The STICKS circle is played like the left stick: the finger's offset from the centre is the push, full at the rim.
   x, y are picture pixels (the screen is at the top of the picture, so they are the desk's too). Both directions go in
   together: one at a time, a finger landing up and right would first sound "right". */
static void push_stick(Touch *t, const TouchCtl *c, int x, int y) {
  double dx = x - c->x, dy = c->y - y; /* up is positive, as the stick code has it */
  double far = sqrt(dx * dx + dy * dy), r = c->w > 0 ? c->w : 1;
  if (far < r) far = r; /* outside the rim: a full push in that direction */
  tab_devices_stick(t->d, (int)(dx * 32767 / far), (int)(dy * 32767 / far));
}

/* The circle can be played only while STICKS shows with nothing over it. A gamepad or keyboard can change the screen
   under a finger that holds it: that finger then lets go (touch_tick), and until it does it plays nothing (touch_move). */
static int circle_live(const Touch *t) { return cur_screen(t) == TAB_STICKS && !pad_overlay(t->pad); }

/* A finger landed on the screen: if it is on the circle, and no other finger has it, it plays. */
static void touch_circle(Touch *t, TouchFinger *f, int x, int y) {
  const Desk *d = t->d;
  if (!circle_live(t) || !d->circle_r) return;
  for (int i = 0; i < TOUCH_FINGERS; i++)
    if (t->finger[i].has && t->finger[i].ctl.kind == CTL_CIRCLE) return;
  long dx = x - d->circle_x, dy = y - d->circle_y, r = d->circle_r;
  if (dx * dx + dy * dy > r * r) return;
  f->has = 1;
  f->ctl = (TouchCtl){CTL_CIRCLE, 0, d->circle_x, d->circle_y, d->circle_r, 0};
  push_stick(t, &f->ctl, x, y);
}

/* What a control does when a finger lands on it. */
static void press(Touch *t, const TouchCtl *c, int y) {
  Desk *d = t->d;
  int open = t->drop;
  if (c->kind != CTL_DROP) t->drop = DROP_NONE; /* anything else closes the list or menu */
  switch (c->kind) {
  case CTL_DROP:
    release_others(t, c); /* what other fingers hold is about to be hidden */
    trigpick_close(d);
    t->drop = open ? DROP_NONE : DROP_PAGES;
    break;
  case CTL_PAGE:
    if (c->arg != t->page) {
      touch_release_all(t);
      t->page = c->arg;
    }
    break;
  case CTL_SLIDER: slide(t, c, y); break;
  case CTL_PAD: fez_pad(d->synth, c->arg); break;
  case CTL_GATE: desk_fire_gate(d); break;
  case CTL_MUTE: d->muted = !d->muted; break;
  case CTL_BANK:
    /* a finger resting on a slider would move a different pot after this, so the sliders are let go */
    for (int i = 0; i < TOUCH_FINGERS; i++)
      if (t->finger[i].has && t->finger[i].ctl.kind == CTL_SLIDER) t->finger[i].has = 0;
    t->bank = !t->bank;
    break;
  case CTL_PULSERS: desk_toggle_pulsers(d); break;
  case CTL_SCREEN:
    /* anything another finger holds belongs to the screen being left, so let it go first */
    release_others(t, c);
    if (c->arg >= DEVICE_PAGE(0)) {
      pad_goto(t->pad, TAB_DEVICES);
      d->dev.sub = c->arg - DEVICE_PAGE(0);
    } else if (c->arg >= 0) pad_goto(t->pad, c->arg);
    else t->drop = DROP_MENU;
    break;
  case CTL_MENU:
    if (pad_menu_is_quit(t->pad, c->arg)) t->drop = DROP_QUIT;
    else if (pad_menu_choose(t->pad, c->arg)) t->drop = DROP_MENU; /* a checkbox or setting: stay, to see it change */
    break;
  case CTL_QUIT:
    if (c->arg == 1) d->quit = 1;
    break;
  case CTL_ACTION: pad_deck_action(t->pad, c->arg); break;
  case CTL_BUTTON: pad_button(t->pad, (Button)c->arg, 1); break; /* held until the finger lifts; pad_tick repeats it */
  case CTL_SHIFT: pad_shift(t->pad, 1); break;                   /* held: the arrows select */
  case CTL_UNDO: desk_key(d, 'z', MOD_CTRL); break;
  case CTL_SAVE: desk_key(d, 's', MOD_CTRL); break; /* as the menu's Save: the Patches screen asks for the name */
  case CTL_GO: desk_key(d, 'r', MOD_CTRL); break;   /* apply the block and run it once */
  case CTL_RUNS:                                    /* the row of sources over it, or away again */
    if (d->tp.mode == TP_CLOSED) trigpick_open_block(d, d->ed.blk);
    else trigpick_close(d);
    break;
  case CTL_TRIG: trigpick_toggle(d, c->arg); break; /* tick or untick it; the row stays */
  case CTL_NEWLINE: desk_key(d, KEY_ENTER, 0); break;
  case CTL_LIST: t->list = c->arg; break;
  case CTL_GROUP: t->group = c->arg; break;
  case CTL_OCTAVE: t->octave = c->arg; break;
  case CTL_WORD: wordpick_insert(&t->pad->pick, wordpick_list_word(&t->pad->pick, t->list, c->arg)); break;
  case CTL_REG: wordpick_insert(&t->pad->pick, wordpick_list_word(&t->pad->pick, PT_REGS, c->arg)); break;
  case CTL_NOTE:
    wordpick_insert(&t->pad->pick, wordpick_list_word(&t->pad->pick, PT_NOTES, (t->octave - 1) * 12 + c->arg));
    break;
  case CTL_PRESET: wordpick_insert(&t->pad->pick, wordpick_preset(c->arg)); break;
  case CTL_TOKEN: wordpick_insert(&t->pad->pick, c->arg ? "!" : "@"); break;
  case CTL_NUMBER: break; /* only shows what has been keyed */
  case CTL_CIRCLE:
  case CTL_DRAG: break; /* not on a deck page: see touch_circle and touch_move */
  case CTL_KEY:
    if (c->arg == KEY_PUT) {
      char b[8];
      snprintf(b, sizeof b, "%d", t->number);
      wordpick_insert(&t->pad->pick, b);
      t->number = t->keyed = 0;
    } else if (c->arg == KEY_RUB) {
      t->number /= 10;
      if (!t->number) t->keyed = 0; /* rubbed out to nothing: the display is empty again */
    } else {
      t->number = fez_clamp(t->number * 10 + c->arg, 0, 32767); /* past 32767 it stops there */
      t->keyed = 1;
    }
    break;
  }
}

/* The DAP's D-pad. A thumb rolls from arrow to arrow without lifting, and lands in the corners between them, so the four are
   one control: the way from the middle of the cross to the finger picks the arrow. Only its own square can be landed on, but
   a thumb already on it (holding) may stray outside. Fills c with the arrow; returns 0 for none (near the middle, or
   outside). x, y: picture pixels. */
static int dap_dpad(const Touch *t, int x, int y, int holding, TouchCtl *c) {
  /* 1) the four arrows as laid out, by their Button numbers */
  TouchCtl all[TOUCH_CTLS], way[4] = {
                                {CTL_BUTTON, 0, 0, 0, 0, 0}
  };
  int n = touch_layout(t, DECK_DAP, all);
  for (int i = 0; i < n; i++)
    if (all[i].arg <= BTN_RIGHT) way[all[i].arg] = all[i];
  /* 2) the square they stand in, and how far the finger is from its middle */
  int x0 = way[BTN_LEFT].x, x1 = way[BTN_RIGHT].x + way[BTN_RIGHT].w;
  int y0 = way[BTN_UP].y, y1 = way[BTN_DOWN].y + way[BTN_DOWN].h;
  y -= t->top;
  if (!holding && (x < x0 || x >= x1 || y < y0 || y >= y1)) return 0;
  int dx = x - (x0 + x1) / 2, dy = y - (y0 + y1) / 2;
  int ax = abs(dx), ay = abs(dy), dead = (x1 - x0) / 10;
  if (ax < dead && ay < dead) return 0;
  /* 3) the longer way wins */
  *c = way[ax > ay ? (dx < 0 ? BTN_LEFT : BTN_RIGHT) : (dy < 0 ? BTN_UP : BTN_DOWN)];
  return 1;
}

/* A finger already on the D-pad moved: if it is now on another arrow, the old one comes up and the new one goes down. */
static void roll_dpad(Touch *t, TouchFinger *f, int x, int y) {
  TouchCtl c;
  if (!dap_dpad(t, x, y, 1, &c) || c.arg == f->ctl.arg) return;
  let_go(t, f);
  int already = held_down(t, &c); /* another finger is on that arrow */
  f->has = 1;
  f->ctl = c;
  if (!already) press(t, &c, y);
}

static TouchFinger *find(Touch *t, long long id) {
  for (int i = 0; i < TOUCH_FINGERS; i++)
    if (t->finger[i].down && t->finger[i].id == id) return &t->finger[i];
  return NULL;
}

void touch_down(Touch *t, long long id, int x, int y) {
  if (t->d->typing) {
    t->d->typing = 0;
    desk_editor_snap(t->d);
  } /* a finger again, after the keyboard */
  /* 1) a place to remember the finger (a second "down" for the same finger means its "up" was lost: start again) */
  touch_up(t, id);
  TouchFinger *f = NULL;
  for (int i = 0; i < TOUCH_FINGERS && !f; i++)
    if (!t->finger[i].down) f = &t->finger[i];
  if (!f) return; /* more fingers than we follow */
  f->down = 1;
  f->id = id;
  f->has = 0;
  /* 2) on the screen above the deck: the tab bar, the STICKS circle, or whatever the screen takes (desk_tap); below it, the
        control under the finger */
  if (y < t->top) {
    t->drop = DROP_NONE;
    if (pad_overlay(t->pad) || t->pad->pick.open || (t->d->dap && t->d->tp.mode != TP_CLOSED))
      return; /* a menu, question or page is over the screen: the deck drives it */
    int tab = desk_tap(t->d, x, y);
    if (tab >= 0) { /* the tab bar: what other fingers hold belongs to the screen being left */
      for (int i = 0; i < TOUCH_FINGERS; i++) let_go(t, &t->finger[i]);
      pad_goto(t->pad, tab);
    } else if (t->d->drag.w) {
      f->has = 1;
      f->ctl = (TouchCtl){CTL_DRAG, 0, x, y, 0, 0};
    } /* a bar (CTRL, SEQ, a MATRIX weight): it follows the finger */
    else
      touch_circle(t, f, x, y);
    return;
  }
  TouchCtl c[TOUCH_CTLS];
  int n = touch_layout(t, touch_page(t), c), dy = y - t->top;
  if (t->d->dap && dap_dpad(t, x, y, 0, &c[0])) { /* the D-pad is one control, corners and all */
    x = c[0].x;
    dy = c[0].y;
    n = 1;
  }
  for (int i = 0; i < n; i++)
    if (x >= c[i].x && x < c[i].x + c[i].w && dy >= c[i].y && dy < c[i].y + c[i].h) {
      /* 3) it belongs to this finger from now until it lifts. A page change lets go of every finger, this one
            included, so it is noted before the press. */
      if (!enabled(t, &c[i])) return;
      int already = held_down(t, &c[i]);
      f->has = 1;
      f->ctl = c[i];
      if (!(already && (c[i].kind == CTL_BUTTON || c[i].kind == CTL_SHIFT))) press(t, &c[i], y);
      fit(t); /* the press may have changed what shows */
      return;
    }
  t->drop = DROP_NONE; /* a touch beside the list or menu closes it */
}

void touch_move(Touch *t, long long id, int x, int y) {
  TouchFinger *f = find(t, id); /* sliders, the circle, a bar and the DAP's D-pad follow a moving finger */
  if (!f || !f->has) return;
  if (f->ctl.kind == CTL_SLIDER) slide(t, &f->ctl, y);
  if (f->ctl.kind == CTL_CIRCLE && circle_live(t)) push_stick(t, &f->ctl, x, y);
  if (f->ctl.kind == CTL_DRAG) desk_drag(t->d, x - f->ctl.x);
  if (t->d->dap && f->ctl.kind == CTL_BUTTON && f->ctl.arg <= BTN_RIGHT) roll_dpad(t, f, x, y);
}

void touch_up(Touch *t, long long id) {
  TouchFinger *f = find(t, id);
  if (f) {
    let_go(t, f);
    f->down = 0;
  }
}

void touch_release_all(Touch *t) {
  for (int i = 0; i < TOUCH_FINGERS; i++)
    if (t->finger[i].down) touch_up(t, t->finger[i].id);
}

/* ---------------------------------------------------------------- drawing */

/* A label centred across a control, one or two lines, with its top at y. */
static void centred(Canvas *cv, const TouchCtl *c, int y, const char *s, int scale, uint32_t colour) {
  char line[48]; /* longer than any label */
  while (*s) {
    int len = (int)strcspn(s, "\n");
    snprintf(line, sizeof line, "%.*s", len, s);
    gfx_text(cv, c->x + (c->w - (int)strlen(line) * GFX_CELL_W * scale + scale) / 2, y, line, scale, colour);
    y += GFX_CELL_H * scale;
    s += len + (s[len] == '\n');
  }
}

/* The slider itself is drawn by desk_draw_slider (tab_play.c), which the desktop's PLAY tab shares. */
static void draw_slider(Touch *t, const TouchCtl *c) {
  int value =
      fez_reg_read(t->d->synth, REG_MP0 + t->bank * 8 + c->arg); /* from the register, so MIDI and gamepad moves show too */
  desk_draw_slider(t->d, &t->cv, c->x, c->y, c->w, c->h, value, held_down(t, c), touch_label(t, c), 1);
}

/* The D-pad's arrows: a small triangle built from rows (or columns) of growing length. */
static void arrow(Canvas *cv, const TouchCtl *c, Button b, uint32_t colour) {
  int cx = c->x + c->w / 2, cy = c->y + c->h / 2;
  for (int i = 0; i < 6; i++) { /* i: how far from the point */
    int along = b == BTN_UP || b == BTN_LEFT ? i - 3 : 3 - i;
    if (b == BTN_UP || b == BTN_DOWN) gfx_fill(cv, cx - i, cy + along, 2 * i + 1, 1, colour);
    else gfx_fill(cv, cx + along, cy - i, 1, 2 * i + 1, colour);
  }
}

/* One button, in the one ink: pressed or "on" (the open page, the screen showing, a ticked cell, the group chosen, mute while
   it is on) is inverted, a control that does nothing just now is dim, anything else is an outline. */
static void draw_button(Touch *t, const TouchCtl *c) {
  Canvas *cv = &t->cv;
  UiPage p;
  ui_begin_on(&p, t->d, cv, 1, c->x, c->y, c->w, c->h);
  const char *label = touch_label(t, c);
  int on = enabled(t, c),
      face = c->kind == CTL_BUTTON && c->arg >= BTN_A && c->arg <= BTN_Y && !touch_coding(t) &&
             !(cur_screen(t) == TAB_STICKS && !pad_overlay(t->pad)); /* (no letters there: see page_layout) */
  int lit = held_down(t, c) || (c->kind == CTL_PAGE && c->arg == touch_page(t)) || (c->kind == CTL_MUTE && t->d->muted) ||
            (c->kind == CTL_BUTTON && c->arg == BTN_SELECT && t->d->muted);
  if (c->kind == CTL_DROP && t->drop) lit = 1;
  if (c->kind == CTL_RUNS && t->d->tp.mode == TP_BLOCK) lit = 1;
  if (c->kind == CTL_SCREEN && screen_here(t, c->arg)) lit = 1;
  if (c->kind == CTL_RUNS && fez_block_sources(t->d->synth, t->d->ed.blk)) lit = 1; /* something triggers this block */
  if (c->kind == CTL_TRIG && trigpick_cell_on(t->d, c->arg)) lit = 1;               /* ticked */
  if (c->kind == CTL_LIST && c->arg == t->list) lit = 1;                            /* the editor's word list showing */
  if ((c->kind == CTL_GROUP && c->arg == t->group) || (c->kind == CTL_OCTAVE && c->arg == t->octave)) lit = 1;
  if (c->kind == CTL_BUTTON && c->arg == BTN_X && touch_coding(t)) lit = 1;
  if (c->kind == CTL_GO) lit = 1;
  if (c->kind == CTL_QUIT && c->arg == 2) { /* the question: not a button, just words */
    centred(cv, c, c->y + (c->h - GFX_CELL_H + 1) / 2, label, 1, gfx_colour(COL_FG));
    return;
  }
  int scale = c->kind == CTL_PAD || c->kind == CTL_NUMBER ? 2 : 1;
  int lines = strchr(label, '\n') ? 2 : 1;
  p.ink = on ? COL_FG : COL_DIM;
  UiRect r = {c->x, c->y, c->w, c->h};
  if (c->kind == CTL_TRIG) { /* a trigger cell is a chip, as in the pop-up (trigpick.c) */
    ui_chip(&p, r, label, !on ? UI_OFF : lit ? UI_SEL : UI_PLAIN);
    if (c->arg == t->d->tp.sel) {
      UiRect in = {c->x + 2, c->y + 2, c->w - 4, c->h - 4};
      ui_box(&p, in);
    } /* the cell the D-pad or arrows are on */
    return;
  }
  ui_button(&p, r, "", on && lit);
  uint32_t text = gfx_colour(on && lit ? COL_BG : on ? COL_FG : COL_DIM);
  centred(cv, c, c->y + (c->h - lines * GFX_CELL_H * scale + scale) / 2, label, scale, text);
  if (c->kind == CTL_BUTTON && c->arg <= BTN_RIGHT) arrow(cv, c, (Button)c->arg, text);
  if (face) { /* the button's letter in the corner */
    char letter[2] = {"ABXY"[c->arg - BTN_A], '\0'};
    gfx_text(cv, c->x + 3, c->y + 3, letter, 1, text);
  }
  if (t->d->dap && c->kind == CTL_BUTTON) { /* and the names the hints, the button help and the manual use */
    const char *name = c->arg == BTN_L1       ? "L1"
                       : c->arg == BTN_R1     ? "R1"
                       : c->arg == BTN_L2     ? "L2"
                       : c->arg == BTN_R2     ? "R2"
                       : c->arg == BTN_START  ? "START"
                       : c->arg == BTN_SELECT ? "SELECT"
                                              : "";
    gfx_text(cv, c->x + 3, c->y + 3, name, 1, text);
  }
}

void touch_draw(Touch *t) {
  gfx_fill(&t->cv, 0, 0, t->cv.w, t->cv.h, gfx_colour(COL_BG));
  TouchCtl c[TOUCH_CTLS];
  int n = touch_layout(t, touch_page(t), c);
  for (int i = 0; i < n; i++) {
    if (c[i].kind == CTL_SLIDER) draw_slider(t, &c[i]);
    else draw_button(t, &c[i]);
  }
}
