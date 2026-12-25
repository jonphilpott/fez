/* The MATRIX tab: the modulation routes.

   A route says "add (weight / 32768) x SOURCE to DESTINATION". The source is one of 34 moving values (LFO, ENV, CV0..3,
   the pots, the automaton, the Lorenz axes, the sequencer ...); the destination is any parameter register. Up to 16
   routes. The voice hears the register plus everything routed to it; the register itself never changes.

     ROUTES ................................. 2 of 16
       LFO > CUTOFF:  [----|=======-------]   40%      one row per route: a bar from -100% to +100%, with a tick
       ENV > PITCH:   [------|==----------]   10%      where the source has the weight now
                      [ + ADD ]

   A source or destination is picked from a pop-up list (ui_popup_groups, under its group headings) under or over the
   route's row, with a box beside it for the highlighted entry's help.

   Keys:
     Up/Down        pick a route (the last row, "+ ADD", adds one)    Left/Right   move between the three cells
     Enter          on SOURCE or DEST: open the list (type to filter, Up/Down, Enter chooses, Esc cancels)
                    on WEIGHT: adjust it (Left/Right step by an eighth of the weight, Shift eight times that; Enter or Esc to stop), so the cursor cannot get stuck
                    on "+ ADD": add a route, then pick its source and destination
     digits, -, .   type a weight from anywhere on the WEIGHT cell, Enter to store: percent, or semitones for a pitch route
     Backspace or Delete   delete the route

   A finger (the tablet, tab_matrix_tap): on a route picks it and the cell under the finger; the same SOURCE or DEST again
   opens its list, as Enter does; on the bar, a drag sideways sets the weight (the bar's width is -100% to +100%, drawn at the cube root so the small weights sit near the middle). On
   "+ ADD", a second tap adds a route. In a list, a tap picks an entry and a second tap on it chooses it; a tap outside the
   list closes it. */
#include "desk.h"
#include <math.h>
#include <stdio.h>
#include "ui.h"
#include <stdlib.h>
#include <string.h>

#define LIST_MAX  MAX_LIST /* the longest pick list (70 parameters, 35 sources): the same cap as d->pars */
#define POPUP_MAX 10       /* the most entries a pick list shows at once */
#define ADD_COLS  7        /* the "+ ADD" button is this many characters wide */

/* The rows of the screen: every route, plus a "+" row while there is room for another. */
static int row_count(const Desk *d) { return d->synth->nroutes + (d->synth->nroutes < MAX_ROUTES ? 1 : 0); }

static const char *dst_name(const Desk *d, int addr) {
  return addr >= 0 && addr < NUM_REGS && d->synth->param_index[addr] >= 0 ? regview_param_name(d->synth, addr) : "?";
}

/* ---- pick lists. A list is the sources (1..34) or the parameters; each entry is a source number or a register address.
   Both are shown like the CTRL tab: under group headings, with a help line for the highlighted entry. The sources keep
   SRC_TABLE's order and its groups; the parameters are in address order (desk_init sorts d->pars), so they fall under the
   same headings as on CTRL (REG_GROUPS). */

static int pick_item_count(const Desk *d) { return d->mtx.mode == MTX_PICK_SRC ? SRC_COUNT - 1 : d->npars; }
static int pick_item(const Desk *d, int i) { return d->mtx.mode == MTX_PICK_SRC ? i + 1 : d->pars[i]; }
static const char *pick_item_name(const Desk *d, int i) {
  return d->mtx.mode == MTX_PICK_SRC ? SRC_TABLE[i + 1].name : dst_name(d, pick_item(d, i));
}

/* The heading an entry sits under: a source's group (SRC_TABLE), or a parameter's group on CTRL (REG_GROUPS; the parameters
   are in address order, so each group is one run). */
static const char *pick_item_group(const Desk *d, int i) {
  if (d->mtx.mode == MTX_PICK_SRC) return SRC_TABLE[i + 1].group;
  int a = pick_item(d, i), g = 0;
  for (int k = 0; k < REG_GROUP_COUNT; k++)
    if (REG_GROUPS[k].first <= a) g = k;
  return REG_GROUPS[g].name;
}
static const char *pick_item_help(const Desk *d, int i) {
  return d->mtx.mode == MTX_PICK_SRC ? SRC_TABLE[i + 1].help : regview_help(pick_item_name(d, i));
}

/* The entries matching the typed filter, as indexes into the full list. */
static int pick_filtered(const Desk *d, int *out) {
  int n = 0;
  for (int i = 0; i < pick_item_count(d) && n < LIST_MAX; i++)
    if (desk_contains_nocase(pick_item_name(d, i), d->mtx.filter)) out[n++] = i;
  return n;
}

/* The pick list's rows: an entry is its position in the filtered list (>= 0); a heading is -(that entry's position + 1),
   placed before the first entry of each group. A group with no matching entry has no heading. Returns how many rows;
   *sel_row is the selected entry's row. The selection moves over entries only, so headings are never picked. */
static int pick_rows(const Desk *d, const int *list, int n, int *rows, int *sel_row) {
  int nr = 0;
  *sel_row = 0;
  for (int k = 0; k < n; k++) {
    if (k == 0 || strcmp(pick_item_group(d, list[k]), pick_item_group(d, list[k - 1])) != 0) rows[nr++] = -(k + 1);
    if (k == d->mtx.psel) *sel_row = nr;
    rows[nr++] = k;
  }
  return nr;
}

/* ---------------------------------------------------------------- drawing */

/* Where a weight (-1 to 1 of full swing) sits on the bar: at its cube root, so the middle of the bar holds the small weights a gentle
   vibrato needs. The finger's drag uses the same curve (desk_drag, curve 3), so the finger stays on the fill. */
static double bar_pos(double x) { return x < 0 ? -cbrt(-x) : cbrt(x); }

/* The pick list, a pop-up under the route's row, or over it when there is more room there, with a box beside it holding
   the highlighted entry's name and help (right of the list, or left; on a screen too narrow for either, the help goes to
   the status line and this returns 0). `row_y` is the row's top and `x` where the list starts; the page's box is from
   page_top to p->bottom. Records where the entries are for a finger (d->list: top is the first row shown, bar_w the
   pop-up's width). Returns 1 if the note box was drawn. */
static int draw_popup(Desk *d, UiPage *p, int row_y, int x, int page_top) {
  static int rows[2 * LIST_MAX];
  int list[LIST_MAX], n = pick_filtered(d, list), sel_row;
  if (d->mtx.psel >= n) d->mtx.psel = n ? n - 1 : 0;
  int nr = pick_rows(d, list, n, rows, &sel_row);
  int s = p->s, ih = ui_popup_item_h(p);
  int below = p->bottom - (row_y + p->pitch), above = row_y - page_top;
  int under = below >= above || below >= ui_popup_h(p, 4);
  int room = under ? below : above, nvis = (room - 4 * s) / ih;
  if (nvis > POPUP_MAX) nvis = POPUP_MAX;
  if (nvis > nr) nvis = nr;
  if (nvis < 1) nvis = 1;
  int top = fez_clamp(sel_row - nvis / 2, 0, nr > nvis ? nr - nvis : 0);
  const char *names[POPUP_MAX];
  char heading[POPUP_MAX];
  for (int i = 0; i < nvis; i++) {
    int code = top + i < nr ? rows[top + i] : 0;
    heading[i] = nr && code < 0;
    names[i] = !nr ? "no match" : code < 0 ? pick_item_group(d, list[-code - 1]) : pick_item_name(d, list[code]);
  }
  UiRect r = {x, 0, 12 * p->cw + 8 * s, ui_popup_h(p, nvis)};
  int sbw = ui_scrollbar_w(p);
  if (r.x + r.w + 2 * s + sbw > p->x + p->w) r.x = p->x + p->w - r.w - 2 * s - sbw;
  if (r.x < p->x) r.x = p->x;
  r.y = under ? row_y + p->pitch : row_y - r.h;
  ui_popup_groups(p, r, names, heading, nvis, nr ? sel_row - top : -1);
  if (nr > nvis) ui_scrollbar(p, r.x + r.w + 2 * s, r.y + 2 * s, nvis * ih, top, nvis, nr);
  d->list.tab = TAB_MATRIX;
  d->list.x = r.x;
  d->list.y = r.y + 2 * s;
  d->list.rh = ih;
  d->list.cw = p->cw; /* for a finger */
  d->list.top = top;
  d->list.rows = nr ? nvis : 0;
  d->list.bar_w = r.w;

  /* the note: as tall as the list (at least five lines), 22 characters wide if there is room */
  if (!n) return 0;
  int gap = 3 * s, right = r.x + r.w + 2 * s + (nr > nvis ? sbw + 2 * s : 0) + gap;
  int need = 14 * p->cw + 8 * s, want = 22 * p->cw + 8 * s;
  UiRect q = {0, r.y, 0, r.h < ui_popup_h(p, 5) ? ui_popup_h(p, 5) : r.h};
  if (q.y + q.h > p->bottom) q.y = p->bottom - q.h;
  if (q.y < page_top) q.y = page_top;
  int space_r = p->x + p->w - right, space_l = r.x - gap - p->x;
  if (space_r >= need) {
    q.x = right;
    q.w = space_r < want ? space_r : want;
  } else if (space_l >= need) {
    q.w = space_l < want ? space_l : want;
    q.x = r.x - gap - q.w;
  } else return 0;
  int key = d->mtx.mode * 1000 + list[d->mtx.psel];
  if (key != d->mtx.help_key) {
    d->mtx.help_key = key;
    d->mtx.help_since = d->now_ms;
  }
  ui_popup_note(p, q, pick_item_name(d, list[d->mtx.psel]), pick_item_help(d, list[d->mtx.psel]), d->mtx.help_since);
  return 1;
}

void tab_matrix_draw(Desk *d, View *v) {
  FezSynth *s = d->synth;
  int picking = d->mtx.mode == MTX_PICK_SRC || d->mtx.mode == MTX_PICK_DST;
  UiPage p;
  ui_begin_view(&p, v);
  ui_columns(&p, 15, 7); /* room for "LFO > CUTOFF" and "+0.25st" */
  if (!d->handheld) {
    char note[16];
    snprintf(note, sizeof note, "%d of %d", s->nroutes, MAX_ROUTES);
    ui_group(&p, "ROUTES", note);
  }
  int page_top = p.y;

  /* 1) which rows show: the selected one in the middle when they do not all fit */
  d->mtx.row = fez_clamp(d->mtx.row, 0, row_count(d) - 1);
  int total = row_count(d), vis = (p.bottom - p.y) / p.pitch;
  if (vis < 1) vis = 1;
  if (vis > total) vis = total;
  int top = fez_clamp(d->mtx.row - vis / 2, 0, total - vis), first_y = p.y;

  /* 2) the rows: SRC > DEST, a bar from -100% to +100% (a tick: what the route adds now), the percent */
  memset(d->mtx.dst_x, 0, sizeof d->mtx.dst_x);
  for (int r = 0; r < vis; r++) {
    int i = top + r, sel = i == d->mtx.row, cur = sel ? d->mtx.cell : -1;
    if (i >= s->nroutes) { /* the "+ ADD" row */
      UiRect c = ui_row(&p, "", NULL, UI_PLAIN);
      UiRect b = {p.label_x, c.y, ADD_COLS * p.cw + 4 * p.s, c.h}; /* in the label column, at the page's left edge */
      ui_button(&p, b, "+ ADD", sel);
      continue;
    }
    const RouteDef *rt = &s->routes[i];
    int adjusting = cur == 2 && d->mtx.mode == MTX_ADJUST, typing = cur == 2 && d->mtx.mode == MTX_TYPE;
    char buf[24];
    if (typing) snprintf(buf, sizeof buf, "%s_", d->mtx.in.buf);
    else regview_fmt_weight(buf, sizeof buf, rt->dst, rt->w);
    UiRect c = ui_row_pair(&p, SRC_TABLE[fez_clamp(rt->src, 0, SRC_COUNT - 1)].name, dst_name(d, rt->dst),
                           cur == 0   ? 1
                           : cur == 1 ? 2
                                      : 0,
                           buf, &d->mtx.dst_x[r]);
    double now = rt->src ? bar_pos((double)rt->w / 32768.0 * fez_matrix_source(s, rt->src) / 32768.0)
                         : UI_NO_NOW; /* the tick: what the route adds now, on the same curve */
    ui_bar(&p, c, bar_pos((double)rt->w / 32768.0), now, 1);
    if (cur == 2) {
      ui_cursor(&p, c);
      if (adjusting) {
        UiRect o = {c.x - 2 * p.s, c.y - 2 * p.s, c.w + 4 * p.s, c.h + 4 * p.s};
        ui_cursor(&p, o);
      }
    }
  }
  if (total > vis) ui_scrollbar(&p, p.x + p.w + p.cw, first_y, vis * p.pitch, top, vis, total);
  d->list.tab = TAB_MATRIX;
  d->list.x = p.x;
  d->list.y = first_y;
  d->list.rh = p.pitch;
  d->list.cw = p.cw; /* for a finger */
  d->list.top = top;
  d->list.rows = vis;
  d->list.bar_w = p.ctl_w;
  d->mtx.bar_x = p.ctl_x;

  /* 3) the pick list over the rows, and the status line's help: the selected cell's, or the filter and the entry's */
  static char help[160];
  const RouteDef *rt = d->mtx.row < s->nroutes ? &s->routes[d->mtx.row] : NULL;
  if (picking) {
    int list[LIST_MAX], n = pick_filtered(d, list);
    int row_y = first_y + (d->mtx.row - top) * p.pitch;
    int noted = draw_popup(d, &p, row_y, d->mtx.mode == MTX_PICK_SRC ? p.label_x : d->mtx.dst_x[d->mtx.row - top], page_top);
    help[0] = '\0';
    if (d->mtx.flen) snprintf(help, sizeof help, "filter: %s_", d->mtx.filter);
    if (!noted) { /* no room for the note beside the list: the help goes here */
      snprintf(help + strlen(help), sizeof help - strlen(help), "%s%s", help[0] ? "   " : "",
               n ? pick_item_help(d, list[d->mtx.psel]) : "no match");
    }
    desk_page_help(v, help);
  } else if (!rt) desk_page_help(v, "Add a route");
  else if (d->mtx.cell == 0) desk_page_help(v, SRC_TABLE[fez_clamp(rt->src, 0, SRC_COUNT - 1)].help);
  else if (d->mtx.cell == 1) desk_page_help(v, regview_help(dst_name(d, rt->dst)));
  else if (d->mtx.mode == MTX_ADJUST)
    desk_page_help(v, desk_buttons(d) ? "ADJUSTING: Left/Right, Y coarse, A done"
                                      : "ADJUSTING: Left/Right, Shift coarse, Enter done");
  else if (regview_is_pitch(rt->dst)) desk_page_help(v, "Depth in semitones at full source");
  else desk_page_help(v, "Depth, -100% to 100% of the range (typed: %)");
}

/* ---------------------------------------------------------------- keys */

static void stop_entry(Desk *d) {
  d->mtx.mode = MTX_NORMAL;
  entry_clear(&d->mtx.in);
}

static void delete_route(Desk *d, int i) {
  fez_remove_route(d->synth, i);
  if (d->drag.tab == TAB_MATRIX) d->drag.w = 0; /* a drag holds a route's number, and the numbers have just moved */
  d->mtx.row = fez_clamp(d->mtx.row, 0, row_count(d) - 1);
}

static void open_pick(Desk *d, int mode) {
  d->mtx.mode = mode;
  d->mtx.flen = 0;
  d->mtx.filter[0] = '\0';
  d->mtx.psel = 0;
  int list[LIST_MAX], n = pick_filtered(d, list);
  const RouteDef *rt = &d->synth->routes[d->mtx.row];
  int now = mode == MTX_PICK_SRC ? rt->src : rt->dst; /* start on the current choice */
  for (int k = 0; k < n; k++)
    if (pick_item(d, list[k]) == now) d->mtx.psel = k;
}

static void pick_key(Desk *d, int key) {
  FezSynth *s = d->synth;
  int list[LIST_MAX], n = pick_filtered(d, list);
  switch (key) {
  case KEY_UP:
    if (n) d->mtx.psel = (d->mtx.psel + n - 1) % n;
    break;
  case KEY_DOWN:
    if (n) d->mtx.psel = (d->mtx.psel + 1) % n;
    break;
  case KEY_BACKSPACE:
    if (d->mtx.flen > 0) {
      d->mtx.filter[--d->mtx.flen] = '\0';
      d->mtx.psel = 0;
    }
    break;
  case KEY_ESC:
    d->mtx.mode = MTX_NORMAL;
    if (d->mtx.adding) {
      delete_route(d, d->mtx.row);
      d->mtx.adding = 0;
    } /* give up on the new route */
    break;
  case KEY_ENTER:
    if (!n) break;
    if (d->mtx.mode == MTX_PICK_SRC) {
      s->routes[d->mtx.row].src = pick_item(d, list[d->mtx.psel]);
      if (d->mtx.adding) open_pick(d, MTX_PICK_DST);
      else d->mtx.mode = MTX_NORMAL; /* a new route goes on to its destination */
    } else {
      s->routes[d->mtx.row].dst = pick_item(d, list[d->mtx.psel]);
      d->mtx.mode = MTX_NORMAL;
      if (d->mtx.adding) {
        d->mtx.adding = 0;
        d->mtx.cell = 2;
      } /* ...then lands on the weight */
    }
    break;
  default: break;
  }
}

static void step_weight(Desk *d, int dir, int mods) {
  RouteDef *rt = &d->synth->routes[d->mtx.row];
  rt->w = regview_step_weight(rt->w, dir,
                              desk_step_size(mods)); /* a step in proportion to the weight: small weights, small steps */
}

void tab_matrix_key(Desk *d, int key, int mods) {
  FezSynth *s = d->synth;
  if (d->mtx.mode == MTX_PICK_SRC || d->mtx.mode == MTX_PICK_DST) {
    pick_key(d, key);
    return;
  }
  d->mtx.row = fez_clamp(d->mtx.row, 0, row_count(d) - 1);
  int on_route = d->mtx.row < s->nroutes;

  switch (key) {
  case KEY_UP:
  case KEY_DOWN: {
    int n = row_count(d);
    d->mtx.row = (d->mtx.row + n + (key == KEY_DOWN ? 1 : -1)) % n;
    stop_entry(d);
    break;
  }
  case KEY_LEFT:
  case KEY_RIGHT: {
    int dir = key == KEY_RIGHT ? 1 : -1;
    if (d->mtx.mode == MTX_ADJUST && on_route) step_weight(d, dir, mods); /* only while adjusting */
    else {
      d->mtx.cell = fez_clamp(d->mtx.cell + dir, 0, 2);
      stop_entry(d);
    }
    break;
  }
  case KEY_ENTER:
    if (!on_route) { /* the "+" row: make a route and choose its source */
      s->routes[s->nroutes].src = 1;
      s->routes[s->nroutes].dst = d->pars[0];
      s->routes[s->nroutes].w = 0;
      s->nroutes++;
      d->mtx.adding = 1;
      d->mtx.cell = 0;
      open_pick(d, MTX_PICK_SRC);
    } else if (d->mtx.mode == MTX_TYPE) { /* in the units shown: semitones for a pitch route, else percent */
      int w;
      if (regview_parse_weight(s->routes[d->mtx.row].dst, d->mtx.in.buf, &w)) s->routes[d->mtx.row].w = w;
      else desk_say(d, "NOT A WEIGHT");
      stop_entry(d);
    } else if (d->mtx.cell == 0) open_pick(d, MTX_PICK_SRC);
    else if (d->mtx.cell == 1) open_pick(d, MTX_PICK_DST);
    else { /* weight: start or stop adjusting */ d->mtx.mode = d->mtx.mode == MTX_ADJUST ? MTX_NORMAL : MTX_ADJUST;
      desk_say(d, d->mtx.mode == MTX_ADJUST ? (desk_buttons(d) ? "ADJUSTING: Left/Right, A when done"
                                                               : "ADJUSTING: Left/Right change, Enter when done")
                                            : "WEIGHT RELEASED");
    }
    break;
  case KEY_ESC: stop_entry(d); break;
  case KEY_BACKSPACE:
    if (d->mtx.mode == MTX_TYPE) {
      entry_backspace(&d->mtx.in);
      if (!d->mtx.in.editing) stop_entry(d);
    } else if (on_route) {
      delete_route(d, d->mtx.row);
      stop_entry(d);
      desk_say(d, "ROUTE DELETED");
    }
    break;
  case KEY_DELETE:
    if (on_route) {
      delete_route(d, d->mtx.row);
      stop_entry(d);
      desk_say(d, "ROUTE DELETED");
    }
    break;
  default: break;
  }
}

/* ---------------------------------------------------------------- a finger */

void tab_matrix_tap(Desk *d, int x, int y) {
  FezSynth *s = d->synth;
  if (d->list.tab != TAB_MATRIX || !d->list.cw || !d->list.rh) return;
  /* 1) a pick list: a tap on an entry picks it, on the picked one again chooses it, outside the list closes it */
  if (d->mtx.mode == MTX_PICK_SRC || d->mtx.mode == MTX_PICK_DST) {
    int r = (y - d->list.y) / d->list.rh;
    if (x < d->list.x || x >= d->list.x + d->list.bar_w || y < d->list.y || r >= d->list.rows) {
      pick_key(d, KEY_ESC);
      return;
    }
    static int rows[2 * LIST_MAX];
    int list[LIST_MAX], sel_row, n = pick_filtered(d, list);
    int nr = pick_rows(d, list, n, rows, &sel_row), code = d->list.top + r < nr ? rows[d->list.top + r] : -1;
    if (code < 0) return;                            /* a heading is not an entry */
    if (code == d->mtx.psel) pick_key(d, KEY_ENTER); /* the picked one again: choose it */
    else d->mtx.psel = code;
    return;
  }
  /* 2) the routes: which one, and which cell (the label's two halves, then the bar and its percent) */
  if (y < d->list.y || x < d->list.x) return;
  int r = (y - d->list.y) / d->list.rh;
  if (r >= d->list.rows) return;
  int i = d->list.top + r, cell = x < d->mtx.dst_x[r] ? 0 : x < d->mtx.bar_x - d->list.cw ? 1 : 2;
  if (i >= row_count(d)) return;
  if (i >= s->nroutes) { /* "+ ADD": picked, then a second tap adds the route */
    if (i == d->mtx.row) tab_matrix_key(d, KEY_ENTER, 0);
    else {
      d->mtx.row = i;
      stop_entry(d);
    }
    return;
  }
  if (i == d->mtx.row && cell == d->mtx.cell && cell < 2 && d->mtx.mode == MTX_NORMAL) {
    tab_matrix_key(d, KEY_ENTER, 0);
    return;
  }
  d->mtx.row = i;
  d->mtx.cell = cell;
  stop_entry(d);
  if (d->list.bar_w && x >= d->mtx.bar_x) { /* the bar: a drag sideways sets the weight (desk_drag) */
    desk_drag_start(d, TAB_MATRIX, -1, d->list.bar_w);
    d->drag.route = i; /* a route's weight, not a register */
    d->drag.from = s->routes[i].w;
    d->drag.span = 65535;
    d->drag.lo = -32768;
    d->drag.hi = 32767;
    d->drag.curve = 3;
  }
}

/* Typed characters: the pick list's filter, or a weight (digits and a leading minus) on the WEIGHT cell. */
void tab_matrix_text(Desk *d, int ch) {
  if (d->mtx.mode == MTX_PICK_SRC || d->mtx.mode == MTX_PICK_DST) {
    if (ch >= 32 && ch <= 126 && d->mtx.flen < (int)sizeof d->mtx.filter - 1) {
      d->mtx.filter[d->mtx.flen++] = (char)ch;
      d->mtx.filter[d->mtx.flen] = '\0';
      d->mtx.psel = 0;
    }
    return;
  }
  if (d->mtx.row >= d->synth->nroutes || d->mtx.cell != 2) return;
  int minus = ch == '-' && d->mtx.in.len == 0;
  int number = (ch >= '0' && ch <= '9') || minus;
  int more = d->mtx.mode == MTX_TYPE &&
             (ch == '.' || ch == '%' || ch == 's' || ch == 't'); /* "12.5", "0.25st": only after a first digit */
  if (number || more) {
    if (d->mtx.mode != MTX_TYPE) entry_clear(&d->mtx.in);
    entry_add(&d->mtx.in, ch, 8);
    d->mtx.mode = MTX_TYPE; /* 8 characters: "-0.25st" */
  }
}
