/* The CTRL tab: every register in one scrolling column, grouped under headings (MASTER, VOICE, MIXER, DELAY, BUFFER ...),
   drawn with the UI toolkit. What each row's control is depends on the register:
     bar       a register you can set. A modulated parameter gets a tick on its bar where the matrix has put it, and its
               value reads "base>now" when that fits.
     meter     a register only the synth writes (LFO, ENV, AMP, the pots ...).
     buttons   a switch with named choices (the waves, TRACK, spring type, freeze): regview_choices says which.
     blocks    a trigger source's set of blocks, a small 8x2 dot glyph where a bar would start; Enter opens the chooser.
     FIRE      a write-only register; Enter (or a tap) pokes a 1.
   The list scrolls to keep the selected row in view, with a scroll bar at the right; its help is on the status line.
   Left/Right steps the selected register (a tap fine, held faster, Shift coarse: regview_step), typing a digit starts an
   entry (Enter stores it, Esc drops it). Tab switches the whole list between two ways of reading it:
     UNITS  parameters in human terms (Hz, ms, note names, percent). Left/Right steps are musical (a semitone for PITCH, a
            fixed fraction of the range for the rest). Registers that are not parameters show their plain number.
     RAW    every register as the number a block would read or write. Left/Right steps are exactly 1 (Shift: 256).
   A typed entry is always the raw number. Read-only registers (ro) refuse writes. */
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* A parameter's value in its units. MDPITCH reads as an interval while MDTRACK is on, which only the synth knows. */
static void fmt_value(Desk *d, char *buf, size_t n, int a, int v) {
  if (a == REG_MDPITCH && d->synth->mem[REG_MDTRACK] >= 16384) regview_fmt_interval(buf, n, v);
  else if (regview_fmt_device(buf, n, d->synth, a, v)) {
  } /* buffer voices: as the BUFFER page shows them, all eight alike */
  else
    regview_fmt_param(buf, n, a, v);
}

/* A register's value as the CTRL list shows it: in units where it has them (unless CTRL is set to raw), else the number.
   The SCOPE tab's list of changes shows values this way too. */
void ctrl_value_text(Desk *d, char *buf, size_t n, int a, int v) {
  char tmp[16];
  int par = d->synth->param_index[a] >= 0 && a != REG_GATE;
  int units = (par || regview_fmt_device(tmp, sizeof tmp, d->synth, a, v)) &&
              !d->ctl_raw; /* buffer voices and slew times are not parameters, but have units too */
  if (units) fmt_value(d, buf, n, a, v);
  else snprintf(buf, n, "%d", v);
}

/* Typed characters build the entry: digits (and a leading minus, for signed registers). A register that shows units (and
   CTRL not in raw mode) also takes what a value in those units is written with: a decimal point, "%", letters ("1.5s",
   "2k", "c#3"). */
static void type_char(Desk *d, int ch) {
  ValueList *l = &d->vl;
  int a = d->regs[d->crow[l->sel]].addr, units = !d->ctl_raw && regview_has_units(d->synth, a);
  if (units && (isalnum((unsigned char)ch) || ch == '.' || ch == '%' || ch == '#' || ch == '/' || ch == '+' || ch == '-'))
    entry_add(&l->in, ch, 9); /* C#-1-12, A4+12, 1.5s */
  else if ((ch >= '0' && ch <= '9') || (ch == '-' && l->in.len == 0)) entry_add(&l->in, ch, 6);
}

/* ---------------------------------------------------------------- the rows: registers under group headings */

/* The headings come from REG_GROUPS (core/regview.c), which the manual's generator reads too. LEVEL is lifted out of the voice
   group into its own MASTER heading at the top, because the volume is the setting everyone reaches for first. */
#define GROUPS      REG_GROUPS
#define NGROUPS     REG_GROUP_COUNT
#define HEAD_MASTER NGROUPS /* heading number of MASTER (it is not in the table) */

/* Row kinds, in d->crow: a value >= 0 is an index into d->regs; a heading is stored as -(heading number + 1). */
static int is_heading(const Desk *d, int row) { return d->crow[row] < 0; }
static const char *heading_name(int h) { return h == HEAD_MASTER ? "MASTER" : GROUPS[h].name; }
const char *ctrl_heading_name(int h) {
  return heading_name(h);
} /* for other screens that list registers the same way (the handheld editor's palette) */

void ctrl_build_rows(Desk *d) {
  int n = 0, g = 0, level = -1;
  for (int i = 0; i < d->nregs; i++)
    if (d->regs[i].addr == REG_LEVEL) level = i;
  d->crow[n++] = -(HEAD_MASTER + 1);
  if (level >= 0) d->crow[n++] = level;
  for (int i = 0; i < d->nregs && n < MAX_LIST + 32 - 1; i++) {
    while (g < NGROUPS && d->regs[i].addr >= GROUPS[g].first)
      d->crow[n++] = -(g++ + 1); /* a heading before the group's first register */
    if (i != level) d->crow[n++] = i;
  }
  d->ncrow = n;
  d->vl.sel = 1; /* the first real row (row 0 is the MASTER heading): LEVEL */
}

/* Up/Down: one row (wrapping), or ten with Shift (stopping at the ends). Headings are never selected: the selection steps
   over them in the direction of travel. */
static void move_selection(Desk *d, int dir, int mods) {
  ValueList *l = &d->vl;
  int n = d->ncrow, sel = l->sel;
  entry_clear(&l->in);
  if (mods & MOD_SHIFT) sel = fez_clamp(sel + dir * 10, 0, n - 1);
  else sel = (sel + dir + n) % n;
  while (is_heading(d, sel)) {
    sel += dir;
    if (mods & MOD_SHIFT) {
      if (sel < 0 || sel >= n) {
        sel = fez_clamp(sel, 0, n - 1);
        dir = -dir;
      }
    } /* Shift stops at an end: turn round */
    else
      sel = (sel + n) % n; /* a plain step wraps */
  }
  l->sel = sel;
}

/* ---------------------------------------------------------------- the tab */

/* Read-only in this list means a block cannot write it. LEVEL carries that flag so blocks leave the master volume alone,
   but the person at the keyboard may set it: the volume is the first row of this tab. */
static int locked(const RegEntry *e) { return e->ro && e->addr != REG_LEVEL; }

static int is_param(const FezSynth *s, int a) { return s->param_index[a] >= 0 && a != REG_GATE; }

/* ---------------------------------------------------------------- drawing */

/* What a row's control is. Which one a register gets depends only on the register, so drawing and fingers agree. */
enum { CK_BAR, CK_METER, CK_SELECT, CK_BLOCKS, CK_BUTTON };

static int ctrl_kind(const RegEntry *e) {
  const char *const *names;
  if (e->wo) return CK_BUTTON;                            /* write-only: a button that pokes a 1 */
  if (fez_is_trigger_set(e->addr)) return CK_BLOCKS;      /* a set of blocks: sixteen cells */
  if (locked(e)) return CK_METER;                         /* read only: a meter (LEVEL is read-only to blocks, not to you) */
  if (regview_choices(e->addr, &names)) return CK_SELECT; /* a switch with named choices */
  return CK_BAR;
}

/* A register's value as a position on its bar or meter: 0..1, or -1..1 for a signed register. */
static double bar_position(const RegEntry *e, int v) {
  int lo, hi;
  if (regview_range(e->addr, &lo, &hi)) return (double)(v - lo) / (hi - lo); /* a small register: the bar spans its own range */
  return e->is_signed ? v / 32768.0 : v / 32767.0;
}

/* The pots (MP0..MP15) are signed though the list does not say so. */
static int bipolar(const RegEntry *e) { return e->is_signed || (e->addr >= REG_MP0 && e->addr <= REG_MP15); }

/* The words in a bar's value column. A modulated parameter shows where the matrix has put it after what you set
   ("2.1k>4.0k") when both fit the column; otherwise just what you set (the tick on the bar shows the rest). */
static void bar_text(Desk *d, const RegEntry *e, int fits, char *out, size_t n) {
  FezSynth *s = d->synth;
  int a = e->addr, base = regview_read(s, a);
  ctrl_value_text(d, out, n, a, base);
  if (is_param(s, a) && a != REG_LEVEL && s->eff[a] != s->mem[a]) {
    char now[24];
    size_t used = strlen(out);
    ctrl_value_text(d, now, sizeof now, a, s->eff[a]);
    /* Append ">now" only when the whole thing fits the column (and so fits out); else the base alone: the tick shows where "now" is. */
    if ((int)(used + 1 + strlen(now)) <= fits && used + 1 + strlen(now) < n) snprintf(out + used, n - used, ">%s", now);
  }
}

/* Where each part of a row is, shared by the draw and the finger: the button of a write-only register is this wide. */
#define BUTTON_COLS 6

/* The selected row stays on screen, with a row of margin above and below where the list allows (a heading just above it
   then shows too). top is the number of the first row shown; vis how many fit. */
static int scroll_top(int top, int sel, int n, int vis) {
  int margin = vis >= 4 ? 1 : 0;
  if (sel < top + margin) top = sel - margin;
  if (sel > top + vis - 1 - margin) top = sel - vis + 1 + margin;
  return fez_clamp(top, 0, n > vis ? n - vis : 0);
}

/* One register's row. sel: it is the selected row. */
static void draw_register(Desk *d, UiPage *p, const RegEntry *e, int sel) {
  ValueList *l = &d->vl;
  FezSynth *s = d->synth;
  int a = e->addr, kind = ctrl_kind(e), base = regview_read(s, a);
  int fits = p->value_w / p->cw, typing = sel && l->in.editing;
  char text[48] = "";
  /* 1) the words in the value column: what is being typed, else the value in units (or raw), else nothing */
  if (typing) snprintf(text, sizeof text, "%s_", l->in.buf);
  else if (kind == CK_BAR) bar_text(d, e, fits, text, sizeof text);
  else if (kind == CK_METER || (kind == CK_SELECT && d->ctl_raw)) ctrl_value_text(d, text, sizeof text, a, base);
  /* 2) the row, then its control */
  UiRect r = ui_row(p, e->name, text, sel ? UI_SEL : UI_PLAIN);
  if (kind == CK_BAR) {
    double now = UI_NO_NOW;
    if (is_param(s, a) && a != REG_LEVEL && s->eff[a] != s->mem[a]) now = bar_position(e, s->eff[a]);
    ui_bar(p, r, bar_position(e, base), now, bipolar(e));
  } else if (kind == CK_METER) {
    ui_meter(p, r, bar_position(e, base), UI_NO_NOW, bipolar(e));
  } else if (kind == CK_SELECT) {
    const char *const *names;
    int n = regview_choices(a, &names);
    ui_selector(p, r, names, n, 1u << regview_choice_of(a, base));
  } else if (kind == CK_BLOCKS) { /* the set as a small glyph, where a bar would start */
    if (!typing) ui_block_set(p, r.x, r.y, r.h, (unsigned)base & 0xffff);
  } else {
    r.w = BUTTON_COLS * p->cw;
    ui_button(p, r, "FIRE", 0);
  }
}

void tab_ctrl_draw(Desk *d, View *v) {
  ValueList *l = &d->vl;
  UiPage p;
  /* 1) the page, with a column at the right for the scroll bar; the label column fits the longest register name */
  ui_begin(&p, d, v->x, v->y, v->w - 2 * GFX_CELL_W * d->scale, v->h);
  const char *names[MAX_LIST + 32];
  int nn = 0, longest = 0;
  for (int i = 0; i < d->nregs && nn < MAX_LIST + 32; i++) {
    names[nn++] = d->regs[i].name;
    if ((int)strlen(d->regs[i].name) > longest) longest = (int)strlen(d->regs[i].name);
  }
  int label_cols = fez_clamp(longest + 1, 1, d->handheld ? 9 : 10);
  /* The value column is as wide as the longest ordinary value ("0.04Hz", "-32768") needs; the bars take the rest. */
  int value_cols = d->handheld ? 8 : 10;
  ui_columns(&p, label_cols, value_cols);
  ui_fit_labels(&p, names, nn);
  /* 2) which rows show: all the same height, so the number that fit is plain arithmetic; only those are drawn */
  int n = d->ncrow, vis = (p.bottom - p.y) / p.pitch;
  if (vis < 1) return;
  l->top = scroll_top(l->top, l->sel, n, vis);
  int first_y = p.y, shown = 0;
  for (int i = l->top; i < n && shown < vis; i++, shown++) {
    int c = d->crow[i];
    if (c < 0) ui_group(&p, heading_name(-c - 1), NULL);
    else draw_register(d, &p, &d->regs[c], i == l->sel);
  }
  /* 3) the scroll bar, and what a finger needs: where the first row is, how tall rows are, where the controls are */
  ui_scrollbar(&p, p.x + p.w + p.cw, first_y, vis * p.pitch, l->top, vis, n);
  d->list.tab = TAB_CTRL;
  d->list.x = p.ctl_x;
  d->list.y = first_y;
  d->list.rh = p.pitch;
  d->list.cw = p.cw;
  d->list.top = l->top;
  d->list.rows = shown;
  d->list.bar_w = p.ctl_w;
  /* 4) the selected register's help goes on the status line */
  desk_page_help(v, regview_help(d->regs[d->crow[l->sel]].name));
}

/* The register on the selected row, if a whole number from 0 to 32767 can be set on it (the number dial on the handheld
   and tablet: wordpick_open_value), or -1: a heading, a read-only, write-only or signed register. */
int tab_ctrl_settable(const Desk *d) {
  if (d->vl.sel < 0 || d->vl.sel >= d->ncrow || is_heading(d, d->vl.sel)) return -1;
  const RegEntry *e = &d->regs[d->crow[d->vl.sel]];
  return locked(e) || e->wo || e->is_signed ? -1 : e->addr;
}

/* A finger on a row selects it. Then, by what the row has: on a bar it can drag the value sideways (desk_drag); on one
   button of a selector it makes that choice; on the button of a write-only register it fires it; on a set of blocks, a
   second tap (the row already selected) opens the block chooser, as Enter does. */
void tab_ctrl_tap(Desk *d, int x, int y) {
  if (d->list.tab != TAB_CTRL || y < d->list.y || d->list.rh <= 0) return;
  int r = (y - d->list.y) / d->list.rh, row = d->list.top + r;
  if (r >= d->list.rows || is_heading(d, row)) return;
  int again = row == d->vl.sel;
  entry_clear(&d->vl.in);
  d->vl.sel = row;
  const RegEntry *e = &d->regs[d->crow[row]];
  int a = e->addr, kind = ctrl_kind(e);
  if (kind == CK_BAR) {
    int hi = 32767, lo = e->is_signed ? -32768 : 0;
    regview_range(a, &lo, &hi);
    d->drag.tab = TAB_CTRL;
    d->drag.addr = a;
    d->drag.route = -1;
    d->drag.from = regview_read(d->synth, a);
    d->drag.w = d->list.bar_w;
    d->drag.span = hi - lo;
    d->drag.lo = lo;
    d->drag.hi = hi;
    d->drag.snap = 1;
  } else if (kind == CK_SELECT) {
    const char *const *names;
    int n = regview_choices(a, &names);
    UiPage p;
    ui_begin(&p, d, 0, 0, 0, 0);
    UiRect whole = {d->list.x, 0, d->list.bar_w, 1};
    for (int c = 0; c < n; c++) {
      UiRect cell = ui_selector_cell(&p, whole, n, c);
      if (x >= cell.x && x < cell.x + cell.w) regview_choose(d->synth, a, c);
    }
  } else if (kind == CK_BUTTON) {
    if (x >= d->list.x && x < d->list.x + BUTTON_COLS * d->list.cw) regview_write(d->synth, a, 1);
  } else if (kind == CK_BLOCKS && again) {
    trigpick_open_source(d, a);
  }
}

/* Step the selected register by dir (+1 or -1); size is STEP_TAP, STEP_HELD or STEP_COARSE (desk_step_size). */
static void step(Desk *d, int dir, int size) {
  ValueList *l = &d->vl;
  const RegEntry *e = &d->regs[d->crow[l->sel]];
  int a = e->addr;
  entry_clear(&l->in);
  if (locked(e) || e->wo) return;
  if (fez_is_trigger_set(a)) {
    desk_say(d, "ENTER CHOOSES ITS BLOCKS");
    return;
  } /* a set of blocks is not a number to step: -1 would be every block */
  int lo, hi;
  if (a == REG_QSCALE || (a == REG_STKSCALE && !regview_read(d->synth, REG_STKTYPE))) { /* a scale number: walk the list */
    regview_write(d->synth, a, fez_scale_step(regview_read(d->synth, a), dir));
  } else if (regview_range(a, &lo, &hi)) { /* a small register: one a tap, a sixteenth of its range coarse, held in its range */
    int by = size == STEP_COARSE ? fez_clamp((hi - lo) / 16, 1, hi - lo) : 1;
    regview_write(d->synth, a, fez_clamp(regview_read(d->synth, a) + dir * by, lo, hi));
  } else if (is_param(d->synth, a) && !d->ctl_raw) regview_pstep(d->synth, a, dir, size); /* a musical step */
  else { /* raw: always 1 (256 coarse); a plain-number switch (BWMODE) stays among its choices */ const char *const *names;
    int n = regview_choices(a, &names);
    regview_write(
        d->synth, a,
        fez_clamp(regview_read(d->synth, a) + dir * (size == STEP_COARSE ? 256 : 1), n ? 0 : -32768, n ? n - 1 : 32767));
  }
}

void tab_ctrl_key(Desk *d, int key, int mods) {
  ValueList *l = &d->vl;
  const RegEntry *e = &d->regs[d->crow[l->sel]];
  int a = e->addr;
  switch (key) {
  case KEY_UP: move_selection(d, -1, mods); break;
  case KEY_DOWN: move_selection(d, 1, mods); break;
  case KEY_TAB: d->ctl_raw = !d->ctl_raw; break;
  case KEY_LEFT:
  case KEY_RIGHT: step(d, key == KEY_RIGHT ? 1 : -1, desk_step_size(mods)); break;
  case KEY_ENTER:
    if (l->in.editing) {
      if (locked(e)) desk_say(d, "READ ONLY");
      else if (!d->ctl_raw &&
               regview_has_units(d->synth, a)) { /* what the value column shows: "50" is 50% on a percent row */
        int raw;
        if (regview_parse_param(d->synth, a, l->in.buf, &raw)) regview_write(d->synth, a, raw);
        else desk_say(d, "NOT A VALUE IN THE UNITS SHOWN");
      } else regview_write(d->synth, a, entry_number(&l->in, -32768, 32767));
      entry_clear(&l->in);
    } else if (e->wo) regview_write(d->synth, a, 1);            /* a write-only register: Enter pokes a 1 (fires it) */
    else if (fez_is_trigger_set(a)) trigpick_open_source(d, a); /* a set of blocks: the trigger pop-up */
    break;
  case KEY_ESC: entry_clear(&l->in); break;
  case KEY_BACKSPACE: entry_backspace(&l->in); break;
  default: break;
  }
}

void tab_ctrl_text(Desk *d, int ch) {
  if (d->crow[d->vl.sel] >= 0) type_char(d, ch);
}
