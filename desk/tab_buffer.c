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
   desk_wave reads short batches of samples under the audio lock. */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const Setting TAPE[] = {
    {"MODE",     REG_BWMODE, 0,  2,     1,   1   }, /* BWMODE */
    {"LENGTH",   REG_BUFMS,  50, 30000, 50,  1000}, /* BUFMS */
    {"SOURCE",   REG_BWSRC,  0,  3,     1,   1   }, /* BWSRC */
    {"IN",       REG_BIN,    0,  32767, 512, 4096}, /* BIN */
    {"FEEDBACK", REG_BWFB,   0,  32767, 512, 4096}, /* BWFB */
    {"KEEP",     REG_BWKP,   0,  32767, 512, 4096}, /* BWKP */
    {"WINDOW",   REG_GWIN,   0,  32767, 512, 4096}, /* GWIN */
    {"ONE-SHOT", REG_BWLEN,  1,  32767, 512, 4096}, /* BWLEN */
    {"TO FX",    REG_MIXBF,  0,  32767, 512, 4096}, /* MIXBF: the mixer's own registers, here so the tape's level is at hand */
    {"TO VCA",   REG_MIXBP,  0,  32767, 512, 4096}, /* MIXBP */
};
#define NTAPE ((int)(sizeof TAPE / sizeof *TAPE))

/* The voice table's value cells: register base address, range, steps, and how many text columns the value takes
   (voice_cells places them). */
typedef struct {
  const char *name;
  int base, lo, hi, step, coarse, width;
} Col;
static const Col COLS[4] = {
    {"POS",  REG_GPOS0,  0, 32767, 256, 2048, 7}, /* "30000ms" */
    {"RATE", REG_GRATE0, 0, 32767, 256, 3072, 6}, /* a semitone; Shift: an octave. "C#4+50" */
    {"LEN",  REG_GLEN0,  0, 32767, 10,  500,  7}, /* 10 ms, so short grains are in reach; Shift: 500 ms. "32767ms" */
    {"LVL",  REG_GLVL0,  0, 32767, 512, 4096, 4}, /* "100%" */
};
static const char *const FLAG_NAME[4] = {"REL", "REV", "TRK", "LOOP"}; /* bits 0..3 of GFLG */
static const char *const FLAG_LETTER[4] = {"R", "V", "T", "L"};        /* the same, where the names do not fit */

static int voice_addr(int base, int voice) { return base + voice; }

/* What the voice actually uses: position, rate and level are matrix targets, so read their effective values. */
static int voice_value(const FezSynth *s, int c, int voice) {
  int a = voice_addr(COLS[c].base, voice);
  return (c == 0 || c == 1 || c == 3) ? s->eff[a] : s->mem[a];
}

/* ---------------------------------------------------------------- friendly text */

static void fmt_pct(char *out, size_t n, int v) { snprintf(out, n, "%d%%", (int)(v * 100.0 / 32767 + 0.5)); }

static void fmt_tape(char *out, size_t n, const FezSynth *s, int addr, int v) {
  static const char *const MODE[3] = {"frozen", "running", "one-shot"};
  static const char *const SRC[4] = {"post-gate", "raw osc", "raw mod", "mixer"};
  if (addr == REG_BWMODE) snprintf(out, n, "%s", MODE[fez_clamp(v, 0, 2)]);
  else if (addr == REG_BUFMS) snprintf(out, n, "%d ms", v);
  else if (addr == REG_BWSRC) snprintf(out, n, "%s", SRC[fez_clamp(v, 0, 3)]);
  else if (addr == REG_BWLEN) snprintf(out, n, "%.2f s", v / 32767.0 * s->mem[REG_BUFMS] / 1000.0);
  else fmt_pct(out, n, v);
}

/* A voice cell as text, in the unit a person thinks in. Position is milliseconds on the tape. */
static void fmt_cell(char *out, size_t n, const FezSynth *s, int c, int voice) {
  regview_fmt_device(out, n, s, voice_addr(COLS[c].base, voice), voice_value(s, c, voice)); /* the same text as CTRL */
}

/* ---------------------------------------------------------------- the TAPE page */

/* The recording as a waveform in a panel: one column is the smallest and largest sample among the tape samples that fall in
   it. All in the ink: the wave solid, the centre line dim. */
static void draw_wave(Desk *d, UiPage *p, UiRect pn) {
  const BufEngine *b = &d->synth->audio.buf;
  int s = p->s, x0 = pn.x + 2 * s, y0 = pn.y + 2 * s, w = pn.w - 4 * s, h = pn.h - 4 * s;
  int len = b->len > 0 ? b->len : 1, mid = y0 + h / 2;
  gfx_fill(p->cv, x0, mid, w, s, gfx_colour(COL_LINE));
  desk_wave(d, p->cv, b->buf, len, x0, mid, w, h);
}

/* Is voice i making sound right now? A grain while its envelope is up, a continuous voice while its level is up. */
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

/* The tape: a panel with the waveform, a line for every voice that has a level (solid while it plays, dim where it would
   start), each voice's number at the top of its line, and the write head (a thick line with a square on top;
   thin and dim when the head is frozen). */
static void draw_tape_picture(Desk *d, UiPage *p, UiRect area) {
  FezSynth *s = d->synth;
  const BufEngine *b = &s->audio.buf;
  int sc = p->s, len = b->len > 0 ? b->len : 1;
  UiRect pn = area;
  char buf[8];
  ui_panel(p, pn);
  draw_wave(d, p, pn);
  int x0 = pn.x + 2 * sc, w = pn.w - 4 * sc, y0 = pn.y + 2 * sc, h = pn.h - 4 * sc;
  int ly = y0 + p->ch, lh = h - p->ch; /* the voices' lines start under their numbers */
  for (int i = 0; i < BUF_VOICES; i++) {
    if (voice_value(s, 3, i) <= 0) continue;
    int active = voice_active(s, i), x = x0 + (int)(voice_place(s, i) * (w - 1)), cur = i == d->bf.voice;
    gfx_fill(p->cv, x, ly, sc, lh, gfx_colour(active ? COL_FG : COL_DIM));
    snprintf(buf, sizeof buf, "%d", i);
    int tx = x - GFX_CELL_W * sc / 2;
    if (cur) gfx_fill(p->cv, tx - sc, y0, GFX_CELL_W * sc + sc, p->ch, gfx_colour(COL_FG));
    gfx_text(p->cv, tx, y0 + sc, buf, sc, gfx_colour(cur ? COL_BG : active ? COL_FG : COL_DIM));
  }
  int hx = x0 + (int)((double)b->wp / len * (w - 1)); /* the write head */
  if (b->state != 0) {
    gfx_fill(p->cv, hx, y0, 2 * sc, h, gfx_colour(COL_FG));
    gfx_fill(p->cv, hx - sc, y0, 4 * sc, 3 * sc, gfx_colour(COL_FG));
  } else gfx_fill(p->cv, hx, y0, sc, h, gfx_colour(COL_DIM));
  /* A tag in the panel's bottom right corner (the voice numbers have the top) says what the head is doing, so it can be seen at a glance: REC (inverted) while it
     writes, ONE-SHOT for a recording that stops by itself, and a dim FROZEN when it is stopped. */
  const char *tag = b->state == 2 ? "REC ONE-SHOT" : b->state == 1 ? "REC" : "FROZEN";
  int tw = (int)strlen(tag) * p->cw + 4 * sc, th = p->ch + 2 * sc;
  int tx = pn.x + pn.w - tw - 3 * sc, ty = pn.y + pn.h - th - 3 * sc;
  if (tw + 6 * sc < pn.w && th + 6 * sc < pn.h) {
    if (b->state != 0) gfx_round_fill(p->cv, tx, ty, tw, th, 2, gfx_colour(COL_FG));
    gfx_text(p->cv, tx + 2 * sc, ty + sc, tag, sc, gfx_colour(b->state != 0 ? COL_BG : COL_DIM));
  }
}

/* Setting i of the TAPE page as a row: a switch (MODE, SOURCE) as buttons, the rest as bars, with the value in friendly units. */
static void tape_row(Desk *d, UiPage *p, int i) {
  FezSynth *s = d->synth;
  const Setting *t = &TAPE[i];
  int a = t->addr, val = fez_reg_read(s, a), sel = i == d->bf.set, top = p->y;
  const char *const *names;
  int nchoice = regview_choices(a, &names), typing = sel && d->bf.mode == BFM_TYPE;
  char text[32] = "";
  if (typing) snprintf(text, sizeof text, "%s_", d->bf.in.buf);
  else if (!nchoice) fmt_tape(text, sizeof text, s, a, val);
  UiRect r = ui_row(p, t->name, text, sel ? UI_SEL : UI_PLAIN);
  d->bf.band[i].x = p->label_x;
  d->bf.band[i].y = top;
  d->bf.band[i].w = p->x + p->w - p->label_x;
  d->bf.band[i].h = p->pitch;
  d->bf.ctl[i].x = r.x;
  d->bf.ctl[i].y = r.y;
  d->bf.ctl[i].w = r.w;
  d->bf.ctl[i].h = r.h;
  if (nchoice) {
    ui_selector(p, r, names, nchoice, 1u << regview_choice_of(a, val));
    return;
  }
  double now = UI_NO_NOW, span = t->hi - t->lo;
  if (s->param_index[a] >= 0 && s->eff[a] != s->mem[a]) now = (s->eff[a] - t->lo) / span;
  ui_bar(p, r, (val - t->lo) / span, now, 0);
}

static void draw_tape_page(Desk *d, View *v, UiPage *p) {
  static const char *const LABELS[] = {"MODE", "LENGTH", "SOURCE",   "IN",    "FEEDBACK",
                                       "KEEP", "WINDOW", "ONE-SHOT", "TO FX", "TO VCA"};
  memset(d->bf.band, 0, sizeof d->bf.band);
  memset(d->bf.ctl, 0, sizeof d->bf.ctl);
  ui_columns(p, d->handheld ? 9 : 10, 8);
  ui_fit_labels(p, LABELS, NTAPE);
  /* 1) the room: the rows first (as many as fit, leaving the picture at least 3 text rows and its number strip), then the
        picture takes the rest, up to 14 text rows, or on a desktop with the room the height it shares with FX DELAY
        (ui_wave_height). The headings go when there is no room for them. */
  int headings = !d->handheld, avail = p->bottom - p->y;
  int min_pic = 4 * p->ch; /* the voice numbers and 3 rows */
  int shared = ui_wave_height(p);
  int gap = shared ? p->ch : 0; /* under the picture, as on FX DELAY, when the page is roomy */
  int vis = (avail - min_pic - gap - (headings ? 2 * p->pitch : 0)) / p->pitch;
  if (headings && vis < 6) {
    headings = 0;
    vis = (avail - min_pic) / p->pitch;
  }
  vis = fez_clamp(vis, 1, NTAPE);
  int pic_h = avail - vis * p->pitch - gap - (headings ? 2 * p->pitch : 0) - 2 * p->s;
  int max_h = shared ? shared : 15 * p->ch;
  if (pic_h > max_h) pic_h = max_h;
  /* 2) the picture, then the rows around the selection */
  if (headings) ui_group(p, "TAPE", NULL);
  UiRect area = ui_take(p, pic_h);
  if (pic_h >= 2 * p->ch) draw_tape_picture(d, p, area);
  if (gap) ui_gap(p);
  if (headings) ui_group(p, "WRITE HEAD", NULL);
  int top = fez_clamp(d->bf.set - vis / 2, 0, NTAPE - vis);
  for (int i = top; i < top + vis; i++) tape_row(d, p, i);
  const char *name = NULL;
  for (int i = 0; i < NAME_COUNT; i++)
    if (NAME_TABLE[i].addr == TAPE[d->bf.set].addr) {
      name = NAME_TABLE[i].name;
      break;
    }
  if (name) desk_page_help(v, regview_help(name));
}

/* ---------------------------------------------------------------- the VOICES page */

/* A row for each of the eight voices: its name, a bar of the tape (the filled part is the stretch the voice reads: where a
   trigger starts it, and how long it plays; a tick shows where it is reading while it sounds), then the four values (POS in ms, RATE, LEN, LVL) and four flag boxes. A column
   head row above names them. The cursor is one cell, d->bf.cell: 0 to 3 a value, 4 to 7 a flag. Where each cell was drawn
   is kept in d->bf.hit for a finger (tab_buffer_tap). */
enum { BFC_BAR = 8 }; /* the slot of the position bar in d->bf.hit (0 to 7 are the cells) */

typedef struct {
  UiRect bar, val[4], flag[4];
  int names, merged;
} VoiceCells; /* merged: POS has no number, its cell is the bar */

/* Split a voice row's control space r: the flags and values are counted back from its right edge, and the bar takes what is
   left (none when under 6 characters). A tile too narrow for the flags' names has them as a letter over a narrow box. */
static VoiceCells voice_cells(const UiPage *p, UiRect r) {
  VoiceCells c;
  c.merged = 0;
  int values = 0;
  for (int k = 0; k < 4; k++) values += COLS[k].width * p->cw + 2 * p->s;
  c.names = r.w - values - 4 * 5 * p->cw >= 8 * p->cw;
  int flag_w = c.names ? 5 * p->cw : 2 * p->cw + 4 * p->s, x = r.x + r.w - 4 * flag_w;
  for (int f = 0; f < 4; f++) {
    UiRect t = {x + f * flag_w, r.y, flag_w, r.h};
    c.flag[f] = t;
  }
  for (int k = 3; k >= 0; k--) {
    int w = COLS[k].width * p->cw + 2 * p->s;
    x -= w;
    UiRect t = {x, r.y, w, r.h};
    c.val[k] = t;
  }
  int bar_w = x - p->cw - r.x;
  UiRect b = {r.x, r.y, bar_w >= 6 * p->cw ? bar_w : 0, r.h};
  c.bar = b;
  /* No room for the bar (the handheld): POS's number goes and the bar takes its place, since the bar shows POS anyway.
     The POS cell is then the bar itself (val[0] is the bar's rectangle, so the cursor, a finger and adjusting use it). */
  if (!c.bar.w) {
    int bx = c.val[1].x - p->cw;
    if (bx - r.x >= 4 * p->cw) {
      UiRect t = {r.x, r.y, bx - r.x, r.h};
      c.bar = t;
      c.val[0] = t;
      c.merged = 1;
    }
  }
  return c;
}

static void draw_voices_page(Desk *d, View *v, UiPage *p) {
  FezSynth *s = d->synth;
  const BufEngine *b = &s->audio.buf;
  memset(d->bf.hit, 0, sizeof d->bf.hit);
  ui_columns(p, 3, 0); /* the label "V0:", then everything else in the control column */
  /* 1) the rows that fit: the head row and the voices (the sounding count as a heading if there is room); a short tile
        scrolls to keep the selected voice on show */
  int avail = (p->bottom - p->y) / p->pitch, heading = avail >= BUF_VOICES + 2 && !d->handheld;
  int vis = fez_clamp(avail - 1 - heading, 1, BUF_VOICES);
  int top = fez_clamp(d->bf.voice - vis / 2, 0, BUF_VOICES - vis);
  char buf[32];
  static char pos_note[40]; /* the POS number while it is adjusted on a bar with no number column */
  pos_note[0] = '\0';
  if (heading) {
    int sounding = 0;
    for (int i = 0; i < BUF_VOICES; i++) sounding += voice_active(s, i);
    if (sounding) snprintf(buf, sizeof buf, "%d of %d sounding", sounding, BUF_VOICES);
    else snprintf(buf, sizeof buf, "none sounding");
    ui_group(p, "VOICES", buf);
  }
  /* 2) the column heads, over the cells of a row */
  UiRect hr = ui_row(p, NULL, NULL, UI_PLAIN);
  VoiceCells hc = voice_cells(p, hr);
  if (hc.bar.w) ui_caption(p, hc.bar, "POS", 1);
  for (int k = hc.bar.w ? 1 : 0; k < 4; k++)
    ui_caption(p, hc.val[k], COLS[k].name, 1); /* (a merged POS is captioned once, over the bar) */
  for (int f = 0; f < 4; f++) ui_caption(p, hc.flag[f], hc.names ? FLAG_NAME[f] : FLAG_LETTER[f], 1);
  /* 3) a row per voice */
  for (int i = top; i < top + vis; i++) {
    int sel = i == d->bf.voice, cur = sel ? d->bf.cell : -1, active = voice_active(s, i), loud = voice_value(s, 3, i) > 0;
    snprintf(buf, sizeof buf, "V%d", i);
    int state = sel ? UI_SEL : loud ? UI_PLAIN : UI_OFF;
    UiRect r = ui_row(p, buf, NULL, active ? (state | UI_FLASH) : state);
    VoiceCells c = voice_cells(p, r);
    if (c.bar.w) { /* the tape as a bar: where a trigger starts the voice; a tick where it reads now */
      /* the stretch a grain reads, from its start (see voice_span), and a tick where it is reading while it sounds */
      double start = voice_start(s, i), span = voice_span(s, i);
      ui_span_bar(p, c.bar, span < 0 ? start + span : start, span < 0 ? start : start + span,
                  active ? voice_place(s, i) : UI_NO_NOW);
      if (cur == 0) ui_cursor(p, c.bar);
      d->bf.hit[i][BFC_BAR].x = c.bar.x;
      d->bf.hit[i][BFC_BAR].y = c.bar.y;
      d->bf.hit[i][BFC_BAR].w = c.bar.w;
      d->bf.hit[i][BFC_BAR].h = c.bar.h;
    }
    for (int k = 0; k < 4; k++) {
      int here = cur == k, adjusting = here && d->bf.mode == BFM_ADJUST, typing = here && d->bf.mode == BFM_TYPE;
      if (typing) snprintf(buf, sizeof buf, "%s_", d->bf.in.buf);
      else fmt_cell(buf, sizeof buf, s, k, i);
      if (k == 0 && c.merged) { /* POS has no number here: the bar stays, the number goes to the status line */
        if (sel && (adjusting || typing)) snprintf(pos_note, sizeof pos_note, "POS %s", buf);
      } else if (adjusting) ui_button(p, c.val[k], buf, 1); /* inverted while Left/Right change it */
      else {
        ui_caption(p, c.val[k], buf, !loud);
        if (here && !(k == 0 && c.bar.w)) ui_cursor(p, c.val[k]);
      }
      d->bf.hit[i][k].x = c.val[k].x;
      d->bf.hit[i][k].y = c.val[k].y;
      d->bf.hit[i][k].w = c.val[k].w;
      d->bf.hit[i][k].h = c.val[k].h;
    }
    for (int f = 0; f < 4; f++) {
      UiRect cell = c.flag[f];
      int side = r.h - 2 * p->s;
      UiRect box = ui_checkbox(p, cell.x + (cell.w - side) / 2, r, (s->mem[REG_GFLG0 + i] >> f) & 1);
      if (cur == 4 + f) ui_cursor(p, box);
      d->bf.hit[i][4 + f].x = cell.x;
      d->bf.hit[i][4 + f].y = cell.y;
      d->bf.hit[i][4 + f].w = cell.w;
      d->bf.hit[i][4 + f].h = cell.h;
    }
  }
  /* 4) what the cell under the cursor does, on the status line */
  int a = d->bf.cell < 4 ? voice_addr(COLS[d->bf.cell].base, d->bf.voice) : REG_GFLG0 + d->bf.voice;
  const char *name = NULL;
  for (int i = 0; i < NAME_COUNT; i++)
    if (NAME_TABLE[i].addr == a) {
      name = NAME_TABLE[i].name;
      break;
    }
  if (pos_note[0]) desk_page_help(v, pos_note);
  else if (d->bf.mode == BFM_ADJUST)
    desk_page_help(v, desk_buttons(d) ? "ADJUSTING: Left/Right, A when done" : "ADJUSTING: Left/Right, Enter when done");
  else if (name) desk_page_help(v, regview_help(name));
  (void)b;
}

void tab_buffer_draw(Desk *d, View *v) {
  static const char *const NAMES[BFP_COUNT] = {"TAPE", "VOICES"};
  UiPage p;
  ui_begin_view(&p, v);
  ui_sub_tabs(&p, NAMES, BFP_COUNT, d->bf.page, &d->bf.tabs);
  if (d->bf.page == BFP_TAPE) draw_tape_page(d, v, &p);
  else draw_voices_page(d, v, &p);
}

/* ---------------------------------------------------------------- keys */

static void stop_entry(Desk *d) {
  d->bf.mode = BFM_NORMAL;
  entry_clear(&d->bf.in);
}

/* The register and limits of whatever is under the cursor, or 0 if it is not a number (a flag). */
static int current_target(const Desk *d, int *addr, int *lo, int *hi, int *step, int *coarse) {
  if (d->bf.page == BFP_TAPE) {
    const Setting *t = &TAPE[d->bf.set];
    *addr = t->addr;
    *lo = t->lo;
    *hi = t->hi;
    *step = t->step;
    *coarse = t->coarse;
    return 1;
  }
  if (d->bf.cell >= 4) return 0;
  const Col *c = &COLS[d->bf.cell];
  *addr = voice_addr(c->base, d->bf.voice);
  *lo = c->lo;
  *hi = c->hi;
  *step = c->step;
  *coarse = c->coarse;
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
  case KEY_UP:
  case KEY_DOWN: {
    int dir = key == KEY_DOWN ? 1 : -1;
    if (tape) d->bf.set = (d->bf.set + dir + NTAPE) % NTAPE;
    else d->bf.voice = (d->bf.voice + dir + BUF_VOICES) % BUF_VOICES;
    stop_entry(d);
    break;
  }
  case KEY_LEFT:
  case KEY_RIGHT: {
    int dir = key == KEY_RIGHT ? 1 : -1;
    if (tape) {
      change(d, dir, mods);
      stop_entry(d);
    } /* the tape page has one column: Left/Right change the value */
    else if (d->bf.mode == BFM_ADJUST)
      change(d, dir, mods); /* the table: only while adjusting */
    else {
      d->bf.cell = fez_clamp(d->bf.cell + dir, 0, 7);
      stop_entry(d);
    }
    break;
  }
  case KEY_ENTER: {
    int addr, lo, hi, step, big;
    if (d->bf.mode == BFM_TYPE && current_target(d, &addr, &lo, &hi, &step, &big)) {
      int raw = entry_number(&d->bf.in, lo, hi); /* typed in the units the cell shows (ms, a note, %), as CTRL does */
      if (regview_has_units(s, addr) && !regview_parse_param(s, addr, d->bf.in.buf, &raw))
        desk_say(d, "NOT A VALUE IN THE UNITS SHOWN");
      else fez_reg_write(s, addr, fez_clamp(raw, lo, hi));
      stop_entry(d);
    } else if (!tape && d->bf.cell >= 4) toggle_flag(d);
    else if (!tape) {
      d->bf.mode = d->bf.mode == BFM_ADJUST ? BFM_NORMAL : BFM_ADJUST;
      desk_say(d, d->bf.mode == BFM_ADJUST
                      ? (desk_buttons(d) ? "ADJUSTING: Left/Right, A when done" : "ADJUSTING: Left/Right, Enter when done")
                      : "RELEASED");
    }
    break;
  }
  case KEY_ESC: stop_entry(d); break;
  case KEY_BACKSPACE:
    entry_backspace(&d->bf.in);
    if (!d->bf.in.editing && d->bf.mode == BFM_TYPE) d->bf.mode = BFM_NORMAL;
    break;
  case KEY_TAB:
    d->bf.page = !d->bf.page;
    stop_entry(d);
    break;
  default: break;
  }
}

void tab_buffer_text(Desk *d, int ch) {
  FezSynth *s = d->synth;
  if (ch == '[' || ch == ']') {
    d->bf.page = (d->bf.page + (ch == ']' ? 1 : BFP_COUNT - 1)) % BFP_COUNT;
    stop_entry(d);
    return;
  }
  if ((ch >= '0' && ch <= '9') ||
      (ch == '.' && d->bf.mode == BFM_TYPE)) { /* a number in the cell's units (ms, a MIDI note, %) */
    if (d->bf.page == BFP_VOICES && d->bf.cell >= 4) return;
    if (d->bf.mode != BFM_TYPE) entry_clear(&d->bf.in);
    entry_add(&d->bf.in, ch, 7);
    d->bf.mode = BFM_TYPE; /* 7 characters: 32767, or a decimal */
    return;
  }
  if (d->bf.mode == BFM_TYPE) return;
  switch (ch) {
  case ' ':
    if (d->bf.page == BFP_VOICES && d->bf.cell >= 4) {
      toggle_flag(d);
      break;
    } /* on a flag, Space is the toggle, as on the Pulsers tab */
    fez_reg_write(s, REG_GTRIG, 1 << d->bf.voice);
    break; /* GTRIG */
  case 's':
  case 'S': fez_reg_write(s, REG_GSTOP, 1 << d->bf.voice); break; /* GSTOP */
  case 'r':
  case 'R':
    fez_reg_write(s, REG_BWTRIG, 1);
    desk_say(d, "RECORDING ONE-SHOT");
    break; /* BWTRIG */
  case 'f':
  case 'F': /* by what the head is doing (BWSTAT), not BWMODE: after a one-shot it is frozen with BWMODE still 1 */
    fez_reg_write(s, REG_BWMODE, fez_reg_read(s, REG_BWSTAT) == 0 ? 1 : 0);
    desk_say(d, s->mem[REG_BWMODE] ? "HEAD RUNNING" : "HEAD FROZEN");
    break;
  case 'c':
  case 'C':
    fez_clear_buffer(s);
    desk_say(d, "TAPE CLEARED");
    break;
  default: break;
  }
}

/* ---------------------------------------------------------------- a finger */

static int hit_in(const Hit *h, int x, int y) {
  return h->w > 0 && x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h;
}

/* A finger: on a page name, that page. TAPE: on a row, select it; a bar then starts a drag of its register, and one button
   of a switch makes that choice. VOICES: on a voice's cell picks it (and its voice), and switches a flag; on the bar, a
   drag sideways sets the position (its whole width the whole tape); a value is picked, for the deck's arrows to change. */
void tab_buffer_tap(Desk *d, int x, int y) {
  int tab = ui_sub_tab_at(&d->bf.tabs, x, y);
  if (tab >= 0) {
    d->bf.page = tab;
    stop_entry(d);
    return;
  }
  if (d->bf.page == BFP_TAPE) {
    UiPage p;
    ui_begin(&p, d, 0, 0, 0, 0); /* for the toolkit's cell geometry */
    for (int i = 0; i < NTAPE; i++) {
      if (!hit_in(&d->bf.band[i], x, y)) continue;
      const Setting *t = &TAPE[i];
      const char *const *names;
      int nchoice = regview_choices(t->addr, &names);
      const Hit *c = &d->bf.ctl[i];
      d->bf.set = i;
      stop_entry(d);
      if (nchoice) {
        UiRect r = {c->x, c->y, c->w, c->h};
        for (int k = 0; k < nchoice; k++) {
          UiRect cell = ui_selector_cell(&p, r, nchoice, k);
          if (x >= cell.x && x < cell.x + cell.w) regview_choose(d->synth, t->addr, k);
        }
      } else if (x >= c->x) {
        d->drag.tab = TAB_BUFFER;
        d->drag.addr = t->addr;
        d->drag.route = -1;
        d->drag.from = fez_reg_read(d->synth, t->addr);
        d->drag.w = c->w;
        d->drag.span = t->hi - t->lo;
        d->drag.lo = t->lo;
        d->drag.hi = t->hi;
        d->drag.snap = 1;
      }
      return;
    }
    return;
  }
  for (int i = 0; i < BUF_VOICES; i++) {
    int cell = -1;
    if (hit_in(&d->bf.hit[i][BFC_BAR], x, y)) cell = 0;
    for (int k = 0; k < 8; k++)
      if (hit_in(&d->bf.hit[i][k], x, y)) cell = k;
    if (cell < 0) { /* the name or a gap: the voice is picked, nothing changes */
      const Hit *h = &d->bf.hit[i][0];
      if (h->w > 0 && y >= h->y && y < h->y + h->h) {
        d->bf.voice = i;
        stop_entry(d);
      }
      continue;
    }
    d->bf.voice = i;
    d->bf.cell = cell;
    stop_entry(d);
    if (cell >= 4) {
      toggle_flag(d);
      return;
    }
    if (hit_in(&d->bf.hit[i][BFC_BAR], x, y)) {
      const Hit *bar = &d->bf.hit[i][BFC_BAR];
      int a = voice_addr(COLS[0].base, i);
      d->drag.tab = TAB_BUFFER;
      d->drag.addr = a;
      d->drag.route = -1;
      d->drag.from = d->synth->mem[a];
      d->drag.w = bar->w;
      d->drag.span = 32767;
      d->drag.lo = 0;
      d->drag.hi = 32767;
      d->drag.snap = 1;
    }
    return;
  }
}
