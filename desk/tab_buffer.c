/* The BUFFER tab: the tape and its eight voices.

   The buffer device is a circular tape of up to 30 seconds (BUF_MAX_SECONDS). One write head records into it (what it records, and how
   much of the voices' own output is fed back, are settings). Eight read voices play it back: a continuous voice is a
   delay tap or a free-running loop; a voice with a length is a grain, a short windowed snippet played once or looped.

   Two pages, switched with [ and ]:
     TAPE     the recording drawn as a waveform, with the write head (a thick line) and every voice's read position
              (numbered lines: bright while playing, dim at the spot it would start), and the tape's settings below
     VOICES   a bar of the tape for each of the eight voices (in two columns on a small screen), and under them the chosen voice's settings, one to a row:
              which voice, position, rate, length, level and four flags (REL relative to the head, REV reverse, TRK
              follows PITCH, LOOP loops). Every row is a label and one control, so a narrow tile only shortens the bars.

   Keys, both pages:  Space  start the selected voice     S  stop it      R  record a one-shot     F  freeze or run the head
                      C  empty the tape
   TAPE:    Up/Down choose a setting, Left/Right change it (Shift: coarse), digits then Enter type a raw value
   VOICES:  the same. On the VOICE row Left/Right choose the voice; on the FLAGS row they move between the flags, and
            Enter or Space switches one.
   A finger (the tablet, tab_buffer_tap): on a voice's bar picks it, and a drag sideways sets its position; on a row,
   picks it, and then sets its value or switches a flag.
   desk_wave reads short batches of samples under the audio lock. */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const Setting TAPE[] = {
    {"MODE",     REG_BWMODE, 1,   1   }, /* BWMODE */
    {"LENGTH",   REG_BUFMS,  50,  1000}, /* BUFMS */
    {"SOURCE",   REG_BWSRC,  1,   1   }, /* BWSRC */
    {"IN",       REG_BIN,    512, 4096}, /* BIN */
    {"FEEDBACK", REG_BWFB,   512, 4096}, /* BWFB */
    {"KEEP",     REG_BWKP,   512, 4096}, /* BWKP */
    {"WINDOW",   REG_GWIN,   512, 4096}, /* GWIN */
    {"ONE-SHOT", REG_BWLEN,  512, 4096}, /* BWLEN */
    {"TO FX",    REG_MIXBF,  512, 4096}, /* MIXBF: the mixer's own registers, here so the tape's level is at hand */
    {"TO VCA",   REG_MIXBP,  512, 4096}, /* MIXBP */
};
#define NTAPE ((int)(sizeof TAPE / sizeof *TAPE))

/* The VOICES page's value rows (POS to LEVEL): each voice has its own register, base + voice. */
typedef struct {
  const char *name;
  int base, step, coarse;
} VoiceSet;
static const VoiceSet VOICE_SET[] = {
    {"POS",   REG_GPOS0,  256, 2048},
    {"RATE",  REG_GRATE0, 256, 3072}, /* a semitone; Shift: an octave */
    {"LEN",   REG_GLEN0,  10,  500 }, /* 10 ms, so short grains are in reach; Shift: 500 ms */
    {"LEVEL", REG_GLVL0,  512, 4096},
};
static const char *const FLAG_NAME[4] = {"REL", "REV", "TRK", "LOOP"}; /* bits 0..3 of GFLG */
static const char *const FLAG_LETTER[4] = {"R", "V", "T", "L"};        /* the same, where the names do not fit */

/* The register of value row `row` (BFV_POS to BFV_LEVEL) for a voice. */
static int voice_addr(int row, int voice) { return VOICE_SET[row - BFV_POS].base + voice; }

/* What the voice actually uses: position, rate and level are matrix targets, so read their effective values. */
static int voice_value(const FezSynth *s, int row, int voice) {
  int a = voice_addr(row, voice);
  return row == BFV_LEN ? s->mem[a] : s->eff[a];
}

/* ---------------------------------------------------------------- friendly text */

/* A TAPE setting's value. (MODE and SOURCE are drawn as buttons with their names, so they have no text.) */
static void fmt_tape(char *out, size_t n, const FezSynth *s, int addr, int v) {
  if (addr == REG_BUFMS) snprintf(out, n, "%d ms", v);
  else if (addr == REG_BWLEN) snprintf(out, n, "%.2f s", v / 32767.0 * s->mem[REG_BUFMS] / 1000.0);
  else regview_fmt_pct(out, n, v);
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
  double off = voice_value(s, BFV_POS, i) / 32767.0 * len;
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
    if (voice_value(s, BFV_LEVEL, i) <= 0) continue;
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
  int nchoice = regview_choices(a, &names), typing = sel && d->bf.typing;
  char text[32] = "";
  if (typing) snprintf(text, sizeof text, "%s_", d->bf.in.buf);
  else if (!nchoice) fmt_tape(text, sizeof text, s, a, val);
  UiRect r = ui_row(p, t->name, text, sel ? UI_SEL : UI_PLAIN);
  d->bf.band[i] = (Hit){p->label_x, top, p->x + p->w - p->label_x, p->pitch};
  d->bf.ctl[i] = ui_hit(r);
  if (nchoice) {
    ui_selector(p, r, names, nchoice, 1u << regview_choice_of(a, val));
    return;
  }
  double now = UI_NO_NOW;
  if (s->param_index[a] >= 0 && s->eff[a] != s->mem[a]) now = regview_bar(a, s->eff[a]);
  ui_bar(p, r, regview_bar(a, val), now, 0);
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
  desk_page_help(v, regview_addr_help(TAPE[d->bf.set].addr));
}

/* ---------------------------------------------------------------- the VOICES page */

/* One voice's line of the overview: its name (inverted when chosen) and a bar of the whole
   tape. The filled part is the stretch the voice reads (see voice_span), and a tick is where it is reading now. */
static void voice_lane(Desk *d, UiPage *p, int i) {
  const FezSynth *s = d->synth;
  int active = voice_active(s, i);
  /* inverted means chosen, and only that: the tick on the bar is what says a voice is sounding */
  int state = i == d->bf.voice ? UI_SEL : voice_value(s, BFV_LEVEL, i) > 0 ? UI_PLAIN : UI_OFF;
  char name[8];
  snprintf(name, sizeof name, "V%d", i);
  UiRect r = ui_row(p, name, NULL, state);
  double start = voice_start(s, i), span = voice_span(s, i);
  ui_span_bar(p, r, span < 0 ? start + span : start, span < 0 ? start : start + span,
              active ? voice_place(s, i) : UI_NO_NOW);
  d->bf.lane[i] = ui_hit(r);
}

/* The eight lines of the overview, each `lane` pixels high: in one column, or with cols 2 as V0..V3 beside V4..V7. Each
   column is a label and a bar running to its edge, so the page's columns are set for it and put back afterwards. */
static void voice_overview(Desk *d, UiPage *p, int cols, int lane) {
  UiPage saved = *p;
  int rows = BUF_VOICES / cols, col_w = (p->w - (cols - 1) * p->cw) / cols;
  p->pitch = lane;
  if (p->ctl_h > lane - p->s) p->ctl_h = lane - p->s;
  p->label_w = 3 * p->cw + 2 * p->s; /* "V0:" */
  p->value_w = 0;
  for (int i = 0; i < BUF_VOICES; i++) {
    p->label_x = saved.x + (i / rows) * (col_w + p->cw);
    p->ctl_x = p->label_x + p->label_w + p->cw;
    p->ctl_w = p->label_x + col_w - p->ctl_x;
    p->y = saved.y + (i % rows) * lane;
    voice_lane(d, p, i);
  }
  int bottom = saved.y + rows * lane;
  *p = saved;
  p->y = bottom;
}

/* Row `row` of the chosen voice (BFV_*): a label and one control, as a TAPE setting is. */
static void voice_row(Desk *d, UiPage *p, int row) {
  FezSynth *s = d->synth;
  int i = d->bf.voice, sel = row == d->bf.row, top = p->y;
  const char *label = row == BFV_VOICE ? "VOICE" : row == BFV_FLAGS ? "FLAGS" : VOICE_SET[row - BFV_POS].name;
  int value = row != BFV_VOICE && row != BFV_FLAGS;
  char text[32] = "";
  if (value && sel && d->bf.typing) snprintf(text, sizeof text, "%s_", d->bf.in.buf);
  else if (value) regview_fmt_device(text, sizeof text, s, voice_addr(row, i), voice_value(s, row, i)); /* as CTRL */
  UiRect r = ui_row(p, label, text, sel ? UI_SEL : UI_PLAIN);
  d->bf.band[row] = (Hit){p->label_x, top, p->x + p->w - p->label_x, p->pitch};
  if (value) {
    int a = voice_addr(row, i);
    double now = s->eff[a] != s->mem[a] && row != BFV_LEN ? regview_bar(a, s->eff[a]) : UI_NO_NOW;
    ui_bar(p, r, regview_bar(a, s->mem[a]), now, 0);
  } else {
    r.w = p->x + p->w - r.x; /* a strip of cells takes the value column too */
    if (row == BFV_VOICE) {
      static const char *const NUMBERS[BUF_VOICES] = {"0", "1", "2", "3", "4", "5", "6", "7"};
      unsigned heard = 0; /* a filled cell is a voice with a level; the ringed one is the chosen voice */
      for (int k = 0; k < BUF_VOICES; k++) heard |= (unsigned)(voice_value(s, BFV_LEVEL, k) > 0) << k;
      ui_blocks(p, r, BUF_VOICES, NUMBERS, heard, i);
    } else {
      const char *const *names = ui_blocks_width(p, 4, FLAG_NAME) <= r.w ? FLAG_NAME : FLAG_LETTER;
      ui_blocks(p, r, 4, names, (unsigned)s->mem[REG_GFLG0 + i] & 0xf, sel ? d->bf.flag : -1);
    }
  }
  d->bf.ctl[row] = ui_hit(r);
}

static void draw_voices_page(Desk *d, View *v, UiPage *p) {
  const FezSynth *s = d->synth;
  memset(d->bf.band, 0, sizeof d->bf.band);
  memset(d->bf.ctl, 0, sizeof d->bf.ctl);
  memset(d->bf.lane, 0, sizeof d->bf.lane);
  static const char *const LABELS[] = {"VOICE", "POS", "RATE", "LEN", "LEVEL", "FLAGS"};
  ui_columns(p, 6, 8);
  ui_fit_labels(p, LABELS, BFV_COUNT);
  /* 1) the room. The chosen voice's rows come first, then the overview: in one column, or in two where eight lines
        are too many (the handheld), or not at all. Then the two headings. */
  int avail = p->bottom - p->y, pitch = p->pitch;
  int vis = fez_clamp(avail / pitch, 1, BFV_COUNT);
  int room = avail - BFV_COUNT * pitch - p->ch / 2; /* half a text row between the two parts */
  int cols = room / BUF_VOICES >= p->ch + p->s ? 1 : 2;
  int lane = room / (BUF_VOICES / cols);
  if (lane > pitch) lane = pitch;
  int lanes = lane >= p->ch + p->s;
  int headings = lanes && avail >= BUF_VOICES / cols * lane + (BFV_COUNT + 2) * pitch;
  /* 2) the overview */
  if (lanes) {
    if (headings) {
      char note[32];
      int sounding = 0;
      for (int i = 0; i < BUF_VOICES; i++) sounding += voice_active(s, i);
      if (sounding) snprintf(note, sizeof note, "%d of %d sounding", sounding, BUF_VOICES);
      else snprintf(note, sizeof note, "none sounding");
      ui_group(p, "VOICES", note);
    }
    voice_overview(d, p, cols, lane);
    if (!headings) p->y += p->ch / 2;
  }
  /* 3) the chosen voice; a very short tile scrolls to keep the cursor's row on show */
  if (headings) {
    char name[16];
    snprintf(name, sizeof name, "VOICE %d", d->bf.voice);
    ui_group(p, name, NULL);
  }
  int top = fez_clamp(d->bf.row - vis / 2, 0, BFV_COUNT - vis);
  for (int row = top; row < top + vis; row++) voice_row(d, p, row);
  /* 4) what the row under the cursor does, on the status line */
  if (d->bf.row == BFV_VOICE) desk_page_help(v, "Which voice the rows below set");
  else if (d->bf.row == BFV_FLAGS) desk_page_help(v, regview_addr_help(REG_GFLG0 + d->bf.voice));
  else desk_page_help(v, regview_addr_help(voice_addr(d->bf.row, d->bf.voice)));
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
  d->bf.typing = 0;
  entry_clear(&d->bf.in);
}

/* The register under the cursor and its steps, or 0 if it is not a number (a flag). */
static int current_target(const Desk *d, int *addr, int *step, int *coarse) {
  if (d->bf.page == BFP_TAPE) {
    const Setting *t = &TAPE[d->bf.set];
    *addr = t->addr;
    *step = t->step;
    *coarse = t->coarse;
    return 1;
  }
  if (d->bf.row == BFV_VOICE || d->bf.row == BFV_FLAGS) return 0;
  const VoiceSet *c = &VOICE_SET[d->bf.row - BFV_POS];
  *addr = voice_addr(d->bf.row, d->bf.voice);
  *step = c->step;
  *coarse = c->coarse;
  return 1;
}

static void change(Desk *d, int dir, int mods) {
  int addr, step, big;
  if (!current_target(d, &addr, &step, &big)) return;
  int v = fez_reg_read(d->synth, addr) + dir * regview_step(step, big, desk_step_size(mods));
  fez_reg_write(d->synth, addr, v); /* (which holds it to the register's limits) */
}

static void toggle_flag(Desk *d) {
  int a = REG_GFLG0 + d->bf.voice;
  fez_reg_write(d->synth, a, d->synth->mem[a] ^ (1 << d->bf.flag));
}

void tab_buffer_key(Desk *d, int key, int mods) {
  FezSynth *s = d->synth;
  int tape = d->bf.page == BFP_TAPE;
  switch (key) {
  case KEY_UP:
  case KEY_DOWN: {
    int dir = key == KEY_DOWN ? 1 : -1;
    if (tape) d->bf.set = (d->bf.set + dir + NTAPE) % NTAPE;
    else d->bf.row = (d->bf.row + dir + BFV_COUNT) % BFV_COUNT;
    stop_entry(d);
    break;
  }
  case KEY_LEFT:
  case KEY_RIGHT: {
    int dir = key == KEY_RIGHT ? 1 : -1;
    if (!tape && d->bf.row == BFV_VOICE) d->bf.voice = (d->bf.voice + dir + BUF_VOICES) % BUF_VOICES;
    else if (!tape && d->bf.row == BFV_FLAGS) d->bf.flag = fez_clamp(d->bf.flag + dir, 0, 3);
    else change(d, dir, mods);
    stop_entry(d);
    break;
  }
  case KEY_ENTER: {
    int addr, step, big;
    if (d->bf.typing && current_target(d, &addr, &step, &big)) {
      const RegLimits *lim = fez_reg_limits(addr);
      int raw =
          entry_number(&d->bf.in, lim->lo, lim->hi); /* typed in the units the row shows (ms, a note, %), as CTRL does */
      if (regview_has_units(s, addr) && !regview_parse_param(s, addr, d->bf.in.buf, &raw))
        desk_say(d, "NOT A VALUE IN THE UNITS SHOWN");
      else fez_reg_write(s, addr, raw);
      stop_entry(d);
    } else if (!tape && d->bf.row == BFV_FLAGS) toggle_flag(d);
    break;
  }
  case KEY_ESC: stop_entry(d); break;
  case KEY_BACKSPACE:
    entry_backspace(&d->bf.in);
    if (!d->bf.in.editing) d->bf.typing = 0;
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
  if ((ch >= '0' && ch <= '9') || (ch == '.' && d->bf.typing)) { /* a number in the row's units (ms, a note, %) */
    int addr, step, big;
    if (!current_target(d, &addr, &step, &big)) return;
    if (!d->bf.typing) entry_clear(&d->bf.in);
    entry_add(&d->bf.in, ch, 7); /* 7 characters: 32767, or a decimal */
    d->bf.typing = 1;
    return;
  }
  if (d->bf.typing) return;
  switch (ch) {
  case ' ':
    if (d->bf.page == BFP_VOICES && d->bf.row == BFV_FLAGS) {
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

/* A finger: on a page name, that page. On a row, select it; a bar then starts a drag of its register, and one button of a
   switch (or one cell of a strip) makes that choice. On VOICES, a voice's bar in the overview picks the voice, and a drag
   sideways sets its position (its whole width the whole tape). */
void tab_buffer_tap(Desk *d, int x, int y) {
  int tab = ui_sub_tab_at(&d->bf.tabs, x, y);
  if (tab >= 0) {
    d->bf.page = tab;
    stop_entry(d);
    return;
  }
  int tape = d->bf.page == BFP_TAPE;
  UiPage p;
  ui_begin(&p, d, 0, 0, 0, 0); /* for the toolkit's cell geometry */
  for (int i = 0; !tape && i < BUF_VOICES; i++) {
    const Hit *h = &d->bf.lane[i];
    if (!ui_hit_in(h, x, y)) continue;
    d->bf.voice = i;
    d->bf.row = BFV_POS;
    stop_entry(d);
    desk_drag_start(d, TAB_BUFFER, voice_addr(BFV_POS, i), h->w);
    return;
  }
  for (int i = 0; i < (tape ? NTAPE : BFV_COUNT); i++) {
    if (!ui_hit_in(&d->bf.band[i], x, y)) continue;
    const Hit *c = &d->bf.ctl[i];
    UiRect r = {c->x, c->y, c->w, c->h};
    if (tape) d->bf.set = i;
    else d->bf.row = i;
    stop_entry(d);
    if (!tape && (i == BFV_VOICE || i == BFV_FLAGS)) {
      int n = i == BFV_VOICE ? BUF_VOICES : 4;
      const char *const *names = i == BFV_VOICE ? NULL : ui_blocks_width(&p, 4, FLAG_NAME) <= r.w ? FLAG_NAME : FLAG_LETTER;
      for (int k = 0; k < n; k++) {
        UiRect cell = ui_block_cell(&p, r, n, names, k);
        if (x < cell.x || x >= cell.x + cell.w) continue;
        if (i == BFV_VOICE) d->bf.voice = k;
        else {
          d->bf.flag = k;
          toggle_flag(d);
        }
        break;
      }
      return;
    }
    int addr = tape ? TAPE[i].addr : voice_addr(i, d->bf.voice);
    const char *const *names;
    int nchoice = regview_choices(addr, &names);
    if (nchoice) {
      for (int k = 0; k < nchoice; k++) {
        UiRect cell = ui_selector_cell(&p, r, nchoice, k);
        if (x >= cell.x && x < cell.x + cell.w) regview_choose(d->synth, addr, k);
      }
    } else if (x >= c->x) {
      desk_drag_start(d, TAB_BUFFER, addr, c->w);
    }
    return;
  }
}
