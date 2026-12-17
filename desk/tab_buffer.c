/* The BUFFER tab: the tape and its eight voices.

   The buffer device is a circular tape of up to 30 seconds (BUF_MAX_SECONDS). One write head records into it (what it records, and how
   much of the voices' own output is fed back, are settings). Eight read voices play it back: a continuous voice is a
   delay tap or a free-running loop; a voice with a length is a grain, a short windowed snippet played once or looped.

   Two pages, switched with [ and ]:
     TAPE     the recording drawn as a waveform, with the write head (amber) and every voice's read position (numbered
              markers: magenta while playing, dim at the spot it would start), and the tape's settings below
     VOICES   a row for each of the eight voices, laid out as PULSERS is (see draw_voices_page): position, rate,
              length, level and four flags (REL relative to the head, REV reverse, TRK follows PITCH, LOOP loops)

   Keys, both pages:  Space  start the selected voice     S  stop it      R  record a one-shot     F  freeze or run the head
                      C  empty the tape
   TAPE:    Up/Down choose a setting, Left/Right change it (Shift: coarse), digits then Enter type a raw value
   VOICES:  Up/Down choose a voice, Left/Right move between cells (never changing a value), Enter on a value starts
            adjusting it (Left/Right, Shift coarse; Enter or Esc stops) or type a raw number then Enter; Enter or Space
            on a flag switches it. Values show in friendly units; the bottom line shows the raw register.
   A finger (the tablet, tab_buffer_tap): on a voice's cell picks it, and switches a flag; on the bar, a drag sideways
   sets the position.
   The waveform is read straight from the audio side's buffer once a frame (without the audio lock: see main.c; a frame may catch the tape mid-write, which only shows as a moment-old picture). */
#include "desk.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const Setting TAPE[] = {
  { "MODE",    REG_BWMODE, 0, 2, 1, 1 },          /* BWMODE */
  { "LENGTH",  REG_BUFMS, 50, 30000, 50, 1000 },   /* BUFMS */
  { "SOURCE",  REG_BWSRC, 0, 3, 1, 1 },          /* BWSRC */
  { "IN",      REG_BIN, 0, 32767, 512, 4096 }, /* BIN */
  { "FEEDBACK",REG_BWFB, 0, 32767, 512, 4096 }, /* BWFB */
  { "KEEP",    REG_BWKP, 0, 32767, 512, 4096 }, /* BWKP */
  { "WINDOW",  REG_GWIN, 0, 32767, 512, 4096 }, /* GWIN */
  { "ONE-SHOT",REG_BWLEN, 1, 32767, 512, 4096 }, /* BWLEN */
  { "TO FX",   REG_MIXBF, 0, 32767, 512, 4096 }, /* MIXBF: the mixer's own registers, here so the tape's level is at hand */
  { "TO VCA",  REG_MIXBP, 0, 32767, 512, 4096 }, /* MIXBP */
};
#define NTAPE ((int)(sizeof TAPE / sizeof *TAPE))

/* The voice table's value cells: register base address, range, steps, and how many text columns the value takes
   (right-aligned; voice_cols places them). */
typedef struct { const char *name; int base, lo, hi, step, coarse, width; } Col;
static const Col COLS[4] = {
  { "POS",  REG_GPOS0, 0, 32767, 256, 2048, 7 },          /* "30000ms" */
  { "RATE", REG_GRATE0, 0, 32767, 256, 3072, 6 },         /* a semitone; Shift: an octave. "C#4+50" */
  { "LEN",  REG_GLEN0, 0, 32767, 10, 500, 7 },            /* 10 ms, so short grains are in reach; Shift: 500 ms. "32767ms" */
  { "LVL",  REG_GLVL0, 0, 32767, 512, 4096, 4 },          /* "100%" */
};
static const char *const FLAG_NAME[4] = { "REL", "REV", "TRK", "LOOP" };   /* bits 0..3 of GFLG */
static const char *const FLAG_LETTER[4] = { "R", "V", "T", "L" };          /* the same, where the names do not fit */

static int voice_addr(int base, int voice) { return base + voice; }

/* What the voice actually uses: position, rate and level are matrix targets, so read their effective values. */
static int voice_value(const FezSynth *s, int c, int voice) {
  int a = voice_addr(COLS[c].base, voice);
  return (c == 0 || c == 1 || c == 3) ? s->eff[a] : s->mem[a];
}

/* ---------------------------------------------------------------- friendly text */

static void fmt_pct(char *out, size_t n, int v) { snprintf(out, n, "%d%%", (int)(v * 100.0 / 32767 + 0.5)); }

static void fmt_tape(char *out, size_t n, const FezSynth *s, int addr, int v) {
  static const char *const MODE[3] = { "frozen", "running", "one-shot" };
  static const char *const SRC[4] = { "post-gate", "raw osc", "raw mod", "mixer" };
  if (addr == REG_BWMODE) snprintf(out, n, "%s", MODE[fez_clamp(v, 0, 2)]);
  else if (addr == REG_BUFMS) snprintf(out, n, "%d ms", v);
  else if (addr == REG_BWSRC) snprintf(out, n, "%s", SRC[fez_clamp(v, 0, 3)]);
  else if (addr == REG_BWLEN) snprintf(out, n, "%.2f s", v / 32767.0 * s->mem[REG_BUFMS] / 1000.0);
  else fmt_pct(out, n, v);
}

/* A voice cell as text, in the unit a person thinks in. Position is milliseconds on the tape. */
static void fmt_cell(char *out, size_t n, const FezSynth *s, int c, int voice) {
  regview_fmt_device(out, n, s, voice_addr(COLS[c].base, voice), voice_value(s, c, voice));   /* the same text as CTRL */
}

/* ---------------------------------------------------------------- the waveform */

/* One column of the picture is the smallest and largest sample among the tape samples that fall in it. */
static void draw_wave(Desk *d, int x0, int y0, int w, int h) {
  const BufEngine *b = &d->synth->audio.buf;
  int len = b->len > 0 ? b->len : 1, mid = y0 + h / 2;
  gfx_fill(&d->cv, x0, y0, w, h, gfx_colour(COL_PNL));
  gfx_fill(&d->cv, x0, mid, w, 1, gfx_colour(COL_SEL));
  for (int col = 0; col < w; col++) {
    int i0 = (int)((long long)col * len / w), i1 = (int)((long long)(col + 1) * len / w);
    if (i1 <= i0) i1 = i0 + 1;
    if (i1 > len) i1 = len;
    float lo, hi;
    desk_wave_column(b->buf, i0, i1, &lo, &hi);
    /* full scale (plus or minus 1) reaches the edge of the picture */
    int y_top = mid - (int)(fminf(hi, 1) * (h / 2 - 1)), y_bot = mid - (int)(fmaxf(lo, -1) * (h / 2 - 1));
    gfx_fill(&d->cv, x0 + col, y_top, 1, y_bot - y_top + 1, gfx_colour(COL_CYN));
  }
  gfx_frame(&d->cv, x0, y0, w, h, gfx_colour(COL_LINE));
}

/* Is voice i making sound right now? A grain while its envelope is up, a continuous voice while its level is up. */
/* A sounding voice's ink. In colour it is magenta (movement). In a mono mode magenta is the same shade as the waveform (cyan) and
   green, so it is drawn in red instead: mono turns red into the hottest shade, underlined, which stands out. */
#define ACTIVE_INK (gfx_mono ? COL_RED : COL_MAG)
static int voice_active(const FezSynth *s, int i) { return s->audio.buf.vo[i].env > 0.001; }

/* Where a trigger starts voice i on the tape, 0 (the tape's start) to 1 (its end): POS, counted back from the write head
   if the voice is REL (as start_pos in core/buf.c). */
static double voice_start(const FezSynth *s, int i) {
  const BufEngine *b = &s->audio.buf;
  int len = b->len > 0 ? b->len : 1;
  double off = voice_value(s, 0, i) / 32767.0 * len;
  double pos = s->mem[REG_GFLG0 + i] & 1 ? b->wp - off : off;
  if (pos < 0) pos += len;
  return pos / len;
}

/* Where voice i is on the tape, 0 to 1: where it is reading while it sounds, else where a trigger would start it. */
static double voice_place(const FezSynth *s, int i) {
  const BufEngine *b = &s->audio.buf;
  return voice_active(s, i) ? b->vo[i].pos / (b->len > 0 ? b->len : 1) : voice_start(s, i);
}

/* How much of the tape a grain of voice i reads, 0 to 1: its length in time (LEN ms) times how fast it reads (the
   speed RATE, and PITCH if it tracks, give it: the audio side's ratio), over the tape's length. Negative when it
   reads backwards (REV). A continuous voice (LEN 0) has no end: it loops the whole tape, or with REL follows the write
   head round it, so it reads all of it (1). */
static double voice_span(const FezSynth *s, int i) {
  const BufEngine *b = &s->audio.buf;
  if (s->mem[REG_GLEN0 + i] == 0) return 1;
  double tape_ms = s->mem[REG_BUFMS] > 0 ? s->mem[REG_BUFMS] : 1;
  double span = s->mem[REG_GLEN0 + i] * b->ratio[i] / tape_ms;
  return span < -1 ? -1 : span > 1 ? 1 : span;
}
static void draw_tape_page(Desk *d, View *v) {
  FezSynth *s = d->synth;
  const BufEngine *b = &s->audio.buf;
  int sc = d->scale, len = b->len > 0 ? b->len : 1;
  int ph = fez_clamp(v->rows - 2 - 1 - NTAPE - 3, 3, 14);          /* picture rows: what is left after the header, ruler, settings, help */
  int x0 = v->x + sc, w = v->w - 2 * sc, y0 = v->y + 2 * v->rh, h = ph * v->rh;
  char buf[64];

  draw_wave(d, x0, y0, w, h);
  /* voices: a numbered marker per voice that has a level. Bright and moving while playing; dim where it would start. */
  for (int i = 0; i < BUF_VOICES; i++) {
    if (voice_value(s, 3, i) <= 0) continue;
    int active = voice_active(s, i);
    int x = x0 + (int)(voice_place(s, i) * (w - 1));
    int colour = active ? ACTIVE_INK : COL_DIM;
    gfx_fill(&d->cv, x, y0, 1, h, gfx_colour(colour));
    snprintf(buf, sizeof buf, "%d", i);
    gfx_text(&d->cv, x - GFX_CELL_W * sc / 2, y0 - v->rh + sc, buf, sc, gfx_colour(i == d->bf.voice ? COL_AMB : colour));
  }
  int hx = x0 + (int)((double)b->wp / len * (w - 1));           /* the write head */
  if (b->state != 0) gfx_fill(&d->cv, hx, y0, 2 * sc, h, gfx_colour(COL_AMB));
  else gfx_fill(&d->cv, hx, y0, sc, h, gfx_colour(COL_DIM));
  /* ruler: the tape's length, and the head's state */
  int ry = 2 + ph;
  snprintf(buf, sizeof buf, "0"); view_text(v, 0, ry, buf, COL_DIM);
  snprintf(buf, sizeof buf, "%d ms", s->mem[REG_BUFMS]); view_text_right(v, 0, v->cols - 1, ry, buf, COL_DIM);
  static const char *const STATE[3] = { "frozen", "running", "rec." };
  /* only the head's state goes red while recording; the selected voice is just the cursor, so it stays dim.
     %-7s pads the state to the longest word, so the voice text never moves when the state changes */
  int n = snprintf(buf, sizeof buf, "%-7s  ", STATE[fez_clamp(s->bw.state, 0, 2)]);
  view_text(v, 6, ry, buf, s->bw.state == 2 ? COL_RED : COL_DIM);
  snprintf(buf, sizeof buf, "voice %d selected", d->bf.voice);
  view_text(v, 6 + n, ry, buf, COL_DIM);

  /* settings */
  int first = 3 + ph, vis = v->rows - first - 2;
  if (vis < 1) vis = 1;
  if (vis > NTAPE) vis = NTAPE;
  int top = fez_clamp(d->bf.set - vis / 2, 0, NTAPE - vis);
  for (int r = 0; r < vis; r++) {
    int i = top + r, sel = i == d->bf.set, val = fez_reg_read(s, TAPE[i].addr);
    char text[32];
    if (sel) view_fill(v, 0, first + r, v->cols - 1, 1, COL_AMBD);
    view_text(v, 0, first + r, TAPE[i].name, sel ? COL_AMB : COL_FG);
    if (sel && d->bf.mode == BFM_TYPE) snprintf(buf, sizeof buf, "%s_", d->bf.in.buf); else snprintf(buf, sizeof buf, "%d", val);
    view_text_right(v, 9, 6, first + r, buf, sel && d->bf.mode == BFM_TYPE ? COL_AMB : COL_FG);
    fmt_tape(text, sizeof text, s, TAPE[i].addr, val);
    view_text(v, 17, first + r, text, COL_DIM);
  }
  const char *name = NULL;
  for (int i = 0; i < NAME_COUNT; i++) if (NAME_TABLE[i].addr == TAPE[d->bf.set].addr) { name = NAME_TABLE[i].name; break; }
  if (name) view_help_foot(v, regview_help(name));
}

/* ---------------------------------------------------------------- the voice table */

/* The VOICES page is laid out as PULSERS is: one tall row per voice that grows to fill the tile, toggle cells for the
   flags, and what the cell under the cursor does on the last row.

     TAPE  VOICES                                                    2 of 8 sounding
                                                                     <- a blank row, where there is room
         POS                          RATE     LEN   LVL
     V0  ---|====|-------------  1200ms    C4    cont   80%  [REL][REV][TRK][LOOP]
     V1  ...                                                 <- the name glows magenta while the voice sounds
     ---------------------------------------------------------------------------
     GPOS0 = 1200   Voice 0 start, as a share of the tape      <- the register under the cursor, and its help

   The bar is the whole tape. A mark shows where a trigger starts the voice (POS), the fill the stretch of tape a grain
   reads (its LEN, at its RATE; all of it for a continuous voice), and a magenta mark where it is reading while it sounds. Where
   it is drawn is kept in d->list (as PULSERS does), so a finger on the tablet finds what it saw (tab_buffer_tap). */

#define C_BAR 3                      /* the bar starts after the name ("V0") and a space */

/* Where the columns start, in text columns. The values and the flags are counted back from the tile's right edge, so the
   bar takes whatever width is left between the name and them. A tile too narrow for the flags' names (the handheld)
   gets cells three columns wide with a letter each. */
typedef struct { int val[4], flag, flag_w, bar_cols; } VoiceCols;
static VoiceCols voice_cols(int cols) {
  VoiceCols c;
  int right = cols - 1, values = 0;                           /* the last column stays blank, as on the other pages */
  for (int k = 0; k < 4; k++) values += COLS[k].width + 1;    /* each value and a space after it */
  c.flag_w = right - 4 * 5 - values >= C_BAR + 8 ? 5 : 3;     /* the names, if a bar of 8 or more still fits */
  c.flag = right - 4 * c.flag_w;
  int x = c.flag;
  for (int k = 3; k >= 0; k--) { x -= COLS[k].width + 1; c.val[k] = x; }
  c.bar_cols = c.val[0] - 1 - C_BAR;                          /* a space before the position's number */
  if (c.bar_cols < 3) c.bar_cols = 0;
  return c;
}

static void draw_voices_page(Desk *d, View *v) {
  FezSynth *s = d->synth;
  const BufEngine *b = &s->audio.buf;
  int sc = d->scale, rh = v->rh;
  VoiceCols c = voice_cols(v->cols);
  char buf[64];

  /* 1) The layout, top to bottom: the page names (tab_buffer_draw), a blank row, the column heads, eight voice rows, and
        the help on the last row. Each voice row is `th` pixels tall: a cell and a pixel at least, up to two text rows
        where the tile has room, on the tablet up to four (a finger's height). A tile with no room for the blank row (the
        handheld) leaves it out; one too short for everything shows what fits from the top. */
  int least_th = VIEW_CELL_H(sc) + sc;
  int head_row = 2, fixed = (head_row + 1) * rh + rh + 2 * sc;   /* names, blank, heads; the help and its rule */
  if (fixed + BUF_VOICES * least_th > v->h) { head_row = 1; fixed -= rh; }
  int th = fez_clamp((v->h - fixed) / BUF_VOICES, least_th, (d->tablet ? 4 : 2) * rh);
  int table_y = v->y + (head_row + 1) * rh, bottom = v->y + v->h - rh - 2 * sc;   /* rows stop above the help */
  int help_shown = table_y + BUF_VOICES * th <= bottom;
  if (!help_shown) bottom = v->y + v->h;

  /* for a finger (tab_buffer_tap): where the table was drawn */
  d->list.tab = TAB_BUFFER; d->list.x = v->x; d->list.y = table_y; d->list.rh = th; d->list.cw = v->cw;
  d->list.top = 0; d->list.rows = BUF_VOICES; d->list.bar_w = c.bar_cols * v->cw;
  d->bf.cols = v->cols;

  /* 2) how many sound, on the page names' row, and the column heads */
  int sounding = 0;
  for (int i = 0; i < BUF_VOICES; i++) sounding += voice_active(s, i);
  if (sounding) snprintf(buf, sizeof buf, "%d of %d sounding", sounding, BUF_VOICES); else snprintf(buf, sizeof buf, "none sounding");
  view_text_right(v, 14, v->cols - 15, 0, buf, COL_DIM);
  if (c.bar_cols) view_text(v, C_BAR, head_row, "POS", COL_DIM);
  for (int k = c.bar_cols ? 1 : 0; k < 4; k++) view_text_right(v, c.val[k], COLS[k].width, head_row, COLS[k].name, COL_DIM);

  /* 3) a row per voice */
  for (int i = 0; i < BUF_VOICES; i++) {
    int y = table_y + i * th, sel = i == d->bf.voice;
    if (y + th > bottom) break;
    int cur = sel ? d->bf.cell : -1, active = voice_active(s, i), loud = voice_value(s, 3, i) > 0;
    double glow = active ? fmin(b->vo[i].env, 1.0) : 0.0;
    if (sel) gfx_fill(&d->cv, v->x, y, (v->cols - 1) * v->cw, th, gfx_colour(COL_PNL));

    /* the name, glowing as the voice sounds */
    snprintf(buf, sizeof buf, "V%d", i);
    view_row_text(v, 0, 2, y, th, buf, gfx_mix(gfx_colour(sel ? COL_AMB : COL_FG), gfx_colour(ACTIVE_INK), glow), 0);

    /* the tape, as a bar: the stretch a grain reads, from its start point (see voice_span), then two marks across the
       bar, where a trigger starts the voice and where it is reading while it sounds */
    if (c.bar_cols) {
      int bx = v->x + C_BAR * v->cw, bw = c.bar_cols * v->cw, bh = rh / 2, by = y + (th - bh) / 2;
      double start = voice_start(s, i), span = voice_span(s, i);
      gfx_fill(&d->cv, bx, by, bw, bh, gfx_colour(COL_SEL));
      /* the stretch: amber when LEN is under the cursor. Forwards from the start, or backwards (REV); past an end of the
         tape it carries on from the other end, as the voice does, so it is drawn in two pieces */
      double from = span < 0 ? start + span : start, to = span < 0 ? start : start + span;
      uint32_t span_ink = gfx_colour(cur == 2 && d->bf.mode == BFM_ADJUST ? COL_GRN : cur == 2 ? COL_AMB : loud ? COL_CYN : COL_LINE);   /* (a quiet one dark, so its dim start mark shows) */
      for (int piece = -1; piece <= 1; piece++) {              /* the stretch, and its copies one tape to either side */
        double a = from + piece, z = to + piece;
        a = a < 0 ? 0 : a; z = z > 1 ? 1 : z;
        if (z > a) gfx_fill(&d->cv, bx + (int)(a * bw + 0.5), by, (int)((z - a) * bw + 0.5), bh, span_ink);
      }
      /* the start point: amber when POS is under the cursor (green while adjusting), and the read position */
      int start_ink = cur == 0 && d->bf.mode == BFM_ADJUST ? COL_GRN : cur == 0 ? COL_AMB : loud ? COL_FG : COL_DIM;
      gfx_fill(&d->cv, bx + (int)(start * (bw - 1)) - sc / 2, by - 2 * sc, 2 * sc, bh + 4 * sc, gfx_colour(start_ink));
      if (active) gfx_fill(&d->cv, bx + (int)(voice_place(s, i) * (bw - 1)), by - 2 * sc, sc, bh + 4 * sc, gfx_colour(ACTIVE_INK));
    }

    /* the values, in friendly units (a number being typed in its place) */
    for (int k = 0; k < 4; k++) {
      int here = cur == k, adjusting = here && d->bf.mode == BFM_ADJUST, typing = here && d->bf.mode == BFM_TYPE;
      if (here) gfx_fill(&d->cv, v->x + c.val[k] * v->cw - v->cw / 2, y + (th - rh) / 2, (COLS[k].width + 1) * v->cw, rh, gfx_colour(adjusting ? COL_GRN : COL_AMBD));
      if (typing) snprintf(buf, sizeof buf, "%s_", d->bf.in.buf); else fmt_cell(buf, sizeof buf, s, k, i);
      view_row_text(v, c.val[k], COLS[k].width, y, th, buf, gfx_colour(adjusting ? COL_BG : here ? COL_AMB : loud ? COL_FG : COL_DIM), 1);
    }

    /* the flags */
    for (int f = 0; f < 4; f++)
      view_cell(v, v->x + (c.flag + f * c.flag_w) * v->cw, y, th, c.flag_w * v->cw, c.flag_w >= 5 ? FLAG_NAME[f] : FLAG_LETTER[f],
                (s->mem[REG_GFLG0 + i] >> f) & 1, cur == 4 + f, 0);
  }

  /* 4) the register under the cursor and what it does, under a rule (as CTRL's help); "NAME = value" only where it fits */
  if (!help_shown) return;
  int a = d->bf.cell < 4 ? voice_addr(COLS[d->bf.cell].base, d->bf.voice) : REG_GFLG0 + d->bf.voice;
  const char *name = NULL;
  for (int i = 0; i < NAME_COUNT; i++) if (NAME_TABLE[i].addr == a) { name = NAME_TABLE[i].name; break; }
  if (d->bf.mode == BFM_ADJUST) snprintf(buf, sizeof buf, desk_buttons(d) ? "ADJUSTING: Left/Right, A when done" : "ADJUSTING: Left/Right, Enter when done");
  else if (!name) buf[0] = '\0';
  else if (v->cols >= 16 + 49) snprintf(buf, sizeof buf, "%-15s %s", "", regview_help(name));
  else snprintf(buf, sizeof buf, "%s", regview_help(name));
  view_help_foot(v, buf);
  if (name && d->bf.mode != BFM_ADJUST && v->cols >= 16 + 49) {   /* the raw value, in the space left at the start of the help */
    char raw[24]; snprintf(raw, sizeof raw, "%s = %d", name, fez_reg_read(s, a));
    view_text(v, 0, v->rows - 1, raw, COL_FG);
  }
}

void tab_buffer_draw(Desk *d, View *v) {
  int page = d->bf.page;
  static const char *const NAMES[BFP_COUNT] = { "TAPE", "VOICES" };
  view_pages(v, NAMES, BFP_COUNT, page);
  if (v->rows < 8) return;
  if (page == BFP_TAPE) draw_tape_page(d, v); else draw_voices_page(d, v);
}

/* ---------------------------------------------------------------- keys */

static void stop_entry(Desk *d) { d->bf.mode = BFM_NORMAL; entry_clear(&d->bf.in); }

/* The register and limits of whatever is under the cursor, or 0 if it is not a number (a flag). */
static int current_target(const Desk *d, int *addr, int *lo, int *hi, int *step, int *coarse) {
  if (d->bf.page == BFP_TAPE) { const Setting *t = &TAPE[d->bf.set]; *addr = t->addr; *lo = t->lo; *hi = t->hi; *step = t->step; *coarse = t->coarse; return 1; }
  if (d->bf.cell >= 4) return 0;
  const Col *c = &COLS[d->bf.cell];
  *addr = voice_addr(c->base, d->bf.voice); *lo = c->lo; *hi = c->hi; *step = c->step; *coarse = c->coarse;
  return 1;
}

static void change(Desk *d, int dir, int mods) {
  int addr, lo, hi, step, big;
  if (!current_target(d, &addr, &lo, &hi, &step, &big)) return;
  int v = fez_reg_read(d->synth, addr) + dir * regview_step(step, big, desk_step_size(mods));
  fez_reg_write(d->synth, addr, fez_clamp(v, lo, hi));
}

static void toggle_flag(Desk *d) {
  int a = REG_GFLG0 + d->bf.voice;
  fez_reg_write(d->synth, a, d->synth->mem[a] ^ (1 << (d->bf.cell - 4)));
}

void tab_buffer_key(Desk *d, int key, int mods) {
  FezSynth *s = d->synth;
  int tape = d->bf.page == BFP_TAPE;
  switch (key) {
    case KEY_UP: case KEY_DOWN: {
      int dir = key == KEY_DOWN ? 1 : -1;
      if (tape) d->bf.set = (d->bf.set + dir + NTAPE) % NTAPE;
      else d->bf.voice = (d->bf.voice + dir + BUF_VOICES) % BUF_VOICES;
      stop_entry(d);
      break;
    }
    case KEY_LEFT: case KEY_RIGHT: {
      int dir = key == KEY_RIGHT ? 1 : -1;
      if (tape) { change(d, dir, mods); stop_entry(d); }                    /* the tape page has one column: Left/Right change the value */
      else if (d->bf.mode == BFM_ADJUST) change(d, dir, mods);              /* the table: only while adjusting */
      else { d->bf.cell = fez_clamp(d->bf.cell + dir, 0, 7); stop_entry(d); }
      break;
    }
    case KEY_ENTER: {
      int addr, lo, hi, step, big;
      if (d->bf.mode == BFM_TYPE && current_target(d, &addr, &lo, &hi, &step, &big)) { fez_reg_write(s, addr, fez_clamp(atoi(d->bf.in.buf), lo, hi)); stop_entry(d); }
      else if (!tape && d->bf.cell >= 4) toggle_flag(d);
      else if (!tape) { d->bf.mode = d->bf.mode == BFM_ADJUST ? BFM_NORMAL : BFM_ADJUST; desk_say(d, d->bf.mode == BFM_ADJUST ? (desk_buttons(d) ? "ADJUSTING: Left/Right, A when done" : "ADJUSTING: Left/Right, Enter when done") : "RELEASED"); }
      break;
    }
    case KEY_ESC: stop_entry(d); break;
    case KEY_BACKSPACE: entry_backspace(&d->bf.in); if (!d->bf.in.editing && d->bf.mode == BFM_TYPE) d->bf.mode = BFM_NORMAL; break;
    case KEY_TAB: d->bf.page = !d->bf.page; stop_entry(d); break;
    default: break;
  }
}

void tab_buffer_text(Desk *d, int ch) {
  FezSynth *s = d->synth;
  if (ch == '[' || ch == ']') { d->bf.page = (d->bf.page + (ch == ']' ? 1 : BFP_COUNT - 1)) % BFP_COUNT; stop_entry(d); return; }
  if (ch >= '0' && ch <= '9') {                                                          /* a raw number for the cell under the cursor */
    if (d->bf.page == BFP_VOICES && d->bf.cell >= 4) return;
    if (d->bf.mode != BFM_TYPE) entry_clear(&d->bf.in);
    entry_add(&d->bf.in, ch, 5); d->bf.mode = BFM_TYPE;              /* 5 characters: 0..32767 */
    return;
  }
  if (d->bf.mode == BFM_TYPE) return;
  switch (ch) {
    case ' ':
      if (d->bf.page == BFP_VOICES && d->bf.cell >= 4) { toggle_flag(d); break; }       /* on a flag, Space is the toggle, as on the Pulsers tab */
      fez_reg_write(s, REG_GTRIG, 1 << d->bf.voice); break;                                   /* GTRIG */
    case 's': case 'S': fez_reg_write(s, REG_GSTOP, 1 << d->bf.voice); break;                  /* GSTOP */
    case 'r': case 'R': fez_reg_write(s, REG_BWTRIG, 1); desk_say(d, "RECORDING ONE-SHOT"); break;   /* BWTRIG */
    case 'f': case 'F':                                         /* by what the head is doing (BWSTAT), not BWMODE: after a one-shot it is frozen with BWMODE still 1 */
      fez_reg_write(s, REG_BWMODE, fez_reg_read(s, REG_BWSTAT) == 0 ? 1 : 0); desk_say(d, s->mem[REG_BWMODE] ? "HEAD RUNNING" : "HEAD FROZEN"); break;
    case 'c': case 'C': fez_clear_buffer(s); desk_say(d, "TAPE CLEARED"); break;
    default: break;
  }
}

/* ---------------------------------------------------------------- a finger */

/* The tablet: a finger on the VOICES table picks the voice and the cell under it. A flag switches; the bar starts a
   drag of the position (desk_drag), its whole width the whole tape; a value is picked, for the deck's arrows to change. */
void tab_buffer_tap(Desk *d, int x, int y) {
  if (d->bf.page != BFP_VOICES || d->list.tab != TAB_BUFFER || !d->list.cw || !d->list.rh) return;
  if (x < d->list.x || y < d->list.y || y >= d->list.y + BUF_VOICES * d->list.rh) return;
  VoiceCols c = voice_cols(d->bf.cols);
  int col = (x - d->list.x) / d->list.cw, cell = -1;
  stop_entry(d);
  d->bf.voice = (y - d->list.y) / d->list.rh;
  if (c.bar_cols && col >= C_BAR && col < C_BAR + c.bar_cols) cell = 0;
  for (int k = 0; k < 4; k++) if (col >= c.val[k] && col < c.val[k] + COLS[k].width) cell = k;
  if (col >= c.flag && col < c.flag + 4 * c.flag_w) cell = 4 + (col - c.flag) / c.flag_w;
  if (cell < 0) return;                                       /* the name or a gap: the voice is picked, nothing changes */
  d->bf.cell = cell;
  if (cell >= 4) { toggle_flag(d); return; }
  if (cell == 0 && c.bar_cols && col < C_BAR + c.bar_cols) {
    int a = voice_addr(COLS[0].base, d->bf.voice);
    d->drag.tab = TAB_BUFFER; d->drag.addr = a; d->drag.route = -1; d->drag.from = d->synth->mem[a];
    d->drag.w = d->list.bar_w; d->drag.span = 32767; d->drag.lo = 0; d->drag.hi = 32767; d->drag.snap = 1;
  }
}
