/* The playing pages: KEYS (the computer keyboard as a piano), PLAY (key pairs move the pots, desktop only) and STICKS (a gamepad's left stick and D-pad as a scale), and
   the gamepad's sticks and buttons everywhere else (the modulation pots MP0..MP3). What a key or a stick PLAYS is in
   core/play.c; here is when it plays and what the page looks like. KEYS is drawn here with the toolkit and driven by the
   page code in tab_devices.c (page_key, with its settings rows from settings_of); STICKS is drawn by tab_devices.c's
   page_draw, which calls tab_play_draw_stick for the circle. */
#include "ui.h"
#include "scales.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* How lit something is, 0..1, that last acted at tick `last` (0: never): full for a moment, then fading over 200 ms (40 ticks of 5 ms). */
static double light_since(const FezSynth *s, unsigned long last) {
  unsigned long since = s->tick_count - last;
  return last && since < 40 ? 1.0 - since / 40.0 : 0.0;
}

/* A pad lights after any block in its set runs. So it lights when it is pressed, and also in time with whatever else
   triggers the same blocks (a pulser, a key, MIDI). */
double pad_light(const FezSynth *s, int n) {
  unsigned long last = 0;
  for (int b = 0; b < NUM_BLOCKS; b++)
    if (((s->mem[REG_PADBLK0 + n] >> b) & 1) && s->block_last_run[b] > last) last = s->block_last_run[b];
  return light_since(s, last);
}

/* A pad's label, at most four characters: the block it triggers, by the editor's name ("B3", "BF"), the lowest one and a
   "+" when it triggers more ("B3+"), or "--" when it triggers none. */
void desk_pad_label(const FezSynth *s, int n, char *out, size_t cap) {
  int set = s->mem[REG_PADBLK0 + n] & 0xffff, low = 0;
  if (!set) {
    snprintf(out, cap, "--");
    return;
  }
  while (!((set >> low) & 1)) low++;
  snprintf(out, cap, "B%X%s", low, set >> (low + 1) ? "+" : "");
}

/* The trace of the notes you play, in a panel, in one ink: a scrolling picture with the newest note at the right edge and a
   line at every C. Held notes are drawn as short bars, one per frame, so a long hold is a long line and a gap is silence.
   The panel's frame is bright while a key is down. */
static void draw_trace(Desk *d, UiRect pn) {
  FezSynth *s = d->synth;
  int sc = d->scale, x0 = pn.x + 2 * sc, y0 = pn.y + 2 * sc, w = pn.w - 4 * sc, h = pn.h - 4 * sc;
  int base = (fez_reg_read(s, REG_KBOCT) + 1) * 12; /* the bottom key's MIDI note */
  int lo = base - 12 < 0 ? 0 : base - 12,
      span = 48;                         /* four octaves shown: one below the keys, then the two and a bit the keys cover */
  for (int n = lo; n < lo + span; n++) { /* a line at every C, labelled */
    if (n % 12) continue;
    int y = y0 + h - 1 - (n - lo) * (h - 1) / span;
    gfx_fill(&d->cv, x0, y, w, 1, gfx_colour(COL_LINE));
    char lab[16];
    snprintf(lab, sizeof lab, "C%d", n / 12 - 1);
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
    int bx = x - colw + 1,
        bw = colw; /* the bar reaches left of x; the oldest ones would poke out past the frame, so cut them at its edge */
    if (bx < x0) {
      bw -= x0 - bx;
      bx = x0;
    }
    gfx_fill(&d->cv, bx, y - sc, bw, 2 * sc, gfx_colour(COL_FG));
  }
  if (s->mem[REG_KBGATE]) gfx_frame(&d->cv, pn.x, pn.y, pn.w, pn.h, gfx_colour(COL_FG));
}

/* The KEYS page: the computer keyboard as a piano (what the keys play is in core/play.c). Top to bottom: the NOTES trace,
   then a row for each of the KB settings in the order of KB_SETTINGS (tab_devices.c: Up/Down and Left/Right and the pop-up on
   BLOCKS are its page_key), and the four pad keys K L ; ' as buttons that light when a block in their set runs. COLOUR and
   ROOT only mean something in the colour TYPE, so in the chromatic one they are dim. The picked row's help is on the status
   line. A tile too short for the trace leaves it out. */
void tab_play_draw_keys(Desk *d, View *v) {
  static const char *const TYPE_NAMES[] = {"CHROMATIC", "COLOUR"};
  static const char *const MODE_NAMES[] = {"NOTES", "SWELL", "CODE"};
  FezSynth *s = d->synth;
  UiPage p;
  ui_begin_view(&p, v);
  int n;
  const Setting *st = settings_of(d, DEV_KEYS, &n);
  int sel = d->dev.sel[DEV_KEYS], colour = fez_reg_read(s, REG_KBTYPE), mode = fez_reg_read(s, REG_KBMODE);
  char buf[32];

  /* 1) the trace: what is left of the height after the rows (the settings, the pad buttons, an LPG bar in swell mode) */
  int octave = fez_reg_read(s, REG_KBOCT), rows = n + 1 + (mode == 1);
  snprintf(buf, sizeof buf, "C%d - E%d", octave, octave + 2);
  ui_group(&p, "NOTES", buf);
  int ph = p.bottom - p.y - rows * p.pitch - 2 * p.s;
  if (ph > 10 * p.ch) ph = 10 * p.ch;
  if (ph >= 3 * p.ch) {
    UiRect pn = ui_take(&p, ph);
    ui_panel(&p, pn);
    draw_trace(d, pn);
  }

  /* 2) one row per setting */
  for (int i = 0; i < n; i++) {
    int a = st[i].addr, val = fez_reg_read(s, a);
    int state = i == sel ? UI_SEL : (a == REG_KBCOL || a == REG_KBROOT) && !colour ? UI_OFF : UI_PLAIN;
    buf[0] = '\0';
    if (a == REG_KBOCT) snprintf(buf, sizeof buf, "C%d-E%d", val, val + 2);
    else if (a == REG_KBCOL) snprintf(buf, sizeof buf, "%d", val);
    else if (a == REG_KBROOT) regview_fmt_note(buf, sizeof buf, val);
    else if (a == REG_KBSWELL) snprintf(buf, sizeof buf, "%d ms", val);
    else if (a == REG_GLIDE) regview_fmt_param(buf, sizeof buf, a, val);
    UiRect r = ui_row(&p, st[i].name, buf[0] ? buf : NULL, state);
    if (a == REG_KBTYPE || a == REG_KBMODE)
      r.w = p.x + p.w - r.x; /* these rows show no value: the selector takes its column too, so the names fit */
    if (a == REG_KBTYPE) ui_selector(&p, r, TYPE_NAMES, 2, 1u << (val ? 1 : 0));
    else if (a == REG_KBMODE) ui_selector(&p, r, MODE_NAMES, 3, 1u << (val < 0 ? 0 : val > 2 ? 2 : val));
    else if (a == REG_KBBLK)
      ui_block_set(&p, r.x, r.y, r.h, (unsigned)val & 0xffff); /* a set of blocks: the small glyph, where the control goes */
    else if (a == REG_KBCOL) ui_semitones(&p, r, (unsigned)fez_colour_mask(val)); /* the colour's five notes */
    else ui_bar(&p, r, regview_bar(a, val), UI_NO_NOW, 0);
  }
  if (mode == 1) { /* in swell mode the keys play no notes: how far the swell has opened the gate */
    UiRect r = ui_row(&p, "LPG", NULL, UI_PLAIN);
    ui_meter(&p, r, fez_reg_read(s, REG_LPG) / 32767.0, UI_NO_NOW, 0);
  }

  /* 3) the pad keys: a button each, lit for 200 ms after a block in its set runs, whoever ran it */
  UiRect r = ui_row(&p, "PADS", NULL, UI_PLAIN);
  r.w = p.x + p.w - r.x;
  int gap = 2 * p.s, bw = (r.w - 3 * gap) / 4;
  for (int k = 0; k < 4; k++) {
    char lab[8], text[16];
    desk_pad_label(s, k, lab, sizeof lab);
    snprintf(text, sizeof text, "%c %s", toupper((unsigned char)KB_KEYS_PAD[k]), lab);
    UiRect b = {r.x + k * (bw + gap), r.y, bw, r.h};
    ui_button(&p, b, text, pad_light(s, k) > 0.5);
  }

  /* 4) the picked setting's help, on the status line */
  desk_page_help(v, regview_addr_help(st[sel].addr));
}

/* ---------------------------------------------------------------- the stick (handheld, or a gamepad on the desktop)

   On the STICKS tab the left stick and the D-pad play a scale (play_stick and play_dpad in core/play.c). Here is only
   when they do: the tab must be in front. */

void tab_devices_stick(Desk *d, int x, int y) { play_stick(&d->stick, d->synth, x, y); }
void tab_devices_stick_release(Desk *d) { play_stick_release(&d->stick, d->synth); }

void desk_gamepad_dpad(Desk *d, int bit, int down) {
  play_dpad_bit(&d->stick, bit, down);
  if (d->layouts[d->layout].tab[d->focus] != TAB_STICKS) return; /* elsewhere it is only remembered (desk_tick lets go) */
  play_dpad(&d->stick, d->synth);
}

/* A gamepad's sticks, the handheld's or one plugged into a computer (SDL numbers the axes 0 left X, 1 left Y, 2 right X,
   3 right Y). Each direction is a modulation pot, MP0 to MP3, except that on the STICKS tab the left stick plays (above). */
#define STICK_DEADZONE 4096 /* a stick at rest wanders a little: inside this the pot sits exactly at its centre */

void desk_gamepad_axis(Desk *d, int axis, int raw) {
  if (axis < 0 || axis > 3) return;
  int v = raw < -32767 ? -32767 : raw; /* keep -v in range */
  if (axis & 1) v = -v;                /* SDL's Y is negative upwards; the pot should rise when you push up */
  if (axis < 2 && d->layouts[d->layout].tab[d->focus] ==
                      TAB_STICKS) { /* the STICKS tab in front: the left stick plays, and MP0/MP1 stay put */
    tab_devices_stick(d, axis == 0 ? v : d->stick.x, axis == 1 ? v : d->stick.y);
    return;
  }
  /* 1) take off the dead zone and stretch what is left to the full range, so the pot leaves its centre smoothly */
  int mag = v < 0 ? -v : v;
  mag = mag <= STICK_DEADZONE ? 0 : (int)((long)(mag - STICK_DEADZONE) * 32767 / (32767 - STICK_DEADZONE));
  v = v < 0 ? -mag : mag;
  /* 2) the pot takes the stick as it is: 0 at rest, -32767..32767 at full push */
  fez_set_pot(d->synth, axis, v);
}

/* A gamepad's A B X Y (by SDL's names, 0 to 3) on the desktop: on the STICKS tab they press pads 0 to 3. */
void desk_gamepad_button(Desk *d, int button) {
  if (d->layouts[d->layout].tab[d->focus] == TAB_STICKS) fez_pad(d->synth, button);
}

/* The stick's picture, in a panel of side pixels each way at (x0, y0): the eight directions as a ring of note names (degree
   numbers for colours) round the centre, in one ink: the direction held is inverted, the root (direction 0) has a box round
   it, and a square marks where the stick is now (filled while a direction is held). */
static void draw_circle(Desk *d, UiPage *p, int x0, int y0, int side) {
  FezSynth *s = d->synth;
  int sc = d->scale, R = side / 2, cx = x0 + R, cy = y0 + R; /* a circle: its box is square, side pixels each way */
  int tr = R - p->ch;                                        /* the note names sit on a ring just inside the edge */
  d->circle_x = cx;
  d->circle_y = cy;
  d->circle_r = R; /* where a finger may play it (touch.c) */
  UiRect box = {x0, y0, side, side};
  ui_panel_round(p, box);
  uint32_t edge = gfx_colour(d->stick.dir >= 0 ? COL_FG : COL_DIM);
  for (int k = 0; k < 64; k++) { /* the outline: 64 short straight lines make a smooth circle */
    double a0 = k * 2 * FEZ_PI / 64, a1 = (k + 1) * 2 * FEZ_PI / 64;
    gfx_line(&d->cv, cx + (int)(sin(a0) * (R - 1)), cy - (int)(cos(a0) * (R - 1)), cx + (int)(sin(a1) * (R - 1)),
             cy - (int)(cos(a1) * (R - 1)), edge);
  }
  for (int dir = 0; dir < 8; dir++) {
    double a = dir * 45.0 * FEZ_PI / 180.0;
    char name[8];
    if (fez_reg_read(s, REG_STKTYPE))
      snprintf(name, sizeof name, "%d",
               dir); /* colours are just-intoned: a note name would need an offset, so show the degree */
    else regview_fmt_note(name, sizeof name, play_stick_pitch(s, dir));
    int w = (int)strlen(name) * p->cw, tx = cx + (int)(sin(a) * tr) - w / 2, ty = cy - (int)(cos(a) * tr) - p->ch / 2;
    ui_glyphs(p, tx, ty, p->ch, name, dir == d->stick.dir ? UI_T_INVERT : UI_T_PLAIN);
    if (dir == 0) {
      UiRect b = {tx - sc, ty - sc, w + 2 * sc, p->ch + 2 * sc};
      ui_box(p, b);
    } /* the root, by shape */
  }
  int dx = cx + d->stick.x * tr / 2 / 32767, dy = cy - d->stick.y * tr / 2 / 32767; /* the stick, at half the ring's size */
  gfx_line(&d->cv, cx, cy, dx, dy, gfx_colour(COL_LINE));
  if (d->stick.dir >= 0) gfx_fill(&d->cv, dx - sc, dy - sc, 3 * sc, 3 * sc, gfx_colour(COL_FG));
  else {
    UiRect b = {dx - sc, dy - sc, 3 * sc, 3 * sc};
    ui_box(p, b);
  }
}

/* The STICKS page: the circle in a panel (beside the rows on a wide tile, above them otherwise), then a row for each of the STK
   settings in the order of STK_SETTINGS (tab_devices.c: Up/Down and Left/Right are its page_key), an LPG meter in swell mode
   (not on the handheld),
   and the four face buttons as pads that light when a block in their set runs. The picked row's help is on the status line. */
void tab_play_draw_stick(Desk *d, View *v) {
  static const char *const TYPE_NAMES[] = {"SCALES", "COLOURS"};
  static const char *const MODE_NAMES[] = {"PLAY", "SWELL", "CODE"};
  FezSynth *s = d->synth;
  UiPage p;
  ui_begin_view(&p, v);
  int n;
  const Setting *st = settings_of(d, DEV_STICK, &n);
  int sel = d->dev.sel[DEV_STICK], mode = fez_reg_read(s, REG_STKMODE), colours = fez_reg_read(s, REG_STKTYPE);
  /* The handheld's small screen (not the tablet's) goes without two things: the LPG meter in swell mode, whose row the circle
     needs more, and the SCALE row's twelve semitone cells, which beside the circle would run into the scale's name. */
  int small = d->handheld && !d->tablet, meter = mode == 1 && !small, scale_words = small;
  int rows = n + meter + 1; /* the settings, the LPG meter, the pads */
  /* 1) the picture, and the page the rows go on */
  int avail = p.bottom - p.y, side;
  UiPage rp = p;
  d->circle_r = 0; /* not on screen, unless drawn below */
  int wide = v->w >= 2 * 30 * p.cw && avail > 6 * p.ch;
  /* A handheld's square screen (720x720, drawn at 360x360) is wide enough by that count, but beside the circle the rows
     are cramped and half the page is empty: there, side by side needs a screen clearly wider than it is tall. */
  if (d->handheld && v->w * 3 < avail * 4) wide = 0;
  if (wide) { /* the circle on the left, the rows beside it */
    side = avail < v->w / 2 ? avail : v->w / 2;
    draw_circle(d, &p, p.x, p.y, side);
    rp.x = p.x + side + p.cw;
    rp.w = p.w - side - p.cw;
    ui_columns(&rp, 8, 10);
  } else { /* narrow: on top, as big as the rows leave room for */
    side = avail - rows * p.pitch - 2 * p.s;
    if (side > p.w) side = p.w;
    if (side >= 4 * p.ch) {
      draw_circle(d, &p, p.x + (p.w - side) / 2, p.y, side);
      rp.y = p.y + side + 2 * p.s;
    }
  }
  /* 2) one row per setting */
  for (int i = 0; i < n; i++) {
    int a = st[i].addr, val = fez_reg_read(s, a);
    char buf[32];
    buf[0] = '\0';
    if (a == REG_STKSCALE) {
      if (colours) snprintf(buf, sizeof buf, "#%d", val & 15);
      else if (scale_words) snprintf(buf, sizeof buf, "%d (%s)", val, fez_scale_name(val));
      else snprintf(buf, sizeof buf, "%s", fez_scale_name(val));
    } else if (a == REG_STKROOT) regview_fmt_note(buf, sizeof buf, val);
    else if (a == REG_STKSWELL) snprintf(buf, sizeof buf, "%d ms", val);
    else if (a == REG_GLIDE) regview_fmt_param(buf, sizeof buf, a, val);
    int words = a == REG_STKSCALE && scale_words; /* drawn below: the words need more than the value column */
    UiRect r = ui_row(&rp, st[i].name, buf[0] && !words ? buf : NULL, i == sel ? UI_SEL : UI_PLAIN);
    if (a == REG_STKTYPE || a == REG_STKMODE)
      r.w = rp.x + rp.w - r.x; /* these rows show no value: the selector takes its column too, so the names fit */
    if (a == REG_STKTYPE) ui_selector(&rp, r, TYPE_NAMES, 2, 1u << (val ? 1 : 0));
    else if (a == REG_STKMODE) ui_selector(&rp, r, MODE_NAMES, 3, 1u << val);
    else if (a == REG_KBBLK) ui_block_set(&rp, r.x, r.y, r.h, (unsigned)val & 0xffff); /* as on KEYS */
    else if (words) /* right-aligned, in line with the other rows' values */
      ui_glyphs(&rp, rp.x + rp.w - (int)strlen(buf) * rp.cw, r.y, r.h, buf, UI_T_PLAIN);
    else if (a == REG_STKSCALE) {
      /* the scale as its twelve semitones, filled where it has a note (colours are rounded to a semitone) */
      ui_semitones(&rp, r, (unsigned)(colours ? fez_colour_mask(val & 15) : fez_scale_mask(val)));
    } else ui_bar(&rp, r, regview_bar(a, val), UI_NO_NOW, 0);
  }
  if (meter) { /* swell: how far the swell has opened the gate */
    UiRect r = ui_row(&rp, "LPG", NULL, UI_PLAIN);
    ui_meter(&rp, r, fez_reg_read(s, REG_LPG) / 32767.0, UI_NO_NOW, 0);
  }
  /* 3) the four face buttons press the pads: one each, with the block it triggers, lit for 200 ms after a block in its set runs */
  static const char *const BUTTON[4] = {"A", "B", "X", "Y"};
  UiRect r = ui_row(&rp, "PADS", NULL, UI_PLAIN);
  r.w = rp.x + rp.w - r.x;
  int gap = 2 * p.s, bw = (r.w - 3 * gap) / 4;
  for (int k = 0; k < 4; k++) {
    char lab[8], text[16];
    desk_pad_label(s, k, lab, sizeof lab);
    snprintf(text, sizeof text, "%s %s", BUTTON[k], lab);
    UiRect b = {r.x + k * (bw + gap), r.y, bw, r.h};
    ui_button(&rp, b, text, pad_light(s, k) > 0.5);
  }
  /* 4) the picked setting's help, on the status line */
  desk_page_help(v, regview_addr_help(st[sel].addr));
}

/* ---------------------------------------------------------------- PLAY (the desktop)

   The tablet's PLAY deck for a keyboard: eight sliders for the pots, under them sixteen block pads (one key each: the A row
   for blocks 0 to 7, the Z row for 8 to 15), and the state of the pulsers and the mute. The keys are in desk_pot_key
   (desk.c), Space (the bank) in tab_play_text; GATE, PULSERS and MUTE keep their keys from everywhere else (Ctrl+G,
   Ctrl+P, Shift+Esc). */

/* One slider: a panel, the part below the value filled with a dim wash of the ink, a bright line at the value, and the
   name under the travel. Shared with the tablet's deck (touch.c), so both look the same. */
void desk_draw_slider(Desk *d, Canvas *cv, int x, int y, int w, int h, int value, int lit, const char *label, int scale) {
  UiPage p;
  ui_begin_on(&p, d, cv, scale, x, y, w, h);
  if (value < 0) value = 0;  /* a gamepad stick pushed down: the bottom */
  int foot = p.ch + 3 * p.s; /* the name sits under the travel */
  UiRect r = {x, y, w, h - foot + 2 * p.s};
  ui_vslider(&p, r, value / 32767.0, lit);
  UiRect cap = {x, y + h - foot + p.s, w, foot - p.s};
  ui_caption(&p, cap, label, 0);
}

/* The tile, top to bottom: POTS, a row of eight vertical sliders for the bank the keys move (MP0 to MP7, or MP8 to MP15 after
   Space), each with its name and its pair of keys under it; BLOCKS, sixteen pads that light when their block runs; and the
   state of the pulsers and the mute. The slider a key moved in the last 300 ms has a doubled outline. A pot below 0 (a
   gamepad stick pushed down) shows as 0. The sliders take the height the rest leaves; a tile too short for them shows only
   their names and keys. */
void tab_play_draw(Desk *d, View *v) {
  FezSynth *s = d->synth;
  UiPage p;
  ui_begin_view(&p, v);
  static const char UP[] = "12345678", DOWN[] = "QWERTYUI";

  /* 1) the sliders: eight equal columns */
  ui_group(&p, "POTS", d->play_bank ? "MP8 to MP15  (Space: the other eight)" : "MP0 to MP7  (Space: the other eight)");
  int below = 2 * p.pitch + p.ch + 3 * p.pitch + p.ch +
              2 * p.pitch; /* the names and keys, a gap, BLOCKS and its two rows, a gap, STATE and its row */
  int sh = p.bottom - p.y - below;
  if (sh > 14 * p.ch) sh = 14 * p.ch;
  int colw = p.w / 8;
  if (sh >= 3 * p.ch) {
    for (int i = 0; i < 8; i++) {
      int pot = d->play_bank * 8 + i,
          lit = d->play_moved == pot && d->play_moved_at && d->now_ms + 1 - d->play_moved_at < 300;
      UiRect r = {p.x + i * colw + colw / 4, p.y, colw / 2, sh};
      ui_vslider(&p, r, fez_reg_read(s, REG_MP0 + pot) / 32767.0, lit);
    }
    p.y += sh + 2 * p.s;
  }
  for (int k = 0; k < 2; k++) { /* the pot's name, then its two keys */
    for (int i = 0; i < 8; i++) {
      char text[8];
      if (k == 0) snprintf(text, sizeof text, "MP%d", d->play_bank * 8 + i);
      else snprintf(text, sizeof text, "%c/%c", UP[i], DOWN[i]);
      UiRect r = {p.x + i * colw, p.y, colw, p.pitch};
      ui_caption(&p, r, text, k);
    }
    p.y += p.pitch;
  }
  ui_gap(&p);

  /* 2) the sixteen block pads, two rows of eight, in the sliders' columns: the block's name and its key. Each is pressed for
        200 ms after its block runs, whatever triggered it; a block with no code is dim. */
  ui_group(&p, "BLOCKS", "keys A to K, Z to ,");
  for (int row = 0; row < 2; row++) {
    UiRect r = ui_take(&p, p.ctl_h);
    for (int k = 0; k < 8; k++) {
      int b = row * 8 + k;
      char text[12], key = PLAY_BLOCK_KEYS[b];
      snprintf(text, sizeof text, "B%X %c", b, toupper((unsigned char)key));
      p.ink = s->vm.blocks[b].src[0] ? COL_FG : COL_DIM;
      UiRect cell = {r.x + k * colw + p.s, r.y, colw - 2 * p.s, r.h};
      ui_button(&p, cell, text, light_since(s, s->block_last_run[b]) > 0.5);
    }
  }
  p.ink = COL_FG;
  ui_gap(&p);

  /* 3) the state: pressed while the pulsers run, and while muted; GATE is just a reminder of its key */
  ui_group(&p, "STATE", NULL);
  UiRect r = ui_take(&p, p.ctl_h);
  int gap = 2 * p.s, bw = (r.w - 2 * gap) / 3;
  const struct {
    const char *label;
    int pressed;
  } STATE[3] = {
      {"PULSERS  Ctrl+P", desk_pulsers_running(d)},
      {"MUTE  Shift+Esc", d->muted               },
      {"GATE  Ctrl+G",    0                      }
  };
  for (int k = 0; k < 3; k++) {
    UiRect b = {r.x + k * (bw + gap), r.y, bw, r.h};
    ui_button(&p, b, STATE[k].label, STATE[k].pressed);
  }

  /* 4) the status line: the pot a key moved last (or the bank's first) */
  static char help[64];
  int pot = d->play_moved_at ? d->play_moved : d->play_bank * 8;
  snprintf(help, sizeof help, "Pot %d, MP%d in the matrix", pot, pot);
  desk_page_help(v, help);
}

/* Every key the tab uses arrives through desk_pot_key, as physical keys; the typed text that follows is ignored here, so
   a letter never reaches anything else. Space is the one exception: it swaps the bank. */
void tab_play_key(Desk *d, int key, int mods) {
  (void)d;
  (void)key;
  (void)mods;
}
void tab_play_text(Desk *d, int ch) {
  if (ch == ' ') d->play_bank = !d->play_bank;
} /* Space: the other eight pots */
