/* The DEVICES tab: the virtual machines that make things happen on their own. One page per device, switched with [ and ].

   LORENZ    three numbers (X, Y, Z) that swirl forever and never repeat. The picture is X across and Z up: the famous
             butterfly. RATE sets the speed, RHO how wild it is; X crossing zero triggers the blocks in BLOCKS.
   CELLULAR  16 cells in a ring. Each generation a cell becomes 0 or 1 from itself and its two neighbours, by the bits of
             RULE. The picture is the history: the newest generation at the bottom, older ones above it. The automaton
             only moves when something steps it (a block writing CASTEP, or Space here). A "birth" in the TAP column
             triggers the blocks in BLOCKS.
   TURING    a ring of bits that is read, sometimes flipped, and fed back in. The picture is its history, newest at the
             bottom; the bits slide left each step. CHANCE 0 repeats forever, 50 percent is random. It steps when a
             pulser in PULSERS fires, or on Space.
   QUANTISER a piano keyboard: the keys lit are the notes of the scale over the root. When ON, the pitch the voice hears
             snaps to the nearest lit key. The PITCH register itself is left alone.

   KEYS      (drawn in tab_play.c, with STICKS and the gamepad) the computer keyboard as a piano (tracker layout, two rows). Hold a key and the voice sounds; let go and it
             falls over REL. Newest key wins; letting go of it returns to the one before. The picture is the notes you
             played, scrolling left. OCTAVE moves the bottom key (C3 by default); every key press triggers the blocks in
             BLOCKS, so blocks can react to playing. Registers KBNOTE, KBGATE, KBOCT, KBBLK; matrix source KB.

   Keys:  ] / [  or  Tab / Shift+Tab   next / previous device       Up/Down      choose a setting
          Left/Right        change it (Shift: coarse)    digits, Enter  type a value (not on KEYS: digits are notes there)
          Enter on BLOCKS   open the pop-up that chooses which blocks the device triggers (trigpick.c)
          Space or Enter    CELLULAR: one generation     LORENZ: restart from a new point
                            QUANTISER: switch on/off     TURING: one step
          CELLULAR n: random row, c: one cell in the middle     LORENZ r: restart     TURING n: random bits
          KEYS: Space or Enter lets go of every key     K L ; '  press pads 0 to 3 (Shift: choose a pad's blocks)

   The pictures are recorded here, not in the core: once a frame we note what the devices look like now. If the
   automaton takes several steps within one frame, each is drawn (the core keeps the last FEZ_RING = 16 rows; if more run
   in one frame the oldest are lost). */
#include "ui.h"
#include "scales.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const Setting CA_SETTINGS[] = {
    {"RULE",   REG_CARULE, 1, 16},
    {"TAP",    REG_CATAP,  1, 4 },
    {"BLOCKS", REG_CABLK,  0, 0 }
}; /* a set of blocks: Enter opens the pop-up */
static const Setting LZ_SETTINGS[] = {
    {"RATE",   REG_LZRATE, 512, 4096},
    {"RHO",    REG_LZRHO,  512, 4096},
    {"BLOCKS", REG_LZBLK,  0,   0   }
};
static const Setting QT_SETTINGS[] = {
    {"ON",     REG_QON,    1,   1   },
    {"QSCALE", REG_QSCALE, 1,   1   },
    {"ROOT",   REG_QROOT,  256, 1792}
}; /* ROOT: a semitone, or a fifth with Shift */
static const Setting TM_SETTINGS[] = {
    {"CHANCE",  REG_TMCHANCE, 512, 4096},
    {"LEN",     REG_TMLEN,    1,   4   },
    {"PULSERS", REG_TMPUL,    1,   1   }
};
static const char *const DEVICE_NAMES[DEV_COUNT] = {
    [DEV_CELLULAR] = "CELLULAR", [DEV_LORENZ] = "LORENZ", [DEV_QUANTISER] = "QUANTISER",
    [DEV_TURING] = "TURING",     [DEV_KEYS] = "KEYS",     [DEV_STICK] = "LEFT STICK"};

static const Setting KB_SETTINGS[] = {
    {"OCTAVE", REG_KBOCT,   1,   1   }, /* the rows are in the order the KEYS page draws them (tab_play.c) */
    {"TYPE",   REG_KBTYPE,  1,   1   },
    {"COLOUR", REG_KBCOL,   1,   4   }, /* chromatic, or the white keys play a colour */
    {"ROOT",   REG_KBROOT,  256, 1792}, /* the colour's first step: a semitone, or a fifth with Shift */
    {"MODE",   REG_KBMODE,  1,   1   },
    {"GLIDE",  REG_GLIDE,   512, 4096}, /* portamento, whatever plays the note */
    {"SWELL",  REG_KBSWELL, 50,  500 }, /* the swell's time, in ms */
    {"BLOCKS", REG_KBBLK,   0,   0   }
};
static const Setting STK_SETTINGS[] = {
    {"TYPE",   REG_STKTYPE,  1,   1   },
    {"SCALE",  REG_STKSCALE, 1,   4   }, /* SCALE: a scale number, or 0..15 for colours (see setting_hi) */
    {"ROOT",   REG_STKROOT,  256, 1792},
    {"MODE",   REG_STKMODE,  1,   1   }, /* ROOT: a semitone, or a fifth with Shift */
    {"GLIDE",  REG_GLIDE,    512, 4096}, /* portamento, whatever plays the note */
    {"BLOCKS", REG_KBBLK,    0,   0   }, /* the keyboard's set: keys and stick share it. Not on the handheld: see settings_of */
    {"SWELL",  REG_STKSWELL, 50,  500 }  /* the D-pad's swell time, in ms. Kept last: see settings_of */
};

/* The stick's rows, without those that are not on show, copied to rows; returns how many. BLOCKS is left out on the
   handheld's small screen, which has no room for it (it is in the menu there: A_STICKS in pad.c). SWELL does nothing
   outside swell mode, so there it is left out. */
static int stick_settings(const Desk *d, Setting *rows) {
  int n = 0, small = d->handheld && !d->tablet, swell = fez_reg_read(d->synth, REG_STKMODE) == 1;
  for (int i = 0; i < (int)(sizeof STK_SETTINGS / sizeof STK_SETTINGS[0]); i++) {
    int a = STK_SETTINGS[i].addr;
    if ((a == REG_KBBLK && small) || (a == REG_STKSWELL && !swell)) continue;
    rows[n++] = STK_SETTINGS[i];
  }
  return n;
}

/* A device page's rows, and how many it shows now. SWELL is the stick's last row, so if it was the picked row when the
   mode changed, the pick moves up to the row above. */
const Setting *settings_of(Desk *d, int sub, int *n) {
  static const Setting *const TABLE[DEV_COUNT] = {[DEV_CELLULAR] = CA_SETTINGS,
                                                  [DEV_LORENZ] = LZ_SETTINGS,
                                                  [DEV_QUANTISER] = QT_SETTINGS,
                                                  [DEV_TURING] = TM_SETTINGS,
                                                  [DEV_KEYS] = KB_SETTINGS}; /* (the stick's: stick_settings) */
  /* counted from the tables themselves, so adding a setting to a table cannot leave a stale number here */
  static const int COUNT[DEV_COUNT] = {[DEV_CELLULAR] = (int)(sizeof CA_SETTINGS / sizeof CA_SETTINGS[0]),
                                       [DEV_LORENZ] = (int)(sizeof LZ_SETTINGS / sizeof LZ_SETTINGS[0]),
                                       [DEV_QUANTISER] = (int)(sizeof QT_SETTINGS / sizeof QT_SETTINGS[0]),
                                       [DEV_TURING] = (int)(sizeof TM_SETTINGS / sizeof TM_SETTINGS[0]),
                                       [DEV_KEYS] = (int)(sizeof KB_SETTINGS / sizeof KB_SETTINGS[0])};
  static Setting stick_rows[sizeof STK_SETTINGS / sizeof STK_SETTINGS[0]]; /* filled afresh on each call */
  *n = sub == DEV_STICK ? stick_settings(d, stick_rows) : COUNT[sub];
  if (d->dev.sel[sub] >= *n) d->dev.sel[sub] = *n - 1;
  return sub == DEV_STICK ? stick_rows : TABLE[sub];
}

/* ---------------------------------------------------------------- recording (once a frame) */

/* Add a row to a history; the oldest falls off when full. A row the same as the last is added only if `always` (it came from a
   step): a dead row, or one the rule leaves alone, still scrolls the picture when stepped. */
static void push_history(uint16_t *hist, int *n, uint16_t row, int always) {
  if (!always && *n > 0 && hist[*n - 1] == row) return;
  if (*n == CA_HIST) {
    memmove(hist, hist + 1, (CA_HIST - 1) * sizeof row);
    (*n)--;
  }
  hist[(*n)++] = row;
}

/* Draw every generation the core ran since the last look (it keeps the last FEZ_RING of them: more than that in one frame and the
   oldest are lost), then the row as it is now, in case something else changed it (a block writing CAROW, a random row, a load). */
static void record(uint16_t *hist, int *n, const int *ring, unsigned gen, unsigned *seen, int now) {
  unsigned from = gen - *seen > FEZ_RING ? gen - FEZ_RING : *seen;
  for (unsigned g = from; g != gen; g++) push_history(hist, n, (uint16_t)ring[g % FEZ_RING], 1);
  *seen = gen;
  push_history(hist, n, (uint16_t)now, 0);
}

void devices_watch(Desk *d) {
  FezSynth *s = d->synth;
  record(d->dev.ca_hist, &d->dev.ca_n, s->ca.hist, s->ca.gen, &d->dev.ca_gen, s->ca.row);
  record(d->dev.tm_hist, &d->dev.tm_n, s->tm.hist, s->tm.steps, &d->dev.tm_gen, s->tm.bits);
  d->dev.lz_x[d->dev.lz_head] = fez_reg_read(s, REG_LZX);
  d->dev.lz_z[d->dev.lz_head] = fez_reg_read(s, REG_LZZ);
  d->dev.lz_head = (d->dev.lz_head + 1) % LZ_HIST;
  if (d->dev.lz_n < LZ_HIST) d->dev.lz_n++;
  /* the keyboard's trace: the note held this frame, or -1. Shifting 480 bytes a frame is nothing. */
  if (d->dev.kb_n == KB_HIST) {
    memmove(d->dev.kb_hist, d->dev.kb_hist + 1, KB_HIST - 1);
    d->dev.kb_n--;
  }
  int swelling = d->keys.swell > 0; /* swell mode plays no notes (KBGATE stays 0): trace PITCH while it sounds */
  d->dev.kb_hist[d->dev.kb_n++] = (int8_t)(s->mem[REG_KBGATE] ? s->mem[REG_KBNOTE] / 256
                                           : swelling         ? (s->mem[REG_PITCH] + 128) / 256
                                                              : -1);
}

/* ---------------------------------------------------------------- drawing */

/* ---------------------------------------------------------------- the toolkit pages (LORENZ, CELLULAR, TURING, QUANTISER)

   Each page is a picture and a few rows, drawn with the toolkit (ui.c). Wide desktop tiles put the picture on the left
   and the rows beside it, at a fixed width, so a bigger tile means a bigger picture; everything else (narrow tiles, the handheld, the tablet) puts the picture on top and the rows
   under it. The picture shrinks before any row is dropped, and where there is not even room for the group headings they
   go first, then the picture. Rows are the page's Settings (so the selection, the keys and the deck work as they always
   have) plus a few that only show something (outputs) or do something when touched (RESTART, STEP). */

/* The words a setting's value shows beside its control: the number, or what it means when that is short. */
static void value_text(const Desk *d, int addr, int val, char *out, size_t n) {
  if (addr == REG_LZRATE) snprintf(out, n, "%.1f/s", lz_units_per_sec(val));
  else if (addr == REG_LZRHO) snprintf(out, n, "%.1f", lz_rho(val));
  else if (addr == REG_QSCALE) snprintf(out, n, "%s", fez_scale_name(val));
  else if (addr == REG_QROOT) regview_fmt_note(out, n, val);
  else if (addr == REG_TMCHANCE) { /* how random it is (see setting_extra): 0 at both ends */
    int rnd = (int)(100.0 - abs(val - 16384) * 100.0 / 16384 + 0.5);
    if (rnd <= 0) snprintf(out, n, "%s", val < 16384 ? "locked" : "lock x2");
    else snprintf(out, n, "%d%%", rnd);
  } else snprintf(out, n, "%d", val);
  (void)d;
}

/* Setting i of the page as a row, with the control that suits it: the 8x2 glyph for a set of blocks, buttons for a switch,
   four blocks for the Turing machine's pulser mask, otherwise a bar (with a tick where modulation has put the value now).
   Records where the row and its control are, for a finger. */
static void setting_row(Desk *d, UiPage *p, int sub, int i) {
  static const char *const PULSER_LABELS[NUM_PULSERS] = {"P0", "P1", "P2", "P3"};
  int n;
  const Setting *st = settings_of(d, sub, &n);
  const Setting *t = &st[i];
  FezSynth *s = d->synth;
  int a = t->addr, val = fez_reg_read(s, a), sel = i == d->dev.sel[sub], top = p->y;
  const char *const *names;
  int nchoice = regview_choices(a, &names), typing = sel && d->dev.in.editing;
  char text[32] = "";
  if (typing) snprintf(text, sizeof text, "%s_", d->dev.in.buf);
  else if (!fez_is_trigger_set(a) && !nchoice && a != REG_TMPUL) value_text(d, a, val, text, sizeof text);
  UiRect r = ui_row(p, t->name, text, sel ? UI_SEL : UI_PLAIN);
  d->dev.band[i] = (Hit){p->label_x, top, p->x + p->w - p->label_x, p->pitch};
  if (fez_is_trigger_set(a)) {
    ui_block_set(p, r.x, r.y, r.h, (unsigned)val & 0xffff);
    r.w = ui_block_set_w(p);
  } else if (nchoice) ui_selector(p, r, names, nchoice, 1u << regview_choice_of(a, val));
  else if (a == REG_TMPUL) {
    r.w = ui_blocks_width(p, NUM_PULSERS, PULSER_LABELS);
    ui_blocks(p, r, NUM_PULSERS, PULSER_LABELS, (unsigned)val, -1);
  } else if (a == REG_QSCALE) {
    /* the scale as its twelve semitones above the root: a cell is lit where the scale has a note. (Not draggable: most
       numbers between 0 and 255 are not scales; Left and Right walk the list.) */
    ui_semitones(p, r, (unsigned)fez_scale_mask(val));
    r.w = 0;
  } else {
    double now = UI_NO_NOW;
    if (s->param_index[a] >= 0 && a != REG_GATE && s->eff[a] != s->mem[a]) now = regview_bar(a, s->eff[a]);
    ui_bar(p, r, regview_bar(a, val), now, 0);
  }
  d->dev.ctl[i] = ui_hit(r);
}

/* A row that does something when touched: a button at the start of the control column, noted for a finger. */
static void button_row(Desk *d, UiPage *p, const char *label) {
  UiRect r = ui_row(p, NULL, NULL, UI_PLAIN);
  r.w = ((int)strlen(label) + 3) * p->cw;
  ui_button(p, r, label, 0);
  d->dev.button = ui_hit(r);
}

/* A row that only shows something: a meter (bipolar for X, Y and Z) with its number, or just words. */
static void meter_row(UiPage *p, const char *label, double value, int bipolar, const char *text) {
  UiRect r = ui_row(p, label, text, UI_PLAIN);
  ui_meter(p, r, value, UI_NO_NOW, bipolar);
}

/* ---- the layout: a picture, and where the rows go */

typedef struct {
  UiRect pic;   /* the picture's place (h 0: none: there is no room) */
  UiPage rows;  /* where the rows go: beside the picture, or the page itself below it */
  int headings; /* draw the group headings (rows are laid out for them) */
} Split;

#define ROWS_MIN_COLS 40 /* beside the picture, the rows need at least this many columns */
#define ROWS_MAX_COLS 44 /* and never take more: a wider tile grows the picture instead */

/* Share what is left of the page. nrows rows and nheads headings (with their gaps) must fit; the picture gets the rest.
   square (never on the handheld): when the tile is wide enough for a square picture (up to max_h pixels) and
   ROWS_MIN_COLS of rows, the picture goes on the left and takes all the width the rows leave, at the page's full height.
   Otherwise it goes on top, up to max_h pixels, or half the page where that is more (square pages only). */
static Split split_page(Desk *d, UiPage *p, int nrows, int nheads, int max_h, int square, const char *pic_group) {
  Split sp;
  memset(&sp, 0, sizeof sp);
  int avail = p->bottom - p->y;
  if (square && !d->handheld) {
    int side = avail < max_h ? avail : max_h, right = p->x + p->w + p->cw, gap = 2 * p->cw;
    if (p->w - side - gap >= ROWS_MIN_COLS * p->cw && side >= 6 * p->ch) {
      int pic_w = p->w - ROWS_MAX_COLS * p->cw - gap;
      if (pic_w < side) pic_w = side; /* not yet room for the widest rows: they take what the square leaves */
      sp.pic.x = p->x;
      sp.pic.y = p->y;
      sp.pic.w = pic_w; /* the picture centres itself in this */
      sp.pic.h = avail;
      int x0 = p->x + pic_w + gap;
      ui_begin(&sp.rows, d, x0, p->y, right - x0, avail);
      sp.headings = nrows * p->pitch + (nheads - 1) * p->pitch + (nheads - 2) * p->ch <= avail;
      return sp;
    }
  }
  /* on top: the heading for the picture (if headings), the picture, the rows */
  if (square && !d->handheld && max_h < avail / 2) max_h = avail / 2;
  for (sp.headings = !d->handheld;; sp.headings = 0) {
    int rows_h = nrows * p->pitch + (sp.headings ? nheads * p->pitch + (nheads - 1) * p->ch : 0);
    int pic_h = avail - rows_h - 2 * p->s;
    if (pic_h > max_h) pic_h = max_h;
    if (pic_h >= 3 * p->ch || !sp.headings) {
      if (pic_h < 3 * p->ch) pic_h = 0;
      if (sp.headings && pic_group) { ui_group(p, pic_group, NULL); }
      sp.pic.x = p->x;
      sp.pic.y = p->y;
      sp.pic.w = p->w;
      sp.pic.h = pic_h;
      p->y += pic_h ? pic_h + 2 * p->s : 0;
      if (sp.headings && pic_h) ui_gap(p);
      sp.rows = *p;
      return sp;
    }
  }
}

/* A group heading, if the page has them; the gap above it unless it is the first thing. */
static void heading(UiPage *p, int on, const char *name, int gap) {
  if (!on) return;
  if (gap) ui_gap(p);
  ui_group(p, name, NULL);
}

/* The rows' columns: the label column fits the page's names. */
static void fit(UiPage *p, const char *const labels[], int n, int value_cols) {
  ui_columns(p, p->d->handheld ? 9 : 10, value_cols);
  ui_fit_labels(p, labels, n);
}

/* ---- pictures */

/* Which of the picture's 16 columns (0 = leftmost) bit c is drawn in. bit0_left: the automaton draws bit 0 at the left,
   because its rule calls cell i - 1 the LEFT neighbour (ca_step in core/devices.c), and only then does Rule 30 look as it
   does in the textbooks (drawn the other way it is the mirror image, Rule 86). The Turing machine draws bit 0 at the right,
   like a number. */
static int bit_col(int c, int bit0_left) { return bit0_left ? c : 15 - c; }

/* A row of 16 bits over time, newest generation at the bottom, centred in the area. A live cell is a filled square, a dead
   one an outline (columns past live_mask are left blank), the newest row has a small tick at its left, and mark_col (if
   not negative) has an outline round its whole column. */
static void draw_history(Desk *d, UiPage *p, UiRect area, const uint16_t *hist, int n, int live_mask, int mark_col,
                         int bit0_left) {
  int s = p->s, pad = 2 * s;
  /* the biggest cell that shows 16 generations; in a short area where that is tiny, bigger cells showing 8 */
  int cs_w = (area.w - 2 * pad - 4 * s) / 16, cs_h = (area.h - 2 * pad) / 16, cs = cs_w < cs_h ? cs_w : cs_h;
  if (cs < 6 * s) {
    int alt = (area.h - 2 * pad) / 8;
    if (alt > cs_w) alt = cs_w;
    if (alt > cs) cs = alt;
  }
  if (cs < 2) return;
  int rows = (area.h - 2 * pad) / cs;
  if (rows > CA_HIST) rows = CA_HIST;
  UiRect pn = {area.x + (area.w - (16 * cs + 2 * pad + 4 * s)) / 2, area.y, 16 * cs + 2 * pad + 4 * s, rows * cs + 2 * pad};
  ui_panel(p, pn);
  int x0 = pn.x + pad + 4 * s, y0 = pn.y + pad;
  for (int r = 0; r < rows && r < n; r++) {
    int bits = hist[n - 1 - r], y = y0 + (rows - 1 - r) * cs;
    for (int c = 0; c < 16; c++) {
      if (!((live_mask >> c) & 1)) continue;
      int x = x0 + bit_col(c, bit0_left) * cs;
      if ((bits >> c) & 1) gfx_fill(p->cv, x + s, y + s, cs - 2 * s, cs - 2 * s, gfx_colour(COL_FG));
      else if (cs >= 6 * s) gfx_square_frame(p->cv, x + s, y + s, cs - 2 * s, cs - 2 * s, gfx_colour(COL_LINE));
      else gfx_fill(p->cv, x + cs / 2, y + cs / 2, s, s, gfx_colour(COL_LINE));
    }
  }
  if (n > 0)
    gfx_fill(p->cv, pn.x + s, y0 + (rows - 1) * cs + cs / 2 - s, 2 * s, 2 * s,
             gfx_colour(COL_FG)); /* the newest row's tick */
  if (mark_col >= 0)
    gfx_square_frame(p->cv, x0 + bit_col(mark_col, bit0_left) * cs, y0 - s, cs, rows * cs + 2 * s, gfx_colour(COL_FG));
  (void)d;
}

/* The Lorenz butterfly: X across and Z up, the trace fading from the dim line colour to the ink with age, the zero axes in
   the dim line colour, and the present as a dot of ink. */
static void draw_attractor(Desk *d, UiPage *p, UiRect area) {
  int s = p->s, side = area.w < area.h ? area.w : area.h;
  UiRect pn = {area.x + (area.w - side) / 2, area.y, side, side};
  if (area.w > 2 * area.h) {
    pn.w = area.w;
    pn.x = area.x;
  } /* a wide, short area: the whole width */
  pn.h = area.h;
  if (pn.w == side) pn.h = side;
  ui_panel(p, pn);
  int x0 = pn.x + 2 * s, y0 = pn.y + 2 * s, w = pn.w - 4 * s, h = pn.h - 4 * s;
  gfx_fill(p->cv, x0 + w / 2, y0, s, h, gfx_colour(COL_LINE));
  gfx_fill(p->cv, x0, y0 + h / 2, w, s, gfx_colour(COL_LINE));
  int px = 0, py = 0;
  for (int k = 0; k < d->dev.lz_n; k++) {
    int i = (d->dev.lz_head - d->dev.lz_n + k + LZ_HIST) % LZ_HIST;
    int x = x0 + (int)((d->dev.lz_x[i] + 32768) / 65536.0 * (w - 1)),
        y = y0 + h - 1 - (int)((d->dev.lz_z[i] + 32768) / 65536.0 * (h - 1));
    double age = (double)k / d->dev.lz_n;                                         /* 0 the oldest point, 1 the newest */
    if (k > 0) gfx_line(p->cv, px, py, x, y, gfx_shade(0.08 + 0.92 * age * age)); /* the old trace fades towards the glass */
    px = x;
    py = y;
  }
  if (d->dev.lz_n) { /* the present, kept inside the box when the trace touches its edge */
    int dx = px - s < x0 ? x0 : px - s > x0 + w - 3 * s ? x0 + w - 3 * s : px - s;
    int dy = py - s < y0 ? y0 : py - s > y0 + h - 3 * s ? y0 + h - 3 * s : py - s;
    gfx_fill(p->cv, dx, dy, 3 * s, 3 * s, gfx_colour(COL_FG));
  }
}

/* One octave of piano keys on a panel. A key is lit (filled with ink) if its note is in the scale over the root. The root has
   an inset outline, and the note the voice is playing now (after quantising) a square, both in the ground colour on a lit
   key and the ink on a dark one, so they read on either. */
static void draw_keyboard(UiPage *p, UiRect area, int mask, int root_pc, int heard_pc) {
  static const int WHITE[7] = {0, 2, 4, 5, 7, 9, 11}, BLACK_AFTER[5] = {0, 1, 3, 4, 5}, BLACK_PC[5] = {1, 3, 6, 8, 10};
  static const char *const LABEL[7] = {"C", "D", "E", "F", "G", "A", "B"};
  int s = p->s, pad = 2 * s;
  UiRect pn = area;
  ui_panel(p, pn);
  int kw = (pn.w - 2 * pad) / 7, x0 = pn.x + (pn.w - 7 * kw) / 2, y0 = pn.y + pad, h = pn.h - 2 * pad, bw = kw * 6 / 10,
      bh = h * 6 / 10;
  for (int i = 0; i < 7; i++) {
    int lit = (mask >> ((WHITE[i] - root_pc + 12) % 12)) & 1, x = x0 + i * kw, mark = lit ? COL_BG : COL_FG;
    if (lit) gfx_fill(p->cv, x + s, y0, kw - 2 * s, h, gfx_colour(COL_FG));
    else {
      gfx_fill(p->cv, x + s, y0, kw - 2 * s, h, gfx_colour(COL_BG));
      gfx_square_frame(p->cv, x + s, y0, kw - 2 * s, h, gfx_colour(COL_LINE));
    }
    if (WHITE[i] == root_pc) gfx_square_frame(p->cv, x + 3 * s, y0 + 2 * s, kw - 6 * s, h - 4 * s, gfx_colour(mark));
    gfx_text(p->cv, x + (kw - GFX_CELL_W * s) / 2, y0 + h - 10 * s, LABEL[i], s, gfx_colour(lit ? COL_BG : COL_DIM));
    if (WHITE[i] == heard_pc) gfx_fill(p->cv, x + kw / 2 - 2 * s, y0 + h - 18 * s, 4 * s, 4 * s, gfx_colour(mark));
  }
  for (int i = 0; i < 5; i++) {
    int lit = (mask >> ((BLACK_PC[i] - root_pc + 12) % 12)) & 1, x = x0 + (BLACK_AFTER[i] + 1) * kw - bw / 2,
        mark = lit ? COL_BG : COL_FG;
    gfx_fill(p->cv, x - s, y0, bw + 2 * s, bh + s,
             gfx_colour(COL_BG)); /* a ring of ground, so a dark key stands out from a lit white one */
    if (lit) gfx_fill(p->cv, x, y0, bw, bh, gfx_colour(COL_FG));
    else gfx_square_frame(p->cv, x, y0, bw, bh, gfx_colour(COL_LINE));
    if (BLACK_PC[i] == root_pc) gfx_square_frame(p->cv, x + 2 * s, y0 + 2 * s, bw - 4 * s, bh - 4 * s, gfx_colour(mark));
    if (BLACK_PC[i] == heard_pc) gfx_fill(p->cv, x + bw / 2 - 2 * s, y0 + bh - 8 * s, 4 * s, 4 * s, gfx_colour(mark));
  }
}

/* The rule's legend, as the textbooks draw it: the eight patterns a cell and its two neighbours can make, 111 down to 000,
   each with the cell it gives in the next generation underneath. A pattern's number is 4 x left + 2 x centre + right, and
   the rule's bit of that number is the answer (ca_step in core/devices.c), so read left to right, top to bottom, the
   answers spell the rule in binary (rule 30 is 00011110). Two rows of four patterns, each 3 cells wide with a cell's gap
   between: 15 cells across and 5 down. It fills the box with cells no bigger than a text row, and is left out if they
   would be under 3 pixels. A set cell is a filled square, a clear one an outline. */
static void draw_rule_legend(UiPage *p, int rule, int x, int y, int w, int h) {
  int cs = w / 15;
  if (cs > p->ch) cs = p->ch;
  if (cs > h / 5) cs = h / 5;
  if (cs < 3) return;
  for (int k = 0; k < 8; k++) {
    int pat = 7 - k; /* 111 first, as in the textbooks */
    int px = x + (k % 4) * 4 * cs, py = y + (k / 4) * 3 * cs;
    for (int c = 0; c < 3; c++) { /* the pattern: left, centre, right */
      gfx_square_frame(p->cv, px + c * cs, py, cs, cs, gfx_colour(COL_LINE));
      if ((pat >> (2 - c)) & 1) gfx_fill(p->cv, px + c * cs + 1, py + 1, cs - 2, cs - 2, gfx_colour(COL_FG));
    }
    gfx_square_frame(p->cv, px + cs, py + cs, cs, cs, gfx_colour(COL_LINE)); /* the answer, under the centre cell */
    if ((rule >> pat) & 1) gfx_fill(p->cv, px + cs + 1, py + cs + 1, cs - 2, cs - 2, gfx_colour(COL_FG));
  }
}

/* ---- the pages */

static void draw_lorenz(Desk *d, UiPage *p) {
  static const char *const LABELS[] = {"RATE", "RHO", "BLOCKS", "X", "Y", "Z"};
  FezSynth *s = d->synth;
  Split sp = split_page(d, p, 7, 3, 16 * p->ch, 1, "ATTRACTOR");
  if (sp.pic.h) draw_attractor(d, p, sp.pic);
  UiPage *r = &sp.rows;
  fit(r, LABELS, 6, 8);
  heading(r, sp.headings, "LORENZ", 0);
  setting_row(d, r, DEV_LORENZ, 0);
  setting_row(d, r, DEV_LORENZ, 1);
  button_row(d, r, "RESTART");
  setting_row(d, r, DEV_LORENZ, 2);
  heading(r, sp.headings, "OUTPUTS", 1);
  static const char *const AXIS[3] = {"X", "Y", "Z"};
  for (int a = 0; a < 3; a++) {
    int val = fez_reg_read(s, REG_LZX + a);
    char buf[16];
    snprintf(buf, sizeof buf, "%d", val);
    meter_row(r, AXIS[a], val / 32768.0, 1, buf);
  }
}

static void draw_cellular(Desk *d, UiPage *p) {
  static const char *const LABELS[] = {"RULE", "BITS", "TAP", "BLOCKS", "ALIVE", "TAP CELL"};
  static const char *const BIT_LABELS[8] = {"7", "6", "5", "4", "3", "2", "1", "0"};
  FezSynth *s = d->synth;
  Split sp = split_page(d, p, 7, 3, 16 * p->ch, 1, "AUTOMATON");
  if (sp.pic.h)
    draw_history(d, p, sp.pic, d->dev.ca_hist, d->dev.ca_n, 0xFFFF, s->ca.tap,
                 1); /* the watched column is outlined; cell 0 at the left */
  UiPage *r = &sp.rows;
  fit(r, LABELS, 6, 8);
  heading(r, sp.headings, "CELLULAR", 0);
  setting_row(d, r, DEV_CELLULAR, 0); /* RULE */
  {                                   /* its eight bits, 7 down to 0, lit where the rule says 1 */
    UiRect b = ui_row(r, "BITS", NULL, UI_PLAIN);
    unsigned lit = 0;
    for (int k = 0; k < 8; k++)
      if ((s->ca.rule >> (7 - k)) & 1) lit |= 1u << k;
    b.w = ui_blocks_width(r, 8, BIT_LABELS);
    ui_blocks(r, b, 8, BIT_LABELS, lit, -1);
    d->dev.rule_bits.x = b.x;
    d->dev.rule_bits.y = b.y;
    d->dev.rule_bits.w = b.w;
    d->dev.rule_bits.h = b.h;
  }
  setting_row(d, r, DEV_CELLULAR, 1); /* TAP */
  button_row(d, r, "STEP");
  setting_row(d, r, DEV_CELLULAR, 2); /* BLOCKS */
  heading(r, sp.headings, "OUTPUTS", 1);
  int alive = fez_reg_read(s, REG_CACOUNT);
  char buf[24];
  snprintf(buf, sizeof buf, "%d of 16", alive);
  meter_row(r, "ALIVE", alive / 16.0, 0, buf);
  ui_text(r, ui_row(r, "TAP CELL", NULL, UI_PLAIN), fez_reg_read(s, REG_CABIT) ? "alive" : "dead");
  /* the legend, in the flow of the page: its own group under the rows, drawn only if the cells would be 4 pixels or more */
  ui_gap(r);
  int top = r->y + r->pitch + r->ch / 2, h = r->bottom - top;
  if (h >= 5 * 4 * r->s) {
    snprintf(buf, sizeof buf, "RULE %d", s->ca.rule);
    ui_group(r, buf, NULL);
    draw_rule_legend(r, s->ca.rule, r->x, r->y + r->ch / 2, r->w, r->bottom - (r->y + r->ch / 2));
  }
}

static void draw_turing(Desk *d, UiPage *p) {
  static const char *const LABELS[] = {"CHANCE", "LEN", "PULSERS", "BITS", "OUT"};
  FezSynth *s = d->synth;
  Split sp = split_page(d, p, 5, 3, 16 * p->ch, 1, "REGISTER");
  int len = s->mem[REG_TMLEN] < 2 ? 2 : s->mem[REG_TMLEN] > 16 ? 16 : s->mem[REG_TMLEN];
  if (sp.pic.h)
    draw_history(d, p, sp.pic, d->dev.tm_hist, d->dev.tm_n, (1 << len) - 1, -1,
                 0); /* bits past the loop length are blank; bit 0 at the right */
  UiPage *r = &sp.rows;
  fit(r, LABELS, 5, 8);
  heading(r, sp.headings, "TURING", 0);
  for (int i = 0; i < 3; i++) setting_row(d, r, DEV_TURING, i);
  heading(r, sp.headings, "OUTPUTS", 1);
  char buf[16];
  snprintf(buf, sizeof buf, "0x%04X", s->tm.bits & 0xffff);
  ui_text(r, ui_row(r, "BITS", NULL, UI_PLAIN), buf);
  int out = fez_reg_read(s, REG_TMOUT);
  snprintf(buf, sizeof buf, "%d", out);
  meter_row(r, "OUT", out / 32767.0, 0, buf);
}

static void draw_quantiser(Desk *d, UiPage *p) {
  static const char *const LABELS[] = {"ON", "QSCALE", "ROOT", "PITCH", "OUTPUT"};
  FezSynth *s = d->synth;
  /* the piano is always on top and never taller than 7 rows: the rows stay right under it */
  Split sp = split_page(d, p, 5, 3, 7 * p->ch, 0, "KEYBOARD");
  int root_pc = ((s->mem[REG_QROOT] + 128) / 256) % 12,
      heard = s->mem[REG_QON] ? ((s->eff[REG_PITCH] + 128) / 256) % 12 : -1;
  if (sp.pic.h) draw_keyboard(p, sp.pic, fez_scale_mask(s->mem[REG_QSCALE]), root_pc, heard);
  UiPage *r = &sp.rows;
  fit(r, LABELS, 5, d->handheld ? 12 : 16); /* the value column holds a scale name */
  heading(r, sp.headings, "QUANTISER", 0);
  for (int i = 0; i < 3; i++) setting_row(d, r, DEV_QUANTISER, i);
  heading(r, sp.headings, "NOTES", 1);
  char name[16];
  regview_fmt_note(name, sizeof name, s->mem[REG_PITCH]);
  ui_text(r, ui_row(r, "PITCH", NULL, UI_PLAIN), name);
  if (s->mem[REG_QON]) regview_fmt_note(name, sizeof name, s->eff[REG_PITCH]);
  else snprintf(name, sizeof name, "off");
  UiRect hr = ui_row(r, "OUTPUT", NULL, s->mem[REG_QON] ? UI_PLAIN : UI_OFF);
  ui_text(r, hr, name);
}

const char *desk_device_name(int page) { return DEVICE_NAMES[page]; }

/* The DEVICES tab turns through its first four pages; KEYS and STICK are tabs of their own (see the end of this file). */
static void turn_page(Desk *d, int step) { /* step +1 or -1, wrapping */
  d->dev.sub = (d->dev.sub + step + DEV_PAGES) % DEV_PAGES;
}

/* The help of the selected setting goes on the status line. */
static void page_help(Desk *d, View *v, int sub) {
  int n;
  const Setting *st = settings_of(d, sub, &n);
  desk_page_help(v, regview_addr_help(st[d->dev.sel[sub]].addr));
}

void tab_devices_draw(Desk *d, View *v) {
  UiPage p;
  ui_begin_view(&p, v);
  memset(d->dev.band, 0, sizeof d->dev.band);
  memset(d->dev.ctl, 0, sizeof d->dev.ctl);
  memset(&d->dev.button, 0, sizeof d->dev.button);
  memset(&d->dev.rule_bits, 0, sizeof d->dev.rule_bits);
  ui_sub_tabs(&p, DEVICE_NAMES, DEV_PAGES, d->dev.sub, &d->dev.tabs);
  switch (d->dev.sub) {
  case DEV_LORENZ: draw_lorenz(d, &p); break;
  case DEV_CELLULAR: draw_cellular(d, &p); break;
  case DEV_TURING: draw_turing(d, &p); break;
  default: draw_quantiser(d, &p); break;
  }
  page_help(d, v, d->dev.sub);
}

/* STICKS and KEYS are tabs of their own, both drawn with the toolkit in tab_play.c. */
static void stick_draw(Desk *d, View *v) {
  tab_play_draw_stick(d, v);
  page_help(d, v, DEV_STICK);
}

static void page_draw(Desk *d, View *v, int sub) {
  if (sub == DEV_KEYS) tab_play_draw_keys(d, v); /* KEYS is drawn with the toolkit, in tab_play.c */
  else if (sub == DEV_STICK) stick_draw(d, v);
}

/* ---------------------------------------------------------------- keys */

static void stop_entry(Desk *d) { entry_clear(&d->dev.in); }

/* A setting's top value. The stick's SCALE is the one that moves: any scale number, or 16 colours. */
static int setting_hi(const Desk *d, const Setting *t) {
  return t->addr == REG_STKSCALE && fez_reg_read(d->synth, REG_STKTYPE) ? 15 : fez_reg_limits(t->addr)->hi;
}

/* A row that holds a scale number: Left and Right walk the list of scales rather than the numbers (see fez_scale_step). */
static int is_scale_row(const Desk *d, const Setting *t) {
  return t->addr == REG_QSCALE || (t->addr == REG_STKSCALE && !fez_reg_read(d->synth, REG_STKTYPE));
}

/* The page's main action: step the automaton or the Turing machine, switch the quantiser, or restart the attractor. */
static void action(Desk *d, int sub) {
  if (sub == DEV_CELLULAR) fez_reg_write(d->synth, REG_CASTEP, 1);
  else if (sub == DEV_QUANTISER) fez_reg_write(d->synth, REG_QON, !fez_reg_read(d->synth, REG_QON));
  else if (sub == DEV_TURING) fez_reg_write(d->synth, REG_TMSTEP, 1);
  else if (sub == DEV_KEYS) desk_all_notes_off(d); /* a stuck note, or just tidying up */
  else if (sub == DEV_STICK) {
    tab_devices_stick_release(d);
    fez_reg_write(d->synth, REG_STKMODE, (fez_reg_read(d->synth, REG_STKMODE) + 1) % 3);
  } /* the next mode: play, swell, code */
  else
    fez_reg_write(d->synth, REG_LZSEED,
                  rand() & 0x7fff); /* ponytail: libc rand, not the synth's generator: a UI gesture needs no replay */
}

static void page_key(Desk *d, int sub, int key, int mods) {
  int n;
  const Setting *st = settings_of(d, sub, &n);
  int *sel = &d->dev.sel[sub];
  switch (key) {
  case KEY_UP:
    *sel = (*sel + n - 1) % n;
    stop_entry(d);
    break;
  case KEY_DOWN:
    *sel = (*sel + 1) % n;
    stop_entry(d);
    break;
  case KEY_LEFT:
  case KEY_RIGHT: {
    const Setting *t = &st[*sel];
    if (fez_is_trigger_set(t->addr)) break; /* a set of blocks is not a number to step: Enter opens its pop-up */
    int dir = key == KEY_RIGHT ? 1 : -1, v = fez_reg_read(d->synth, t->addr);
    if (is_scale_row(d, t)) fez_reg_write(d->synth, t->addr, fez_scale_step(v, dir));
    else
      fez_reg_write(d->synth, t->addr,
                    fez_clamp(v + dir * regview_step(t->step, t->coarse, desk_step_size(mods)), fez_reg_limits(t->addr)->lo,
                              setting_hi(d, t)));
    if (t->addr == REG_STKTYPE && fez_reg_read(d->synth, REG_STKTYPE))
      fez_reg_write(d->synth, REG_STKSCALE, fez_reg_read(d->synth, REG_STKSCALE) & 15); /* on to colours: there are 16 */
    stop_entry(d);
    break;
  }
  case KEY_ENTER:
    if (d->dev.in.editing) {
      int a = st[*sel].addr, lo = fez_reg_limits(a)->lo, hi = setting_hi(d, &st[*sel]);
      int raw = entry_number(&d->dev.in, lo, hi);
      if (regview_has_setting_units(d->synth, a) && !regview_parse_setting(d->synth, a, d->dev.in.buf, &raw))
        desk_say(d, "NOT A VALUE IN THE UNITS SHOWN");
      else fez_reg_write(d->synth, a, fez_clamp(raw, lo, hi));
      stop_entry(d);
    } else if (fez_is_trigger_set(st[*sel].addr))
      trigpick_open_source(d, st[*sel].addr); /* which blocks the device triggers */
    else action(d, sub);
    break;
  case KEY_ESC: stop_entry(d); break;
  case KEY_BACKSPACE: entry_backspace(&d->dev.in); break;
  default: break;
  }
}

static void page_text(Desk *d, int sub, int ch) {
  if (sub == DEV_KEYS && ch != ' ')
    return; /* on the KEYS tab the letters and digits are notes (played from key events), not typing */
  int n;
  const Setting *st = settings_of(d, sub, &n);
  if ((ch >= '0' && ch <= '9') ||
      (ch == '.' && d->dev.in.len > 0 && regview_has_setting_units(d->synth, st[d->dev.sel[sub]].addr))) {
    entry_add(&d->dev.in, ch, 7); /* 7 characters: 32767, or a decimal such as 0.25 */
  } else if (ch == ' ') {
    if (!d->dev.in.editing) action(d, sub);
  } else if (sub == DEV_CELLULAR && (ch == 'n' || ch == 'N')) fez_reg_write(d->synth, REG_CAROW, rand() & 0xffff);
  else if (sub == DEV_CELLULAR && (ch == 'c' || ch == 'C')) fez_reg_write(d->synth, REG_CAROW, 1 << 8);
  else if (sub == DEV_LORENZ && (ch == 'r' || ch == 'R')) action(d, sub);
  else if (sub == DEV_TURING && (ch == 'n' || ch == 'N'))
    fez_reg_write(d->synth, REG_TMBITS,
                  (int16_t)(rand() & ((1 << fez_reg_read(d->synth, REG_TMLEN)) -
                                      1))); /* only the bits the loop uses. ponytail: libc rand, as above */
}

/* ---------------------------------------------------------------- the tabs

   DEVICES turns through its four pages ([ ] or Tab); KEYS and STICKS are one page each, drawn and driven by the same code. */
void tab_devices_key(Desk *d, int key, int mods) {
  if (key == KEY_TAB) {
    turn_page(d, mods & MOD_SHIFT ? -1 : 1);
    stop_entry(d);
    return;
  }
  page_key(d, d->dev.sub, key, mods);
}
void tab_devices_text(Desk *d, int ch) {
  if (ch == '[' || ch == ']') {
    turn_page(d, ch == ']' ? 1 : -1);
    stop_entry(d);
    return;
  }
  page_text(d, d->dev.sub, ch);
}
void tab_keys_draw(Desk *d, View *v) { page_draw(d, v, DEV_KEYS); }
void tab_keys_key(Desk *d, int key, int mods) { page_key(d, DEV_KEYS, key, mods); }
void tab_keys_text(Desk *d, int ch) { page_text(d, DEV_KEYS, ch); }
void tab_sticks_draw(Desk *d, View *v) { page_draw(d, v, DEV_STICK); }
void tab_sticks_key(Desk *d, int key, int mods) { page_key(d, DEV_STICK, key, mods); }
void tab_sticks_text(Desk *d, int ch) { page_text(d, DEV_STICK, ch); }

/* ---------------------------------------------------------------- a finger */

/* A finger: on a page name, that page; on a row, select it; then by what the row has: a bar starts a drag of its register
   (desk_drag), one choice of a switch makes it, a cell of the Turing machine's pulser mask or of the rule's bits flips it,
   a set of blocks opens its pop-up on a second tap, and RESTART or STEP does it. */
void tab_devices_tap(Desk *d, int x, int y) {
  int sub = d->dev.sub, tab = ui_sub_tab_at(&d->dev.tabs, x, y);
  if (tab >= 0) {
    d->dev.sub = tab;
    stop_entry(d);
    return;
  }
  if (ui_hit_in(&d->dev.button, x, y)) {
    action(d, sub);
    return;
  }
  UiPage p;
  ui_begin(&p, d, 0, 0, 0, 0); /* for the toolkit's cell geometry */
  if (ui_hit_in(&d->dev.rule_bits, x, y)) {
    int bit = 0;
    UiRect r = {d->dev.rule_bits.x, d->dev.rule_bits.y, d->dev.rule_bits.w, d->dev.rule_bits.h};
    for (int k = 0; k < 8; k++) {
      UiRect c = ui_block_cell(&p, r, 8, NULL, k);
      if (x >= c.x && x < c.x + c.w) bit = 7 - k;
    }
    fez_reg_write(d->synth, REG_CARULE, fez_reg_read(d->synth, REG_CARULE) ^ (1 << bit));
    return;
  }
  int n;
  const Setting *st = settings_of(d, sub, &n);
  for (int i = 0; i < n && i < 8; i++) {
    const Hit *b = &d->dev.band[i], *c = &d->dev.ctl[i];
    if (!ui_hit_in(b, x, y)) continue;
    int again = i == d->dev.sel[sub], a = st[i].addr;
    const char *const *names;
    int nchoice = regview_choices(a, &names);
    d->dev.sel[sub] = i;
    stop_entry(d);
    if (fez_is_trigger_set(a)) {
      if (again) trigpick_open_source(d, a);
    } else if (nchoice) {
      UiRect r = {c->x, c->y, c->w, c->h};
      for (int k = 0; k < nchoice; k++) {
        UiRect cell = ui_selector_cell(&p, r, nchoice, k);
        if (x >= cell.x && x < cell.x + cell.w) regview_choose(d->synth, a, k);
      }
    } else if (a == REG_TMPUL) {
      UiRect r = {c->x, c->y, c->w, c->h};
      for (int k = 0; k < NUM_PULSERS; k++) {
        UiRect cell = ui_block_cell(&p, r, NUM_PULSERS, NULL, k);
        if (x >= cell.x && x < cell.x + cell.w) fez_reg_write(d->synth, a, fez_reg_read(d->synth, a) ^ (1 << k));
      }
    } else if (c->w > 0 && x >= c->x) {
      desk_drag_start(d, TAB_DEVICES, a, c->w);
    }
    return;
  }
}
