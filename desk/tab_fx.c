/* The FX tab: the effects at the end of the chain, one page each, switched with [ and ] (or Tab and Shift+Tab), and the
   master level. Every sound, including the buffer's return, goes through them in this order: delay, spring or Fezverb,
   compressor, level.

   DELAY   the output tape delay. The picture is the tape loop itself: the delay line is a ring of 12 s of audio and the
           picture shows what it holds right now. TIME and FEEDBACK are the echo; DAMPING is the lowpass each echo passes
           through (lower = duller); WOBBLE is the tape's wandering speed (it bends the pitch of the echoes); NOISE is
           tape hiss written into the loop, so it builds up with feedback; FREEZE holds the loop's contents for ever;
           MIX is the wet level; INPUT is how much of the dry sound is written to the tape.
   SPRING  the reverb after the delay: a spring tank, or Fezverb (TYPE). MIX, DECAY, TONE and WIDTH shape it.
   LEVEL   the master level, and three meters you can only read: the output's peak (OUT), the AMP register (the
           loudness follower) and the compressor's gain reduction (COMP).

   Keys:  [ ] or Tab / Shift+Tab   next / previous page        Up/Down   choose a setting
          Left/Right   change it (Shift: coarse)               digits, Enter   type a value
          Space or Enter   DELAY: freeze on or off    SPRING: switch between the spring and Fezverb

   Each row is one entry of a table (FxItem). Drawing a row also remembers where it landed (Desk.fx.row), so that a
   finger can find it (tab_fx_tap). */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* What a row is: a bar you set, a two-way selector, or a meter you only read. */
enum { FXK_BAR, FXK_SEL, FXK_METER };
/* Which reading a meter row shows (FxItem.meter). */
enum { FXM_OUT, FXM_AMP, FXM_COMP };

typedef struct {
  const char *label;        /* the row's label */
  int addr;                 /* its register (-1: a meter with no register of its own) */
  int kind;                 /* FXK_ */
  int step, coarse;         /* a Left/Right press and a Shift one (regview_step turns these into tap, held and coarse) */
  int meter;                /* FXK_METER: FXM_ */
  const char *help;         /* a meter's help (a register's comes from the tables); NULL for a register */
  const char *const *names; /* FXK_SEL: the two choices, off first */
} FxItem;

static const char *const FREEZE_NAMES[] = { "off", "FROZEN" };
static const char *const TYPE_NAMES[] = { "SPRING", "FEZVERB" };

static const FxItem DELAY_ITEMS[] = {
  { "TIME",     REG_DLYTIME, FXK_BAR, 128, 2731, 0, NULL, NULL },
  { "FEEDBACK", REG_DLYFB,   FXK_BAR, 512, 4096, 0, NULL, NULL },
  { "DAMPING",  REG_DLYLP,   FXK_BAR, 512, 4096, 0, NULL, NULL },
  { "WOBBLE",   REG_DLYWOB,  FXK_BAR, 512, 4096, 0, NULL, NULL },
  { "NOISE",    REG_DLYNZ,   FXK_BAR, 512, 4096, 0, NULL, NULL },
  { "MIX",      REG_DLYMIX,  FXK_BAR, 512, 4096, 0, NULL, NULL },
  { "INPUT",    REG_DLYIN,   FXK_BAR, 512, 4096, 0, NULL, NULL },
  { "FREEZE",   REG_DLYFRZ,  FXK_SEL, 0, 0, 0, NULL, FREEZE_NAMES },
};
static const FxItem SPRING_ITEMS[] = {
  { "TYPE",  REG_SPRTYPE, FXK_SEL, 0, 0, 0, NULL, TYPE_NAMES },
  { "MIX",   REG_SPRMIX,  FXK_BAR, 512, 4096, 0, NULL, NULL },
  { "DECAY", REG_SPRDEC,  FXK_BAR, 512, 4096, 0, NULL, NULL },
  { "TONE",  REG_SPRTONE, FXK_BAR, 512, 4096, 0, NULL, NULL },
  { "WIDTH", REG_SPRWID,  FXK_BAR, 512, 4096, 0, NULL, NULL },
};
static const FxItem LEVEL_ITEMS[] = {
  { "LEVEL", REG_LEVEL, FXK_BAR,   512, 4096, 0, NULL, NULL },
  { "OUT",   -1,        FXK_METER, 0, 0, FXM_OUT,  "The output's recent peak level (read only)", NULL },
  { "AMP",   REG_AMP,   FXK_METER, 0, 0, FXM_AMP,  NULL, NULL },
  { "COMP",  -1,        FXK_METER, 0, 0, FXM_COMP, "How far the compressor turns the sound down (read only)", NULL },
};

static const char *const PAGE_NAMES[FX_PAGES] = { "DELAY", "SPRING", "LEVEL" };

static const FxItem *items_of(int sub, int *n) {
  switch (sub) {
    case FX_DELAY:  *n = (int)(sizeof DELAY_ITEMS / sizeof DELAY_ITEMS[0]);   return DELAY_ITEMS;
    case FX_SPRING: *n = (int)(sizeof SPRING_ITEMS / sizeof SPRING_ITEMS[0]); return SPRING_ITEMS;
    default:        *n = (int)(sizeof LEVEL_ITEMS / sizeof LEVEL_ITEMS[0]);   return LEVEL_ITEMS;
  }
}

/* ---------------------------------------------------------------- reading */

/* The compressor's gain reduction, 0 (none) to 1: the same formula as the compressor in core/audio.c (above 0.3162 the
   gain is over^(1/8) / over, where over is the envelope in units of the threshold). Read without the audio lock, as the
   tape picture does: one stale number does no harm. */
static double comp_reduction(const Desk *d) {
  double over = d->synth->audio.comp_env / 0.3162;
  double gain = over > 1.0 ? pow(over, 0.125) / over : 1.0;
  return 1.0 - gain;
}

/* A meter row's reading, 0..1. */
static double meter_value(const Desk *d, int meter) {
  switch (meter) {
    case FXM_OUT: return d->peak > 1 ? 1 : d->peak;
    case FXM_AMP: return fez_reg_read(d->synth, REG_AMP) / 32767.0;
    default:      return comp_reduction(d);
  }
}

/* The words for a row's value: its register in friendly units, or a meter's reading. */
static void value_text(const Desk *d, const FxItem *it, char *out, size_t n) {
  if (it->kind == FXK_METER) {
    if (it->meter == FXM_COMP) {
      double red = comp_reduction(d);                          /* the gain is 1 - red; in decibels that is 20 log10 of it (below 0) */
      if (red < 0.0005) snprintf(out, n, "0.0 dB");
      else snprintf(out, n, "%.1f dB", 20.0 * log10(1.0 - red));
    }
    else snprintf(out, n, "%d%%", (int)(meter_value(d, it->meter) * 100 + 0.5));
  } else regview_fmt_param(out, n, it->addr, regview_pget(d->synth, it->addr));
}

/* The register's help line, for the status line. */
static const char *item_help(const FxItem *it) {
  if (it->help) return it->help;
  for (int i = 0; i < NAME_COUNT; i++)
    if (NAME_TABLE[i].addr == it->addr) return regview_help(NAME_TABLE[i].name);
  return NULL;
}

/* ---------------------------------------------------------------- drawing */

/* The tape loop, live, in one ink. The delay line is a ring of 12 s of audio (DLY_SAMPLES); the picture is that ring,
   drawn left to right, so what you see is what the loop holds right now. The shaded band runs from the read head forward
   to the write head: the echo on its way round. The read head is a thin line, the write head a thicker one (dim when the
   loop is frozen and the write head has stopped). Wobble makes the read head waver, turning TIME slides it, and hiss shows
   as fuzz on the flat line. Like the buffer page, it reads the audio side's memory directly (without the audio lock). */
static void draw_tape(Desk *d, UiPage *p, UiRect pn, int frozen) {
  const Audio *a = &d->synth->audio;
  int sc = p->s, x0 = pn.x + 2 * sc, y0 = pn.y + 2 * sc, w = pn.w - 4 * sc, h = pn.h - 4 * sc, mid = y0 + h / 2;
  /* 1) the loop span: from the read head forward to the write head, wrapping round the end of the ring */
  int wx = (int)((double)a->dly_w / DLY_SAMPLES * (w - 1)), rx = (int)(a->dly_rp / DLY_SAMPLES * (w - 1));
  if (rx <= wx) gfx_fill(p->cv, x0 + rx, y0, wx - rx + 1, h, gfx_colour(COL_LINE));
  else { gfx_fill(p->cv, x0 + rx, y0, w - rx, h, gfx_colour(COL_LINE)); gfx_fill(p->cv, x0, y0, wx + 1, h, gfx_colour(COL_LINE)); }
  /* 2) the audio: each column shows the smallest and largest sample among the ring samples that fall in it */
  gfx_fill(p->cv, x0, mid, w, 1, gfx_colour(COL_DIM));
  for (int col = 0; col < w; col++) {
    int i0 = (int)((long long)col * DLY_SAMPLES / w), i1 = (int)((long long)(col + 1) * DLY_SAMPLES / w);
    float lo, hi;
    desk_wave_column(a->dly, i0, i1 < DLY_SAMPLES ? i1 : DLY_SAMPLES, &lo, &hi);
    int y_top = mid - (int)(fminf(hi, 1) * (h / 2 - 1)), y_bot = mid - (int)(fmaxf(lo, -1) * (h / 2 - 1));
    gfx_fill(p->cv, x0 + col, y_top, 1, y_bot - y_top + 1, gfx_colour(COL_FG));
  }
  /* 3) the heads (a head at the very end must not be drawn past the picture) */
  int rxc = rx > w - sc ? w - sc : rx, wxc = wx > w - 2 * sc ? w - 2 * sc : wx;
  gfx_fill(p->cv, x0 + rxc, y0, sc, h, gfx_colour(COL_FG));
  gfx_fill(p->cv, x0 + wxc, y0, 2 * sc, h, gfx_colour(frozen ? COL_DIM : COL_FG));
}

/* Draw row i of the page and remember where it landed (for a finger). `i` is the row's number on the page (the selection). */
static void draw_item(Desk *d, UiPage *p, int sub, int i, const FxItem *it) {
  char text[32];
  int sel = i == d->fx.sel[sub], typing = sel && d->fx.in.editing && it->kind == FXK_BAR;
  value_text(d, it, text, sizeof text);
  if (typing) snprintf(text, sizeof text, "%s_", d->fx.in.buf);
  UiRect r = ui_row(p, it->label, it->kind == FXK_SEL ? NULL : text, sel ? UI_SEL : UI_PLAIN);
  FxRow *row = &d->fx.row[i];
  row->y = r.y; row->h = r.h; row->x = r.x; row->w = r.w; row->addr = it->addr; row->kind = it->kind;
  if (it->kind == FXK_BAR) {
    int a = it->addr;
    double now = UI_NO_NOW;
    /* where modulation has put the value now (not LEVEL: it is not in the register file, so eff means nothing there) */
    if (a != REG_LEVEL && d->synth->param_index[a] >= 0 && d->synth->eff[a] != d->synth->mem[a]) now = d->synth->eff[a] / 32767.0;
    ui_bar(p, r, regview_pget(d->synth, a) / 32767.0, now, 0);
  } else if (it->kind == FXK_SEL) {
    int on = regview_pget(d->synth, it->addr) >= 16384;
    ui_selector(p, r, it->names, 2, 1u << on);
    for (int c = 0; c < 2; c++) { UiRect cell = ui_selector_cell(p, r, 2, c); row->cx[c] = cell.x; row->cw[c] = cell.w; }
  } else ui_meter(p, r, meter_value(d, it->meter), UI_NO_NOW, 0);
}

/* The rows of a page's table from `first`, `count` of them. In a tile too short for them all, the rows above the selected one
   scroll off (it is always on show); a row not drawn keeps h = 0 in Desk.fx.row, so a finger never finds it. */
static void draw_items(Desk *d, UiPage *p, int sub, const FxItem *items, int first, int count) {
  int room = (p->bottom - p->y) / p->pitch;
  if (room < 1) room = 1;
  int skip = d->fx.sel[sub] - first - room + 1;                 /* how many rows must go for the selected one to fit */
  if (skip < 0) skip = 0;
  if (skip > count - 1) skip = count - 1;
  for (int i = first + skip; i < first + count; i++) draw_item(d, p, sub, i, &items[i]);
}

/* The page's tab bar: DELAY SPRING LEVEL, indented under the main bar, each name's span noted for a finger. */
static void draw_sub_tabs(Desk *d, UiPage *p) { ui_sub_tabs(p, PAGE_NAMES, FX_PAGES, d->fx.sub, &d->fx.tabs); }

/* DELAY: the tape picture in a panel, then the settings. The picture takes the height the rows leave (at most 6 text rows).
   A short tile or a small screen shrinks it first. Without room for 2 text rows it is left out, with its BUFFER heading, so
   no setting is ever the one to go. The handheld has neither heading: the sub-tab already names the page, and the FREEZE
   row already says when it is frozen, so the two rows go to the picture. */
static void draw_delay(Desk *d, UiPage *p) {
  int n; const FxItem *items = items_of(FX_DELAY, &n);
  int frozen = d->synth->eff[REG_DLYFRZ] >= 16384;
  /* 1) what the rest of the page needs: the DELAY heading and a gap (desktop only), every row, and the air under the panel */
  int need = (d->handheld ? 0 : p->pitch + p->ch) + n * p->pitch + 2 * p->s;
  int heading = d->handheld ? 0 : p->pitch;
  int ph = p->bottom - p->y - heading - need;
  if (ph > 6 * p->ch) ph = 6 * p->ch;
  /* 2) the picture, if it fits */
  if (ph >= 2 * p->ch) {
    if (!d->handheld) ui_group(p, "BUFFER", frozen ? "FROZEN" : "0 - 12.0 s");
    UiRect pn = ui_take(p, ph);
    ui_panel(p, pn);
    draw_tape(d, p, pn, frozen);
    if (!d->handheld) ui_gap(p);
  }
  /* 3) the settings */
  if (!d->handheld) ui_group(p, "DELAY", NULL);
  draw_items(d, p, FX_DELAY, items, 0, n);
}

static void draw_spring(Desk *d, UiPage *p) {
  int n; const FxItem *items = items_of(FX_SPRING, &n);
  ui_group(p, d->synth->mem[REG_SPRTYPE] >= 16384 ? "FEZVERB" : "SPRING", NULL);
  draw_items(d, p, FX_SPRING, items, 0, n);
}

static void draw_level(Desk *d, UiPage *p) {
  int n; const FxItem *items = items_of(FX_LEVEL, &n);
  ui_group(p, "OUTPUT", NULL);
  draw_items(d, p, FX_LEVEL, items, 0, 1);
  ui_gap(p);
  ui_group(p, "METERS", "read only");
  draw_items(d, p, FX_LEVEL, items, 1, n - 1);
}

void tab_fx_draw(Desk *d, View *v) {
  UiPage p;
  ui_begin_view(&p, v);
  int n; const FxItem *items = items_of(d->fx.sub, &n);
  if (d->fx.sel[d->fx.sub] >= n) d->fx.sel[d->fx.sub] = n - 1;
  d->fx.nrow = n;
  memset(d->fx.row, 0, sizeof d->fx.row);                       /* rows drawn below say where they are; the rest stay unfindable */
  draw_sub_tabs(d, &p);
  if (d->fx.sub == FX_DELAY) draw_delay(d, &p);
  else if (d->fx.sub == FX_SPRING) draw_spring(d, &p);
  else draw_level(d, &p);
  desk_page_help(v, item_help(&items[d->fx.sel[d->fx.sub]]));
}

/* ---------------------------------------------------------------- keys */

static void turn_page(Desk *d, int step) {                     /* step +1 or -1, wrapping */
  d->fx.sub = (d->fx.sub + step + FX_PAGES) % FX_PAGES;
  entry_clear(&d->fx.in);
}

/* The page's main action: freeze the tape, or switch between the spring and Fezverb. The register is on at 16384 or more
   and set to 0 or 32767. */
static void action(Desk *d) {
  int addr = d->fx.sub == FX_DELAY ? REG_DLYFRZ : d->fx.sub == FX_SPRING ? REG_SPRTYPE : -1;
  if (addr >= 0) fez_reg_write(d->synth, addr, fez_reg_read(d->synth, addr) >= 16384 ? 0 : 32767);
}

void tab_fx_key(Desk *d, int key, int mods) {
  int n; const FxItem *items = items_of(d->fx.sub, &n);
  int *sel = &d->fx.sel[d->fx.sub];
  const FxItem *it = &items[*sel];
  switch (key) {
    case KEY_TAB:  turn_page(d, mods & MOD_SHIFT ? -1 : 1); break;
    case KEY_UP:   *sel = (*sel + n - 1) % n; entry_clear(&d->fx.in); break;
    case KEY_DOWN: *sel = (*sel + 1) % n; entry_clear(&d->fx.in); break;
    case KEY_LEFT: case KEY_RIGHT: {
      int dir = key == KEY_RIGHT ? 1 : -1;
      entry_clear(&d->fx.in);
      if (it->kind == FXK_SEL) fez_reg_write(d->synth, it->addr, dir > 0 ? 32767 : 0);     /* right: the second choice, left: the first */
      else if (it->kind == FXK_BAR) {
        int v = regview_pget(d->synth, it->addr);
        regview_write(d->synth, it->addr, fez_clamp(v + dir * regview_step(it->step, it->coarse, desk_step_size(mods)), 0, 32767));
      }
      break;
    }
    case KEY_ENTER:
      if (d->fx.in.editing) {
        if (it->kind == FXK_BAR) {                                      /* typed in the units shown: "50" is 50%, "1.5s" a second and a half */
          int raw;
          if (regview_has_units(d->synth, it->addr) && regview_parse_param(d->synth, it->addr, d->fx.in.buf, &raw)) regview_write(d->synth, it->addr, raw);
          else if (regview_has_units(d->synth, it->addr)) desk_say(d, "NOT A VALUE IN THE UNITS SHOWN");
          else regview_write(d->synth, it->addr, fez_clamp(atoi(d->fx.in.buf), 0, 32767));
        }
        entry_clear(&d->fx.in);
      }
      else action(d);
      break;
    case KEY_ESC: entry_clear(&d->fx.in); break;
    case KEY_BACKSPACE: entry_backspace(&d->fx.in); break;
    default: break;
  }
}

void tab_fx_text(Desk *d, int ch) {
  int n; const FxItem *items = items_of(d->fx.sub, &n);
  if (ch == '[' || ch == ']') { turn_page(d, ch == ']' ? 1 : -1); return; }
  int bar = items[d->fx.sel[d->fx.sub]].kind == FXK_BAR;
  if (bar && ((ch >= '0' && ch <= '9') || ((ch == '.' || ch == '%' || isalpha(ch)) && d->fx.in.editing))) entry_add(&d->fx.in, ch, 8);   /* a number, then its unit: "1.5s", "200ms", "2k" */
  else if (ch == ' ' && !d->fx.in.editing) action(d);
}

/* ---------------------------------------------------------------- fingers */

/* A finger: on a page name, that page; on a row, select it; on a bar, start a drag of its register (desk_drag); on one
   choice of a selector, make that choice. */
void tab_fx_tap(Desk *d, int x, int y) {
  int tab = ui_sub_tab_at(&d->fx.tabs, x, y);
  if (tab >= 0) { d->fx.sub = tab; entry_clear(&d->fx.in); return; }
  if (y >= d->fx.tabs.y && y < d->fx.tabs.y + d->fx.tabs.h) return;
  for (int i = 0; i < d->fx.nrow; i++) {
    const FxRow *row = &d->fx.row[i];
    if (y < row->y || y >= row->y + row->h) continue;
    d->fx.sel[d->fx.sub] = i;
    entry_clear(&d->fx.in);
    if (row->kind == FXK_BAR) {
      d->drag.tab = TAB_FX; d->drag.addr = row->addr; d->drag.route = -1; d->drag.from = regview_pget(d->synth, row->addr);
      d->drag.w = row->w; d->drag.span = 32767; d->drag.lo = 0; d->drag.hi = 32767; d->drag.snap = 1;
    } else if (row->kind == FXK_SEL) {
      for (int c = 0; c < 2; c++) if (x >= row->cx[c] && x < row->cx[c] + row->cw[c]) fez_reg_write(d->synth, row->addr, c ? 32767 : 0);
    }
    return;
  }
}
