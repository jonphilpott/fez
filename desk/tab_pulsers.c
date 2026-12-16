/* The PULSERS tab: the four clocks, how fast each runs, what each clocks and which blocks each triggers.

   A pulser is a timer and a trigger source. Each time it fires it triggers the blocks in its set (the register PBLKn),
   and it can also step the sequencer (SQPUL), the Turing machine (TMPUL) or start a grain (GRPUL). The page is two
   tables, one row per pulser in each, like MATRIX and SEQ:

     PULSERS                                         2 of 4 running   <- with a blank row under it, where there is room

        RUN  RATE                  BPM  EVERY   SEQ  TM  GRN
     P0 [ON ] ========-----------  290  0.21s  [ON][  ][  ]     <- the name glows magenta as the pulser fires
     P1 [off] ===----------------  120  0.50s  [  ][  ][  ]
     ...
     BLOCKS ------------------------------------------------
     P0 [0][1][2][3][4][5][6][7][8][9][A][B][C][D][E][F]       <- green: in the pulser's set (as the trigger pop-up)
     ...
     Start or stop pulser 0                                     <- what the cell under the cursor does

   Cells are drawn as the trigger pop-up draws them (trigpick.c): green when on, an amber frame under the cursor, and a
   magenta glow for a moment after they act. The rate bar is drawn as SEQ draws its notes.

   A cursor sits on one cell. Up/Down step through the eight rows (the four pulsers in the top table, then the four in
   BLOCKS), returning to the column last used in that table; Left/Right move along the row, Tab/Shift+Tab through every cell.
     Space or Enter   toggle the cell (RUN, SEQ, TM, GRN or a block)
     Enter on the rate bar   adjust it: Left/Right then change the rate by 5 BPM (Shift: 40), so the cursor
                      cannot get stuck on the bar. Enter or Esc stops adjusting, as does Up/Down or Tab.
     digits           type a rate in BPM (10 to 600) from anywhere, Enter to store, Esc to cancel
     + and -          step the rate by 5          F   fire the pulser now

   A finger (the tablet, tab_pulsers_tap): on a cell picks it and toggles it; on the rate bar, a drag sideways sets the
   rate (the bar's width is 10 to 600). */
#include "desk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The cells of a pulser, in cursor order: the top table's five, then its sixteen blocks. */
enum { F_ON, F_RATE, F_SEQ, F_TM, F_GRN, F_BLOCK0, FIELD_COUNT = F_BLOCK0 + NUM_BLOCKS };

#define RATE_MIN 10
#define RATE_MAX 600
#define FIRE_LIGHT_TICKS 40          /* a glow lasts 40 ticks of 5 ms: 200 ms, as in the trigger pop-up */

/* Where the columns start, in text columns. The left ones are fixed; the right ones are counted back from the tile's
   right edge, so the bar takes whatever width is left in between. */
#define C_NAME 0
#define CELL_W 5                     /* a cell in the top table: 5 columns, so three letters have room on each side */
#define C_ON   3                     /* RUN */
#define C_BAR  (C_ON + CELL_W + 1)
#define C_GRID 3                     /* where the block cells start */

/* The inner margin of every cell, in pixels at scale 1, so its text never touches its frame. Across, each cell is a
   column or more wider than its text, so only the height needs keeping to it: a cell is never less than the glyphs'
   8 pixels plus this above and below. */
#define CELL_PAD 2

typedef struct { int bpm, every, seq, tm, grn, bar_cols, block_px; } Columns;

/* The columns for a tile `cols` text columns of `cw` pixels wide. The block cells are measured in pixels, not columns,
   so the sixteen share out the width evenly: a column and a half each leaves room round a digit on the handheld. They
   stop at three columns each, except on the tablet, where they take the whole width for a finger. */
static Columns columns_of(int cols, int cw, int tablet) {
  Columns c;
  int right = cols - 1;                                       /* the last column stays blank, as on the other pages */
  c.grn = right - CELL_W; c.tm = c.grn - CELL_W; c.seq = c.tm - CELL_W;   /* three cells */
  c.every = c.seq - 6;                                        /* "0.21s": 5 wide, then a space */
  c.bpm = c.every - 5;                                        /* "600" or "600_" while typing: 4 wide, then a space */
  c.bar_cols = c.bpm - 1 - C_BAR;                             /* a space before the number */
  c.block_px = (right - C_GRID) * cw / NUM_BLOCKS;
  if (!tablet && c.block_px > 3 * cw) c.block_px = 3 * cw;
  return c;
}

static void set_rate(Desk *d, int row, int rate) { fez_reg_write(d->synth, REG_PRATE0 + row, rate); }   /* the register clamps to RATE_MIN..RATE_MAX */

/* The 4-bit mask of pulsers behind a clock cell, or -1 for a cell that has none. */
static int mask_reg(int field) { return field == F_SEQ ? REG_SQPUL : field == F_TM ? REG_TMPUL : field == F_GRN ? REG_GRPUL : -1; }

/* How brightly pulser p glows, 0..1: 1 as it fires, fading to 0 over FIRE_LIGHT_TICKS. */
static double fire_light(const FezSynth *s, int p) {
  unsigned long since = s->tick_count - s->pulsers[p].last_fire;      /* ticks since it fired (last_fire 0 = never) */
  return s->pulsers[p].last_fire && since < FIRE_LIGHT_TICKS ? 1.0 - (double)since / FIRE_LIGHT_TICKS : 0.0;
}

/* ---------------------------------------------------------------- drawing */

/* What the cell under the cursor does. Kept to 40 characters so it fits one line of the handheld's screen. */
static void cell_help(char *buf, size_t size, int p, int field) {
  if      (field == F_ON)   snprintf(buf, size, "Start or stop pulser %d", p);
  else if (field == F_RATE) snprintf(buf, size, "Pulses per minute, %d to %d", RATE_MIN, RATE_MAX);
  else if (field == F_SEQ)  snprintf(buf, size, "P%d steps the sequencer", p);
  else if (field == F_TM)   snprintf(buf, size, "P%d steps the Turing machine", p);
  else if (field == F_GRN)  snprintf(buf, size, "P%d starts a grain from the buffer", p);
  else                      snprintf(buf, size, "P%d triggers block %X each time it fires", p, field - F_BLOCK0);
}

/* Where text of `len` letters starts so it sits centred in a cell drawn `w` pixels wide at pixel x. Most letters leave
   their last column blank, so count it out (+ s) or the text sits a pixel left of centre. The cells and their column
   heads both use this, so a head is centred over its cell whatever its length. */
static int cell_text_x(int x, int w, int len, int s) {
  return x + (w - len * GFX_CELL_W * s + s) / 2;
}

/* A cell as the trigger pop-up draws one: `w` pixels wide (less a gap of a pixel or so to the next) from pixel `x`, in a
   row `h` pixels tall at pixel `y`. It is the text plus CELL_PAD above and below, a little taller in a tall row, and on
   the tablet as tall as the row allows, for a finger. Green with dark text when on; an amber frame under the cursor (and
   a dark amber fill when off); `glow` (0..1) mixes in magenta, for something that has just acted. */
static void draw_cell(View *v, int x, int y, int h, int w, const char *label, int on, int cursor, double glow) {
  Desk *d = v->d;
  int s = d->scale, least = (8 + 2 * CELL_PAD + 2) * s;      /* the text, its margins and the frame's two lines */
  int ch = h - 4 * s;
  if (ch > (d->tablet ? h : least + 2 * s)) ch = d->tablet ? h : least + 2 * s;
  if (ch < least) ch = least;
  w -= 2 * s;
  int cy = y + (h - ch) / 2;                                  /* centred in the row */
  uint32_t fill = gfx_mix(gfx_colour(on ? COL_GRN : cursor ? COL_AMBD : COL_PNL), gfx_colour(COL_MAG), glow);
  gfx_fill(&d->cv, x, cy, w, ch, fill);
  gfx_frame(&d->cv, x, cy, w, ch, gfx_colour(cursor ? COL_AMB : COL_LINE));
  gfx_text(&d->cv, cell_text_x(x, w, (int)strlen(label), s), cy + (ch - 8 * s) / 2, label, s, gfx_colour(on ? COL_BG : COL_DIM));
}

/* A column head on text row `row`, centred over the cells that start at text column `col` (as draw_cell centres their labels). */
static void cell_head(View *v, int col, int row, const char *label) {
  int s = v->d->scale;
  int x = cell_text_x(v->x + col * v->cw, CELL_W * v->cw - 2 * s, (int)strlen(label), s);   /* draw_cell's width, less its gap */
  gfx_text(&v->d->cv, x, v->y + row * v->rh, label, s, gfx_colour(COL_DIM));
}

/* Text at a text column, centred in a row `h` pixels tall at pixel `y` (right-aligned in `width` columns if right). */
static void row_text(View *v, int col, int width, int y, int h, const char *str, int colour, int right) {
  int len = (int)strlen(str), sc = v->d->scale;
  if (right && len > width) { str += len - width; len = width; }
  int x = v->x + (right ? col + width - len : col) * v->cw;
  gfx_text(&v->d->cv, x, y + (h - 8 * sc) / 2, str, sc, gfx_colour(colour));
}

void tab_pulsers_draw(Desk *d, View *v) {
  FezSynth *s = d->synth;
  int sc = d->scale, rh = v->rh;
  Columns c = columns_of(v->cols, v->cw, d->tablet);
  char buf[48];

  /* 1) The layout, top to bottom: the title and a blank row, the column heads, four pulser rows, the BLOCKS heading,
        four block rows, and the help on the tile's last row. A tile with no room for the title and its blank row (the
        handheld) leaves both out and starts with the heads: the tab bar above already names the page. Each pulser row is
        `th` pixels tall: one text row with a little air, and up to two text rows where the tile has room (as SEQ does),
        so the page fills a tall tile; on the tablet up to four, so each cell is a finger's height. A tile too short for
        all of it shows what fits from the top. */
  int least_th = (8 + 2 * CELL_PAD + 3) * sc;                 /* at least a cell and a pixel between rows (the handheld has just that) */
  int head_row = 2;                                           /* the heads' text row: under the title and a blank row ... */
  int fixed = (head_row + 2) * rh + rh + 2 * sc;              /* title, the gap, heads, BLOCKS heading; the help and its rule */
  if (fixed + 2 * NUM_PULSERS * least_th > v->h) {            /* ... unless they would push the help off (the handheld) */
    head_row = 0; fixed -= 2 * rh;
  }
  int th = (v->h - fixed) / (2 * NUM_PULSERS);
  th = fez_clamp(th, least_th, (d->tablet ? 4 : 2) * rh);
  int table_y = v->y + (head_row + 1) * rh, grid_y = table_y + NUM_PULSERS * th + rh;   /* the first row of each table */
  int bottom = v->y + v->h - rh - 2 * sc;                     /* rows stop above the help */
  int help_shown = grid_y + NUM_PULSERS * th <= bottom;       /* room for the help below the grid */
  if (!help_shown) bottom = v->y + v->h;

  /* for a finger (tab_pulsers_tap): where the two tables were drawn */
  d->list.tab = TAB_PULSERS; d->list.x = v->x; d->list.y = table_y; d->list.rh = th; d->list.cw = v->cw;
  d->list.top = 0; d->list.rows = NUM_PULSERS; d->list.bar_w = c.bar_cols >= 3 ? c.bar_cols * v->cw : 0;
  d->pul.grid_y = grid_y; d->pul.cols = v->cols;

  /* 2) the title and how many run (if there is room), and the column heads (lined up with the cells below, as MATRIX does) */
  if (head_row > 0) {
    view_text(v, 0, 0, "PULSERS", COL_AMB);
    int running = 0;
    for (int p = 0; p < NUM_PULSERS; p++) running += s->pulsers[p].on;
    if (running) snprintf(buf, sizeof buf, "%d of %d running", running, NUM_PULSERS);
    else snprintf(buf, sizeof buf, desk_buttons(d) ? "all off" : "all off (Ctrl+P)");
    view_text_right(v, 8, v->cols - 9, 0, buf, running ? COL_DIM : COL_RED);
  }
  cell_head(v, C_ON, head_row, "RUN");                        /* each head centred over its cell */
  if (c.bar_cols >= 3) view_text(v, C_BAR, head_row, "RATE", COL_DIM);
  view_text_right(v, c.bpm, 3, head_row, "BPM", COL_DIM);
  view_text_right(v, c.every, 5, head_row, "EVERY", COL_DIM);
  cell_head(v, c.seq, head_row, "SEQ");
  cell_head(v, c.tm, head_row, "TM");
  cell_head(v, c.grn, head_row, "GRN");

  /* 3) the top table: one row per pulser */
  for (int p = 0; p < NUM_PULSERS; p++) {
    int y = table_y + p * th, sel = p == d->pul.row;
    if (y + th > bottom) break;
    int cur = sel && d->pul.field < F_BLOCK0 ? d->pul.field : -1;   /* the cell under the cursor in this row, or -1 */
    int on = s->pulsers[p].on, rate = s->mem[REG_PRATE0 + p];
    double glow = fire_light(s, p);
    if (cur >= 0) gfx_fill(&d->cv, v->x, y, (v->cols - 1) * v->cw, th, gfx_colour(COL_PNL));

    /* the name, glowing magenta as the pulser fires */
    snprintf(buf, sizeof buf, "P%d", p);
    gfx_text(&d->cv, v->x + C_NAME * v->cw, y + (th - 8 * sc) / 2, buf, sc, gfx_mix(gfx_colour(sel ? COL_AMB : COL_FG), gfx_colour(COL_MAG), glow));

    draw_cell(v, v->x + C_ON * v->cw, y, th, CELL_W * v->cw, on ? "ON" : "off", on, cur == F_ON, 0);

    /* the rate: a bar across RATE_MIN..RATE_MAX (green while it is being adjusted, amber under the cursor), then the number */
    int adjusting = cur == F_RATE && d->pul.adjusting;
    if (c.bar_cols >= 3) {
      int bx = v->x + C_BAR * v->cw, bw = c.bar_cols * v->cw, bh = rh / 2, by = y + (th - bh) / 2;
      double frac = (double)(rate - RATE_MIN) / (RATE_MAX - RATE_MIN);
      frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
      gfx_fill(&d->cv, bx, by, bw, bh, gfx_colour(COL_SEL));
      gfx_fill(&d->cv, bx, by, (int)(frac * bw + 0.5), bh, gfx_colour(adjusting ? COL_GRN : cur == F_RATE ? COL_AMB : on ? COL_CYN : COL_DIM));
    }
    int typing = sel && d->pul.in.editing;
    if (cur == F_RATE) gfx_fill(&d->cv, v->x + c.bpm * v->cw, y + (th - rh) / 2, 4 * v->cw, rh, gfx_colour(adjusting ? COL_GRN : COL_AMBD));
    if (typing) snprintf(buf, sizeof buf, "%s_", d->pul.in.buf); else snprintf(buf, sizeof buf, "%d", rate);
    row_text(v, c.bpm, 4, y, th, buf, adjusting ? COL_BG : cur == F_RATE || typing ? COL_AMB : on ? COL_FG : COL_DIM, 1);
    snprintf(buf, sizeof buf, "%.2fs", 60.0 / rate);
    row_text(v, c.every, 5, y, th, buf, on ? COL_FG : COL_DIM, 1);

    /* what it clocks, each cell glowing as the pulser fires if it is on */
    for (int f = F_SEQ; f <= F_GRN; f++) {
      int col = f == F_SEQ ? c.seq : f == F_TM ? c.tm : c.grn, set = (s->mem[mask_reg(f)] >> p) & 1;
      draw_cell(v, v->x + col * v->cw, y, th, CELL_W * v->cw, f == F_SEQ ? "SEQ" : f == F_TM ? "TM" : "GRN", set, cur == f, set ? glow : 0);
    }
  }

  /* 4) BLOCKS: a heading with a rule along to the edge (as CTRL's), then a row of sixteen cells per pulser */
  int head_y = grid_y - rh;
  if (head_y + rh <= bottom) {
    row_text(v, 0, 0, head_y, rh, "BLOCKS", COL_DIM, 0);
    gfx_fill(&d->cv, v->x + 7 * v->cw, head_y + rh / 2, v->w - 7 * v->cw - v->cw, 1, gfx_colour(COL_LINE));
  }
  for (int p = 0; p < NUM_PULSERS; p++) {
    int y = grid_y + p * th, sel = p == d->pul.row;
    if (y + th > bottom) break;
    int cur = sel && d->pul.field >= F_BLOCK0 ? d->pul.field - F_BLOCK0 : -1;
    double glow = fire_light(s, p);
    if (cur >= 0) gfx_fill(&d->cv, v->x, y, (v->cols - 1) * v->cw, th, gfx_colour(COL_PNL));
    snprintf(buf, sizeof buf, "P%d", p);
    gfx_text(&d->cv, v->x + C_NAME * v->cw, y + (th - 8 * sc) / 2, buf, sc, gfx_mix(gfx_colour(sel ? COL_AMB : COL_FG), gfx_colour(COL_MAG), glow));
    for (int b = 0; b < NUM_BLOCKS; b++) {
      int set = (s->mem[REG_PBLK0 + p] >> b) & 1;
      char lab[2] = { "0123456789ABCDEF"[b], '\0' };
      draw_cell(v, v->x + C_GRID * v->cw + b * c.block_px, y, th, c.block_px, lab, set, cur == b, set ? glow : 0);
    }
  }

  /* 5) what the cell under the cursor does, on the last row under a rule (as CTRL's help) */
  if (help_shown) {
    if (d->pul.adjusting) snprintf(buf, sizeof buf, desk_buttons(d) ? "ADJUSTING: Left/Right, A when done" : "ADJUSTING: Left/Right, Enter when done");
    else cell_help(buf, sizeof buf, d->pul.row, d->pul.field);
    view_help_foot(v, buf);
  }
}

/* ---------------------------------------------------------------- keys */

static void toggle_field(Desk *d) {
  FezSynth *s = d->synth;
  int p = d->pul.row, f = d->pul.field;
  if (f == F_ON || f == F_RATE) s->pulsers[p].on = !s->pulsers[p].on;
  else if (mask_reg(f) >= 0) s->mem[mask_reg(f)] ^= (int16_t)(1 << p);
  else s->mem[REG_PBLK0 + p] = (int16_t)fez_i16(s->mem[REG_PBLK0 + p] ^ (1 << (f - F_BLOCK0)));   /* block 15 is the sign bit: fez_i16 keeps it */
}

static void step_rate(Desk *d, int dir, int coarse) {
  int p = d->pul.row;
  set_rate(d, p, d->synth->mem[REG_PRATE0 + p] + dir * (coarse ? 40 : 5));
}

static void stop_entry(Desk *d) { entry_clear(&d->pul.in); d->pul.adjusting = 0; }

/* Tab/Shift+Tab: through every cell of the pulser, both tables. */
static void move_field(Desk *d, int dir) {
  d->pul.field = (d->pul.field + dir + FIELD_COUNT) % FIELD_COUNT;
  stop_entry(d);
}

/* Left/Right: along the row, round to its other end, never into the other table. */
static void move_along(Desk *d, int dir) {
  int first = d->pul.field >= F_BLOCK0 ? F_BLOCK0 : 0, n = d->pul.field >= F_BLOCK0 ? NUM_BLOCKS : F_BLOCK0;
  d->pul.field = first + (d->pul.field - first + dir + n) % n;
  stop_entry(d);
}

/* Up/Down. Count the screen's rows as one list: the four pulsers in the top table, then the four in BLOCKS. Each table
   keeps its own column (keep[0] the top table's, keep[1] the blocks'), so going down and up again comes back to it. */
static void move_row(Desk *d, int dir) {
  int kind = d->pul.field >= F_BLOCK0;                                        /* 0 the top table, 1 the blocks */
  int line = (kind * NUM_PULSERS + d->pul.row + dir + 2 * NUM_PULSERS) % (2 * NUM_PULSERS);
  d->pul.keep[kind] = d->pul.field;                                           /* remember the column we are leaving */
  d->pul.row = line % NUM_PULSERS;
  d->pul.field = line >= NUM_PULSERS ? (d->pul.keep[1] < F_BLOCK0 ? F_BLOCK0 : d->pul.keep[1])   /* keep[1] starts at 0 */
                                     : (d->pul.keep[0] < F_BLOCK0 ? d->pul.keep[0] : F_ON);
  stop_entry(d);
}

void tab_pulsers_key(Desk *d, int key, int mods) {
  int p = d->pul.row;
  switch (key) {
    case KEY_UP:    move_row(d, -1); break;
    case KEY_DOWN:  move_row(d, 1); break;
    case KEY_LEFT: case KEY_RIGHT: {
      int dir = key == KEY_RIGHT ? 1 : -1;
      if (d->pul.adjusting) step_rate(d, dir, mods & MOD_SHIFT);       /* only while the rate is being adjusted */
      else move_along(d, dir);
      break;
    }
    case KEY_TAB: move_field(d, mods & MOD_SHIFT ? -1 : 1); break;
    case KEY_ENTER:
      if (d->pul.in.editing) { set_rate(d, p, atoi(d->pul.in.buf)); stop_entry(d); }                 /* store a typed rate */
      else if (d->pul.field == F_RATE) {                                                     /* start or stop adjusting the rate */
        d->pul.adjusting = !d->pul.adjusting;
        desk_say(d, d->pul.adjusting ? (desk_buttons(d) ? "ADJUSTING: Left/Right, A when done" : "ADJUSTING: Left/Right change, Enter when done") : "RATE SET");
      } else toggle_field(d);
      break;
    case KEY_ESC: stop_entry(d); break;
    case KEY_BACKSPACE:
      entry_backspace(&d->pul.in);
      break;
    default: break;
  }
}

void tab_pulsers_text(Desk *d, int ch) {
  int p = d->pul.row;
  if (ch >= '0' && ch <= '9') {                               /* typing a number goes to the rate, wherever the cursor is */
    entry_add(&d->pul.in, ch, 3); d->pul.adjusting = 0; d->pul.field = F_RATE;   /* 3 characters: rates run 10..600 */
  } else if (ch == ' ') {
    if (d->pul.in.editing) return;                               /* the space key does not end an entry; Enter does */
    toggle_field(d);
  } else if (ch == '+' || ch == '=') step_rate(d, 1, 0);
  else if (ch == '-' || ch == '_') step_rate(d, -1, 0);
  else if (ch == 'f' || ch == 'F') fez_pulse(d->synth, p);
}

/* ---------------------------------------------------------------- a finger */

/* Which cell of the top table text column `col` is in, or -1 for none (the name, or a gap). */
static int table_field(const Columns *c, int col) {
  if (col >= C_ON && col < C_ON + CELL_W) return F_ON;
  if ((col >= C_BAR && col < C_BAR + c->bar_cols) || (col >= c->bpm && col < c->every + 5)) return F_RATE;
  if (col >= c->seq && col < c->seq + CELL_W) return F_SEQ;
  if (col >= c->tm && col < c->tm + CELL_W) return F_TM;
  if (col >= c->grn && col < c->grn + CELL_W) return F_GRN;
  return -1;
}

void tab_pulsers_tap(Desk *d, int x, int y) {
  if (d->list.tab != TAB_PULSERS || x < d->list.x || !d->list.cw || !d->list.rh) return;
  Columns c = columns_of(d->pul.cols, d->list.cw, d->tablet);
  int col = (x - d->list.x) / d->list.cw, field;
  stop_entry(d);
  /* 1) which pulser, and which table */
  if (y >= d->list.y && y < d->list.y + NUM_PULSERS * d->list.rh) {
    d->pul.row = (y - d->list.y) / d->list.rh;
    field = table_field(&c, col);
  } else if (y >= d->pul.grid_y && y < d->pul.grid_y + NUM_PULSERS * d->list.rh) {
    d->pul.row = (y - d->pul.grid_y) / d->list.rh;
    int gx = x - d->list.x - C_GRID * d->list.cw, b = gx >= 0 ? gx / c.block_px : NUM_BLOCKS;
    field = b < NUM_BLOCKS ? F_BLOCK0 + b : -1;
  } else return;
  if (field < 0) return;                                      /* the name or a gap: the pulser is picked, nothing changes */
  /* 2) the cell: the bar starts a drag of the rate (desk_drag); the rate's number just picks it; the rest toggle */
  d->pul.field = field;
  if (field != F_RATE) { toggle_field(d); return; }
  if (d->list.bar_w && col >= C_BAR && col < C_BAR + c.bar_cols) {
    int p = d->pul.row;
    d->drag.tab = TAB_PULSERS; d->drag.addr = REG_PRATE0 + p; d->drag.route = -1; d->drag.from = d->synth->mem[REG_PRATE0 + p];
    d->drag.w = d->list.bar_w; d->drag.span = RATE_MAX - RATE_MIN; d->drag.lo = RATE_MIN; d->drag.hi = RATE_MAX; d->drag.snap = 1;
  }
}
