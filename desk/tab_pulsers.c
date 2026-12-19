/* The PULSERS tab: the four clocks, how fast each runs, what each clocks and which blocks each triggers.

   A pulser is a timer and a trigger source. Each time it fires it triggers the blocks in its set (the register PBLKn),
   and it can also step the sequencer (SQPUL), the Turing machine (TMPUL) or start a grain (GRPUL). The page is three
   groups, drawn with the toolkit (ui.c); a "line" below is one row of it:

     PULSERS                                          lines 0 to 3, one per pulser
       P0: [x] ======----------  120 BPM               a RUN box, then the rate bar
     CLOCKS                                           lines 4 to 6, one per thing that can be clocked
       SEQ: [P0][P1][P2][P3]                           a cell per pulser: filled = that pulser clocks it
     BLOCKS                                           lines 7 to 10, one per pulser
       P0: [0][1][2][3] ... [F]                        filled = the pulser triggers that block

   The cursor is one cell: d->pul.row is its line (0 to 10) and d->pul.field the cell in it (a pulser's line has two,
   RUN and RATE; a clock's four; a block line's sixteen). A small screen has no room for the headings and the gaps
   between groups, then it leaves them out, and if the lines still do not fit the ones above the cursor scroll off.

   Up/Down change line (the cell last used in that kind of line is kept); Left/Right move along it; Tab and Shift+Tab
   go through every cell.
     Space or Enter   toggle the cell (RUN, a clock's pulser, a block)
     Enter on the rate bar   adjust it: Left/Right then change the rate by 5 BPM (Shift: 40), so the cursor
                      cannot get stuck on the bar. Enter or Esc stops adjusting, as does Up/Down or Tab.
     digits           type a rate in BPM (10 to 600) for the cursor's pulser, Enter to store, Esc to cancel
     + and -          step the rate by 5          F   fire the pulser now

   A finger (the tablet, tab_pulsers_tap): on a cell picks it and toggles it; on the rate bar, a drag sideways sets the
   rate (the bar's width is 10 to 600). */
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE_MIN         10
#define RATE_MAX         600
#define FIRE_LIGHT_TICKS 40 /* a glow lasts 40 ticks of 5 ms: 200 ms, as in the trigger pop-up */

/* The three kinds of line, and the cells in a pulser's line. */
enum { K_PULSER, K_CLOCK, K_BLOCK };
enum { C_RUN, C_RATE };
#define FIRST_CLOCK NUM_PULSERS /* the first clock's line: after the four pulsers' */
#define NUM_CLOCKS  3
#define FIRST_BLOCK (NUM_PULSERS + NUM_CLOCKS) /* the first block line */

static const char *const CLOCK_NAMES[NUM_CLOCKS] = {"SEQ", "TM", "GRN"};
static const char *const PULSER_NAMES[NUM_PULSERS] = {"P0", "P1", "P2", "P3"};

static int kind_of(int line) { return line < FIRST_CLOCK ? K_PULSER : line < FIRST_BLOCK ? K_CLOCK : K_BLOCK; }
static int cells_in(int line) {
  int k = kind_of(line);
  return k == K_PULSER ? 2 : k == K_CLOCK ? NUM_PULSERS : NUM_BLOCKS;
}

/* The mask register of clock c (SEQ, TM or GRN): bit p is set when pulser p clocks it. */
static int clock_reg(int c) { return c == 0 ? REG_SQPUL : c == 1 ? REG_TMPUL : REG_GRPUL; }

/* The pulser the cursor is about: its own line, the cell of a clock's line, or the pulser of a block line. */
static int cur_pulser(const Desk *d) {
  int k = kind_of(d->pul.row);
  return k == K_PULSER ? d->pul.row : k == K_CLOCK ? d->pul.field : d->pul.row - FIRST_BLOCK;
}

static void set_rate(Desk *d, int p, int rate) {
  fez_reg_write(d->synth, REG_PRATE0 + p, rate);
} /* the register clamps to RATE_MIN..RATE_MAX */

/* How brightly pulser p glows, 0..1: 1 as it fires, fading to 0 over FIRE_LIGHT_TICKS. */
static double fire_light(const FezSynth *s, int p) {
  unsigned long since = s->tick_count - s->pulsers[p].last_fire; /* ticks since it fired (last_fire 0 = never) */
  return s->pulsers[p].last_fire && since < FIRE_LIGHT_TICKS ? 1.0 - (double)since / FIRE_LIGHT_TICKS : 0.0;
}

/* ---------------------------------------------------------------- drawing */

/* What the cell under the cursor does, for the status line. */
static const char *cell_help(const Desk *d) {
  static char buf[80];
  int p = cur_pulser(d), line = d->pul.row, field = d->pul.field;
  if (d->pul.adjusting)
    return desk_buttons(d) ? "ADJUSTING: Left/Right, A when done" : "ADJUSTING: Left/Right, Enter when done";
  switch (kind_of(line)) {
  case K_PULSER:
    snprintf(buf, sizeof buf, field == C_RUN ? "Start or stop pulser %d" : "Pulses per minute, %d to %d",
             field == C_RUN ? p : RATE_MIN, RATE_MAX);
    break;
  case K_CLOCK: {
    static const char *const DOES[NUM_CLOCKS] = {"steps the sequencer", "steps the Turing machine",
                                                 "starts a grain from the buffer"};
    snprintf(buf, sizeof buf, "P%d %s", p, DOES[line - FIRST_CLOCK]);
    break;
  }
  default: snprintf(buf, sizeof buf, "P%d triggers block %X each time it fires", p, field); break;
  }
  return buf;
}

/* A line's start: the group it begins, or NULL. */
static const char *group_at(int line, char *note, size_t cap, const Desk *d) {
  note[0] = '\0';
  if (line == 0) {
    int running = 0;
    for (int p = 0; p < NUM_PULSERS; p++) running += d->synth->pulsers[p].on;
    if (running) snprintf(note, cap, "%d of %d running", running, NUM_PULSERS);
    else snprintf(note, cap, "all off");
    return "PULSERS";
  }
  if (line == FIRST_CLOCK) return "CLOCKS";
  if (line == FIRST_BLOCK) return "BLOCKS";
  return NULL;
}

/* Draw one line and remember where its cells landed (Desk.pul.line). */
static void draw_line(Desk *d, UiPage *p, int line, int heads) {
  FezSynth *s = d->synth;
  int sel = d->pul.row == line, k = kind_of(line), field = d->pul.field;
  char label[16], value[24];
  d->pul.line[line].n = cells_in(line);
  if (k == K_PULSER) {
    int pl = line, on = s->pulsers[pl].on, rate = s->mem[REG_PRATE0 + pl];
    snprintf(label, sizeof label, "P%d", pl);
    if (sel && d->pul.in.editing) snprintf(value, sizeof value, "%.10s_", d->pul.in.buf);
    else if (sel && d->pul.adjusting) snprintf(value, sizeof value, "<%d>", rate);
    else snprintf(value, sizeof value, "%d BPM", rate);
    UiRect r = ui_row(p, label, value,
                      (sel ? UI_SEL : UI_PLAIN) |
                          (fire_light(s, pl) > 0.5 ? UI_FLASH : 0)); /* the label flashes as the pulser fires */
    UiRect box = ui_checkbox(p, r.x, r, on);
    UiRect bar = {box.x + box.w + p->cw, r.y, r.x + r.w - (box.x + box.w + p->cw), r.h};
    ui_bar(p, bar, (double)(rate - RATE_MIN) / (RATE_MAX - RATE_MIN), UI_NO_NOW, 0);
    if (sel) ui_cursor(p, field == C_RUN ? box : bar);
    d->pul.line[line].cell[C_RUN] = (Hit){box.x, box.y, box.w, box.h};
    d->pul.line[line].cell[C_RATE] = (Hit){bar.x, bar.y, bar.w, bar.h};
    d->pul.line[line].y = r.y;
    d->pul.line[line].h = r.h;
    return;
  }
  /* a clock's four cells, or a pulser's sixteen: the row's control and value columns together are the strip of cells */
  int n = cells_in(line), pl = k == K_BLOCK ? line - FIRST_BLOCK : 0;
  const char *const *labels = k == K_CLOCK ? PULSER_NAMES : NULL;
  if (k == K_CLOCK) snprintf(label, sizeof label, "%s", CLOCK_NAMES[line - FIRST_CLOCK]);
  else snprintf(label, sizeof label, heads ? "P%d" : "P%d BLK", pl);
  UiRect r = ui_row(p, label, NULL, (sel ? UI_SEL : UI_PLAIN) | (k == K_BLOCK && fire_light(s, pl) > 0.5 ? UI_FLASH : 0));
  r.w = p->x + p->w - r.x;
  unsigned on =
      k == K_CLOCK ? (unsigned)s->mem[clock_reg(line - FIRST_CLOCK)] & 0xf : (unsigned)s->mem[REG_PBLK0 + pl] & 0xffff;
  ui_blocks(p, r, n, labels, on, sel ? field : -1);
  if (k == K_BLOCK && fire_light(s, pl) > 0.5)
    ui_block_marks(p, r, n, on, 0, on); /* a dot on each block the pulser has just run */
  for (int i = 0; i < n; i++) {
    UiRect c = ui_block_cell(p, r, n, labels, i);
    d->pul.line[line].cell[i] = (Hit){c.x, c.y, c.w, c.h};
  }
  d->pul.line[line].y = r.y;
  d->pul.line[line].h = r.h;
}

void tab_pulsers_draw(Desk *d, View *v) {
  UiPage p;
  ui_begin_view(&p, v);
  memset(d->pul.line, 0, sizeof d->pul.line);
  char note[24];
  /* 1) what fits. With everything: three headings, two gaps and the eleven lines. A short screen drops the gaps, then the
        headings (a block line's label then says BLK, so it is not mistaken for a pulser's). */
  int space = p.bottom - p.y, lines_h = PUL_LINES * p.pitch;
  int heads = lines_h + 3 * p.pitch <= space, gaps = lines_h + 3 * p.pitch + 2 * p.ch <= space;
  {
    static const char *const L[] = {"P0 BLK", "SEQ", "TM", "GRN"}, *const L2[] = {"P0", "SEQ", "TM", "GRN"};
    if (heads) ui_fit_labels(&p, L2, 4);
    else ui_fit_labels(&p, L, 4);
  } /* short labels: no wide empty margin at the left */
  /* 2) the first line shown: all of them if they fit, else the first from which the cursor's line still fits */
  int first = 0;
  for (; first < d->pul.row; first++) {
    int need = 0;
    for (int l = first; l <= d->pul.row; l++) {
      need += p.pitch;
      if (heads && group_at(l, note, sizeof note, d)) need += p.pitch + (gaps && l > first ? p.ch : 0);
    }
    if (need <= space) break;
  }
  /* 3) the lines, each group under its heading */
  for (int l = first; l < PUL_LINES; l++) {
    const char *g = group_at(l, note, sizeof note, d);
    int need = p.pitch + (heads && g ? p.pitch + (gaps && l > first ? p.ch : 0) : 0);
    if (p.y + need > p.bottom) break;
    if (heads && g) {
      if (gaps && l > first) ui_gap(&p);
      ui_group(&p, g, note[0] ? note : NULL);
    }
    draw_line(d, &p, l, heads);
  }
  d->pul.nline = PUL_LINES;
  desk_page_help(v, cell_help(d));
}

/* ---------------------------------------------------------------- keys */

static void toggle_field(Desk *d) {
  FezSynth *s = d->synth;
  int line = d->pul.row, field = d->pul.field, k = kind_of(line);
  if (k == K_PULSER) s->pulsers[line].on = !s->pulsers[line].on; /* RUN, and the rate bar: Space starts or stops it */
  else if (k == K_CLOCK) s->mem[clock_reg(line - FIRST_CLOCK)] ^= (int16_t)(1 << field);
  else
    s->mem[REG_PBLK0 + line - FIRST_BLOCK] = (int16_t)fez_i16(s->mem[REG_PBLK0 + line - FIRST_BLOCK] ^
                                                              (1 << field)); /* block 15 is the sign bit: fez_i16 keeps it */
}

static void step_rate(Desk *d, int dir, int coarse) {
  int p = cur_pulser(d);
  set_rate(d, p, d->synth->mem[REG_PRATE0 + p] + dir * (coarse ? 40 : 5));
}

static void stop_entry(Desk *d) {
  entry_clear(&d->pul.in);
  d->pul.adjusting = 0;
}

/* Tab/Shift+Tab: through every cell of every line, round to the other end. */
static void move_field(Desk *d, int dir) {
  int f = d->pul.field + dir;
  if (f >= cells_in(d->pul.row)) {
    d->pul.row = (d->pul.row + 1) % PUL_LINES;
    f = 0;
  } else if (f < 0) {
    d->pul.row = (d->pul.row + PUL_LINES - 1) % PUL_LINES;
    f = cells_in(d->pul.row) - 1;
  }
  d->pul.field = f;
  stop_entry(d);
}

/* Left/Right: along the line, round to its other end, never onto another line. */
static void move_along(Desk *d, int dir) {
  int n = cells_in(d->pul.row);
  d->pul.field = (d->pul.field + dir + n) % n;
  stop_entry(d);
}

/* Up/Down: the next line. Each kind of line keeps its own column (keep[kind]), so going down and up again comes back to it. */
static void move_row(Desk *d, int dir) {
  d->pul.keep[kind_of(d->pul.row)] = d->pul.field;
  d->pul.row = (d->pul.row + dir + PUL_LINES) % PUL_LINES;
  int keep = d->pul.keep[kind_of(d->pul.row)], n = cells_in(d->pul.row);
  d->pul.field = keep < n ? keep : n - 1;
  stop_entry(d);
}

void tab_pulsers_key(Desk *d, int key, int mods) {
  switch (key) {
  case KEY_UP: move_row(d, -1); break;
  case KEY_DOWN: move_row(d, 1); break;
  case KEY_LEFT:
  case KEY_RIGHT: {
    int dir = key == KEY_RIGHT ? 1 : -1;
    if (d->pul.adjusting) step_rate(d, dir, mods & MOD_SHIFT); /* only while the rate is being adjusted */
    else move_along(d, dir);
    break;
  }
  case KEY_TAB: move_field(d, mods & MOD_SHIFT ? -1 : 1); break;
  case KEY_ENTER:
    if (d->pul.in.editing) {
      set_rate(d, cur_pulser(d), entry_number(&d->pul.in, 0, 32767));
      stop_entry(d);
    }                                                                     /* store a typed rate */
    else if (kind_of(d->pul.row) == K_PULSER && d->pul.field == C_RATE) { /* start or stop adjusting the rate */
      d->pul.adjusting = !d->pul.adjusting;
      desk_say(d, d->pul.adjusting ? (desk_buttons(d) ? "ADJUSTING: Left/Right, A when done"
                                                      : "ADJUSTING: Left/Right change, Enter when done")
                                   : "RATE SET");
    } else toggle_field(d);
    break;
  case KEY_ESC: stop_entry(d); break;
  case KEY_BACKSPACE: entry_backspace(&d->pul.in); break;
  default: break;
  }
}

void tab_pulsers_text(Desk *d, int ch) {
  if (ch >= '0' && ch <= '9') { /* typing a number goes to the rate of the cursor's pulser, wherever the cursor is */
    if (!d->pul.in.editing) {
      d->pul.row = cur_pulser(d);
      d->pul.field = C_RATE;
    }
    entry_add(&d->pul.in, ch, 3);
    d->pul.adjusting = 0; /* 3 characters: rates run 10..600 */
  } else if (ch == ' ') {
    if (d->pul.in.editing) return; /* the space key does not end an entry; Enter does */
    toggle_field(d);
  } else if (ch == '+' || ch == '=') step_rate(d, 1, 0);
  else if (ch == '-' || ch == '_') step_rate(d, -1, 0);
  else if (ch == 'f' || ch == 'F') fez_pulse(d->synth, cur_pulser(d));
}

/* ---------------------------------------------------------------- a finger */

/* A finger picks the cell it is on and acts: RUN and the clock and block cells toggle; the rate bar starts a drag of the
   rate (desk_drag). On a line but not on a cell, the line is picked and nothing changes. */
void tab_pulsers_tap(Desk *d, int x, int y) {
  for (int l = 0; l < PUL_LINES; l++) {
    const Hit *row = d->pul.line[l].cell;
    if (!d->pul.line[l].h || y < d->pul.line[l].y || y >= d->pul.line[l].y + d->pul.line[l].h) continue;
    stop_entry(d);
    d->pul.row = l;
    int n = d->pul.line[l].n, i = 0;
    while (i < n && !(x >= row[i].x && x < row[i].x + row[i].w)) i++;
    if (i >= n) {
      d->pul.field = d->pul.field < n ? d->pul.field : n - 1;
      return;
    }
    d->pul.field = i;
    if (kind_of(l) != K_PULSER || i == C_RUN) {
      toggle_field(d);
      return;
    }
    d->drag.tab = TAB_PULSERS;
    d->drag.addr = REG_PRATE0 + l;
    d->drag.route = -1;
    d->drag.from = d->synth->mem[REG_PRATE0 + l];
    d->drag.w = row[C_RATE].w;
    d->drag.span = RATE_MAX - RATE_MIN;
    d->drag.lo = RATE_MIN;
    d->drag.hi = RATE_MAX;
    d->drag.snap = 1;
    return;
  }
}
