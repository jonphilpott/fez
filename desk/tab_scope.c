/* The SCOPE tab, information only: the output waveform on the left, and on the right the registers that changed lately.
   The waveform: the audio thread copies every sample it renders into a ring buffer (copied to d->scope each frame); here we find a rising zero
   crossing so a steady tone holds still, and draw the next stretch.
   The changes: see changes_watch below.
   Also here: the backdrop (scope_backdrop), the same waveform drawn dimly behind every screen when Setup.backdrop is on. */
#include "desk.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define SHOWN   1024            /* samples across the screen: 21 ms at 48 kHz */
#define SEARCH  SCOPE_RING            /* how far back we look for a trigger point */

/* One ear's trace in its own lane (a box px,py,pw,ph): a zero line, lines at plus and minus one half, and the beam. The trace looks like
   a phosphor beam: a bright core a few pixels thick (3 rows at the default scale), with a dimmer glow either side. A line is thickened
   by drawing it several times, shifted up and down a pixel at a time. Two passes (all the glow, then all the core) so the glow of one
   segment never paints over the core of the last. `sc` is the text scale, so the beam keeps the same visual weight in a big or small
   window. `ch` is 0 for left, 1 for right; `start` is the first sample to draw. */
static void draw_lane(Desk *d, UiPage *p, int px, int py, int pw, int ph, int ch, unsigned start, int colour) {
  Canvas *cv = &d->cv;
  unsigned mask = SCOPE_RING - 1;
  UiRect lane = { px, py, pw, ph };
  ui_panel(p, lane);                                                            /* the lane is a panel, like any moving picture */
  gfx_fill(cv, px, py + ph / 2, pw, 1, gfx_colour(COL_LINE));                   /* zero line */
  gfx_fill(cv, px, py + ph / 4, pw, 1, gfx_colour(COL_LINE));                   /* plus and minus one half */
  gfx_fill(cv, px, py + 3 * ph / 4, pw, 1, gfx_colour(COL_LINE));
  int sc = d->scale;
  /* the beam: the colour's own shade, with a faint halo around it at about a seventh of its level */
  uint32_t core = gfx_colour(colour);
  uint32_t glow = gfx_shade(0.15 * FEZ_MONO_LEVEL[colour]);
  Canvas tile = *cv;                                                           /* remember the tile's clip, to put it back after */
  gfx_clip(cv, px, py, pw, ph);                                                /* a tall wave must not spill into the other lane */
  for (int pass = 0; pass < 2; pass++) {
    int reach = pass == 0 ? sc : sc / 2;                                       /* glow: wide, core: narrow */
    int prev_x = 0, prev_y = 0;
    for (int x = 0; x < pw; x++) {
      float v = d->scope[2 * ((start + (unsigned)(x * SHOWN / pw)) & mask) + ch];
      v = v > 1 ? 1 : v < -1 ? -1 : v;
      int y = py + ph / 2 - (int)(v * (ph / 2 - sc - 2));                       /* leave room so the glow stays inside the lane */
      if (x > 0)
        for (int dy = -reach; dy <= reach; dy++) gfx_line(cv, px + prev_x, prev_y + dy, px + x, y + dy, pass == 0 ? glow : core);
      prev_x = x; prev_y = y;
    }
  }
  cv->clip_x0 = tile.clip_x0; cv->clip_y0 = tile.clip_y0; cv->clip_x1 = tile.clip_x1; cv->clip_y1 = tile.clip_y1;   /* back to the tile's clip, not the whole window */
  gfx_text(cv, px + 2, py + 1, ch ? "R" : "L", sc, gfx_colour(colour));
}

/* Where a trace starts: the newest SHOWN samples are always drawable, so look earlier in the LEFT channel, back to SEARCH
   samples, for a rising zero crossing, so a steady tone holds still; with none, the newest SHOWN. */
static unsigned trigger_start(const Desk *d) {
  unsigned head = *d->scope_head, mask = SCOPE_RING - 1, start = head - SHOWN;
  for (unsigned back = SHOWN; back < SEARCH; back++) {
    unsigned i = head - back;
    if (d->scope[2 * ((i - 1) & mask)] < 0.0f && d->scope[2 * (i & mask)] >= 0.0f) { start = i; break; }
  }
  return start;
}

/* The peak level as two short ticks at the lane's left edge, at plus and minus the peak, for where there is no header to
   write it in. The lane's lines at one half and the edges (full scale) are the ruler. */
static void draw_peak_ticks(Desk *d, int px, int py, int ph) {
  int sc = d->scale, half = ph / 2 - sc - 2, off = (int)((d->peak > 1 ? 1 : d->peak) * half);
  gfx_fill(&d->cv, px, py + ph / 2 - off, 4 * sc, sc, gfx_colour(COL_FG));
  gfx_fill(&d->cv, px, py + ph / 2 + off, 4 * sc, sc, gfx_colour(COL_FG));
}

/* `across`: the tablet's upright strip, wide and short. There the waves need every pixel of height, so there is no header
   line, and the two ears sit side by side (each as tall as the strip) with the peak shown as ticks, not as a number. */
static void draw_scope(Desk *d, View *v, int across) {
  char info[64];
  UiPage p;
  ui_begin_view(&p, v);
  if (!across) {
    snprintf(info, sizeof info, "%.0f ms  peak %.2f", SHOWN * 1000.0 / FEZ_SAMPLE_RATE, d->peak);
    if ((int)strlen(info) > v->cols - 14) snprintf(info, sizeof info, "peak %.2f", d->peak);   /* narrow: the time across never changes, so it goes first */
    ui_group(&p, "SCOPE", info);
  }
  if (!d->scope || !d->scope_head) return;

  int px = v->x, py = across ? v->y : p.y, pw = v->w, ph = v->y + v->h - py;
  if (pw < 8 || ph < 16) return;

  /* 1. where to start: both lanes start at the same sample, so any time difference between the ears shows as a shift
     between the two traces */
  unsigned start = trigger_start(d);
  /* 2. two lanes, left above right, with a small gap */
  int gap = 3;
  if (across) {
    int lw = (pw - gap) / 2;
    draw_lane(d, &p, px, py, lw, ph, 0, start, COL_FG);
    draw_lane(d, &p, px + lw + gap, py, pw - lw - gap, ph, 1, start, COL_FG);
    draw_peak_ticks(d, px, py, ph);
    draw_peak_ticks(d, px + lw + gap, py, ph);
    return;
  }
  int lane = (ph - gap) / 2;
  draw_lane(d, &p, px, py, pw, lane, 0, start, COL_FG);
  draw_lane(d, &p, px, py + lane + gap, pw, lane, 1, start, COL_FG);
}

/* ---------------------------------------------------------------- the backdrop

   The same stretch of the output the scope shows, left and right mixed into one trace, across the whole window behind every
   screen: a dim beam through the middle, swinging up to 40% of the window's height either way at full scale. It is
   drawn after everything else, but only onto pixels still the plain background colour, so it shows in the empty space and
   never covers a letter, bar or panel. While there is sound it moves, so every frame is new and is uploaded (main.c): that
   costs a little CPU, which is why it is a setting, off at first. */
#define BACKDROP_INK 0.055       /* the beam's level of the ink: just above the panel shade, so pages read over it */

void scope_backdrop(Desk *d) {
  Canvas *cv = &d->cv;
  if (!d->scope || !d->scope_head || cv->w < 2) return;
  unsigned start = trigger_start(d), mask = SCOPE_RING - 1;
  uint32_t bg = gfx_colour(COL_BG), ink = gfx_shade(BACKDROP_INK);
  int mid = cv->h / 2, swing = cv->h * 40 / 100, thick = d->scale, prev = mid;
  for (int x = 0; x < cv->w; x++) {
    /* 1) the sample under this column, left and right averaged, kept to full scale */
    unsigned i = (start + (unsigned)((long long)x * SHOWN / cv->w)) & mask;
    float v = 0.5f * (d->scope[2 * i] + d->scope[2 * i + 1]);
    v = v > 1 ? 1 : v < -1 ? -1 : v;
    int y = mid - (int)(v * swing);
    /* 2) the column from the last height to this one, so a steep edge stays joined up, thickened up and down */
    int top = (x ? (prev < y ? prev : y) : y) - thick, bottom = (x ? (prev > y ? prev : y) : y) + thick;
    if (top < 0) top = 0;
    if (bottom > cv->h - 1) bottom = cv->h - 1;
    for (int yy = top; yy <= bottom; yy++) {
      uint32_t *p = &cv->px[yy * cv->w + x];
      if (*p == bg) *p = ink;                                  /* only the bare background */
    }
    prev = y;
  }
}

/* ---------------------------------------------------------------- the registers that changed lately

   A block writing CUTOFF, a pot moving, a pulser's rate set by code: they all show here, newest first, each with its value
   as the CTRL tab shows it, so you can see what a patch is doing. An entry stays, dim, until newer ones push it out of sight. Once a frame (changes_watch, from desk_tick, whichever tab
   is in front) every register in the CTRL list is read and compared with the frame before; a difference stamps the time.
   A block writing the value a register already holds changes nothing, so it does not show.

   Registers that move by themselves all the time (LFO, ENV, NOISE, the Lorenz and automaton outputs, ...) are the read-only
   ones, and they would fill the list, so they are left out. LEVEL and the pots are read-only too, but only to blocks: a person
   moves them, so they stay in. */
#define FRESH_MS 1000.0         /* younger than this: drawn in the movement colour */
#define DIM_MS 4000.0           /* older than this: dim. It stays listed until newer changes push it off the end */
#define BURST 24                /* more changes than this in one frame is a patch load, not playing: not listed */
#define COL_W 18                /* characters per column: a name (up to 8), a space, a value (up to 7), and a gap */

static int watched(const RegEntry *e) {
  return (!e->ro || e->addr == REG_LEVEL || (e->addr >= REG_MP0 && e->addr <= REG_MP15));
}

void changes_watch(Desk *d) {
  int changed[MAX_LIST], n = 0;
  for (int i = 0; i < d->nregs; i++) {
    int a = d->regs[i].addr;
    if (d->regs[i].wo) {                                /* write-only: it cannot be read, so go by the core's count of writes */
      if (d->chg.seeded && d->synth->wr_count[a] != d->chg.wcount[i]) changed[n++] = i;
      d->chg.wcount[i] = d->synth->wr_count[a]; d->chg.last[i] = d->synth->wr_last[a];
      continue;
    }
    int v = regview_read(d->synth, a);
    if (d->chg.seeded && v != d->chg.last[i] && watched(&d->regs[i])) changed[n++] = i;
    d->chg.last[i] = v;
  }
  d->chg.seeded = 1;                                    /* the first look only learns the values: nothing has "changed" yet */
  if (n > BURST) return;   /* ponytail: a guess at a patch load; a hook from the loaders if a big block write ever goes missing */
  for (int k = 0; k < n; k++) d->chg.at[changed[k]] = d->now_ms + 1;   /* + 1: 0 means never, and the clock starts at 0 */
}

static void draw_changes(Desk *d, View *v) {
  /* 1. every register that has changed, newest first (an insertion sort: there are at most a few dozen) */
  int list[MAX_LIST], n = 0;
  for (int i = 0; i < d->nregs; i++) {
    double at = d->chg.at[i];
    if (at <= 0) continue;                              /* never changed */
    int k = n++;
    while (k > 0 && d->chg.at[list[k - 1]] < at) { list[k] = list[k - 1]; k--; }
    list[k] = i;
  }
  UiPage p;
  ui_begin_view(&p, v);
  ui_group(&p, "WRITE LOG", NULL);

  /* 2. down the first column, then the next, as many as fit; older ones fade, and the oldest fall off the end */
  int lh = p.ch + p.s, y0 = p.y, rows = (v->y + v->h - y0) / lh, cols = v->cols / COL_W;
  if (rows < 1) return;
  if (cols < 1) cols = 1;
  for (int k = 0; k < n && k < rows * cols; k++) {
    int i = list[k], x = v->x + (k / rows) * COL_W * p.cw, y = y0 + k % rows * lh;
    double age = d->now_ms + 1 - d->chg.at[i];
    int style = age < FRESH_MS ? UI_T_INVERT : age < DIM_MS ? UI_T_PLAIN : UI_T_DIM;   /* just changed: inverted */
    char buf[24];
    ctrl_value_text(d, buf, sizeof buf, d->regs[i].addr, d->chg.last[i]);
    ui_glyphs(&p, x, y, lh, d->regs[i].name, style);
    if (fez_is_trigger_set(d->regs[i].addr) && !d->ctl_raw) { p.ink = style == UI_T_DIM ? COL_DIM : COL_FG; ui_block_set(&p, x + 9 * p.cw, y, lh, (unsigned)d->chg.last[i]); }   /* a set of blocks: dots */
    else ui_glyphs(&p, x + 9 * p.cw + (7 - (int)strlen(buf)) * p.cw, y, lh, buf, style == UI_T_INVERT ? UI_T_PLAIN : style);
  }
}

/* Split in two along the longer side: side by side in a wide tile, the scope above the log in a tall one (the tablet on its
   side), so the waves always get the tile's full height or a good share of a tall one. Each half is a View of its own, so both
   draw as if they had the tile, with a rule between. The split is on a cell boundary, so the second half's text lines up. */
void tab_scope_draw(Desk *d, View *v) {
  View a = *v, b = *v;
  /* The tablet's tile is either a thin strip over the screen (upright) or a block on the right (on its side). The block can come
     out nearly square, so there "wide" means clearly wide: twice as wide as high. The strip puts the two lanes side by side; the
     block stacks them, left above right. */
  int strip = d->tablet ? v->w > 2 * v->h : v->w > v->h;
  if (!strip) {
    int half = (v->rows / 2) * v->rh;
    a.h = half - v->rh / 2; a.rows = a.h / v->rh;
    b.y = v->y + half; b.h = v->h - half; b.rows = b.h / v->rh;
    gfx_fill(&d->cv, v->x, v->y + half - v->rh / 4 - 1, v->w, 1, gfx_colour(COL_LINE));
  } else {
    int half = (v->cols / 2) * v->cw;
    a.w = half - v->cw; a.cols = a.w / v->cw;
    b.x = v->x + half; b.w = v->w - half; b.cols = b.w / v->cw;
    gfx_fill(&d->cv, v->x + half - v->cw / 2 - 1, v->y, 1, v->h, gfx_colour(COL_LINE));
  }
  draw_scope(d, &a, d->tablet && strip);
  draw_changes(d, &b);
}

void tab_scope_key(Desk *d, int key, int mods) { (void)d; (void)key; (void)mods; }
void tab_scope_text(Desk *d, int ch) { (void)d; (void)ch; }
