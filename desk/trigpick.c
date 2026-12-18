/* The trigger pop-up: a small box over the screen for choosing which blocks a trigger source triggers. Every UI uses it:
   the desktop's keys, the handheld's buttons through pad.c, and the tablet, which draws the same cells as a row of boxes
   on its deck instead (touch.c asks trigpick_cells, trigpick_cell_name, trigpick_cell_on and trigpick_toggle).

   Each trigger source (a pulser, the automaton, the Lorenz attractor, the keyboard, a pad) keeps the set of blocks it
   triggers in one register, bit n for block n (TRIG_SOURCE_TABLE in core/tables.c lists them). The pop-up edits those
   bits from either end:

     SOURCE mode   one source, sixteen cells, one per block. A lit cell is a block in its set.
                   Opened from the DEVICES pages (CA, LORENZ, KEYS) and the pads (PLAY, KEYS, STICKS).
     BLOCK mode    one block, a cell per source. A lit cell is a source whose set holds the block.
                   Opened from the editor (Ctrl+B, or "Triggered by..." in the handheld's menu, or the tablet's button).

   Keys while it is open: the arrows move, Space or Enter toggles the cell, Esc closes (the handheld: A or X toggles,
   B closes). The box is drawn last, over the screen (not on the tablet: its deck shows the cells, and a finger on the
   screen closes the pop-up, see desk_tap).

   Key and tap handlers run with the audio locked (main.c), so a toggle is a plain register write. */
#include "desk.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define BLOCK_COLS 4             /* SOURCE mode: four rows of four blocks */
#define CELL_CHARS 6             /* a cell is six characters wide ("PAD0" with air) */
#define LIGHT_TICKS 40           /* a block that has just run glows magenta for 40 ticks of 5 ms: 200 ms */

/* ---------------------------------------------------------------- the cells */

/* How many cells there are, and where cell i sits in the grid (row, column). */
static int cell_count(const Desk *d) { return d->tp.mode == TP_SOURCE ? NUM_BLOCKS : d->tp.mode == TP_BLOCK ? TRIG_SOURCE_COUNT : 0; }
int trigpick_cells(const Desk *d) { return cell_count(d); }

static void cell_place(const Desk *d, int i, int *row, int *col) {
  if (d->tp.mode == TP_SOURCE) { *row = i / BLOCK_COLS; *col = i % BLOCK_COLS; return; }
  *row = TRIG_SOURCE_TABLE[i].row;
  *col = 0;                                                   /* the column: how many sources before it share its row */
  for (int k = 0; k < i; k++) if (TRIG_SOURCE_TABLE[k].row == *row) (*col)++;
}

static int grid_rows(const Desk *d) {
  int rows = 0, r, c;
  for (int i = 0; i < cell_count(d); i++) { cell_place(d, i, &r, &c); if (r + 1 > rows) rows = r + 1; }
  return rows;
}

/* Is cell i lit: in SOURCE mode, is block i in the set; in BLOCK mode, does source i's set hold the block? */
static int cell_on(const Desk *d, int i) {
  const int16_t *mem = d->synth->mem;
  if (d->tp.mode == TP_SOURCE) return (mem[d->tp.target] >> i) & 1;
  return (mem[TRIG_SOURCE_TABLE[i].addr] >> d->tp.target) & 1;
}

int trigpick_cell_on(const Desk *d, int i) { return i >= 0 && i < cell_count(d) && cell_on(d, i); }

/* Cell i's name: in SOURCE mode the block, by the editor's names (B0 to BF); in BLOCK mode the source (P0, CA, PAD3 ...). */
const char *trigpick_cell_name(const Desk *d, int i) {
  static char lab[16][4];
  if (i < 0 || i >= cell_count(d)) return "";
  if (d->tp.mode == TP_BLOCK) return TRIG_SOURCE_TABLE[i].name;
  snprintf(lab[i], sizeof lab[i], "B%X", i);
  return lab[i];
}

/* Flip one bit of one source's set. A set uses all 16 bits, so block 15 is the sign bit: fez_i16 keeps it. */
static void flip(Desk *d, int addr, int block) {
  d->synth->mem[addr] = (int16_t)fez_i16(d->synth->mem[addr] ^ (1 << block));
}

static void toggle(Desk *d, int i) {
  if (d->tp.mode == TP_SOURCE) flip(d, d->tp.target, i);
  else flip(d, TRIG_SOURCE_TABLE[i].addr, d->tp.target);
}

/* Flip block `block` in source `source`'s set, as a cell of the BLOCK pop-up does. */
void trigpick_toggle_block(Desk *d, int source, int block) {
  if (source >= 0 && source < TRIG_SOURCE_COUNT && block >= 0 && block < NUM_BLOCKS) flip(d, TRIG_SOURCE_TABLE[source].addr, block);
}

/* Select cell i and toggle it: what a finger on the tablet's box does. */
void trigpick_toggle(Desk *d, int i) {
  if (i < 0 || i >= cell_count(d)) return;
  d->tp.sel = i;
  toggle(d, i);
}

/* ---------------------------------------------------------------- opening and closing */

void trigpick_open_source(Desk *d, int addr) {
  if (!fez_is_trigger_set(addr)) return;
  d->tp.mode = TP_SOURCE; d->tp.target = addr; d->tp.sel = 0;
}

void trigpick_open_block(Desk *d, int block) {
  if (block < 0 || block >= NUM_BLOCKS) return;
  d->tp.mode = TP_BLOCK; d->tp.target = block; d->tp.sel = 0;
}

void trigpick_close(Desk *d) { d->tp.mode = TP_CLOSED; }

/* ---------------------------------------------------------------- keys */

/* Up/Down: to the row above or below, in the same column or the last one that row has. */
static void move_row(Desk *d, int dir) {
  int r, c, rows = grid_rows(d);
  cell_place(d, d->tp.sel, &r, &c);
  int to = (r + dir + rows) % rows, best = -1, rr, cc;
  for (int i = 0; i < cell_count(d); i++) {
    cell_place(d, i, &rr, &cc);
    if (rr == to && cc <= c) best = i;                         /* cells come in row order, so the last match is the closest column */
  }
  if (best >= 0) d->tp.sel = best;
}

void trigpick_key(Desk *d, int key, int mods) {
  (void)mods;
  int n = cell_count(d);
  switch (key) {
    case KEY_LEFT:  d->tp.sel = (d->tp.sel + n - 1) % n; break;
    case KEY_RIGHT: case KEY_TAB: d->tp.sel = (d->tp.sel + 1) % n; break;
    case KEY_UP:    move_row(d, -1); break;
    case KEY_DOWN:  move_row(d, 1); break;
    case KEY_ENTER: toggle(d, d->tp.sel); break;
    case KEY_ESC:   trigpick_close(d); break;
    default: break;                                            /* every other key is swallowed while the box is open */
  }
}

void trigpick_text(Desk *d, int ch) {
  if (ch == ' ') toggle(d, d->tp.sel);
}

const char *trigpick_hint(const Desk *d) {
  if (d->tablet && !d->typing) return "Tap a box to tick it; tap the screen when done";   /* the boxes are on its deck */
  return desk_buttons(d) ? "A toggle  B done" : "Space toggle";
}

/* ---------------------------------------------------------------- drawing */

/* The box's size and place, worked out the same way for drawing and for a finger: centred on the screen, a title row,
   a line saying what the selected cell means, a blank row, the grid, a blank row. */
typedef struct { int x, y, w, h, cw, rh, gx, gy; } Box;

static Box box_of(const Desk *d) {
  Box b;
  int s = d->scale;
  b.cw = GFX_CELL_W * s; b.rh = GFX_CELL_H * s + 4 * s;        /* a cell row: a text row plus air */
  int gcols = d->tp.mode == TP_SOURCE ? BLOCK_COLS : 4;
  b.w = (gcols * CELL_CHARS + 4) * b.cw;
  if (b.w < 32 * b.cw) b.w = 32 * b.cw;                         /* room for the title and the line under it (28 characters at most) */
  if (b.w > d->cv.w) b.w = d->cv.w;
  b.h = (grid_rows(d) + 4) * b.rh;
  b.x = (d->cv.w - b.w) / 2; b.y = (d->cv.h - b.h) / 2;
  if (b.y < 0) b.y = 0;
  b.gx = b.x + (b.w - gcols * CELL_CHARS * b.cw) / 2; b.gy = b.y + 3 * b.rh;
  return b;
}

/* How lit cell i is with movement, 0..1: in SOURCE mode a block that has just run, in BLOCK mode a pulser that has just
   fired. It fades over LIGHT_TICKS. */
static double cell_light(const Desk *d, int i) {
  const FezSynth *s = d->synth;
  unsigned long last = d->tp.mode == TP_SOURCE ? s->block_last_run[i] : i < NUM_PULSERS ? s->pulsers[i].last_fire : 0;
  unsigned long since = s->tick_count - last;
  return last && since < LIGHT_TICKS ? 1.0 - (double)since / LIGHT_TICKS : 0.0;
}

void trigpick_draw(Desk *d) {
  if (d->tp.mode == TP_CLOSED || d->tablet) return;            /* (the tablet shows the cells on its deck) */
  Canvas *cv = &d->cv;
  int s = d->scale;
  Box b = box_of(d);
  gfx_unclip(cv);
  UiPage p;
  ui_begin(&p, d, b.x, b.y, b.w, b.h);
  UiRect frame = { b.x, b.y, b.w - s, b.h - s };
  ui_popup_frame(&p, frame);

  /* 1) the title as a heading row, and under it what the selected cell means, dim */
  char title[48], line[64];
  int sel = d->tp.sel;
  if (d->tp.mode == TP_SOURCE) {
    const char *name = "?", *what = "";
    for (int i = 0; i < TRIG_SOURCE_COUNT; i++) if (TRIG_SOURCE_TABLE[i].addr == d->tp.target) { name = TRIG_SOURCE_TABLE[i].name; what = TRIG_SOURCE_TABLE[i].what; }
    snprintf(title, sizeof title, "%s BLOCK TRIGGERS", name);
    snprintf(line, sizeof line, "when %s", what);
  } else {
    snprintf(title, sizeof title, "B%X TRIGGER SOURCES", d->tp.target);
    snprintf(line, sizeof line, "%s: when %s", TRIG_SOURCE_TABLE[sel].name, TRIG_SOURCE_TABLE[sel].what);
  }
  UiPage hp = p;                                               /* the heading, with its dotted rule, inside the box's margins */
  hp.x = b.x + 2 * b.cw; hp.w = b.w - 4 * b.cw; hp.y = b.y; hp.pitch = b.rh;
  ui_group(&hp, title, NULL);
  line[(b.w - 4 * b.cw) / b.cw] = '\0';                        /* (cut to fit the box) */
  ui_glyphs(&p, b.x + 2 * b.cw, b.y + b.rh, b.rh, line, UI_T_DIM);

  /* 2) the cells: filled when on, the other way round for a moment after they act, a ring on the selected one */
  for (int i = 0; i < cell_count(d); i++) {
    int r, c;
    cell_place(d, i, &r, &c);
    UiRect cell = { b.gx + c * CELL_CHARS * b.cw, b.gy + r * b.rh, CELL_CHARS * b.cw - 2 * s, b.rh - 2 * s };
    int on = cell_on(d, i) != (cell_light(d, i) > 0.4);
    ui_chip(&p, cell, trigpick_cell_name(d, i), on ? UI_SEL : UI_PLAIN);
    if (i == sel) ui_cursor(&p, cell);
  }
}
