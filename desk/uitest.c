/* The UI toolkit's test page (fez --uitest, and build/uishot): every control in ui.c in each of its states, on one screen,
   so a change to how they look can be checked at a glance, at every scale and in every theme. Nothing on it does anything.

   Wide screens get two columns: the rows on the left, the panel, pop-up and alert on the right. The handheld gets one
   column, cut off at the bottom of the screen (the rows come first, so they show). */
#include "ui.h"
#include <math.h>
#include <string.h>

/* The rows: one or two of each kind of control, in each state. */
static void draw_rows(UiPage *p) {
  static const char *const WAVES[] = { "SIN", "TRI", "SAW", "SQR", "S&H" };
  static const char *const FREEZE[] = { "off", "FROZEN" };
  static const char *const CLOCKS[] = { "P0", "P1", "P2", "P3" };
  static const char *const BITS[] = { "7", "6", "5", "4", "3", "2", "1", "0" };

  ui_group(p, "BARS", "set");
  ui_bar(p, ui_row(p, "TIME", "126 ms", UI_SEL), 0.30, UI_NO_NOW, 0);
  ui_bar(p, ui_row(p, "FEEDBACK", "37%", UI_PLAIN), 0.37, 0.55, 0);          /* modulated: the tick is past the fill */
  ui_bar(p, ui_row(p, "CUTOFF", "2.1 kHz", UI_PLAIN), 0.70, 0.40, 0);        /* modulated: the tick is inside the fill */
  ui_bar(p, ui_row(p, "PAN", "-40%", UI_PLAIN), -0.40, UI_NO_NOW, 1);
  ui_bar(p, ui_row(p, "WOBBLE", "0%", UI_OFF), 0.50, UI_NO_NOW, 0);
  ui_gap(p);

  ui_group(p, "METERS", "read only");
  ui_meter(p, ui_row(p, "LFO", "64%", UI_PLAIN), 0.64, 0.8, 0);
  ui_meter(p, ui_row(p, "X", "-0.52", UI_PLAIN), -0.52, UI_NO_NOW, 1);
  ui_gap(p);

  ui_group(p, "CHOICES", NULL);
  ui_selector(p, ui_row(p, "LFOWAVE", "SAW", UI_SEL), WAVES, 5, 1u << 2);
  ui_selector(p, ui_row(p, "FREEZE", NULL, UI_PLAIN), FREEZE, 2, 1u << 0);
  ui_selector(p, ui_row(p, "SENDS", "both", UI_PLAIN), WAVES, 2, 3u);         /* two neighbours chosen: they stay apart */
  ui_gap(p);

  ui_group(p, "BLOCKS", "38/128 - changed");
  UiRect r = ui_take(p, p->ctl_h);                         /* the editor's row of 16: the page's whole width, no label */
  if (r.w > ui_blocks_width(p, 16, NULL)) r.w = ui_blocks_width(p, 16, NULL);
  ui_blocks(p, r, 16, NULL, 1u << 3 | 1u << 9, 5);
  ui_block_marks(p, r, 16, 1u << 3 | 1u << 9, 1u << 3 | 1u << 6, 1u << 9 | 1u << 12);
  r = ui_row(p, "CLOCK", NULL, UI_SEL);
  ui_blocks(p, r, 4, CLOCKS, 1u << 0 | 1u << 2, 2);
  r = ui_row(p, "RULE BITS", "30", UI_PLAIN);
  ui_blocks(p, r, 8, BITS, 0x1e, -1);
  ui_gap(p);

  ui_group(p, "SWITCHES", NULL);
  r = ui_row(p, "P0", "120 BPM", UI_PLAIN);
  UiRect box = ui_checkbox(p, r.x, r, 1);
  UiRect rest = { box.x + box.w + p->cw, r.y, r.x + r.w - (box.x + box.w + p->cw), r.h };
  ui_bar(p, rest, 0.4, UI_NO_NOW, 0);
  r = ui_row(p, "P1", "90 BPM", UI_PLAIN);
  ui_checkbox(p, r.x, r, 0);
  rest.y = r.y;
  ui_bar(p, rest, 0.3, UI_NO_NOW, 0);
  r = ui_row(p, "LORENZ", NULL, UI_PLAIN);
  UiRect b1 = { r.x, r.y, 9 * p->cw, r.h }, b2 = { r.x + 10 * p->cw, r.y, 9 * p->cw, r.h };
  ui_button(p, b1, "RESTART", 0);
  ui_button(p, b2, "FIRE", 1);
  ui_gap(p);

  ui_group(p, "MORE", NULL);
  ui_span_bar(p, ui_row(p, "SPAN", "20-60%", UI_PLAIN), 0.20, 0.60, UI_NO_NOW);
  ui_span_bar(p, ui_row(p, "FULL", "whole", UI_PLAIN), 0.0, 1.0, UI_NO_NOW);   /* a full stretch shows a gap where it starts */
  r = ui_row(p, "BLOCKS", NULL, UI_PLAIN);
  ui_block_set(p, r.x, r.y, r.h, 0x0f55u);                                      /* the 8x2 glyph */
  ui_text(p, ui_row(p, "NOTE", NULL, UI_PLAIN), "words in a row");
  r = ui_row(p, "CHIPS", NULL, UI_PLAIN);
  static const char *const CHIPS[3] = { "255", "RND", "\\ note" };
  for (int k = 0; k < 3; k++) { UiRect c = { r.x + k * 8 * p->cw, r.y, 7 * p->cw, r.h }; ui_chip(p, c, CHIPS[k], k == 1 ? UI_SEL : k == 2 ? UI_OFF : UI_PLAIN | (k == 0 ? UI_MIDTEXT : 0)); }
  r = ui_row(p, "CODE", NULL, UI_PLAIN);                                        /* the code's three shades: word, number, comment */
  ui_glyphs(p, r.x, r.y, r.h, "DUP", UI_T_PLAIN);
  ui_glyphs(p, r.x + 4 * p->cw, r.y, r.h, "440", UI_T_MID);
  ui_glyphs(p, r.x + 8 * p->cw, r.y, r.h, "\\ note", UI_T_DIM);
}

/* The right-hand things: a panel with a wave in it, a pop-up list, an alert. */
static void draw_extras(UiPage *p) {
  static const char *const WORDS[] = { "CUTOFF", "CXFOLD", "CXRATIO", "CXWAVE", "CTR" };
  ui_group(p, "PANEL", "0 - 12.0 s");
  UiRect pn = ui_take(p, 6 * p->ch);
  ui_panel(p, pn);
  /* a damped sine across the panel, in the ink, so the panel's shade shows behind something */
  int mid = pn.y + pn.h / 2, amp = pn.h / 2 - 2 * p->s, last = mid;
  for (int i = 0; i < pn.w - 4 * p->s; i++) {
    double t = (double)i / (pn.w - 4 * p->s);
    int y = mid - (int)lround(amp * exp(-2.5 * t) * sin(t * 6.283 * 7));
    gfx_line(p->cv, pn.x + 2 * p->s + i - 1, last, pn.x + 2 * p->s + i, y, gfx_colour(COL_FG));
    last = y;
  }
  ui_gap(p);
  ui_group(p, "POP-UP", NULL);
  UiRect pr = { p->x + 2 * p->cw, p->y, 14 * p->cw, ui_popup_h(p, 5) };
  ui_popup(p, pr, WORDS, 5, 2);
  p->y += pr.h + 2 * p->ch;
  ui_alert(p, "B3 will not compile: CUTOF is not a word");
  ui_gap(p);
  ui_alert(p, "line 2: unknown token: SUPERCALIFRAGILISTICEXPIALIDOCIOUS, and a long way more words follow it");   /* wraps to three lines */
  ui_gap(p);
  ui_group(p, "POP-UP WITH HEADINGS", NULL);
  static const char *const GROUPED[] = { "FILTER", "CUTOFF", "RESO", "ENVELOPE", "ATK" };
  static const char HEADS[] = { 1, 0, 0, 1, 0 };
  UiRect gr = { p->x + 2 * p->cw, p->y, 14 * p->cw, ui_popup_h(p, 5) };
  ui_popup_groups(p, gr, GROUPED, HEADS, 5, 2);
  p->y += gr.h + p->ch;
  ui_group(p, "SLIDERS", NULL);
  for (int k = 0; k < 3; k++) { UiRect v = { p->x + k * 3 * p->cw, p->y, 2 * p->cw, 5 * p->ch }; ui_vslider(p, v, 0.3 + 0.3 * k, k == 2); }
}

void desk_uitest_draw(Desk *d) {
  Canvas *cv = &d->cv;
  static const char *const TABS[] = { "EDITOR", "PATCHES", "CTRL", "DEVICES", "FX", "BUFFER", "PULSERS", "SEQ", "MATRIX" };
  static const char *const SUBS[] = { "DELAY", "SPRING", "LEVEL" };
  static const UiHint DESK_HINTS[] = { { "Space", "freeze" }, { "[ ]", "page" }, { "Enter", "clock" }, { "F1", "help" } };
  static const UiHint PAD_HINTS[] = { { "A", "gate" }, { "B", "back" }, { "X", "freeze" }, { "L2/R2", "page" } };
  int buttons = d->handheld;
  gfx_unclip(cv);
  gfx_fill(cv, 0, 0, cv->w, cv->h, gfx_colour(COL_BG));

  UiPage p;
  int m = 2 * d->scale;                                                   /* a margin round the screen */
  ui_begin(&p, d, m, m, cv->w - 2 * m, cv->h - 2 * m);

  /* 1. the tab bars: the main one with FX showing, the sub-tab bar under it */
  int x = p.x + d->scale;
  ui_tab_bar(&p, p.x, p.y, p.w, 0);
  for (int i = 0; i < 9 && x < p.x + p.w; i++) x += ui_tab(&p, x, p.y, TABS[i], i == 4, 0);
  int y = p.y + ui_tab_h(&p, 0) + d->scale;
  x = p.x;
  ui_tab_bar(&p, x, y, p.w, 1);
  for (int i = 0; i < 3; i++) x += ui_tab(&p, x, y, SUBS[i], i == 0, 1);
  y += ui_tab_h(&p, 1) + 2 * d->scale;

  /* 2. the status line along the bottom: a rule, the help row, then the key hints right-aligned (the handheld's from the left) */
  int hh = ui_status_row_h(&p), status_h = 2 * hh + 4 * d->scale, sy = cv->h - m - status_h;
  gfx_fill(cv, p.x, sy, p.w, d->scale, gfx_colour(COL_FG));
  ui_help_line(&p, p.x, sy + 2 * d->scale, p.w, "Delay time, 0 to 12 s, linear");
  const UiHint *hints = buttons ? PAD_HINTS : DESK_HINTS;
  int nh = buttons ? 4 : 4, hw = ui_hints_width(&p, hints, nh, buttons);
  ui_hints(&p, buttons ? p.x : p.x + p.w - hw, sy + 3 * d->scale + hh, hints, nh, buttons);

  /* 3. the page: one column, or two side by side with a scroll bar between them */
  int bottom = sy - 2 * d->scale, sbw = ui_scrollbar_w(&p);
  int two = p.w >= 90 * p.cw;
  int left_w = two ? p.w * 55 / 100 : p.w - sbw - p.cw;
  gfx_clip(cv, p.x, y, p.w, bottom - y);
  UiPage rows;
  ui_begin(&rows, d, p.x, y, left_w, bottom - y);
  draw_rows(&rows);
  ui_scrollbar(&p, p.x + left_w + p.cw, y, bottom - y, 3, 10, 30);
  if (two) {
    UiPage right;
    int rx = p.x + left_w + sbw + 3 * p.cw;
    ui_begin(&right, d, rx, y, p.x + p.w - rx, bottom - y);
    draw_extras(&right);
  }
  gfx_unclip(cv);
}
