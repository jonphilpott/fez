/* The SEQ tab: the eight-step sequencer.

   Each step holds a pitch and can be switched on or off. Every clock (a pulser with its SEQ bit set, or you)
   moves to the next enabled step inside the loop length and then, by the drive bits, writes that step's pitch to
   PITCH and/or fires the envelope. The registers behind it are SQ0..SQ7 (the pitches), SQEN, SQLEN, SQDRV.

   One row per step: its number, a box that says whether it plays, a bar and the note's name. The step the sequencer
   played last has a ">" before its number. Under the steps, SEQUENCER: LENGTH, who CLOCKS it, what each clock SENDS
   (PITCH and GATE) and a RESTART button.

   Keys:
     Up/Down         pick a step
     Left/Right      move its value in fine steps (1/16 semitone); Shift snaps to the next note below or above
     Space           switch the step on or off
     a to g          start typing a note: a letter, then # or b, then an octave number (c#3, bb2, g); a bare
                     letter keeps the step's octave. Enter stores it, Esc cancels.
     Enter           clock the sequencer once now        R   go back to the start (the next clock plays step 1)
     + and -         steps in the loop (1 to 8)          P   clock writes PITCH on/off     T   clock fires the gate on/off
   (the page itself shows none of these: the status line shows the help of the picked step, and F1 lists every key)

   A finger (the tablet, tab_seq_tap): on a step's box switches it; on its bar, a drag sideways moves the note in whole
   semitones (the bar's width is its four octaves); on the LENGTH bar a drag sets the length; on PITCH or GATE switches it;
   on RESTART restarts. */
#include "ui.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define NSTEPS 8
#define STEP0  REG_SQ0           /* the first step register; SQ1.. follow */
#define PITCH_MIN 6144           /* the range the steps accept: note 24 to note 102 */
#define PITCH_MAX 26112
#define DISPLAY_LOW  36          /* the bars span notes 36 to 84 */
#define DISPLAY_SPAN 48
enum { H_BOX, H_BAR, H_ROW };    /* the places remembered for each step */

static void cancel_entry(Desk *d) { entry_clear(&d->seq.in); }

/* ---------------------------------------------------------------- drawing */

/* The pulsers clocking the sequencer, as "P0 120 BPM" (one) or "P0 P1" (several), or "none". */
static void clocked_by(const FezSynth *s, char *out, size_t cap) {
  size_t l = 0; int n = 0;
  for (int p = 0; p < NUM_PULSERS; p++) n += ((s->mem[REG_SQPUL] >> p) & 1) && s->pulsers[p].on;
  out[0] = '\0';
  for (int p = 0; p < NUM_PULSERS; p++) {
    if (!(((s->mem[REG_SQPUL] >> p) & 1) && s->pulsers[p].on)) continue;
    if (n == 1) l += (size_t)snprintf(out + l, cap - l, "P%d %d BPM", p, s->mem[REG_PRATE0 + p]);
    else l += (size_t)snprintf(out + l, cap - l, "%sP%d", l ? " " : "", p);
  }
  if (!l) snprintf(out, cap, "none");
}

static Hit hit_of(UiRect r) { Hit h = { r.x, r.y, r.w, r.h }; return h; }

/* Is there room under the page for another row? A short screen shows the rows that fit, from the top. */
static int room(const UiPage *p) { return p->y + p->pitch <= p->bottom; }

void tab_seq_draw(Desk *d, View *v) {
  FezSynth *s = d->synth;
  int en = s->mem[REG_SQEN], len = fez_clamp(s->mem[REG_SQLEN], 1, NSTEPS), drv = s->mem[REG_SQDRV];
  UiPage p;
  char buf[48], by[32];
  ui_begin_view(&p, v);
  { static const char *const L[] = { ">8", "LENGTH", "SENDS", "CLOCK" }; ui_fit_labels(&p, L, 4); }
  memset(d->seq.step, 0, sizeof d->seq.step);
  memset(&d->seq.len, 0, sizeof d->seq.len); memset(&d->seq.pitch, 0, sizeof d->seq.pitch);
  memset(&d->seq.gate, 0, sizeof d->seq.gate); memset(&d->seq.restart, 0, sizeof d->seq.restart);
  /* 1) the headings and the gap between the groups only if every row still fits (11 rows, two headings, a gap) */
  int space = p.bottom - p.y, heads = 13 * p.pitch <= space, gaps = heads && 13 * p.pitch + p.ch <= space;
  /* 2) one row per step */
  if (heads) ui_group(&p, "STEPS", NULL);
  for (int i = 0; i < NSTEPS && room(&p); i++) {
    int sel = i == d->seq.sel, on = (en >> i) & 1, value = s->mem[STEP0 + i];
    char label[8], note[24];
    snprintf(label, sizeof label, s->sq_count > 0 && s->sq_cur == i ? ">%d" : "%d", i + 1);
    if (sel && d->seq.in.editing) snprintf(note, sizeof note, "%.8s_", d->seq.in.buf);
    else regview_fmt_note(note, sizeof note, value);
    UiRect r = ui_row(&p, label, note, sel ? UI_SEL : i >= len ? UI_OFF : UI_PLAIN);
    UiRect box = ui_checkbox(&p, r.x, r, on && i < len);
    UiRect bar = { box.x + box.w + p.cw, r.y, r.x + r.w - (box.x + box.w + p.cw), r.h };
    double fr = (value / 256.0 - DISPLAY_LOW) / DISPLAY_SPAN;
    ui_bar(&p, bar, fr < 0 ? 0 : fr > 1 ? 1 : fr, UI_NO_NOW, 0);
    d->seq.step[i][H_BOX] = hit_of(box); d->seq.step[i][H_BAR] = hit_of(bar);
    d->seq.step[i][H_ROW] = (Hit){ p.x, r.y, p.w, r.h };
  }
  /* 3) the sequencer's own settings */
  if (gaps) ui_gap(&p);
  if (heads) ui_group(&p, "SEQUENCER", drv ? NULL : "SQOUT only");
  if (room(&p)) {
    snprintf(buf, sizeof buf, "%d steps", len);
    UiRect r = ui_row(&p, "LENGTH", buf, d->seq.sel == SEQ_LENGTH ? UI_SEL : UI_PLAIN);
    ui_bar(&p, r, (len - 1) / (double)(NSTEPS - 1), UI_NO_NOW, 0);
    d->seq.len = hit_of(r);
  }
  /* What a clock sends: one selector, PITCH and GATE, either or both chosen (neither: blocks read SQOUT themselves). */
  if (room(&p)) {
    static const char *const SENDS[] = { "PITCH", "GATE" };
    UiRect r = ui_row(&p, "SENDS", drv & 3 ? NULL : "SQOUT", d->seq.sel == SEQ_SENDS ? UI_SEL : UI_PLAIN);
    ui_selector(&p, r, SENDS, 2, (unsigned)(drv & 3));
    if (d->seq.sel == SEQ_SENDS) ui_cursor(&p, ui_selector_cell(&p, r, 2, d->seq.sends));   /* which one Left/Right and Space are on */
    d->seq.pitch = hit_of(ui_selector_cell(&p, r, 2, 0));
    d->seq.gate = hit_of(ui_selector_cell(&p, r, 2, 1));
  }
  /* The clock, read only (it is set on the PULSERS page), with RESTART in the same row so the handheld has room for it. */
  if (room(&p)) {
    clocked_by(s, by, sizeof by);
    char *bpm = strstr(by, " BPM");
    if (bpm && (int)strlen(by) * p.cw > p.value_w) *bpm = '\0';            /* a narrow value column (the handheld): "P0 120" */
    UiRect r = ui_row(&p, "CLOCK", by, d->seq.sel == SEQ_CLOCK ? UI_SEL : UI_PLAIN);
    UiRect b = { r.x, r.y, 9 * p.cw, r.h };
    ui_button(&p, b, "RESTART", 0);
    if (d->seq.sel == SEQ_CLOCK) ui_cursor(&p, b);
    d->seq.restart = hit_of(b);
  }
  /* 4) the status line: the picked step's help, or why nothing plays */
  static char help[64];
  if (d->seq.sel == SEQ_LENGTH) snprintf(help, sizeof help, "Steps in the loop, 1 to 8");
  else if (d->seq.sel == SEQ_SENDS) snprintf(help, sizeof help, "What each clock sends: pitch, gate, or neither");
  else if (d->seq.sel == SEQ_CLOCK) snprintf(help, sizeof help, "Set on a pulser's SEQ cell. Enter: restart");
  else if (!((s->mem[REG_SQPUL]) & 0xf)) snprintf(help, sizeof help, "No clock: set SEQ on a pulser (or press Enter)");
  else snprintf(help, sizeof help, "Step %d: a-g types a note", d->seq.sel + 1);
  desk_page_help(v, help);
}

/* ---------------------------------------------------------------- a finger */

static int in_hit(const Hit *h, int x, int y) { return h->w > 0 && x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h; }

static void restart(Desk *d) { d->synth->sq_cur = NSTEPS - 1; desk_say(d, "RESTARTED"); }   /* the next clock lands on step 1 */

void tab_seq_tap(Desk *d, int x, int y) {
  FezSynth *s = d->synth;
  cancel_entry(d);
  for (int i = 0; i < NSTEPS; i++) {
    if (!in_hit(&d->seq.step[i][H_ROW], x, y)) continue;
    d->seq.sel = i;
    if (in_hit(&d->seq.step[i][H_BOX], x, y)) {                       /* the box: on or off (a step past the loop's end has none) */
      if (i < fez_clamp(s->mem[REG_SQLEN], 1, NSTEPS)) s->mem[REG_SQEN] ^= (int16_t)(1 << i);
    } else if (in_hit(&d->seq.step[i][H_BAR], x, y)) {                /* the bar: a drag sideways moves the note (desk_drag) */
      d->drag.tab = TAB_SEQ; d->drag.addr = STEP0 + i; d->drag.route = -1; d->drag.from = s->mem[STEP0 + i];
      d->drag.w = d->seq.step[i][H_BAR].w; d->drag.span = DISPLAY_SPAN * 256; d->drag.lo = PITCH_MIN; d->drag.hi = PITCH_MAX; d->drag.snap = 256;
    }
    return;
  }
  if (in_hit(&d->seq.len, x, y)) {                                    /* LENGTH: a drag, 1 to 8 steps across the whole bar */
    d->drag.tab = TAB_SEQ; d->drag.addr = REG_SQLEN; d->drag.route = -1; d->drag.from = s->mem[REG_SQLEN];
    d->drag.w = d->seq.len.w; d->drag.span = NSTEPS - 1; d->drag.lo = 1; d->drag.hi = NSTEPS; d->drag.snap = 1;
    d->seq.sel = SEQ_LENGTH;
  } else if (in_hit(&d->seq.pitch, x, y)) { s->mem[REG_SQDRV] ^= 1; d->seq.sel = SEQ_SENDS; d->seq.sends = 0; }
  else if (in_hit(&d->seq.gate, x, y)) { s->mem[REG_SQDRV] ^= 2; d->seq.sel = SEQ_SENDS; d->seq.sends = 1; }
  else if (in_hit(&d->seq.restart, x, y)) { restart(d); d->seq.sel = SEQ_CLOCK; }
}

/* ---------------------------------------------------------------- keys */

/* Left/Right move the raw pitch value (8.8 semitones, so a step of 16 is 6 cents). Shift snaps to a note instead: the
   next semitone strictly above or below, which is the neighbour if the step already sits on a note. */
#define FINE_STEP 16
static void nudge_step(Desk *d, int dir, int snap) {
  int i = d->seq.sel, v = d->synth->mem[STEP0 + i];
  if (snap) {
    int semis = v / 256, rest = v % 256;                       /* whole semitones, and how far past them (never negative: v >= 0) */
    v = dir > 0 ? (semis + 1) * 256 : (rest ? semis : semis - 1) * 256;
  } else v += dir * FINE_STEP;
  d->synth->mem[STEP0 + i] = (int16_t)fez_clamp(v, PITCH_MIN, PITCH_MAX);
}

static void commit_entry(Desk *d) {
  int i = d->seq.sel, pitch;
  int cur_octave = d->synth->mem[STEP0 + i] / 3072 - 1;       /* 3072 = an octave in 8.8 semitones; C4 = 15360 -> octave 4 */
  if (vm_parse_note(d->seq.in.buf, cur_octave, &pitch) == 1) d->synth->mem[STEP0 + i] = (int16_t)fez_clamp(pitch, PITCH_MIN, PITCH_MAX);
  else desk_say(d, "NOT A NOTE (try c#3)");
  cancel_entry(d);
}

void tab_seq_key(Desk *d, int key, int mods) {
  FezSynth *s = d->synth;
  switch (key) {
    case KEY_UP:    cancel_entry(d); d->seq.sel = (d->seq.sel + SEQ_ROWS - 1) % SEQ_ROWS; break;   /* the eight steps, then LENGTH, SENDS and CLOCK */
    case KEY_DOWN:  cancel_entry(d); d->seq.sel = (d->seq.sel + 1) % SEQ_ROWS; break;
    case KEY_LEFT: case KEY_RIGHT: {
      int dir = key == KEY_RIGHT ? 1 : -1;
      cancel_entry(d);
      if (d->seq.sel < NSTEPS) nudge_step(d, dir, mods & MOD_SHIFT);                 /* Shift: snap to a note */
      else if (d->seq.sel == SEQ_LENGTH) s->mem[REG_SQLEN] = (int16_t)fez_clamp(s->mem[REG_SQLEN] + dir, 1, NSTEPS);
      else if (d->seq.sel == SEQ_SENDS) d->seq.sends = dir > 0;                      /* Right: GATE, Left: PITCH */
      break;
    }
    case KEY_ENTER:
      if (d->seq.in.editing) commit_entry(d);
      else if (d->seq.sel == SEQ_CLOCK) restart(d);
      else fez_seq_clock(s);
      break;
    case KEY_ESC: cancel_entry(d); break;
    case KEY_BACKSPACE:
      entry_backspace(&d->seq.in);
      break;
    default: break;
  }
}

void tab_seq_text(Desk *d, int ch) {
  FezSynth *s = d->synth;
  if (d->seq.in.editing) {                                        /* while typing a note, letters belong to the note */
    if (isalnum(ch) || ch == '#' || ch == '-') entry_add(&d->seq.in, ch, 5);   /* 5 characters: a note such as "Bb-1" */
    return;
  }
  int lower = tolower(ch);
  if (lower >= 'a' && lower <= 'g' && d->seq.sel < NSTEPS) { entry_clear(&d->seq.in); entry_add(&d->seq.in, lower, 5); return; }
  switch (lower) {
    case ' ':
      if (d->seq.sel < NSTEPS) s->mem[REG_SQEN] ^= (int16_t)(1 << d->seq.sel);
      else if (d->seq.sel == SEQ_SENDS) s->mem[REG_SQDRV] ^= (int16_t)(1 << d->seq.sends);
      else if (d->seq.sel == SEQ_CLOCK) restart(d);
      break;
    case '+': case '=': s->mem[REG_SQLEN] = (int16_t)fez_clamp(s->mem[REG_SQLEN] + 1, 1, NSTEPS); break;
    case '-': case '_': s->mem[REG_SQLEN] = (int16_t)fez_clamp(s->mem[REG_SQLEN] - 1, 1, NSTEPS); break;
    case 'p': s->mem[REG_SQDRV] ^= 1; break;
    case 't': s->mem[REG_SQDRV] ^= 2; break;
    case 'r': restart(d); break;
    default: break;
  }
}
