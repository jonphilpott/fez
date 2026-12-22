/* The UI toolkit: see ui.h for what it is and how a page uses it.

   Every size below is written at text scale 1 and multiplied by p->s. A few numbers recur:
     - a line (an outline, a rule, a divider) is s pixels thick;
     - a control is CTL_H (12) tall: a 6-pixel capital centred in it, with air above and below, inside its outline (and a
       pixel of ground between the capitals and a chosen button's fill, which sits 2 pixels in);
     - a row is ROW_H (13) tall, so the controls of two rows have a pixel of ground between them. */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CTL_H 12 /* a control's height, at scale 1 */
#define ROW_H 13 /* a row's height, at scale 1 */
/* The font's 8 rows: row 0 is blank, capitals fill rows 1 to 6, and row 7 is for descenders (the tail of p). Text is placed
   so its capitals sit in the middle of a box; text_y says where the glyph's top row goes for that. */
#define CAP_TOP 1
#define CAP_H   6

static int text_y(const UiPage *p, int y, int h) { return y + (h - CAP_H * p->s) / 2 - CAP_TOP * p->s; }

static uint32_t ink(int colour) { return gfx_colour(colour); }

/* How wide a piece of text is, in pixels, not counting the blank column every letter leaves at its right. */
static int text_w(const UiPage *p, const char *s) {
  int n = (int)strlen(s);
  return n ? n * p->cw - p->s : 0;
}

/* Text centred in a box (across and down). Text too long for the box is cut at the right. */
static void text_centred(UiPage *p, int x, int y, int w, int h, const char *s, int colour) {
  char buf[64];
  int fit = (w + p->s) / p->cw; /* how many letters fit */
  snprintf(buf, sizeof buf, "%.*s", fit < 0 ? 0 : fit, s);
  gfx_text(p->cv, x + (w - text_w(p, buf)) / 2, text_y(p, y, h), buf, p->s, ink(colour));
}

/* An outline s pixels thick, its corners rounded to `level` (see gfx_round). It is drawn as s rings, each one level less
   round than the ring outside it, so they nest with no gaps at the corners (as desk.c draws the focused tile). */
static void outline(UiPage *p, int x, int y, int w, int h, int level, int colour) {
  for (int k = 0; k < p->s; k++) {
    int l = level - k < 0 ? 0 : level - k;
    gfx_round_frame(p->cv, x + k, y + k, w - 2 * k, h - 2 * k, l, ink(colour));
  }
}

/* A box filled with a 2x2 checker of the ink and the ground (each square s pixels): the "read-only" fill of a meter. */
static void checker(UiPage *p, int x, int y, int w, int h, int colour) { gfx_checker(p->cv, x, y, w, h, p->s, ink(colour)); }

/* A filled circle `d` pixels across with its top-left corner at (x, y): row by row, each row as wide as the circle is there. */
static void disc(UiPage *p, int x, int y, int d, int colour) {
  double r = d / 2.0;
  for (int j = 0; j < d; j++) {
    double dy = j + 0.5 - r, half = sqrt(r * r - dy * dy);
    int x0 = (int)floor(r - half + 0.5), x1 = (int)floor(r + half + 0.5);
    gfx_fill(p->cv, x + x0, y + j, x1 - x0, 1, ink(colour));
  }
}

/* A rectangle with only its top-right corner rounded, as the current tab is drawn. The corner is the level-3 staircase of
   gfx.c (3, 1, 1 pixels in), each step s pixels tall. */
static void fill_tab(UiPage *p, int x, int y, int w, int h, int colour) {
  static const int IN[3] = {3, 1, 1};
  for (int j = 0; j < h; j++) {
    int step = j / p->s, in = step < 3 ? IN[step] * p->s : 0;
    gfx_fill(p->cv, x, y + j, w - in, 1, ink(colour));
  }
}

/* A rect made smaller by `by` pixels on every side. */
static UiRect inset(UiRect r, int by) {
  UiRect o = {r.x + by, r.y + by, r.w - 2 * by, r.h - 2 * by};
  return o;
}

/* ---------------------------------------------------------------- laying out a page */

void ui_begin(UiPage *p, Desk *d, int x, int y, int w, int h) { ui_begin_on(p, d, &d->cv, d->scale, x, y, w, h); }

void ui_begin_on(UiPage *p, Desk *d, Canvas *cv, int scale, int x, int y, int w, int h) {
  memset(p, 0, sizeof *p);
  p->d = d;
  p->cv = cv;
  p->s = scale;
  p->cw = GFX_CELL_W * p->s;
  p->ch = GFX_CELL_H * p->s;
  p->x = x;
  p->w = w - p->cw;
  p->y = y;
  p->bottom = y + h; /* a cell of margin at the right, so values never touch the tile's border */
  /* The tablet's rows are a finger tall (as its lists are now); the controls grow to fill them and the text stays its size. */
  p->pitch = d->tablet ? 2 * p->ch : ROW_H * p->s;
  p->ctl_h = d->tablet ? p->pitch - 4 * p->s : CTL_H * p->s;
  p->ink = COL_FG;
  if (d->handheld) ui_columns(p, 9, 8); /* 256 pixels across: narrower label and value columns */
  else ui_columns(p, 10, 10);
}

void ui_begin_view(UiPage *p, View *v) { ui_begin(p, v->d, v->x, v->y, v->w, v->h); }

/* The columns: [label + room for its selection box] [a cell of space] [control ...] [a cell of space] [value]. */
void ui_columns(UiPage *p, int label_cols, int value_cols) {
  p->label_x = p->x;
  p->label_w = label_cols * p->cw + 2 * p->s;
  p->ctl_x = p->label_x + p->label_w + p->cw;
  p->value_w = value_cols * p->cw;
  p->value_x = p->x + p->w - p->value_w;
  p->ctl_w = p->value_x - p->cw - p->ctl_x;
  if (p->ctl_w < p->cw) p->ctl_w = p->cw; /* a very narrow page: the control squeezes, but never vanishes */
}

/* Narrow the label column to the longest of these labels and its colon (never wider than the default), and move the control
   column left to start just after it, so a page of short labels ("P0", "SEQ") has no wide empty margin on its left. */
void ui_fit_labels(UiPage *p, const char *const labels[], int n) {
  int longest = 0;
  for (int i = 0; i < n; i++) {
    int l = (int)strlen(labels[i]) + 1;
    if (l > longest) longest = l;
  } /* + 1 for the colon */
  int w = longest * p->cw + 2 * p->s;
  if (w < p->label_w) p->label_w = w;
  p->ctl_x = p->label_x + p->label_w + p->cw;
  p->ctl_w = p->value_x - p->cw - p->ctl_x;
  if (p->ctl_w < p->cw) p->ctl_w = p->cw;
}

void ui_gap(UiPage *p) { p->y += p->ch; }

UiRect ui_take(UiPage *p, int h) {
  UiRect r = {p->x, p->y, p->w, h};
  p->y += h + 2 * p->s; /* a little air under a picture */
  return r;
}

/* NAME ............................ note */
void ui_group(UiPage *p, const char *name, const char *note) {
  int s = p->s, ty = text_y(p, p->y, p->pitch);
  gfx_text(p->cv, p->x, ty, name, s, ink(COL_FG));
  int from = p->x + text_w(p, name) + p->cw, to = p->x + p->w;
  if (note && note[0]) {
    to -= text_w(p, note) + p->cw;
    gfx_text(p->cv, p->x + p->w - text_w(p, note), ty, note, s, ink(COL_FG));
  }
  if (to - from >= s)
    gfx_dots(p->cv, from, ty + (CAP_TOP + CAP_H / 2) * s, (to - from - s) / (3 * s) + 1, 3 * s, 0, s,
             ink(COL_LINE)); /* the dotted rule, at the capitals' middle */
  p->y += p->pitch;
}

void ui_rule(UiPage *p, int x, int y, int len, int vertical) {
  int s = p->s, n = len >= s ? (len - s) / (3 * s) + 1 : 0;
  if (vertical) gfx_dots(p->cv, x, y, n, 0, 3 * s, s, ink(COL_LINE));
  else gfx_dots(p->cv, x, y, n, 3 * s, 0, s, ink(COL_LINE));
}

UiRect ui_row(UiPage *p, const char *label, const char *value, int state) {
  int s = p->s, y = p->y, flash = (state & UI_FLASH) != 0;
  state &= ~UI_FLASH;
  p->y += p->pitch;
  p->ink = state == UI_OFF ? COL_DIM : COL_FG;
  UiRect c = {p->ctl_x, y + (p->pitch - p->ctl_h) / 2, p->ctl_w, p->ctl_h};
  int ty = text_y(p, c.y, c.h);
  /* 1. the label, right-aligned and ending in a colon; inverted (ground on an ink box) when the row is selected */
  if (label && label[0]) {
    char buf[64];
    snprintf(buf, sizeof buf, "%s:", label);
    int tw = text_w(p, buf), tx = p->label_x + p->label_w - 2 * s - tw;
    if ((state == UI_SEL) != flash) { /* inverted: selected, or flashing (both: plain) */
      gfx_round_fill(p->cv, tx - 2 * s, c.y, tw + 4 * s, c.h, 1, ink(COL_FG));
      gfx_text(p->cv, tx, ty, buf, s, ink(COL_BG));
    } else gfx_text(p->cv, tx, ty, buf, s, ink(p->ink));
  }
  /* 2. the value, right-aligned in its column; a value too long keeps its start ("126 ms" before "126 m") */
  if (value && value[0]) {
    char buf[64];
    snprintf(buf, sizeof buf, "%.*s", p->value_w / p->cw, value);
    gfx_text(p->cv, p->value_x + p->value_w - text_w(p, buf), ty, buf, s, ink(p->ink));
  }
  return c;
}

UiRect ui_row_pair(UiPage *p, const char *a, const char *b, int lit, const char *value, int *b_x) {
  int s = p->s, y = p->y;
  p->y += p->pitch;
  p->ink = COL_FG;
  UiRect c = {p->ctl_x, y + (p->pitch - p->ctl_h) / 2, p->ctl_w, p->ctl_h};
  int ty = text_y(p, c.y, c.h);
  /* 1. the label "A > B", or "A>B" when the spaces will not fit, with B cut if even that is too long */
  int room = (p->label_w - 2 * s) / p->cw, la = (int)strlen(a), lb = (int)strlen(b);
  const char *sep = la + lb + 3 <= room ? " > " : ">";
  int ls = (int)strlen(sep);
  if (la + ls + lb > room) lb = room - la - ls > 1 ? room - la - ls : 1;
  int total = (la + ls + lb) * p->cw, x = p->label_x + p->label_w - 2 * s - total;
  int bx = x + (la + ls) * p->cw;
  char buf[32];
  snprintf(buf, sizeof buf, "%.*s", la, a);
  if (lit == 1) gfx_round_fill(p->cv, x - 2 * s, c.y, la * p->cw + 4 * s, c.h, 1, ink(COL_FG));
  gfx_text(p->cv, x, ty, buf, s, ink(lit == 1 ? COL_BG : COL_FG));
  gfx_text(p->cv, x + la * p->cw, ty, sep, s, ink(COL_FG));
  snprintf(buf, sizeof buf, "%.*s", lb, b);
  if (lit == 2) gfx_round_fill(p->cv, bx - 2 * s, c.y, lb * p->cw + 4 * s, c.h, 1, ink(COL_FG));
  gfx_text(p->cv, bx, ty, buf, s, ink(lit == 2 ? COL_BG : COL_FG));
  if (b_x) *b_x = bx - 2 * s;
  /* 2. the value, right-aligned in its column */
  if (value && value[0]) {
    char v[64];
    snprintf(v, sizeof v, "%.*s", p->value_w / p->cw, value);
    gfx_text(p->cv, p->value_x + p->value_w - text_w(p, v), ty, v, s, ink(COL_FG));
  }
  return c;
}

/* ---------------------------------------------------------------- controls */

/* Bars and meters are a little shorter than the controls with text in them, so a page of bars looks light: two pixels
   less than the control's place. Inside the outline a pixel of ground, then the fill. */
static UiRect bar_box(const UiPage *p, UiRect r) { return inset(r, p->s); }

/* The fill's span across the inside of a bar, from x0 to x1: from the left end, or from the centre when bipolar. */
static void fill_span(UiRect in, double value, int bipolar, int *x0, int *x1) {
  if (bipolar) {
    value = value < -1 ? -1 : value > 1 ? 1 : value;
    int mid = in.x + in.w / 2, at = mid + (int)lround(value * (in.w / 2));
    *x0 = at < mid ? at : mid;
    *x1 = at < mid ? mid : at;
  } else {
    value = value < 0 ? 0 : value > 1 ? 1 : value;
    *x0 = in.x;
    *x1 = in.x + (int)lround(value * in.w);
  }
}

void ui_bar(UiPage *p, UiRect r, double value, double now, int bipolar) {
  UiRect b = bar_box(p, r), in = inset(b, 2 * p->s); /* in: inside the outline and its pixel of ground */
  outline(p, b.x, b.y, b.w, b.h, 2, p->ink);
  int x0, x1;
  fill_span(in, value, bipolar, &x0, &x1);
  gfx_fill(p->cv, x0, in.y, x1 - x0, in.h, ink(p->ink));
  if (bipolar) gfx_fill(p->cv, in.x + in.w / 2, b.y + p->s, p->s, b.h - 2 * p->s, ink(p->ink)); /* the centre mark */
  if (now > UI_NO_NOW) {
    /* The live value: a tick across the inside, in the ground where it crosses the fill and in ink where it does not. */
    int t0, t1;
    fill_span(in, now, bipolar, &t0, &t1);
    int tx = bipolar ? (now < 0 ? t0 : t1) : t1;
    if (tx > in.x + in.w - p->s) tx = in.x + in.w - p->s;
    int over_fill = tx >= x0 && tx < x1;
    gfx_fill(p->cv, tx, b.y + p->s, p->s, b.h - 2 * p->s, ink(over_fill ? COL_BG : p->ink));
  }
}

void ui_span_bar(UiPage *p, UiRect r, double from, double to, double now) {
  UiRect b = bar_box(p, r), in = inset(b, 2 * p->s);
  outline(p, b.x, b.y, b.w, b.h, 2, p->ink);
  for (int piece = -1; piece <= 1;
       piece++) { /* the stretch, and its copies one loop to either side: what runs off one end comes in at the other */
    double a = from + piece, z = to + piece;
    a = a < 0 ? 0 : a;
    z = z > 1 ? 1 : z;
    if (z > a) gfx_fill(p->cv, in.x + (int)lround(a * in.w), in.y, (int)lround((z - a) * in.w), in.h, ink(p->ink));
  }
  /* A stretch as long as the whole bar fills it: a gap of ground where it begins keeps that place on show (a BUFFER voice
     that plays continuously still has a start you chose). */
  if (to - from >= 1) {
    double f = from - floor(from);
    gfx_fill(p->cv, in.x + (int)lround(f * (in.w - 2 * p->s)), in.y, 2 * p->s, in.h, ink(COL_BG));
  }
  if (now > UI_NO_NOW) {
    int tx = in.x + (int)lround((now < 0 ? 0 : now > 1 ? 1 : now) * (in.w - p->s));
    int over = 0;
    for (int piece = -1; piece <= 1; piece++) over |= now >= from + piece && now < to + piece;
    gfx_fill(p->cv, tx, b.y + p->s, p->s, b.h - 2 * p->s, ink(over ? COL_BG : p->ink));
  }
}

void ui_item(UiPage *p, UiRect r, const char *text, int selected) {
  int s = p->s;
  char buf[96];
  snprintf(buf, sizeof buf, "%.*s", (r.w - 3 * s) / p->cw, text);
  if (selected) gfx_round_fill(p->cv, r.x, r.y, r.w, r.h, 2, ink(COL_FG));
  gfx_text(p->cv, r.x + 2 * s, text_y(p, r.y, r.h), buf, s, ink(selected ? COL_BG : p->ink));
}

int ui_lines_h(const UiPage *p) { return p->ch + p->s; }

/* Text too long for its space scrolls by itself, so nothing is cut off for good: 3 s still at the top (time to start
   reading), then up one line every 1.2 s, 3 s still at the end, and back to the top. Time is d->now_ms, so the drawing
   needs no state of its own: the caller only says when this text first showed. */
void ui_lines(UiPage *p, UiRect r, char lines[][64], const int *dim, int n, double since_ms) {
  int lh = ui_lines_h(p), rows = r.h / lh, extra = n - rows, top = 0;
  if (rows <= 0) return;
  if (extra > 0) {
    double cycle = 6000.0 + extra * 1200.0, t = fmod(p->d->now_ms - since_ms, cycle);
    if (t < 0) t = 0;
    top = t < 3000.0 ? 0 : (int)((t - 3000.0) / 1200.0);
    if (top > extra) top = extra;
  }
  for (int i = 0; i < rows && top + i < n; i++)
    gfx_text(p->cv, r.x, r.y + i * lh + (lh - p->ch) / 2, lines[top + i], p->s, ink(dim[top + i] ? COL_DIM : COL_FG));
}

void ui_text(UiPage *p, UiRect r, const char *text) { gfx_text(p->cv, r.x, text_y(p, r.y, r.h), text, p->s, ink(p->ink)); }

void ui_meter(UiPage *p, UiRect r, double value, double now, int bipolar) {
  UiRect b = bar_box(p, r), in = inset(b, 2 * p->s);
  outline(p, b.x, b.y, b.w, b.h, 2, p->ink);
  int x0, x1;
  fill_span(in, value, bipolar, &x0, &x1);
  checker(p, x0, in.y, x1 - x0, in.h, p->ink);
  if (bipolar) gfx_fill(p->cv, in.x + in.w / 2, b.y + p->s, p->s, b.h - 2 * p->s, ink(p->ink));
  if (now > UI_NO_NOW) { /* a second reading (the CPU meter's worst): a solid tick */
    int t0, t1;
    fill_span(in, now, bipolar, &t0, &t1);
    int tx = bipolar ? (now < 0 ? t0 : t1) : t1;
    if (tx > in.x + in.w - p->s) tx = in.x + in.w - p->s;
    gfx_fill(p->cv, tx, b.y + p->s, p->s, b.h - 2 * p->s, ink(p->ink));
  }
}

/* Button i of a selector runs from its left divider (or the strip's left edge) to the next one. */
UiRect ui_selector_cell(const UiPage *p, UiRect r, int n, int i) {
  (void)p;
  int x0 = r.x + r.w * i / n, x1 = r.x + r.w * (i + 1) / n;
  UiRect c = {x0, r.y, x1 - x0, r.h};
  return c;
}

void ui_selector(UiPage *p, UiRect r, const char *const names[], int n, unsigned chosen) {
  int s = p->s;
  if (n <= 0) return;
  outline(p, r.x, r.y, r.w, r.h, 3, p->ink);
  for (int i = 0; i < n; i++) {
    UiRect c = ui_selector_cell(p, r, n, i);
    if (i > 0) gfx_fill(p->cv, c.x, r.y, s, r.h, ink(p->ink)); /* the divider on its left */
    int on = (chosen >> i) & 1;
    /* A chosen button: filled, inside a ring of ground, so two chosen neighbours stay two buttons. */
    if (on) gfx_fill(p->cv, c.x + 2 * s, r.y + 2 * s, c.w - 3 * s - (i == n - 1 ? s : 0), r.h - 4 * s, ink(p->ink));
    text_centred(p, c.x + s, r.y, c.w - s, r.h, names[i], on ? COL_BG : p->ink);
  }
}

/* Block cells are a little wider than tall, or wider still when a label needs more room (every cell of the row then widens
   to the longest label). Cells share their outlines (each starts on the last one's right edge). */
static int block_w(const UiPage *p, int n, const char *const labels[]) {
  int w = p->ctl_h + 6 * p->s; /* wider than tall: air round the letter, and room for the marks */
  for (int i = 0; labels && i < n; i++) {
    int need = text_w(p, labels[i]) + 10 * p->s;
    if (need > w) w = need;
  }
  return w;
}

int ui_blocks_width(const UiPage *p, int n, const char *const labels[]) { return n * (block_w(p, n, labels) - p->s) + p->s; }

/* A row given less room than its cells want squeezes them to fit (never below square). */
UiRect ui_block_cell(const UiPage *p, UiRect r, int n, const char *const labels[], int i) {
  int w = block_w(p, n, labels), fit = n > 0 ? (r.w - p->s) / n + p->s : w;
  if (w > fit) w = fit > r.h ? fit : r.h;
  UiRect c = {r.x + i * (w - p->s), r.y, w, r.h};
  return c;
}

/* A set of 16 blocks as a small glyph: two rows of eight dots, block 0 top left, 15 bottom right. Each dot is 2 pixels
   with a 1 pixel gap (times the scale); on is lit in on_colour, off in COL_LINE. The one definition of this picture:
   view_blocks (the pages not yet on the toolkit) calls it too. */
void ui_block_dots(Canvas *cv, int scale, int x, int y, int h, unsigned set, int on_colour) {
  int dot = 2 * scale, step = 3 * scale;
  int y0 = y + (h - (2 * step - scale)) / 2;
  for (int b = 0; b < 16; b++)
    gfx_fill(cv, x + (b % 8) * step, y0 + (b / 8) * step, dot, dot, gfx_colour((set >> b) & 1 ? on_colour : COL_LINE));
}

void ui_block_set(UiPage *p, int x, int y, int h, unsigned set) { ui_block_dots(p->cv, p->s, x, y, h, set, p->ink); }

int ui_block_set_w(const UiPage *p) { return 23 * p->s; } /* 8 dots of 3 pixels, less the last gap */

/* The labels of a row of sixteen blocks, when ui_blocks is given none. */
static const char *const HEX[16] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "A", "B", "C", "D", "E", "F"};

void ui_blocks(UiPage *p, UiRect r, int n, const char *const labels[], unsigned on, int cursor) {
  int s = p->s;
  for (int i = 0; i < n; i++) {
    UiRect c = ui_block_cell(p, r, n, labels, i);
    int lit = (on >> i) & 1;
    outline(p, c.x, c.y, c.w, c.h, 0, p->ink);
    if (lit) gfx_fill(p->cv, c.x + s, c.y + s, c.w - 2 * s, c.h - 2 * s, ink(p->ink));
    /* The cursor: the outline twice as thick (a second ring just inside it); on a filled cell that ring is in the ground. */
    if (i == cursor) outline(p, c.x + s, c.y + s, c.w - 2 * s, c.h - 2 * s, 0, lit ? COL_BG : p->ink);
    text_centred(p, c.x, c.y, c.w, c.h, labels ? labels[i] : HEX[i & 15], lit ? COL_BG : p->ink);
  }
}

void ui_semitones(UiPage *p, UiRect r, unsigned mask) {
  static const char *const LABELS[12] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11"};
  ui_blocks(p, r, 12, LABELS, mask, -1);
}

void ui_block_marks(UiPage *p, UiRect r, int n, unsigned on, unsigned changed, unsigned fired) {
  int s = p->s;
  for (int i = 0; i < n; i++) {
    UiRect c = ui_block_cell(p, r, n, NULL, i);
    int lit = (on >> i) & 1, col = lit ? COL_BG : p->ink; /* marks show in the ground on a filled cell */
    /* Ran since the last frame: the cell's ground pulses to the line shade (from black, or from the ink on the filled
       cell), and its label is drawn again over it. */
    if ((fired >> i) & 1) {
      gfx_fill(p->cv, c.x + s, c.y + s, c.w - 2 * s, c.h - 2 * s, ink(COL_LINE));
      text_centred(p, c.x, c.y, c.w, c.h, HEX[i & 15], col);
    }
    if ((changed >> i) & 1)
      gfx_fill(p->cv, c.x + c.w - 4 * s, c.y + 2 * s, 2 * s, 2 * s, ink(col)); /* changed, not applied */
  }
}

int ui_wave_height(const UiPage *p) {
  if (p->d->handheld) return 0;
  /* sized for the page with the most under its picture: TAPE, with BF_MAX_ROWS rows, two headings, the gap under the
     panel and the air under that */
  int h = p->bottom - p->y - (BF_MAX_ROWS + 2) * p->pitch - p->ch - 2 * p->s;
  if (h > UI_WAVE_MAX_ROWS * p->ch) h = UI_WAVE_MAX_ROWS * p->ch;
  return h >= 4 * p->ch ? h : 0;
}

UiRect ui_checkbox(UiPage *p, int x, UiRect row, int on) {
  int side = row.h - 2 * p->s, u = side / 9 < p->s ? p->s : side / 9; /* u: one pixel of the 9x9 drawing below */
  UiRect b = {x, row.y + (row.h - side) / 2, side, side};
  outline(p, b.x, b.y, b.w, b.h, 0, p->ink);
  if (on) {
    /* A tick on a 9x9 grid (the outline is its edge): a short stroke down to the right, then a long one up. Each point is
       two pixels tall, so the stroke reads at scale 1. */
    static const int TICK[6][2] = {
        {2, 3},
        {3, 4},
        {4, 5},
        {5, 4},
        {6, 3},
        {7, 2}
    };
    for (int k = 0; k < 6; k++) gfx_fill(p->cv, b.x + TICK[k][0] * u, b.y + TICK[k][1] * u, u, 2 * u, ink(p->ink));
  }
  return b;
}

void ui_button(UiPage *p, UiRect r, const char *label, int pressed) {
  if (pressed) gfx_round_fill(p->cv, r.x, r.y, r.w, r.h, 3, ink(p->ink));
  else outline(p, r.x, r.y, r.w, r.h, 3, p->ink);
  text_centred(p, r.x, r.y, r.w, r.h, label, pressed ? COL_BG : p->ink);
}

/* A slider you set by key or finger: the bar turned on end. Outline, a pixel of ground, then the fill rising from the bottom.
   `lit` (it moved a moment ago) doubles the outline. */
void ui_vslider(UiPage *p, UiRect r, double value, int lit) {
  int s = p->s;
  outline(p, r.x, r.y, r.w, r.h, 3, p->ink);
  if (lit) outline(p, r.x + s, r.y + s, r.w - 2 * s, r.h - 2 * s, 2, p->ink);
  UiRect in = inset(r, 2 * s + (lit ? s : 0));
  value = value < 0 ? 0 : value > 1 ? 1 : value;
  int fill = (int)lround(value * in.h);
  gfx_fill(p->cv, in.x, in.y + in.h - fill, in.w, fill, ink(p->ink));
}

void ui_caption(UiPage *p, UiRect r, const char *text, int dim) {
  text_centred(p, r.x, r.y, r.w, r.h, text, dim ? COL_DIM : p->ink);
}

/* The cursor on one cell of a row that holds several (the checkbox or the bar of a pulser's row): an outline round it, as
   ui_blocks draws its cursor on a block. Drawn at r grown by a pixel, so it sits outside the control's own outline. */
void ui_cursor(UiPage *p, UiRect r) {
  UiRect o = inset(r, -p->s);
  outline(p, o.x, o.y, o.w, o.h, 2, p->ink);
}

void ui_glyphs(UiPage *p, int x, int y, int h, const char *text, int style) {
  if (style == UI_T_INVERT) gfx_fill(p->cv, x, y, (int)strlen(text) * p->cw, h, ink(COL_FG));
  gfx_text(p->cv, x, text_y(p, y, h), text, p->s,
           ink(style == UI_T_INVERT ? COL_BG
               : style == UI_T_DIM  ? COL_DIM
               : style == UI_T_MID  ? COL_MID
                                    : COL_FG));
}

void ui_underline(UiPage *p, int x, int y, int h, int n) {
  gfx_fill(p->cv, x, text_y(p, y, h) + 8 * p->s, n * p->cw, p->s, ink(COL_FG));
}

void ui_box(UiPage *p, UiRect r) {
  int s = p->s;
  gfx_fill(p->cv, r.x, r.y, r.w, s, ink(COL_FG));
  gfx_fill(p->cv, r.x, r.y + r.h - s, r.w, s, ink(COL_FG));
  gfx_fill(p->cv, r.x, r.y, s, r.h, ink(COL_FG));
  gfx_fill(p->cv, r.x + r.w - s, r.y, s, r.h, ink(COL_FG));
}

void ui_chip(UiPage *p, UiRect r, const char *text, int state) {
  int shade = (state & UI_SHADE) != 0, mid = (state & UI_MIDTEXT) != 0;
  state &= ~(UI_SHADE | UI_MIDTEXT);
  if (state == UI_SEL) gfx_round_fill(p->cv, r.x, r.y, r.w, r.h, 1, ink(COL_FG));
  else {
    if (shade) gfx_round_fill(p->cv, r.x, r.y, r.w, r.h, 1, ink(COL_PNL));
    outline(p, r.x, r.y, r.w, r.h, 0, state == UI_OFF ? COL_DIM : COL_FG);
  }
  gfx_text(p->cv, r.x + (r.w - text_w(p, text)) / 2, text_y(p, r.y, r.h), text, p->s,
           ink(state == UI_SEL   ? COL_BG
               : state == UI_OFF ? COL_DIM
               : mid             ? COL_MID
                                 : COL_FG));
}

void ui_panel_round(UiPage *p, UiRect r) { disc(p, r.x, r.y, r.w < r.h ? r.w : r.h, COL_PNL); }

void ui_panel(UiPage *p, UiRect r) { gfx_round_fill(p->cv, r.x, r.y, r.w, r.h, 3, ink(COL_PNL)); }

int ui_scrollbar_w(const UiPage *p) { return p->cw; }

/* A dotted line down the middle (the track) and a solid bar on it (the thumb): its length is the share of the list that
   shows, its place how far down the list the view is. A list that fits has no thumb. */
void ui_scrollbar(UiPage *p, int x, int y, int h, int top, int visible, int total) {
  int s = p->s, mid = x + 2 * s;
  if (h >= s) gfx_dots(p->cv, mid, y, (h - s) / (2 * s) + 1, 0, 2 * s, s, ink(COL_FG));
  if (total <= visible || total <= 0) return;
  int th = h * visible / total, min = 2 * p->ch;
  if (th < min) th = min;
  if (th > h) th = h;
  int ty = y + (h - th) * top / (total - visible);
  gfx_fill(p->cv, x + s, ty, 3 * s, th, ink(COL_FG));
}

/* ---------------------------------------------------------------- the frame around pages */

/* The main tab bar is reversed: a strip of ink with the names in the ground, and the showing tab cut out of it as a tab of
   ground with its name in ink (its top-right corner rounded), so it reads as the page in front. The sub-tab bar under it
   is the other way round, quieter: names on the ground sitting on a rule, the showing one filled with ink.
   Draw the bar (ui_tab_bar) first, then each name on it (ui_tab). The main bar's strip is in p->ink, so a tile that is not
   focused can draw its bar dimmer (COL_DIM). */
static int tab_body_h(const UiPage *p, int sub) { return p->ch + (sub ? 1 : 3) * p->s; }
static int rule_h(const UiPage *p, int sub) { return sub ? p->s : 0; }

/* A page's own sub-tab bar (DELAY SPRING LEVEL; TAPE VOICES): the bar, each name on it, and where they all landed, so a
   finger can find them (ui_sub_tab_at). The page's rows then start just below. */
void ui_sub_tabs(UiPage *p, const char *const names[], int n, int current, UiTabs *out) {
  int x = p->x, y = p->y;
  ui_tab_bar(p, x, y, p->w, 1);
  out->n = n > 6 ? 6 : n;
  for (int i = 0; i < out->n; i++) {
    int w = ui_tab(p, x, y, names[i], i == current, 1);
    out->x0[i] = x;
    out->x1[i] = x + w;
    x += w;
  }
  out->y = y;
  out->h = ui_tab_h(p, 1);
  p->y += out->h + 2 * p->s;
}

int ui_sub_tab_at(const UiTabs *t, int x, int y) {
  if (y < t->y || y >= t->y + t->h) return -1;
  for (int i = 0; i < t->n; i++)
    if (x >= t->x0[i] && x < t->x1[i]) return i;
  return -1;
}

int ui_tab_h(const UiPage *p, int sub) { return tab_body_h(p, sub) + rule_h(p, sub); }

void ui_tab_bar(UiPage *p, int x, int y, int w, int sub) {
  if (sub) { /* a sub-tab bar: a dim strip with a rule under it */
    gfx_fill(p->cv, x, y, w, tab_body_h(p, sub), ink(COL_DIM));
    gfx_fill(p->cv, x, y + tab_body_h(p, sub), w, rule_h(p, sub), ink(COL_FG));
  } else gfx_round_fill(p->cv, x, y, w, tab_body_h(p, sub), 2, ink(p->ink));
}

int ui_tab(UiPage *p, int x, int y, const char *name, int current, int sub) {
  int w = text_w(p, name) + 2 * p->cw, h = tab_body_h(p, sub);
  int colour;
  if (sub) {
    if (current) fill_tab(p, x, y, w, h, COL_FG);
    colour = COL_BG; /* the ground on the dim strip, or on the current tab's ink */
  } else {
    if (current)
      fill_tab(p, x, y + p->s, w, h - p->s, COL_BG); /* a pixel of the strip left above it, so it is a tab, not a hole */
    colour = current ? p->ink : COL_BG;
  }
  gfx_text(p->cv, x + p->cw, text_y(p, y + (sub || !current ? 0 : p->s), h - (sub || !current ? 0 : p->s)), name, p->s,
           ink(colour));
  return w;
}

/* ---------------------------------------------------------------- the status line */

/* A hint's parts are 12 pixels tall (at scale 1): an outline, a pixel of air, the 8 rows of a letter with its descender
   (the p of "page"), a pixel of air, an outline. */
int ui_status_row_h(const UiPage *p) { return 12 * p->s; }

/* On the handheld a key is a button glyph: a single letter (A, B, X, Y) is a filled circle, a longer name (L2, R2, MENU)
   a filled rounded box, both in the dim ink. On the desktop a key is its name in dim text inside a rounded outline in the
   rule colour. A hint with no key ("type to filter") has none. */
static int key_w(const UiPage *p, const char *key, int buttons) {
  if (!key[0]) return 0;
  if (!buttons) return text_w(p, key) + 6 * p->s;
  return strlen(key) == 1 ? ui_status_row_h(p) : text_w(p, key) + 4 * p->s;
}

/* What a key does: plain dim text beside the key, on the handheld and the desktop alike. */
static int action_w(const UiPage *p, const char *action, int buttons) {
  if (!action[0]) return 0;
  (void)buttons;
  return text_w(p, action);
}

static int key_gap(const UiPage *p, const UiHint *h, int buttons) {
  (void)buttons;
  return h->key[0] && h->action[0] ? 3 * p->s : 0;
}

static int one_hint_w(const UiPage *p, const UiHint *h, int buttons) {
  return key_w(p, h->key, buttons) + key_gap(p, h, buttons) + action_w(p, h->action, buttons);
}

int ui_hints_width(const UiPage *p, const UiHint *h, int n, int buttons) {
  int w = 0;
  for (int i = 0; i < n; i++) w += one_hint_w(p, &h[i], buttons) + (i ? 2 * p->cw : 0);
  return w;
}

void ui_hints(UiPage *p, int x, int y, const UiHint *h, int n, int buttons) {
  int s = p->s, hh = ui_status_row_h(p), ty = y + 2 * s;
  for (int i = 0; i < n; i++) {
    int kw = key_w(p, h[i].key, buttons);
    if (!kw)
      ;
    else if (buttons && strlen(h[i].key) == 1) {
      disc(p, x, y, hh, COL_DIM);
      text_centred(p, x, y, hh, hh, h[i].key, COL_BG);
    } else if (buttons) {
      gfx_round_fill(p->cv, x, y, kw, hh, 3, ink(COL_DIM));
      text_centred(p, x, y, kw, hh, h[i].key, COL_BG);
    } else {
      outline(p, x, y, kw, hh, 3, COL_LINE);
      text_centred(p, x, y, kw, hh, h[i].key, COL_DIM);
    }
    x += kw + key_gap(p, &h[i], buttons);
    int aw = action_w(p, h[i].action, buttons);
    if (aw) gfx_text(p->cv, x, ty, h[i].action, s, ink(COL_DIM));
    x += aw + 2 * p->cw;
  }
}

/* Is this word a key's name? Anything with a digit or one of / + - [ ] ; ' , (Up/Down, Ctrl+S, F1, 0-9, [ ]), any one
   or two letters (A, L2, Q), and the named keys. Other words ("type", "Tap") start an action. */
static int is_key(const char *w, int len) {
  static const char *const NAMED[] = {"Enter",  "Tab",   "Space",  "Esc",  "Backspace",
                                      "Delete", "Shift", "Arrows", "Dpad", "Menu"};
  if (len <= 2) return 1;
  for (int i = 0; i < len; i++)
    if (strchr("0123456789/+-[];',", w[i])) return 1;
  for (int i = 0; i < (int)(sizeof NAMED / sizeof *NAMED); i++)
    if ((int)strlen(NAMED[i]) == len && !strncmp(NAMED[i], w, (size_t)len)) return 1;
  return 0;
}

int ui_parse_hints(const char *text, UiHint *out, int max, char *buf, int cap) {
  int n = 0;
  snprintf(buf, (size_t)cap, "%s", text ? text : "");
  char *at = buf;
  while (*at && n < max) {
    while (*at == ' ') at++; /* the gap before the item */
    if (!*at) break;
    char *item = at, *end = strstr(at, "  "); /* the item runs to the next double space */
    if (end) {
      *end = '\0';
      at = end + 2;
    } else at += strlen(at);
    UiHint *h = &out[n++];
    if (!strncmp(item, "[ ]", 3)) { /* "[ ]" is one key, space and all */
      h->key = "[ ]";
      h->action = item[3] ? item + 4 : "";
      continue;
    }
    char *sp = strchr(item, ' ');
    int wl = sp ? (int)(sp - item) : (int)strlen(item);
    if (is_key(item, wl)) {
      h->key = item;
      h->action = sp ? sp + 1 : "";
      if (sp) *sp = '\0';
    } else {
      h->key = "";
      h->action = item;
    }
  }
  return n;
}

void ui_help_line(UiPage *p, int x, int y, int w, const char *help) {
  char buf[128];
  snprintf(buf, sizeof buf, "%.*s", (w + p->s) / p->cw, help);
  gfx_text(p->cv, x, y + 2 * p->s, buf, p->s, ink(COL_DIM));
}

/* ---------------------------------------------------------------- things over a page */

static int item_h(const UiPage *p) { return p->ch + 2 * p->s; }

int ui_popup_item_h(const UiPage *p) { return item_h(p); }

int ui_popup_h(const UiPage *p, int n) { return n * item_h(p) + 4 * p->s; }

/* A pop-up: a box of ground with an outline and a solid shadow s pixels down and to the right, so it stands off the page behind it.
   heading (may be NULL): heading[i] non-zero draws item i as a group heading, dim, with a short dotted rule after it. */
/* The pop-up's box: ground, a rounded outline, and a solid shadow s pixels down and to the right. */
void ui_popup_frame(UiPage *p, UiRect r) {
  int s = p->s;
  gfx_fill(p->cv, r.x + s, r.y + s, r.w, r.h, ink(COL_FG));   /* the shadow, under the box */
  gfx_round_fill(p->cv, r.x, r.y, r.w, r.h, 2, ink(COL_POP)); /* a shade, so the box reads as raised off the black page */
  outline(p, r.x, r.y, r.w, r.h, 2, COL_FG);
}

void ui_popup_groups(UiPage *p, UiRect r, const char *const items[], const char *heading, int n, int current) {
  int s = p->s;
  ui_popup_frame(p, r);
  for (int i = 0; i < n; i++) {
    int iy = r.y + 2 * s + i * item_h(p);
    if (iy + item_h(p) > r.y + r.h) break;
    int head = heading && heading[i];
    if (i == current && !head) gfx_round_fill(p->cv, r.x + 2 * s, iy, r.w - 4 * s, item_h(p), 1, ink(COL_FG));
    char buf[64];
    snprintf(buf, sizeof buf, "%.*s", (r.w - 6 * s) / p->cw, items[i]);
    int ty = text_y(p, iy, item_h(p)), tx = r.x + 4 * s;
    gfx_text(p->cv, tx, ty, buf, s, ink(head ? COL_DIM : i == current ? COL_BG : COL_FG));
    if (head) { /* a dotted rule from the name to the box's right edge */
      int x0 = tx + (int)strlen(buf) * p->cw + p->cw / 2, x1 = r.x + r.w - 4 * s;
      for (int x = x0; x < x1; x += 2 * s) gfx_fill(p->cv, x, iy + item_h(p) / 2, s, s, ink(COL_LINE));
    }
  }
}

void ui_popup(UiPage *p, UiRect r, const char *const items[], int n, int current) {
  ui_popup_groups(p, r, items, NULL, n, current);
}

void ui_popup_note(UiPage *p, UiRect r, const char *title, const char *text, double since_ms) {
  int s = p->s;
  gfx_fill(p->cv, r.x + s, r.y + s, r.w, r.h, ink(COL_FG));
  gfx_round_fill(p->cv, r.x, r.y, r.w, r.h, 2, ink(COL_BG));
  outline(p, r.x, r.y, r.w, r.h, 2, COL_FG);
  int ih = item_h(p), width = (r.w - 8 * s) / p->cw;
  char buf[64];
  snprintf(buf, sizeof buf, "%.*s", width, title);
  gfx_text(p->cv, r.x + 4 * s, text_y(p, r.y + 2 * s, ih), buf, s, ink(COL_FG));
  static char lines[40][64];
  static int dim[40];
  int nl = wrap_text(text, width, lines, 40);
  for (int i = 0; i < nl; i++) dim[i] = 1;
  UiRect body = {r.x + 4 * s, r.y + 2 * s + ih + s, r.w - 8 * s, r.h - 4 * s - ih - 2 * s};
  ui_lines(p, body, lines, dim, nl, since_ms);
}

/* The lines of an alert's message: wrapped to the room beside the "!" disc, at most 3; a message longer than that ends its last
   line in "..". Returns how many lines. */
#define ALERT_LINES 3
static int alert_lines(const UiPage *p, const char *msg, char lines[][64]) {
  int room =
      (p->w - 6 * p->s - 2 * p->ch - p->cw) / p->cw; /* the box's width less its margins, the disc and the gap after it */
  if (room > 60) room = 60;
  if (room < 8) room = 8;
  static char all[8][64];
  int n = wrap_text(msg, room, all, 8);
  if (n > ALERT_LINES) {
    n = ALERT_LINES;
    int len = (int)strlen(all[n - 1]);
    if (len > room - 2) len = room - 2;
    snprintf(all[n - 1] + len, 4, "..");
  }
  for (int i = 0; i < n; i++) memcpy(lines[i], all[i], 64);
  return n > 0 ? n : 1;
}

int ui_alert_h(const UiPage *p, const char *msg) {
  char lines[ALERT_LINES][64];
  int n = alert_lines(p, msg, lines);
  return n * p->ch + (n - 1) * p->s + 6 * p->s;
}

/* An alert: the page's width, an outline, a filled circle with "!" in it, and the message beside it, wrapped to up to 3 lines
   (the box grows to fit; ui_alert_h says how tall it will be). */
int ui_alert(UiPage *p, const char *msg) {
  int s = p->s;
  char lines[ALERT_LINES][64];
  int n = alert_lines(p, msg, lines), h = ui_alert_h(p, msg);
  UiRect r = ui_take(p, h);
  outline(p, r.x, r.y, r.w, r.h, 3, COL_FG);
  int d = p->ch, cx = r.x + 3 * s, cy = r.y + 3 * s;
  disc(p, cx, cy, d, COL_FG);
  text_centred(p, cx, cy, d, d, "!", COL_BG);
  int tx = cx + d + p->cw;
  for (int i = 0; i < n; i++) gfx_text(p->cv, tx, r.y + 3 * s + i * (p->ch + s), lines[i], s, ink(COL_FG));
  return h;
}
