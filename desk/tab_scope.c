/* The SCOPE tab, information only: the output waveform on the left, and on the right the registers that changed lately.
   The waveform: the audio thread copies every sample it renders into a ring buffer (d->scope); here we find a rising zero
   crossing so a steady tone holds still, and draw the next stretch.
   The changes: see changes_watch below. */
#include "desk.h"
#include <stdio.h>
#include <string.h>

#define SHOWN   1024            /* samples across the screen: 21 ms at 48 kHz */
#define SEARCH  2048            /* how far back we look for a trigger point */

/* One ear's trace in its own lane (a box px,py,pw,ph): a zero line, lines at plus and minus one half, and the beam. The trace looks like
   a phosphor beam: a bright core a few pixels thick (3 rows at the default scale), with a dimmer glow either side. A line is thickened
   by drawing it several times, shifted up and down a pixel at a time. Two passes (all the glow, then all the core) so the glow of one
   segment never paints over the core of the last. `sc` is the text scale, so the beam keeps the same visual weight in a big or small
   window. `ch` is 0 for left, 1 for right; `start` is the first sample to draw. */
static void draw_lane(Desk *d, int px, int py, int pw, int ph, int ch, unsigned start, int colour) {
  Canvas *cv = &d->cv;
  unsigned mask = SCOPE_RING - 1;
  gfx_fill(cv, px, py, pw, ph, gfx_colour(COL_PNL));
  gfx_fill(cv, px, py + ph / 2, pw, 1, gfx_colour(COL_LINE));                   /* zero line */
  gfx_fill(cv, px, py + ph / 4, pw, 1, gfx_colour(COL_SEL));                    /* plus and minus one half */
  gfx_fill(cv, px, py + 3 * ph / 4, pw, 1, gfx_colour(COL_SEL));
  int sc = d->scale;
  /* the beam: bright, a touch toward white. In mono the plain ink, because the mono pass knows its shade but would dim a blend. */
  uint32_t core = gfx_mono ? gfx_colour(colour) : gfx_mix(gfx_colour(colour), gfx_colour(COL_FG), 0.12);
  uint32_t glow = gfx_mix(gfx_colour(COL_BG), gfx_colour(colour), 0.45);       /* the halo around it */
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

static void draw_scope(Desk *d, View *v) {
  char info[64];
  snprintf(info, sizeof info, "%.0f ms  peak %.2f", SHOWN * 1000.0 / FEZ_SAMPLE_RATE, d->peak);
  if ((int)strlen(info) > v->cols - 8) snprintf(info, sizeof info, "peak %.2f", d->peak);   /* narrow: the time across never changes, so it goes first */
  view_text(v, 0, 0, "SCOPE", COL_AMB);
  view_text_right(v, 8, v->cols - 8, 0, info, COL_DIM);
  if (!d->scope || !d->scope_head) return;

  int px = v->x, py = v->y + v->rh, pw = v->w, ph = v->h - v->rh;
  if (pw < 8 || ph < 16) return;

  /* 1. the newest SHOWN samples are always drawable; look earlier in the LEFT channel for a rising crossing to start from.
     Both lanes start at the same sample, so any time difference between the ears shows as a shift between the two traces. */
  unsigned head = *d->scope_head, mask = SCOPE_RING - 1;
  unsigned newest_start = head - SHOWN, start = newest_start;
  for (unsigned back = SHOWN; back < SEARCH; back++) {
    unsigned i = head - back;
    if (d->scope[2 * ((i - 1) & mask)] < 0.0f && d->scope[2 * (i & mask)] >= 0.0f) { start = i; break; }
  }
  /* 2. two lanes, left above right, with a small gap */
  int gap = 3, lane = (ph - gap) / 2;
  draw_lane(d, px, py, pw, lane, 0, start, COL_GRN);
  draw_lane(d, px, py + lane + gap, pw, lane, 1, start, COL_CYN);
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
  return !e->wo && (!e->ro || e->addr == REG_LEVEL || (e->addr >= REG_MP0 && e->addr <= REG_MP15));
}

void changes_watch(Desk *d) {
  int changed[MAX_LIST], n = 0;
  for (int i = 0; i < d->nregs; i++) {
    int v = regview_read(d->synth, d->regs[i].addr);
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
  view_text(v, 0, 0, "WRITE LOG", COL_AMB);

  /* 2. down the first column, then the next, as many as fit; older ones fade, and the oldest fall off the end */
  int rows = v->rows - 1, cols = v->cols / COL_W;
  if (rows < 1) return;
  if (cols < 1) cols = 1;
  for (int k = 0; k < n && k < rows * cols; k++) {
    int i = list[k], col = (k / rows) * COL_W, row = 1 + k % rows;
    double age = d->now_ms + 1 - d->chg.at[i];
    int ink = age < FRESH_MS ? COL_MAG : age < DIM_MS ? COL_FG : COL_DIM;
    char buf[24];
    ctrl_value_text(d, buf, sizeof buf, d->regs[i].addr, d->chg.last[i]);
    view_text(v, col, row, d->regs[i].name, ink);
    if (fez_is_trigger_set(d->regs[i].addr) && !d->ctl_raw) view_blocks(v, col + 9, 7, row, d->chg.last[i], ink);   /* a set of blocks: dots */
    else view_text_right(v, col + 9, 7, row, buf, ink);
  }
}

/* Split in two along the longer side: side by side in a wide tile, the scope above the log in a tall one (the tablet on its
   side), so the waves always get the tile's full height or a good share of a tall one. Each half is a View of its own, so both
   draw as if they had the tile, with a rule between. The split is on a cell boundary, so the second half's text lines up. */
void tab_scope_draw(Desk *d, View *v) {
  View a = *v, b = *v;
  if (v->h > v->w) {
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
  draw_scope(d, &a);
  draw_changes(d, &b);
}

void tab_scope_key(Desk *d, int key, int mods) { (void)d; (void)key; (void)mods; }
void tab_scope_text(Desk *d, int ch) { (void)d; (void)ch; }
