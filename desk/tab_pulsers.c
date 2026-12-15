/* The PULSERS tab: the four clocks, which blocks each one triggers, and how fast.

   A pulser is a timer and a trigger source. Each time it fires it triggers the blocks in its set (the register PBLKn),
   and it can also clock the sequencer (SEQ) or start a grain (GRN). Each pulser is a card of three rows:

     P0 [ON ] [=====-----] 120 BPM  [SEQ] [GRN]   <- controls (the dot lights when it fires)
     blocks 0 1 2 3 4 5 6 7 8 9 A B C D E F       <- the blocks it triggers (lit = in its set)
     running  every 0.50 s                         <- a summary

   A cursor sits on one cell. Up/Down step through the rows as drawn (controls, blocks, next pulser's controls, ...),
   returning to the cell last used in that kind of row; Left/Right and Tab/Shift+Tab move between cells.
     Space or Enter   toggle the cell (on/off, SEQ, GRN, or a block)
     Enter on the rate slider   adjust it: Left/Right then change the rate by 5 BPM (Shift: 40), so the cursor
                      cannot get stuck on the slider. Enter or Esc stops adjusting, as does Up/Down or Tab.
     digits           type a rate in BPM (10 to 600) from anywhere, Enter to store, Esc to cancel
     + and -          step the rate by 5          F   fire the pulser now */
#include "desk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { F_ON, F_RATE, F_SEQ, F_GRN, F_BLOCK0, FIELD_COUNT = F_BLOCK0 + NUM_BLOCKS };

#define RATE_MIN 10
#define RATE_MAX 600
#define FIRE_LIGHT_TICKS 40          /* the firing light stays lit for 40 ticks of 5 ms: 200 ms */


static void set_rate(Desk *d, int row, int rate) { fez_reg_write(d->synth, REG_PRATE0 + row, rate); }   /* the register clamps to RATE_MIN..RATE_MAX */

/* ---------------------------------------------------------------- drawing */

/* What the cell under the cursor does. Kept to 40 characters so it fits one line of the handheld's screen. */
static void cell_help(char *buf, size_t size, int p, int field) {
  if      (field == F_ON)   snprintf(buf, size, "Start or stop pulser %d", p);
  else if (field == F_RATE) snprintf(buf, size, "Pulses per minute, %d to %d", RATE_MIN, RATE_MAX);
  else if (field == F_SEQ)  snprintf(buf, size, "P%d steps the sequencer", p);
  else if (field == F_GRN)  snprintf(buf, size, "P%d starts a grain from the buffer", p);
  else                      snprintf(buf, size, "P%d triggers block %X each time it fires", p, field - F_BLOCK0);
}

/* One row of the tab as a View of its own, `h` pixels tall at pixel `y`, so a row can be taller than a text row. */
static View row_at(const View *v, int y, int h) { View r = *v; r.y = y; r.rh = h; r.rows = 1; return r; }

void tab_pulsers_draw(Desk *d, View *v) {
  FezSynth *s = d->synth;
  int sc = d->scale;
  /* 1) The layout. A card is a row of controls, a row of block cells and a summary line. When all four cards fit with
        taller rows for the two rows of boxes (the handheld's screen has just the room), the boxes get air around their
        text; otherwise the cards are three plain text rows and as many as fit are shown. */
  int th, card, visible;                                      /* th: height of a row of boxes; card: one card's height */
  if (v->h - v->rh >= NUM_PULSERS * (3 * v->rh + 11 * sc)) {  /* two rows of rh + 5 pixels, the summary, 1 pixel apart */
    th = v->rh + 5 * sc; visible = NUM_PULSERS;
    card = (v->h - v->rh) / NUM_PULSERS;                      /* share out a small tile ... */
    if (card > 2 * th + v->rh + 7 * sc) card = 2 * th + v->rh + 7 * sc;   /* ... but never more than 7 pixels between cards */
  } else {
    th = v->rh; card = 3 * v->rh; visible = fez_clamp((v->rows - 2) / 3, 0, NUM_PULSERS);
  }
  if (visible < 1) return;
  /* the cell's help goes on the bottom row; a tile with no room under the cards puts it in the selected card's summary */
  int help_below = (v->rows - 1) * v->rh >= v->rh + visible * card;
  char help[64];
  cell_help(help, sizeof help, d->pul.row, d->pul.field);
  if (help_below) view_text(v, 0, v->rows - 1, help, COL_HELP);
  int first = fez_clamp(d->pul.row - visible / 2, 0, NUM_PULSERS - visible);

  view_text(v, 0, 0, "PULSERS", COL_AMB);
  int running = desk_pulsers_running(d);
  view_text_right(v, 10, v->cols - 10, 0, desk_buttons(d) ? (running ? "on" : "all OFF") : running ? "on (Ctrl+P)" : "all OFF (Ctrl+P)", running ? COL_DIM : COL_RED);

  for (int k = 0; k < visible; k++) {
    int p = first + k, sel = p == d->pul.row;
    int y0 = v->y + v->rh + k * card, y1 = y0 + th, y2 = y1 + th;            /* the tops of the card's three rows */
    View boxes0 = row_at(v, y0, th), boxes1 = row_at(v, y1, th);           /* rows of boxes, for view_cell */
    View text0 = row_at(v, y0 + (th - v->rh) / 2, v->rh), text1 = row_at(v, y1 + (th - v->rh) / 2, v->rh), text2 = row_at(v, y2, v->rh);   /* plain text, centred in its row */
    char buf[48];
    int on = s->pulsers[p].on, rate = s->mem[REG_PRATE0 + p];
    int cur_field = sel ? d->pul.field : -1;

    if (sel) gfx_fill(&d->cv, v->x, y0, (v->cols - 1) * v->cw, 2 * th + v->rh, gfx_colour(COL_PNL));

    /* 2) controls row: name and firing light, ON, rate, period, SEQ, GRN */
    snprintf(buf, sizeof buf, "P%d", p);
    view_text(&text0, 0, 0, buf, sel ? COL_AMB : COL_FG);
    unsigned long since = s->tick_count - s->pulsers[p].last_fire;      /* ticks since it fired (last_fire 0 = never) */
    double light = s->pulsers[p].last_fire && since < FIRE_LIGHT_TICKS ? 1.0 - (double)since / FIRE_LIGHT_TICKS : 0.0;
    gfx_fill(&d->cv, v->x + 3 * v->cw, y0 + (th - 4 * sc) / 2, 4 * sc, 4 * sc, gfx_mix(gfx_colour(COL_SEL), gfx_colour(COL_MAG), light));

    view_cell(&boxes0, 5, 0, 4, on ? "ON" : "off", on ? COL_GRN : COL_DIM, cur_field == F_ON ? COL_AMBD : COL_PNL, cur_field == F_ON);
    /* the rate: a slider across RATE_MIN..RATE_MAX, then the number (or the number being typed) */
    int adjusting = sel && d->pul.adjusting && cur_field == F_RATE;
    view_cell(&boxes0, 10, 0, 18, "", COL_FG, cur_field == F_RATE ? COL_AMBD : COL_PNL, cur_field == F_RATE);
    if (adjusting)                                                   /* a brighter fill: the slider is live */
      gfx_fill(&d->cv, v->x + 10 * v->cw + 1, y0 + sc + 1, 18 * v->cw - 2 * sc - 2, th - 2 * sc - 2, gfx_mix(gfx_colour(COL_AMBD), gfx_colour(COL_AMB), 0.45));
    {
      int bx = v->x + 10 * v->cw + 4 * sc, bw = 9 * v->cw, by = y0 + th / 2 - sc;
      double frac = (double)(rate - RATE_MIN) / (RATE_MAX - RATE_MIN);
      frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
      gfx_fill(&d->cv, bx, by, bw, 2 * sc, gfx_colour(COL_SEL));                              /* the track */
      gfx_fill(&d->cv, bx, by, (int)(frac * bw), 2 * sc, gfx_colour(adjusting ? COL_GRN : on ? COL_AMB : COL_DIM)); /* filled up to the value */
      gfx_fill(&d->cv, bx + (int)(frac * (bw - 3 * sc)), by - 3 * sc, 3 * sc, 8 * sc, gfx_colour(cur_field == F_RATE ? COL_AMB : COL_FG));   /* the handle */
    }
    if (sel && d->pul.in.editing) snprintf(buf, sizeof buf, "%s_", d->pul.in.buf); else snprintf(buf, sizeof buf, "%d BPM", rate);
    view_text_right(&text0, 20, 7, 0, buf, sel && d->pul.in.editing ? COL_AMB : COL_FG);
    int sq = (s->mem[REG_SQPUL] >> p) & 1, gr = (s->mem[REG_GRPUL] >> p) & 1;
    view_cell(&boxes0, 29, 0, 4, "SEQ", sq ? COL_GRN : COL_DIM, cur_field == F_SEQ ? COL_AMBD : COL_PNL, cur_field == F_SEQ);
    view_cell(&boxes0, 34, 0, 4, "GRN", gr ? COL_GRN : COL_DIM, cur_field == F_GRN ? COL_AMBD : COL_PNL, cur_field == F_GRN);

    /* 3) blocks row: lit cells are the blocks this pulser triggers */
    view_text(&text1, 0, 0, "blocks", COL_DIM);
    for (int b = 0; b < NUM_BLOCKS; b++) {
      int runs = (s->mem[REG_PBLK0 + p] >> b) & 1, here = cur_field == F_BLOCK0 + b;
      char lab[2] = { "0123456789ABCDEF"[b], '\0' };
      view_cell(&boxes1, 7 + b * 2, 0, 2, lab, runs ? COL_BG : COL_DIM, runs ? COL_MAG : (here ? COL_AMBD : COL_PNL), here);
    }

    /* 4) summary row: running or not, and the rate as a period (what it runs is lit in the cells above) */
    snprintf(buf, sizeof buf, "%s  every %.2f s", on ? "running" : "stopped", 60.0 / s->mem[REG_PRATE0 + p]);
    view_text(&text2, 0, 0, sel && !help_below ? help : buf, sel && !help_below ? COL_HELP : COL_DIM);
    /* a rule between cards, in the space under the summary (or along its bottom edge when there is none) */
    int gap = card - 2 * th - v->rh;
    if (k < visible - 1 || !gap) gfx_fill(&d->cv, v->x, gap ? y2 + v->rh + (gap - 1) / 2 : y2 + v->rh - 2, v->w, 1, gfx_colour(COL_LINE));
  }
}

/* ---------------------------------------------------------------- keys */

static void toggle_field(Desk *d) {
  FezSynth *s = d->synth;
  int p = d->pul.row, f = d->pul.field;
  if (f == F_ON || f == F_RATE) s->pulsers[p].on = !s->pulsers[p].on;
  else if (f == F_SEQ) s->mem[REG_SQPUL] ^= (int16_t)(1 << p);
  else if (f == F_GRN) s->mem[REG_GRPUL] ^= (int16_t)(1 << p);
  else s->mem[REG_PBLK0 + p] = (int16_t)fez_i16(s->mem[REG_PBLK0 + p] ^ (1 << (f - F_BLOCK0)));   /* block 15 is the sign bit: fez_i16 keeps it */
}

static void step_rate(Desk *d, int dir, int coarse) {
  int p = d->pul.row;
  set_rate(d, p, d->synth->mem[REG_PRATE0 + p] + dir * (coarse ? 40 : 5));
}

static void stop_entry(Desk *d) { entry_clear(&d->pul.in); d->pul.adjusting = 0; }

static void move_field(Desk *d, int dir) {
  d->pul.field = (d->pul.field + dir + FIELD_COUNT) % FIELD_COUNT;
  stop_entry(d);
}

/* Up/Down. Count the screen's rows as one list, two to a pulser: even rows hold the controls, odd rows the blocks. */
static void move_row(Desk *d, int dir) {
  int kind = d->pul.field >= F_BLOCK0;                                        /* 0 controls, 1 blocks */
  int line = (d->pul.row * 2 + kind + dir + NUM_PULSERS * 2) % (NUM_PULSERS * 2);
  d->pul.keep[kind] = d->pul.field;                                           /* remember the cell we are leaving */
  d->pul.row = line / 2;
  d->pul.field = line % 2 ? (d->pul.keep[1] < F_BLOCK0 ? F_BLOCK0 : d->pul.keep[1]) : d->pul.keep[0];   /* keep[1] starts at 0 */
  stop_entry(d);
}

void tab_pulsers_key(Desk *d, int key, int mods) {
  int p = d->pul.row;
  switch (key) {
    case KEY_UP:    move_row(d, -1); break;
    case KEY_DOWN:  move_row(d, 1); break;
    case KEY_LEFT: case KEY_RIGHT: {
      int dir = key == KEY_RIGHT ? 1 : -1;
      if (d->pul.adjusting) step_rate(d, dir, mods & MOD_SHIFT);       /* only while the slider is being adjusted */
      else move_field(d, dir);
      break;
    }
    case KEY_TAB: move_field(d, mods & MOD_SHIFT ? -1 : 1); break;
    case KEY_ENTER:
      if (d->pul.in.editing) { set_rate(d, p, atoi(d->pul.in.buf)); stop_entry(d); }                 /* store a typed rate */
      else if (d->pul.field == F_RATE) {                                                     /* start or stop adjusting the slider */
        d->pul.adjusting = !d->pul.adjusting;
        desk_say(d, d->pul.adjusting ? (desk_buttons(d) ? "ADJUSTING: Left/Right, A when done" : "ADJUSTING: Left/Right change, Enter when done") : "SLIDER RELEASED");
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
