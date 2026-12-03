/* The DEVICES tab: the virtual machines that make things happen on their own. One page per device, switched with [ and ].

   LORENZ    three numbers (X, Y, Z) that swirl forever and never repeat. The picture is X across and Z up: the famous
             butterfly. RATE sets the speed, RHO how wild it is; X crossing zero can fire a pulser (TRIG).
   CELLULAR  16 cells in a ring. Each generation a cell becomes 0 or 1 from itself and its two neighbours, by the bits of
             RULE. The picture is the history: the newest generation at the bottom, older ones above it. The automaton
             only moves when something steps it (a block writing CASTEP, or Space here). A "birth" in the TAP column
             can fire a pulser (TRIG).
   TURING    a ring of bits that is read, sometimes flipped, and fed back in. The picture is its history, newest at the
             bottom; the bits slide left each step. CHANCE 0 repeats forever, 50 percent is random. It steps when a
             pulser in PULSERS fires, or on Space.
   QUANTISER a piano keyboard: the keys lit are the notes of the scale over the root. When ON, the pitch the voice hears
             snaps to the nearest lit key. The PITCH register itself is left alone.

   DELAY     (also holds the spring reverb's settings, SPRING MIX to SPRING WIDTH) the output tape delay: every sound, including the buffer's return, goes through it (then the spring, then the
             compressor). The picture is the train of echoes it makes: one bar per repeat, each as tall as the feedback
             leaves it. TIME and FEEDBACK are the echo; DAMPING is the lowpass each echo passes through (lower = duller);
             WOBBLE is the tape's wandering speed (it bends the pitch of the echoes); NOISE is tape hiss written into
             the loop, so it builds up with feedback; FREEZE holds the loop's contents for ever; MIX is the wet level.

   KEYS      the computer keyboard as a piano (tracker layout, two rows). Hold a key and the voice sounds; let go and it
             falls over REL. Newest key wins; letting go of it returns to the one before. The picture is the notes you
             played, scrolling left. OCTAVE moves the bottom key (C3 by default); PULSERS are fired on every key press, so
             blocks can react to playing. Registers KBNOTE, KBGATE, KBOCT, KBPUL; matrix source KB.

   Keys:  ] / [  or  Tab / Shift+Tab   next / previous device       Up/Down      choose a setting
          Left/Right        change it (Shift: coarse)    digits, Enter  type a value (not on KEYS: digits are notes there)
          Space or Enter    CELLULAR: one generation     LORENZ: restart from a new point
                            QUANTISER: switch on/off     TURING: one step
          CELLULAR n: random row, c: one cell in the middle     LORENZ r: restart     TURING n: random bits
          KEYS: Space or Enter lets go of every key

   The pictures are recorded here, not in the core: once a frame we note what the devices look like now. If the
   automaton takes several steps within one frame, each is drawn (the core keeps the last FEZ_RING = 16 rows; if more run
   in one frame the oldest are lost). */
#include "desk.h"
#include "scales.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const Setting CA_SETTINGS[] = {
  { "RULE", REG_CARULE, 0, 255, 1, 16 }, { "TAP", REG_CATAP, 0, 15, 1, 4 }, { "TRIG", REG_CATRIG, 0, 4, 1, 1 } };
static const Setting LZ_SETTINGS[] = {
  { "RATE", REG_LZRATE, 0, 32767, 512, 4096 }, { "RHO", REG_LZRHO, 0, 32767, 512, 4096 }, { "TRIG", REG_LZTRIG, 0, 4, 1, 1 } };
static const Setting QT_SETTINGS[] = {
  { "ON", REG_QON, 0, 1, 1, 1 }, { "QSCALE", REG_QSCALE, 0, 7, 1, 1 }, { "ROOT", REG_QROOT, 0, 32767, 256, 1792 } };   /* ROOT: a semitone, or a fifth with Shift */
static const Setting TM_SETTINGS[] = {
  { "CHANCE", REG_TMCHANCE, 0, 32767, 512, 4096 }, { "LEN", REG_TMLEN, 2, 16, 1, 4 }, { "PULSERS", REG_TMPUL, 0, 15, 1, 1 } };
static const Setting DLY_SETTINGS[] = {
  { "TIME", REG_DLYTIME, 0, 32767, 128, 2731 }, { "FEEDBACK", REG_DLYFB, 0, 32767, 512, 4096 }, { "DAMPING", REG_DLYLP, 0, 32767, 512, 4096 },
  { "WOBBLE", REG_DLYWOB, 0, 32767, 512, 4096 }, { "NOISE", REG_DLYNZ, 0, 32767, 512, 4096 },
  { "FREEZE", REG_DLYFRZ, 0, 32767, 32767, 32767 },                           /* on at or above half, so one step flips it */
  { "MIX", REG_DLYMIX, 0, 32767, 512, 4096 }, { "INPUT", REG_DLYIN, 0, 32767, 512, 4096 },
  /* the spring reverb comes after the delay in the effects chain, so its rows follow the delay's */
  { "SPRING MIX", REG_SPRMIX, 0, 32767, 512, 4096 }, { "SPRING DECAY", REG_SPRDEC, 0, 32767, 512, 4096 },
  { "SPRING TONE", REG_SPRTONE, 0, 32767, 512, 4096 }, { "SPRING WIDTH", REG_SPRWID, 0, 32767, 512, 4096 } };
static const char *const DEVICE_NAMES[DEV_COUNT] = { [DEV_DELAY] = "DELAY", [DEV_CELLULAR] = "CELLULAR", [DEV_LORENZ] = "LORENZ", [DEV_QUANTISER] = "QUANTISER", [DEV_TURING] = "TURING", [DEV_KEYS] = "KEYS", [DEV_STICK] = "LEFT STICK" };

static const Setting KB_SETTINGS[] = {
  { "OCTAVE", REG_KBOCT, 0, 8, 1, 1 }, { "PULSERS", REG_KBPUL, 0, 15, 1, 1 },
  { "TYPE", REG_KBTYPE, 0, 1, 1, 1 }, { "COLOUR", REG_KBCOL, 0, 15, 1, 4 },            /* chromatic, or the white keys play a colour */
  { "ROOT", REG_KBROOT, 0, 32767, 256, 1792 },                                         /* the colour's first step: a semitone, or a fifth with Shift */
  { "MODE", REG_KBMODE, 0, 2, 1, 1 }, { "SWELL", REG_KBSWELL, 50, 4000, 50, 500 } };   /* play notes, or swell LPG by time held */
static const Setting STK_SETTINGS[] = {
  { "TYPE", REG_STKTYPE, 0, 1, 1, 1 }, { "SCALE", REG_STKSCALE, 0, 15, 1, 4 },      /* SCALE: 0..7 for scales, 0..15 for colours (see setting_hi) */
  { "ROOT", REG_STKROOT, 0, 32767, 256, 1792 }, { "MODE", REG_STKMODE, 0, 1, 1, 1 },     /* ROOT: a semitone, or a fifth with Shift */
  { "SWELL", REG_STKSWELL, 50, 4000, 50, 500 } };                                       /* the D-pad's swell time, in ms */

static const Setting *settings_of(int sub, int *n) {
  static const Setting *const TABLE[DEV_COUNT] = { [DEV_DELAY] = DLY_SETTINGS, [DEV_CELLULAR] = CA_SETTINGS, [DEV_LORENZ] = LZ_SETTINGS, [DEV_QUANTISER] = QT_SETTINGS, [DEV_TURING] = TM_SETTINGS, [DEV_KEYS] = KB_SETTINGS, [DEV_STICK] = STK_SETTINGS };
  /* counted from the tables themselves, so adding a setting to a table cannot leave a stale number here */
  static const int COUNT[DEV_COUNT] = { [DEV_DELAY] = (int)(sizeof DLY_SETTINGS / sizeof DLY_SETTINGS[0]), [DEV_CELLULAR] = (int)(sizeof CA_SETTINGS / sizeof CA_SETTINGS[0]),
    [DEV_LORENZ] = (int)(sizeof LZ_SETTINGS / sizeof LZ_SETTINGS[0]), [DEV_QUANTISER] = (int)(sizeof QT_SETTINGS / sizeof QT_SETTINGS[0]),
    [DEV_TURING] = (int)(sizeof TM_SETTINGS / sizeof TM_SETTINGS[0]), [DEV_KEYS] = (int)(sizeof KB_SETTINGS / sizeof KB_SETTINGS[0]),
    [DEV_STICK] = (int)(sizeof STK_SETTINGS / sizeof STK_SETTINGS[0]) };
  *n = COUNT[sub];
  return TABLE[sub];
}


/* ---------------------------------------------------------------- recording (once a frame) */

/* Add a row to a history; the oldest falls off when full. A row the same as the last is added only if `always` (it came from a
   step): a dead row, or one the rule leaves alone, still scrolls the picture when stepped. */
static void push_history(uint16_t *hist, int *n, uint16_t row, int always) {
  if (!always && *n > 0 && hist[*n - 1] == row) return;
  if (*n == CA_HIST) { memmove(hist, hist + 1, (CA_HIST - 1) * sizeof row); (*n)--; }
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
  if (d->dev.kb_n == KB_HIST) { memmove(d->dev.kb_hist, d->dev.kb_hist + 1, KB_HIST - 1); d->dev.kb_n--; }
  int swelling = d->kb_swell > 0;                                  /* swell mode plays no notes (KBGATE stays 0): trace PITCH while it sounds */
  d->dev.kb_hist[d->dev.kb_n++] = (int8_t)(s->mem[REG_KBGATE] ? s->mem[REG_KBNOTE] / 256 : swelling ? (s->mem[REG_PITCH] + 128) / 256 : -1);
}

/* ---------------------------------------------------------------- drawing */

static void trig_name(char *out, size_t n, int v) { if (v >= 0 && v < NUM_PULSERS) snprintf(out, n, "P%d", v); else snprintf(out, n, "off"); }

/* The words beside a setting's number: what the value means (a trigger's pulser, a note, a time in ms or Hz, "on" or "off").
   Worked out from `val`, so the page can show it for the stored value and again for the value modulation has made of it. */
static void setting_extra(const Desk *d, int addr, int val, char *extra, size_t n) {
  extra[0] = '\0';
    if (addr == REG_CATRIG || addr == REG_LZTRIG) trig_name(extra, n, val);
    else if (addr == REG_CARULE) for (int b = 7; b >= 0; b--) extra[7 - b] = (char)('0' + ((val >> b) & 1)), extra[8] = '\0';
    else if (addr == REG_LZRHO) snprintf(extra, n, "rho %.1f", lz_rho(val));
    else if (addr == REG_LZRATE) snprintf(extra, n, "%.1f/s", lz_units_per_sec(val));
    else if (addr == REG_QON) snprintf(extra, n, "%s", val ? "on" : "off");
    else if (addr == REG_QSCALE) snprintf(extra, n, "%s", fez_scale_name(val));
    else if (addr == REG_QROOT) regview_fmt_note(extra, n, val);
    else if (addr == REG_TMCHANCE) {
      /* Show what the chance DOES, not the raw flip odds: 0 never flips (locked), 16384 is a coin toss (fully random),
         and 32767 always flips, which locks again into a loop twice TMLEN long, inverted every other pass. So
         "how random" peaks in the middle and falls to 0 at both ends. */
      int rnd = (int)(100.0 - abs(val - 16384) * 100.0 / 16384 + 0.5);
      if (rnd <= 0) snprintf(extra, n, val < 16384 ? "locked" : "locked, 2x long");
      else snprintf(extra, n, val > 16384 ? "%d%% random, 2x" : "%d%% random", rnd);
    }
    else if (addr >= REG_DLYTIME && addr <= REG_SPRTONE) regview_fmt_param(extra, n, addr, val);      /* the tape delay's and the spring's registers (one run of addresses) */
    else if (addr == REG_KBOCT) snprintf(extra, n, fez_reg_read(d->synth, REG_KBTYPE) ? "C%d to B%d (unused: ROOT)" : "C%d to B%d", val, val + 1);     /* the two rows of keys */
    else if (addr == REG_KBTYPE) snprintf(extra, n, "%s", val ? "colour (white keys)" : "chromatic");
    else if (addr == REG_KBMODE) snprintf(extra, n, "%s", val == 2 ? "pitch only" : val ? "swell (LPG)" : "play notes");
    else if (addr == REG_KBSWELL) snprintf(extra, n, "%d ms", val);
    else if (addr == REG_KBCOL) snprintf(extra, n, "%s", fez_reg_read(d->synth, REG_KBTYPE) ? "just intoned" : "(TYPE 0: unused)");
    else if (addr == REG_KBROOT) { regview_fmt_note(extra, n, val); if (!fez_reg_read(d->synth, REG_KBTYPE)) strcat(extra, " (TYPE 0: unused)"); }
    else if (addr == REG_STKTYPE) snprintf(extra, n, "%s", val ? "colours (just)" : "scales");
    else if (addr == REG_STKSCALE) snprintf(extra, n, "%s", fez_reg_read(d->synth, REG_STKTYPE) ? "colour" : fez_scale_name(val));
    else if (addr == REG_STKROOT) regview_fmt_note(extra, n, val);
    else if (addr == REG_STKMODE) snprintf(extra, n, "%s", val ? "swell (LPG)" : "play notes");
    else if (addr == REG_STKSWELL) snprintf(extra, n, "%d ms (D-pad)", val);
    else if (addr == REG_TMPUL || addr == REG_KBPUL) {
      size_t l = 0; extra[0] = '\0';
      for (int p = 0; p < NUM_PULSERS; p++) if ((val >> p) & 1) l += (size_t)snprintf(extra + l, n - l, "%sP%d", l ? " " : "", p);
      if (!l) snprintf(extra, n, "none");
    }
}

/* The settings list of the page at (col, row), `width` cells wide. */
static void draw_settings(Desk *d, View *v, int sub, int col, int row, int width) {
  int n; const Setting *st = settings_of(sub, &n);
  int nw = sub == DEV_DELAY ? 13 : 8;       /* the name column: the delay page has "SPRING DECAY", the others short names */
  for (int i = 0; i < n; i++) {
    int sel = i == d->dev.sel[sub], val = fez_reg_read(d->synth, st[i].addr);
    char buf[48], extra[32] = "";
    if (sel) view_fill(v, col, row + i, width, 1, COL_AMBD);
    view_text(v, col, row + i, st[i].name, sel ? COL_AMB : COL_FG);
    if (sel && d->dev.in.editing) snprintf(buf, sizeof buf, "%s_", d->dev.in.buf); else snprintf(buf, sizeof buf, "%d", val);
    view_text_right(v, col + nw, 6, row + i, buf, sel && d->dev.in.editing ? COL_AMB : COL_FG);
    setting_extra(d, st[i].addr, val, extra, sizeof extra);
    view_text(v, col + nw + 7, row + i, extra, COL_DIM);
    /* a register the matrix modulates also shows where modulation has put it now, in magenta at the right edge, as CTRL does */
    int a = st[i].addr;
    if (d->synth->param_index[a] >= 0 && a != REG_GATE && d->synth->eff[a] != val) {
      char now[32];
      setting_extra(d, a, d->synth->eff[a], now, sizeof now);
      if (!now[0]) snprintf(now, sizeof now, "%d", d->synth->eff[a]);
      view_text_right(v, col + width - 9, 8, row + i, now, COL_MAG);
    }
  }
}

/* A picture of a row of 16 bits over time: newest generation at the bottom. Bit 0 is drawn at the right, like a number.
   cs is the size of one cell in pixels (usually the text row height; smaller on the handheld, to leave room for the settings
   beside the picture). The picture is prows text rows tall, so a smaller cell shows more generations.
   live_mask says which bits are in use (others are drawn as dark columns); mark_col, if not negative, shades one bit's column. */
static void draw_history(Desk *d, View *v, const uint16_t *hist, int n, int prows, int cs, int live_mask, int mark_col) {
  int x0 = v->x, y0 = v->y + 2 * v->rh, rows = prows * v->rh / cs, sc = d->scale;
  if (rows > CA_HIST) rows = CA_HIST;
  gfx_fill(&d->cv, x0, y0, 16 * cs, rows * cs, gfx_colour(COL_PNL));
  for (int c = 0; c < 16; c++)
    if (!((live_mask >> c) & 1)) gfx_fill(&d->cv, x0 + (15 - c) * cs, y0, cs, rows * cs, gfx_colour(COL_BG));
  if (mark_col >= 0) gfx_fill(&d->cv, x0 + (15 - mark_col) * cs, y0, cs, rows * cs, gfx_colour(COL_SEL));
  for (int r = 0; r < rows && r < n; r++) {
    int gen = n - 1 - r, y = y0 + (rows - 1 - r) * cs, bits = hist[gen];
    for (int c = 0; c < 16; c++)
      if (((bits >> c) & 1) && ((live_mask >> c) & 1))
        gfx_fill(&d->cv, x0 + (15 - c) * cs + sc, y + sc, cs - 2 * sc, cs - 2 * sc, gfx_colour(r == 0 ? COL_AMB : COL_CYN));
  }
  gfx_frame(&d->cv, x0, y0, 16 * cs, rows * cs, gfx_colour(COL_LINE));
}

/* compact: the handheld's layout. The picture (cells of size cs) is on the left, the settings on the right, and the two
   status lines run along the bottom under both. Otherwise the status lines sit under the settings. */
static void draw_cellular(Desk *d, View *v, int prows, int cs, int compact, int sx, int sy, int swidth) {
  FezSynth *s = d->synth;
  draw_history(d, v, d->dev.ca_hist, d->dev.ca_n, prows, cs, 0xFFFF, s->ca.tap);    /* the watched column is shaded */
  draw_settings(d, v, DEV_CELLULAR, sx, sy, swidth);
  char buf[64];
  int alive = fez_reg_read(s, REG_CACOUNT), watched = fez_reg_read(s, REG_CABIT);
  int row = compact ? 2 + prows + 1 : sy + 4, col = compact ? 0 : sx;
  snprintf(buf, sizeof buf, "alive %d of 16", alive); view_text(v, col, row, buf, COL_FG);
  snprintf(buf, sizeof buf, "watching cell %d: %s", s->ca.tap, watched ? "alive" : "dead"); view_text(v, col, row + 1, buf, COL_FG);
  if (!d->handheld && sy + 7 < v->rows - 1) view_text(v, sx, sy + 7, "Space: step once", COL_DIM);     /* (the handheld's button bar says it) */
  if (!d->handheld && sy + 8 < v->rows - 1) view_text(v, sx, sy + 8, "n: random row   c: one cell", COL_DIM);
}

/* One octave of piano keys. A key is lit if its note is in the scale over the root. The key the voice is playing now
   (after quantising) gets an amber dot. */
static void draw_keyboard(Desk *d, int x0, int y0, int w, int h, int mask, int root_pc, int heard_pc) {
  static const int WHITE[7] = { 0, 2, 4, 5, 7, 9, 11 }, BLACK_AFTER[5] = { 0, 1, 3, 4, 5 }, BLACK_PC[5] = { 1, 3, 6, 8, 10 };
  static const char *const LABEL[7] = { "C", "D", "E", "F", "G", "A", "B" };
  int sc = d->scale, kw = w / 7, bw = kw * 6 / 10, bh = h * 6 / 10;
  for (int i = 0; i < 7; i++) {
    int lit = (mask >> ((WHITE[i] - root_pc + 12) % 12)) & 1, x = x0 + i * kw;
    gfx_fill(&d->cv, x + sc, y0, kw - 2 * sc, h, gfx_colour(lit ? COL_CYN : COL_SEL));
    if (WHITE[i] == root_pc) gfx_frame(&d->cv, x + sc, y0, kw - 2 * sc, h, gfx_colour(COL_AMB));
    gfx_text(&d->cv, x + (kw - GFX_CELL_W * sc) / 2, y0 + h - 10 * sc, LABEL[i], sc, gfx_colour(lit ? COL_BG : COL_DIM));
    if (WHITE[i] == heard_pc) gfx_fill(&d->cv, x + kw / 2 - 2 * sc, y0 + h - 16 * sc, 4 * sc, 4 * sc, gfx_colour(COL_AMB));
  }
  for (int i = 0; i < 5; i++) {
    int lit = (mask >> ((BLACK_PC[i] - root_pc + 12) % 12)) & 1, x = x0 + (BLACK_AFTER[i] + 1) * kw - bw / 2;
    gfx_fill(&d->cv, x, y0, bw, bh, gfx_colour(COL_BG));
    if (lit) gfx_fill(&d->cv, x + sc, y0, bw - 2 * sc, bh - sc, gfx_mix(gfx_colour(COL_BG), gfx_colour(COL_CYN), 0.7));
    if (BLACK_PC[i] == root_pc) gfx_frame(&d->cv, x, y0, bw, bh, gfx_colour(COL_AMB));
    if (BLACK_PC[i] == heard_pc) gfx_fill(&d->cv, x + bw / 2 - 2 * sc, y0 + bh - 6 * sc, 4 * sc, 4 * sc, gfx_colour(COL_AMB));
  }
}

static void draw_quantiser(Desk *d, View *v, int pane_w, int prows, int sx, int sy, int swidth) {
  FezSynth *s = d->synth;
  int h = prows * v->rh < 7 * v->rh ? prows * v->rh : 7 * v->rh;
  int root_pc = ((s->mem[REG_QROOT] + 128) / 256) % 12, heard = s->mem[REG_QON] ? ((s->eff[REG_PITCH] + 128) / 256) % 12 : -1;
  draw_keyboard(d, v->x, v->y + 2 * v->rh, pane_w, h, fez_scale_mask(s->mem[REG_QSCALE]), root_pc, heard);
  draw_settings(d, v, DEV_QUANTISER, sx, sy, swidth);
  char buf[48], name[16];
  regview_fmt_note(name, sizeof name, s->mem[REG_PITCH]);
  snprintf(buf, sizeof buf, "PITCH register  %s", name); view_text(v, sx, sy + 4, buf, COL_FG);
  if (s->mem[REG_QON]) { regview_fmt_note(name, sizeof name, s->eff[REG_PITCH]); snprintf(buf, sizeof buf, "voice hears     %s", name); view_text(v, sx, sy + 5, buf, COL_GRN); }
  else view_text(v, sx, sy + 5, "voice hears     the register as it is", COL_DIM);
  if (!d->handheld && sy + 7 < v->rows - 1) view_text(v, sx, sy + 7, "Space: on or off", COL_DIM);
  if (sy + 8 < v->rows - 1) view_text(v, sx, sy + 8, "amber frame: the root", COL_DIM);
}

static void draw_turing(Desk *d, View *v, int pane_w, int prows, int sx, int sy, int swidth) {
  FezSynth *s = d->synth;
  int len = s->mem[REG_TMLEN] < 2 ? 2 : s->mem[REG_TMLEN] > 16 ? 16 : s->mem[REG_TMLEN];
  (void)pane_w;
  draw_history(d, v, d->dev.tm_hist, d->dev.tm_n, prows, v->rh, (1 << len) - 1, -1);        /* bits past the loop length are dark */
  draw_settings(d, v, DEV_TURING, sx, sy, swidth);
  char buf[32];
  int out = fez_reg_read(s, REG_TMOUT);
  snprintf(buf, sizeof buf, "bits %04X", s->tm.bits & 0xffff); view_text(v, sx, sy + 4, buf, COL_FG);
  view_text(v, sx, sy + 5, "out", COL_DIM);
  view_bar(v, sx + 4, sy + 5, swidth - 12 > 4 ? swidth - 12 : 4, out / 32767.0, COL_CYN, COL_SEL);
  snprintf(buf, sizeof buf, "%d", out); view_text_right(v, sx + swidth - 7, 6, sy + 5, buf, COL_FG);
  if (!d->handheld && sy + 7 < v->rows - 1) view_text(v, sx, sy + 7, "Space: step once", COL_DIM);
  if (!d->handheld && sy + 8 < v->rows - 1) view_text(v, sx, sy + 8, "n: random bits", COL_DIM);
}

/* The tape loop, live. The delay line is a ring of 12 s of audio (DLY_SAMPLES); the picture is that ring, drawn left to right, so what
   you see is what the loop holds right now. The write head (amber) sweeps across laying down new sound; the read head
   (magenta) trails it by the delay time, and the shaded band between them is the echo on its way round. Wobble makes the
   read head waver, turning TIME slides it, and hiss shows as fuzz on the flat line. Frozen, the write head stops (grey),
   the frame goes amber and the picture holds still. Like the buffer page, it reads the audio side's memory directly
   (without the audio lock: see main.c). */
static void draw_delay(Desk *d, View *v, int pane_w, int prows, int top) {
  const Audio *a = &d->synth->audio;
  int x0 = v->x + d->scale, y0 = v->y + top * v->rh, w = pane_w - d->scale, h = prows * v->rh, sc = d->scale, mid = y0 + h / 2;
  int frozen = d->synth->eff[REG_DLYFRZ] >= 16384;
  gfx_fill(&d->cv, x0, y0, w, h, gfx_colour(COL_PNL));
  /* 1) the loop span: from the read head forward to the write head, wrapping round the end of the ring */
  int wx = (int)((double)a->dly_w / DLY_SAMPLES * (w - 1)), rx = (int)(a->dly_rp / DLY_SAMPLES * (w - 1));
  if (rx <= wx) gfx_fill(&d->cv, x0 + rx, y0, wx - rx + 1, h, gfx_colour(COL_SEL));
  else { gfx_fill(&d->cv, x0 + rx, y0, w - rx, h, gfx_colour(COL_SEL)); gfx_fill(&d->cv, x0, y0, wx + 1, h, gfx_colour(COL_SEL)); }
  /* 2) the audio: each column shows the smallest and largest sample among the ring samples that fall in it */
  gfx_fill(&d->cv, x0, mid, w, 1, gfx_colour(COL_LINE));
  for (int col = 0; col < w; col++) {
    int i0 = (int)((long long)col * DLY_SAMPLES / w), i1 = (int)((long long)(col + 1) * DLY_SAMPLES / w);
    float lo, hi;
    desk_wave_column(a->dly, i0, i1 < DLY_SAMPLES ? i1 : DLY_SAMPLES, &lo, &hi);
    int y_top = mid - (int)(fminf(hi, 1) * (h / 2 - 1)), y_bot = mid - (int)(fmaxf(lo, -1) * (h / 2 - 1));
    gfx_fill(&d->cv, x0 + col, y_top, 1, y_bot - y_top + 1, gfx_colour(COL_CYN));
  }
  /* 3) the heads */
  int rxc = rx > w - sc ? w - sc : rx, wxc = wx > w - 2 * sc ? w - 2 * sc : wx;      /* a head at the very end must not be drawn past the frame */
  gfx_fill(&d->cv, x0 + rxc, y0, sc, h, gfx_colour(COL_MAG));
  gfx_fill(&d->cv, x0 + wxc, y0, 2 * sc, h, gfx_colour(frozen ? COL_DIM : COL_AMB));
  gfx_frame(&d->cv, x0, y0, w, h, gfx_colour(frozen ? COL_AMB : COL_LINE));
  /* 4) the ruler under the picture */
  char buf[48];
  view_text(v, 0, top + prows, "0", COL_DIM);
  snprintf(buf, sizeof buf, "%.1f s", (double)DLY_SAMPLES / FEZ_SAMPLE_RATE); view_text_right(v, 0, v->cols - 1, top + prows, buf, COL_DIM);
  if (v->cols >= 48 || frozen) view_text(v, 6, top + prows, frozen ? "frozen" : "write head amber, read head magenta", frozen ? COL_AMB : COL_DIM);   /* the caption only if it fits */
}

/* The keyboard: a scrolling trace of the notes you play, newest at the right edge, with a line at every C. Held notes are
   drawn as short bars, one per frame, so a long hold is a long line and a gap is silence. Under the settings, in swell mode,
   a bar shows how open the gate is (LPG); then the computer keys drawn as a piano, with the ones held right now lit. */
static void draw_keys(Desk *d, View *v, int pane_w, int prows, int sx, int sy, int swidth) {
  FezSynth *s = d->synth;
  int x0 = v->x + d->scale, y0 = v->y + 2 * v->rh, w = pane_w - d->scale, h = prows * v->rh, sc = d->scale;
  int base = (fez_reg_read(s, REG_KBOCT) + 1) * 12;                 /* the bottom key's MIDI note */
  int lo = base - 12 < 0 ? 0 : base - 12, span = 48;                  /* four octaves shown: one below the keys, the two the keys cover, one above */
  gfx_fill(&d->cv, x0, y0, w, h, gfx_colour(COL_PNL));
  for (int n = lo; n < lo + span; n++) {                              /* a line at every C, labelled */
    if (n % 12) continue;
    int y = y0 + h - 1 - (n - lo) * (h - 1) / span;
    gfx_fill(&d->cv, x0, y, w, 1, gfx_colour(COL_SEL));
    char lab[16]; snprintf(lab, sizeof lab, "C%d", n / 12 - 1);
    gfx_text(&d->cv, x0 + 2 * sc, y - GFX_CELL_H * sc - sc, lab, sc, gfx_colour(COL_DIM));
  }
  int colw = w / KB_HIST + 1;
  for (int k = 0; k < d->dev.kb_n; k++) {
    int note = d->dev.kb_hist[k];
    if (note < 0) continue;
    if (note < lo) note = lo;
    if (note >= lo + span) note = lo + span - 1;
    int x = x0 + w - 1 - (d->dev.kb_n - 1 - k) * (w - 1) / (KB_HIST - 1);
    int y = y0 + h - 1 - (note - lo) * (h - 1) / span;
    int bx = x - colw + 1, bw = colw;                                 /* the bar reaches left of x; the oldest ones would poke out past the frame, so cut them at its edge */
    if (bx < x0) { bw -= x0 - bx; bx = x0; }
    gfx_fill(&d->cv, bx, y - sc, bw, 2 * sc, gfx_colour(k == d->dev.kb_n - 1 ? COL_AMB : COL_MAG));
  }
  gfx_frame(&d->cv, x0, y0, w, h, gfx_colour(s->mem[REG_KBGATE] ? COL_AMB : COL_LINE));
  view_text(v, 0, 2 + prows, "older", COL_DIM);
  view_text_right(v, 0, v->cols - 1, 2 + prows, "now", COL_DIM);
  draw_settings(d, v, DEV_KEYS, sx, sy, swidth);
  int nset; settings_of(DEV_KEYS, &nset);
  /* In swell mode the keys play no notes, so the trace shows only which pitch; how far the swell has opened the gate is this
     bar, on the spare row under the settings (the same LPG bar as the STICKS tab's). */
  if (fez_reg_read(s, REG_KBMODE) == 1) {
    view_text(v, sx, sy + nset, "LPG", COL_DIM);
    view_bar(v, sx + 8, sy + nset, swidth - 8 > 4 ? swidth - 8 : 4, fez_reg_read(s, REG_LPG) / 32767.0, COL_MAG, COL_SEL);
  }

  /* the keys, as a little piano. Black keys sit between the white ones above them, so the rows line up like the real thing.
     The white keys are semitones 0 2 4 5 7 9 11 of an octave and the black ones 1 3 6 8 10 (the gaps are E-F and B-C). */
  static const int WHITE[7] = { 0, 2, 4, 5, 7, 9, 11 };
  static const int BLACK[5] = { 1, 3, 6, 8, 10 }, BLACK_COL[5] = { 1, 3, 7, 9, 11 };
  int ly = sy + nset + 1, lx = 2;                                              /* under the settings, one line of space */
  for (int row = 1; row >= 0; row--) {                                         /* the upper octave first, as it sits above on the keyboard */
    const char *keys = row ? KB_KEYS_HIGH : KB_KEYS_LOW;
    int top = ly + (1 - row) * 2;                                              /* each octave is two lines: black keys, then white */
    for (int i = 0; i < 7; i++) {
      char ch = keys[WHITE[i]], t[2] = { (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch), 0 };
      view_text(v, lx + 2 * i, top + 1, t, d->kb_key_note[(int)ch] ? COL_MAG : COL_FG);
    }
    for (int i = 0; i < 5; i++) {
      char ch = keys[BLACK[i]], t[2] = { (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch), 0 };
      if (fez_reg_read(s, REG_KBTYPE)) t[0] = '.';                           /* colour mode: the black keys are silent */
      view_text(v, lx + BLACK_COL[i], top, t, d->kb_key_note[(int)ch] ? COL_MAG : COL_DIM);
    }
    char name[24]; int oct = fez_reg_read(s, REG_KBOCT) + row;
    if (fez_reg_read(s, REG_KBTYPE)) snprintf(name, sizeof name, "degrees %d to %d", 7 * row, 7 * row + 6);   /* colour mode: steps, not octaves */
    else snprintf(name, sizeof name, "C%d to B%d", oct, oct);
    view_text(v, lx + 16, top + 1, name, COL_DIM);
  }
}

static void draw_lorenz(Desk *d, View *v, int pane_w, int prows, int sx, int sy, int swidth) {
  FezSynth *s = d->synth;
  int x0 = v->x, y0 = v->y + 2 * v->rh, w = pane_w, h = prows * v->rh, sc = d->scale;
  gfx_fill(&d->cv, x0, y0, w, h, gfx_colour(COL_PNL));
  gfx_fill(&d->cv, x0 + w / 2, y0, 1, h, gfx_colour(COL_SEL));                 /* the zero axes */
  gfx_fill(&d->cv, x0, y0 + h / 2, w, 1, gfx_colour(COL_SEL));
  /* the trace, oldest to newest, fading in. Register values -32768..32767 fill the box. */
  int px = 0, py = 0;
  for (int k = 0; k < d->dev.lz_n; k++) {
    int i = (d->dev.lz_head - d->dev.lz_n + k + LZ_HIST) % LZ_HIST;
    int x = x0 + (int)((d->dev.lz_x[i] + 32768) / 65536.0 * (w - 1)), y = y0 + h - 1 - (int)((d->dev.lz_z[i] + 32768) / 65536.0 * (h - 1));
    if (k > 0) gfx_line(&d->cv, px, py, x, y, gfx_mix(gfx_colour(COL_SEL), gfx_colour(COL_CYN), (double)k / d->dev.lz_n));
    px = x; py = y;
  }
  if (d->dev.lz_n) {                                                           /* the present: a dot, kept inside the box when the trace touches its edge */
    int dx = px - sc < x0 ? x0 : px - sc > x0 + w - 3 * sc ? x0 + w - 3 * sc : px - sc;
    int dy = py - sc < y0 ? y0 : py - sc > y0 + h - 3 * sc ? y0 + h - 3 * sc : py - sc;
    gfx_fill(&d->cv, dx, dy, 3 * sc, 3 * sc, gfx_colour(COL_AMB));
  }
  gfx_frame(&d->cv, x0, y0, w, h, gfx_colour(COL_LINE));

  draw_settings(d, v, DEV_LORENZ, sx, sy, swidth);
  static const char *const AXIS[3] = { "X", "Y", "Z" };
  for (int a = 0; a < 3; a++) {
    int val = fez_reg_read(s, REG_LZX + a);
    char buf[16]; snprintf(buf, sizeof buf, "%d", val);
    view_text(v, sx, sy + 4 + a, AXIS[a], COL_DIM);
    view_bar(v, sx + 2, sy + 4 + a, swidth - 10 > 4 ? swidth - 10 : 4, (val + 32768) / 65535.0, COL_CYN, COL_SEL);
    view_text_right(v, sx + swidth - 7, 6, sy + 4 + a, buf, COL_FG);
  }
  if (!d->handheld && sy + 8 < v->rows - 1) view_text(v, sx, sy + 8, "Space or r: restart", COL_DIM);
}

/* The DEVICES tab turns through its first four pages; DELAY, KEYS and STICK are tabs of their own (see the end of this file). */
static void turn_page(Desk *d, int step) {                                                /* step +1 or -1, wrapping */
  d->dev.sub = (d->dev.sub + step + DEV_PAGES) % DEV_PAGES;
}

/* ---------------------------------------------------------------- the stick (handheld)

   The left stick (on the STICKS tab) picks a degree of the scale by its direction: up is the root, and each 45 degrees clockwise is the next
   degree, so the eight directions are degrees 0 to 7 (a seven-note scale reaches the octave at up-left). Two modes:
     play   pushing out plays the note (through fez_note_on, like a key: the envelope fires and holds; KBPUL pulsers fire);
            moving round to another direction plays the next, and letting the stick go back to the centre lets go.
     swell  the direction sets PITCH without a new attack, and how far the stick is pushed sets LPG (the gate held
            open by hand), so a note swells in and fades as the stick returns. */
#define PI_ 3.14159265358979323846     /* C99 has no M_PI */
#define STK_ON  12000                  /* pushed this far (of 32767) the stick picks a direction */
#define STK_OFF 8000                   /* and lets go only back inside this: the gap stops a note chattering at the edge */
#define STK_DEAD 4096                  /* LPG is 0 inside this (a stick at rest is never exactly at the centre) */
#define STK_HOLD 30.0                  /* degrees: the direction changes only this far past the middle of its slice (22.5 + 7.5) */

static int stick_pitch(const Desk *d, int dir) {        /* the pitch (8.8) of direction dir: the root plus degree dir of the scale or colour */
  FezSynth *s = d->synth;
  int k = fez_reg_read(s, REG_STKSCALE);
  int above = fez_reg_read(s, REG_STKTYPE) ? fez_colour_degree(k, dir) : fez_scale_degree(k > 7 ? 7 : k, dir);
  return fez_clamp(fez_reg_read(s, REG_STKROOT) + above, 0, 32767);
}

void tab_devices_stick_release(Desk *d) {
  if (d->dev.stk_note >= 0) fez_note_off(d->synth, d->dev.stk_note);
  if (d->dev.stk_swell) fez_reg_write(d->synth, REG_LPG, 0);
  d->dev.stk_note = d->dev.stk_dir = -1; d->dev.stk_swell = 0;
  d->dev.dpad = 0; d->dev.dpad_level = 0;
}

void tab_devices_stick(Desk *d, int x, int y) {
  FezSynth *s = d->synth;
  int swell = fez_reg_read(s, REG_STKMODE) == 1;
  d->dev.stk_x = x; d->dev.stk_y = y;
  /* 1) a change of mode lets go of what the other mode held */
  if (swell && d->dev.stk_note >= 0) { fez_note_off(s, d->dev.stk_note); d->dev.stk_note = -1; }
  if (!swell && d->dev.stk_swell) { fez_reg_write(s, REG_LPG, 0); d->dev.stk_swell = 0; }
  /* 2) how far and which way. atan2(x, y) measures the angle from straight up, clockwise, in -180..180 degrees. */
  double mag = sqrt((double)x * x + (double)y * y), ang = atan2((double)x, (double)y) * 180.0 / PI_;
  if (ang < 0) ang += 360;
  int out = mag > STK_ON || (d->dev.stk_dir >= 0 && mag > STK_OFF);
  if (!out) d->dev.stk_dir = -1;
  else {
    int dir = (int)floor((ang + 22.5) / 45.0) % 8;                       /* the 45 degree slice it points into */
    if (d->dev.stk_dir >= 0 && dir != d->dev.stk_dir) {                  /* near a border: keep the old slice until clearly past it */
      double off = fabs(ang - d->dev.stk_dir * 45.0);
      if (off > 180) off = 360 - off;
      if (off < STK_HOLD) dir = d->dev.stk_dir;
    }
    d->dev.stk_dir = dir;
  }
  /* 3) play: a new direction is a new note. The keyboard device takes whole notes, so the stick presses the nearest key
     (the attack, KBNOTE, KBPUL) and then sets PITCH exactly, for a colour's just notes that fall between keys. The new key
     goes down before the old one comes up, so the voice never sees no key held between them. */
  if (!swell) {
    int pitch = d->dev.stk_dir >= 0 ? stick_pitch(d, d->dev.stk_dir) : -1;
    if (pitch != (d->dev.stk_note >= 0 ? d->dev.stk_pitch : -1)) {
      int note = pitch >= 0 ? (pitch + 128) / 256 : -1, old = d->dev.stk_note;
      if (note >= 0) { fez_note_on(s, note); fez_reg_write(s, REG_PITCH, pitch); }
      if (old >= 0 && old != note) fez_note_off(s, old);                  /* the same key again was simply pressed again */
      d->dev.stk_note = note; d->dev.stk_pitch = pitch;
    }
    return;
  }
  /* 4) swell: the direction moves PITCH (no attack); the distance past the dead zone opens the gate, 0 to full */
  if (d->dev.stk_dir >= 0) fez_reg_write(s, REG_PITCH, stick_pitch(d, d->dev.stk_dir));
  double open = (mag > 32767 ? 32767 : mag) - STK_DEAD;
  fez_reg_write(s, REG_LPG, open > 0 ? (int)(open * 32767 / (32767 - STK_DEAD)) : 0);
  d->dev.stk_swell = 1;
}

/* The D-pad on the STICKS tab, for a device with no sticks (or as well as them). Its eight directions, diagonals included, are
   the stick's eight 45 degree slices, so a press is the stick pushed all the way that way. To play notes it goes through
   tab_devices_stick as such a push. A D-pad cannot say how far it is pushed, so for a swell the time held stands in for
   the distance: tab_devices_dpad_tick opens LPG over STKSWELL ms while a direction is held and closes it over the
   same time once none is; changing direction meanwhile only changes the note. */
static const signed char DPAD_DIR[16] = {      /* the bits held (1 up, 2 right, 4 down, 8 left) to a direction, -1 for none or nonsense */
  -1, 0, 2, 1, 4, -1, 3, -1, 6, 7, -1, -1, 5, -1, -1, -1 };

void desk_gamepad_dpad(Desk *d, int bit, int down) {
  if (down) d->dev.dpad |= bit; else d->dev.dpad &= ~bit;
  if (d->layouts[d->layout].tab[d->focus] != TAB_STICKS) return;   /* elsewhere it is only remembered (desk_tick lets go) */
  int dir = DPAD_DIR[d->dev.dpad & 15];
  int x = dir >= 0 ? (int)lround(32767 * sin(dir * 45.0 * PI_ / 180)) : 0, y = dir >= 0 ? (int)lround(32767 * cos(dir * 45.0 * PI_ / 180)) : 0;
  if (fez_reg_read(d->synth, REG_STKMODE) != 1) { tab_devices_stick(d, x, y); return; }   /* play: a full push that way */
  d->dev.stk_x = x; d->dev.stk_y = y;                              /* swell: the note now (no attack), the gate in the tick */
  d->dev.stk_dir = dir;
  if (dir >= 0) { fez_reg_write(d->synth, REG_PITCH, stick_pitch(d, dir)); d->dev.stk_swell = 1; }
}

/* Each frame while STICKS is in front: a D-pad swell opens or closes by the time that passed. */
void tab_devices_dpad_tick(Desk *d, double dt_ms) {
  if (fez_reg_read(d->synth, REG_STKMODE) != 1 || (!d->dev.dpad && d->dev.dpad_level <= 0)) return;   /* nothing of the D-pad's to move */
  double step = dt_ms / fez_reg_read(d->synth, REG_STKSWELL);
  d->dev.dpad_level += DPAD_DIR[d->dev.dpad & 15] >= 0 ? step : -step;
  d->dev.dpad_level = d->dev.dpad_level < 0 ? 0 : d->dev.dpad_level > 1 ? 1 : d->dev.dpad_level;
  fez_reg_write(d->synth, REG_LPG, (int)lround(d->dev.dpad_level * 32767));
  d->dev.stk_swell = 1;                                            /* LPG is ours: leaving the tab puts it back to 0 */
}

/* A gamepad's sticks, the handheld's or one plugged into a computer (SDL numbers the axes 0 left X, 1 left Y, 2 right X,
   3 right Y). Each direction is a modulation pot, MP0 to MP3, except that on the STICKS tab the left stick plays (above). */
#define STICK_DEADZONE 4096           /* a stick at rest wanders a little: inside this the pot sits exactly at its centre */

void desk_gamepad_axis(Desk *d, int axis, int raw) {
  if (axis < 0 || axis > 3) return;
  int v = raw < -32767 ? -32767 : raw;               /* keep -v in range */
  if (axis & 1) v = -v;                              /* SDL's Y is negative upwards; the pot should rise when you push up */
  if (axis < 2 && d->layouts[d->layout].tab[d->focus] == TAB_STICKS) {   /* the STICKS tab in front: the left stick plays, and MP0/MP1 stay put */
    tab_devices_stick(d, axis == 0 ? v : d->dev.stk_x, axis == 1 ? v : d->dev.stk_y);
    return;
  }
  /* 1) take off the dead zone and stretch what is left to the full range, so the pot leaves its centre smoothly */
  int mag = v < 0 ? -v : v;
  mag = mag <= STICK_DEADZONE ? 0 : (int)((long)(mag - STICK_DEADZONE) * 32767 / (32767 - STICK_DEADZONE));
  v = v < 0 ? -mag : mag;
  /* 2) the pot takes the stick as it is: 0 at rest, -32767..32767 at full push */
  fez_set_pot(d->synth, axis, v);
}

/* A gamepad's A B X Y (by SDL's names, 0 to 3) on the desktop: on the STICKS tab they fire pulsers P0 to P3. */
void desk_gamepad_button(Desk *d, int button) {
  if (button >= 0 && button < NUM_PULSERS && d->layouts[d->layout].tab[d->focus] == TAB_STICKS) d->synth->vm.pending |= 1u << button;   /* on the next tick, as TRIG does */
}

/* The stick's picture: the eight directions as a ring of note names (degree numbers for colours) round the centre, the one held lit, and a dot where
   the stick is now. In swell mode a bar along the bottom shows LPG. */
static void draw_stick(Desk *d, View *v, int x0, int y0, int side, int sx, int sy, int swidth) {
  FezSynth *s = d->synth;
  int sc = d->scale, R = side / 2, cx = x0 + R, cy = y0 + R;       /* a circle: its box is square, side pixels each way */
  int tr = R - v->rh;                                               /* the note names sit on a ring just inside the edge */
  uint32_t edge = gfx_colour(d->dev.stk_dir >= 0 ? COL_AMB : COL_LINE);
  for (int k = 0; k < 64; k++) {                                    /* the outline: 64 short straight lines make a smooth circle */
    double a0 = k * 2 * PI_ / 64, a1 = (k + 1) * 2 * PI_ / 64;
    gfx_line(&d->cv, cx + (int)(sin(a0) * (R - 1)), cy - (int)(cos(a0) * (R - 1)), cx + (int)(sin(a1) * (R - 1)), cy - (int)(cos(a1) * (R - 1)), edge);
  }
  for (int dir = 0; dir < 8; dir++) {
    double a = dir * 45.0 * PI_ / 180.0;
    char name[8];
    if (fez_reg_read(s, REG_STKTYPE)) snprintf(name, sizeof name, "%d", dir);   /* colours are just-intoned: a note name would need an offset, so show the degree */
    else regview_fmt_note(name, sizeof name, stick_pitch(d, dir));
    int tx = cx + (int)(sin(a) * tr) - (int)strlen(name) * v->cw / 2, ty = cy - (int)(cos(a) * tr) - v->rh / 2;
    gfx_text(&d->cv, tx, ty, name, sc, gfx_colour(dir == d->dev.stk_dir ? COL_MAG : dir == 0 ? COL_GRN : COL_FG));   /* the root in green */
  }
  int dx = cx + d->dev.stk_x * tr / 2 / 32767, dy = cy - d->dev.stk_y * tr / 2 / 32767;   /* the stick, at half the ring's size */
  gfx_line(&d->cv, cx, cy, dx, dy, gfx_colour(COL_SEL));
  gfx_fill(&d->cv, dx - sc, dy - sc, 3 * sc, 3 * sc, gfx_colour(d->dev.stk_dir >= 0 ? COL_MAG : COL_DIM));
  draw_settings(d, v, DEV_STICK, sx, sy, swidth);
  int n; settings_of(DEV_STICK, &n);
  if (fez_reg_read(s, REG_STKMODE) == 1) {
    view_text(v, sx, sy + n, "LPG", COL_DIM);
    view_bar(v, sx + 8, sy + n, swidth - 8 > 4 ? swidth - 8 : 4, fez_reg_read(s, REG_LPG) / 32767.0, COL_MAG, COL_SEL);
  }
  /* The four face buttons fire the pulsers: one pad each, lit for 200 ms (40 ticks) after its pulser fires, by hand or by its clock. */
  static const char *const BUTTON[NUM_PULSERS] = { "A", "B", "X", "Y" };
  int py = sy + n + 1, pw = (swidth + 1) / NUM_PULSERS;
  for (int p = 0; p < NUM_PULSERS; p++) {
    unsigned long since = s->tick_count - s->pulsers[p].last_fire;
    double light = s->pulsers[p].last_fire && since < 40 ? 1.0 - since / 40.0 : 0.0;
    int x = v->x + (sx + p * pw) * v->cw, y = v->y + py * v->rh;
    gfx_fill(&d->cv, x, y, (pw - 1) * v->cw, v->rh, gfx_mix(gfx_colour(COL_PNL), gfx_colour(COL_MAG), light));
    char buf[12]; snprintf(buf, sizeof buf, "%s P%d", BUTTON[p], p);
    view_text(v, sx + p * pw + 1, py, buf, light > 0.5 ? COL_BG : COL_FG);
  }
}

/* One page, whichever tab shows it. Row 0 is the page names (DEVICES) or the tab's title (KEYS, STICKS); the picture starts at row 2. */
/* The help of the selected setting, as the CTRL and BUFFER tabs show it. Normally one line on the bottom row, which every page
   keeps free. The handheld's cellular page (compact) uses its bottom rows for its own status, so there the help is wrapped
   into the empty space under the settings instead; and a page squeezed to its smallest picture has no free row, so it
   shows none. */
static void draw_setting_help(Desk *d, View *v, int sub, int room, int compact, int sx, int sy, int swidth) {
  int n; const Setting *st = settings_of(sub, &n);
  const Setting *sel = &st[d->dev.sel[sub]];
  const char *help = NULL;
  for (int i = 0; i < NAME_COUNT; i++)
    if (NAME_TABLE[i].addr == sel->addr) { help = regview_help(NAME_TABLE[i].name); break; }
  if (!help || !room) return;
  if (compact) {
    char lines[4][64];
    int k = wrap_text(help, swidth, lines, 4);
    for (int i = 0; i < k && sy + n + 1 + i < v->rows - 3; i++) view_text(v, sx, sy + n + 1 + i, lines[i], COL_DIM);
  } else view_text(v, 0, v->rows - 1, help, COL_DIM);
}

static void page_draw(Desk *d, View *v, int sub) {
  if (sub < DEV_PAGES) view_pages(v, DEVICE_NAMES, DEV_PAGES, sub);
  else if (sub == DEV_STICK) { /* one page: the tab bar names it, so no title row */ }
  else if (d->handheld && sub == DEV_DELAY) { /* no title: see top below */ }
  else view_pages(v, &DEVICE_NAMES[sub], 1, 0);

  /* Wide tiles: the picture on the left, the settings beside it. Narrow tiles: the settings go under the picture. */
  int top_only = sub == DEV_DELAY || sub == DEV_KEYS || sub == DEV_QUANTISER || sub == DEV_STICK;   /* these pictures are always on top, full width, the text always below */
  int pane_w = 16 * v->rh, wide = v->w >= pane_w + 26 * v->cw && !top_only;
  /* The cellular page on a small screen (the Brick's 256x192): shrink the picture's cells until the settings fit beside it. */
  int cs = v->rh, compact = 0;
  if (sub == DEV_CELLULAR && !wide) {
    int fit = (v->w - 26 * v->cw) / 16;                                      /* the settings and the status text need 24 columns, plus gaps */
    if (fit >= 6) { cs = fit < v->rh ? fit : v->rh; compact = 1; pane_w = 16 * cs; }
  }
  /* The handheld's delay page has one page and no sub-tabs, so it drops its title row and the blank row under it (the tab bar
     names the screen) and gives the room to the picture and the help line. */
  int top = (d->handheld && sub == DEV_DELAY) ? 0 : 2;                       /* the first row of the picture */
  int prows, sx, sy, swidth, room = 1;                                      /* room: the bottom row is free for the setting's help */
  if (compact) { prows = v->rows - 5; sx = (pane_w + v->cw - 1) / v->cw + 2; sy = 2; swidth = v->cols - sx - 1; }   /* 5 = the two header rows and the blank and two status rows below */
  else if (wide) { prows = v->rows - 3; sx = (pane_w + v->cw - 1) / v->cw + 2; sy = 2; swidth = v->cols - sx - 1; }   /* 3 = the two header rows and the help row */
  else {
    /* Narrow (or top_only): the picture on top, then a blank row, then the text. Rows the text needs under the picture:
       the blank row, the n settings, and each page's own lines below them (delay none; quantiser and keys their live
       values and hints, which reach sy + 8; the others reach sy + 7). */
    int n; settings_of(sub, &n);
    int below = 1 + n + (sub == DEV_DELAY ? 1 : sub == DEV_STICK ? 3 : sub == DEV_QUANTISER || sub == DEV_KEYS ? 6 : 5);   /* every page keeps the bottom row for the selected setting's help (the stick's pulser pads sit just above it) */
    prows = v->rows - top - below;
    if (sub == DEV_QUANTISER && prows > 7) prows = 7;                        /* the piano is never taller than 7 rows: keep the text right under it */
    if (prows < 3) { prows = 3; room = 0; }                                  /* squeezed to the smallest picture: the settings fill the screen */
    sx = 0; sy = top + prows + 1; swidth = v->cols - 1;
  }
  if (sub == DEV_STICK) {
    /* The picture is a circle in a square box. Beside the settings when the tile is wide enough for both (the box is as tall as
       the tile, and the settings need 30 columns); otherwise the circle goes on top and the settings run full width under it. */
    int n; settings_of(sub, &n);
    int side = v->rows * v->rh - v->rh, beside_w = v->w - 30 * v->cw;      /* minus the help row */
    if (side <= beside_w) {
      sx = (side + v->cw - 1) / v->cw + 1; sy = 0; swidth = v->cols - sx - 1;
      draw_stick(d, v, v->x, v->y, side, sx, sy, swidth);
    } else {
      int below = n + 4;                                                   /* settings, LPG bar, pads, a blank row and the help row */
      side = (v->rows - below) * v->rh;
      if (side > v->w - 2) side = v->w - 2;
      sx = 0; sy = v->rows - below + 1; swidth = v->cols - 1;
      draw_stick(d, v, v->x + (v->w - side) / 2, v->y, side, sx, sy, swidth);
    }
    draw_setting_help(d, v, sub, 1, 0, sx, sy, swidth);
    return;
  }
  if (prows < 3) return;
  if (sub == DEV_CELLULAR) draw_cellular(d, v, prows, cs, compact, sx, sy, swidth);
  else if (sub == DEV_LORENZ) draw_lorenz(d, v, wide ? pane_w : v->w - 2, prows, sx, sy, swidth);
  else if (sub == DEV_QUANTISER) draw_quantiser(d, v, wide ? pane_w : v->w - 2, prows, sx, sy, swidth);
  else if (sub == DEV_DELAY) { draw_delay(d, v, v->w - 2, prows, top); draw_settings(d, v, DEV_DELAY, sx, sy, swidth); }
  else if (sub == DEV_KEYS) draw_keys(d, v, v->w - 2, prows, sx, sy, swidth);
  else draw_turing(d, v, pane_w, prows, sx, sy, swidth);
  draw_setting_help(d, v, sub, room, compact, sx, sy, swidth);
}

void tab_devices_draw(Desk *d, View *v) { page_draw(d, v, d->dev.sub); }

/* ---------------------------------------------------------------- keys */


static void stop_entry(Desk *d) { entry_clear(&d->dev.in); }

/* A setting's top value. The stick's SCALE is the one that moves: 8 scales, or 16 colours. */
static int setting_hi(const Desk *d, const Setting *t) {
  return t->addr == REG_STKSCALE && !fez_reg_read(d->synth, REG_STKTYPE) ? 7 : t->hi;
}

/* The page's main action: step the automaton or the Turing machine, switch the quantiser or the freeze, or restart the attractor. */
static void action(Desk *d, int sub) {
  if (sub == DEV_CELLULAR) fez_reg_write(d->synth, REG_CASTEP, 1);
  else if (sub == DEV_QUANTISER) fez_reg_write(d->synth, REG_QON, !fez_reg_read(d->synth, REG_QON));
  else if (sub == DEV_TURING) fez_reg_write(d->synth, REG_TMSTEP, 1);
  else if (sub == DEV_KEYS) desk_all_notes_off(d);                              /* a stuck note, or just tidying up */
  else if (sub == DEV_STICK) { tab_devices_stick_release(d); fez_reg_write(d->synth, REG_STKMODE, !fez_reg_read(d->synth, REG_STKMODE)); }   /* play or swell */
  else if (sub == DEV_DELAY) fez_reg_write(d->synth, REG_DLYFRZ, fez_reg_read(d->synth, REG_DLYFRZ) >= 16384 ? 0 : 32767);   /* freeze on or off */
  else fez_reg_write(d->synth, REG_LZSEED, rand() & 0x7fff);                         /* ponytail: libc rand, not the synth's generator: a UI gesture needs no replay */
}

static void page_key(Desk *d, int sub, int key, int mods) {
  int n; const Setting *st = settings_of(sub, &n);
  int *sel = &d->dev.sel[sub];
  switch (key) {
    case KEY_UP:   *sel = (*sel + n - 1) % n; stop_entry(d); break;
    case KEY_DOWN: *sel = (*sel + 1) % n; stop_entry(d); break;
    case KEY_LEFT: case KEY_RIGHT: {
      const Setting *t = &st[*sel];
      int dir = key == KEY_RIGHT ? 1 : -1, v = fez_reg_read(d->synth, t->addr);
      fez_reg_write(d->synth, t->addr, fez_clamp(v + dir * ((mods & MOD_SHIFT) ? t->coarse : t->step), t->lo, setting_hi(d, t)));
      if (t->addr == REG_STKTYPE && fez_reg_read(d->synth, REG_STKSCALE) > 7 && !fez_reg_read(d->synth, REG_STKTYPE)) fez_reg_write(d->synth, REG_STKSCALE, 7);   /* back to scales: there are only 8 */
      stop_entry(d);
      break;
    }
    case KEY_ENTER:
      if (d->dev.in.editing) { fez_reg_write(d->synth, st[*sel].addr, fez_clamp(atoi(d->dev.in.buf), st[*sel].lo, setting_hi(d, &st[*sel]))); stop_entry(d); }
      else action(d, sub);
      break;
    case KEY_ESC: stop_entry(d); break;
    case KEY_BACKSPACE:
      entry_backspace(&d->dev.in);
      break;
    default: break;
  }
}

static void page_text(Desk *d, int sub, int ch) {
  if (sub == DEV_KEYS && ch != ' ') return;            /* on the KEYS tab the letters and digits are notes (played from key events), not typing */
  if (ch >= '0' && ch <= '9') {
    entry_add(&d->dev.in, ch, 5);                                   /* 5 characters: 0..32767 */
  } else if (ch == ' ') { if (!d->dev.in.editing) action(d, sub); }
  else if (sub == DEV_CELLULAR && (ch == 'n' || ch == 'N')) fez_reg_write(d->synth, REG_CAROW, rand() & 0xffff);
  else if (sub == DEV_CELLULAR && (ch == 'c' || ch == 'C')) fez_reg_write(d->synth, REG_CAROW, 1 << 8);
  else if (sub == DEV_LORENZ && (ch == 'r' || ch == 'R')) action(d, sub);
  else if (sub == DEV_TURING && (ch == 'n' || ch == 'N')) fez_reg_write(d->synth, REG_TMBITS, (int16_t)(rand() & ((1 << fez_reg_read(d->synth, REG_TMLEN)) - 1)));   /* only the bits the loop uses. ponytail: libc rand, as above */
}

/* ---------------------------------------------------------------- the tabs

   DEVICES turns through its four pages ([ ] or Tab); DELAY, KEYS and STICKS are one page each, drawn and driven by the same code. */
void tab_devices_key(Desk *d, int key, int mods) {
  if (key == KEY_TAB) { turn_page(d, mods & MOD_SHIFT ? -1 : 1); stop_entry(d); return; }
  page_key(d, d->dev.sub, key, mods);
}
void tab_devices_text(Desk *d, int ch) {
  if (ch == '[' || ch == ']') { turn_page(d, ch == ']' ? 1 : -1); stop_entry(d); return; }
  page_text(d, d->dev.sub, ch);
}
void tab_delay_draw(Desk *d, View *v)           { page_draw(d, v, DEV_DELAY); }
void tab_delay_key(Desk *d, int key, int mods)  { page_key(d, DEV_DELAY, key, mods); }
void tab_delay_text(Desk *d, int ch)            { page_text(d, DEV_DELAY, ch); }
void tab_keys_draw(Desk *d, View *v)            { page_draw(d, v, DEV_KEYS); }
void tab_keys_key(Desk *d, int key, int mods)   { page_key(d, DEV_KEYS, key, mods); }
void tab_keys_text(Desk *d, int ch)             { page_text(d, DEV_KEYS, ch); }
void tab_sticks_draw(Desk *d, View *v)          { page_draw(d, v, DEV_STICK); }
void tab_sticks_key(Desk *d, int key, int mods) { page_key(d, DEV_STICK, key, mods); }
void tab_sticks_text(Desk *d, int ch)           { page_text(d, DEV_STICK, ch); }
