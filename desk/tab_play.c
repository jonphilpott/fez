/* The playing pages: KEYS (the computer keyboard as a piano), PLAY (key pairs move the pots, desktop only) and STICKS (a gamepad's left stick and D-pad as a scale), and
   the gamepad's sticks and buttons everywhere else (the modulation pots MP0..MP3). What a key or a stick PLAYS is in
   core/play.c; here is when it plays and what the page looks like. Both pages are drawn and driven by the page code in
   tab_devices.c (page_draw, page_key), which calls tab_play_draw_keys and tab_play_draw_stick for the picture and uses
   its settings rows (draw_settings, settings_of) for the rest. */
#include "desk.h"
#include "scales.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* How lit something is, 0..1, that last acted at tick `last` (0: never): magenta for 200 ms (40 ticks of 5 ms), fading. */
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
  if (!set) { snprintf(out, cap, "--"); return; }
  while (!((set >> low) & 1)) low++;
  snprintf(out, cap, "B%X%s", low, set >> (low + 1) ? "+" : "");
}

/* The keyboard: a scrolling trace of the notes you play, newest at the right edge, with a line at every C. Held notes are
   drawn as short bars, one per frame, so a long hold is a long line and a gap is silence. Under the settings, in swell mode,
   a bar shows how open the gate is (LPG); then the computer keys drawn as a piano, with the ones held right now lit. */
void tab_play_draw_keys(Desk *d, View *v, int pane_w, int prows, int sx, int sy, int swidth) {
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
      view_text(v, lx + 2 * i, top + 1, t, play_key_held(&d->keys, ch) ? COL_MAG : COL_FG);
    }
    for (int i = 0; i < 5; i++) {
      char ch = keys[BLACK[i]], t[2] = { (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch), 0 };
      if (fez_reg_read(s, REG_KBTYPE)) t[0] = '.';                           /* colour mode: the black keys are silent */
      view_text(v, lx + BLACK_COL[i], top, t, play_key_held(&d->keys, ch) ? COL_MAG : COL_DIM);
    }
    char name[24]; int oct = fez_reg_read(s, REG_KBOCT) + row;
    if (fez_reg_read(s, REG_KBTYPE)) snprintf(name, sizeof name, "degrees %d to %d", 7 * row, 7 * row + 6);   /* colour mode: steps, not octaves */
    else snprintf(name, sizeof name, "C%d to B%d", oct, oct);
    if (v->cols - (lx + 16 + 5 * 4) >= (int)strlen(name) + 1) view_text(v, lx + 17 + 5 * 4, top + 1, name, COL_DIM);   /* after the pads, if there is room (OCTAVE's row says the range too) */
  }

  /* The pad keys K L ; ' as four pads to the right of the piano, drawn as the STICKS tab draws its A B X Y pads: each lights
     magenta for 200 ms (40 ticks) after a block in its set runs, then fades. The block it triggers is on the pad's first
     line and the key under it. They need about 6 columns each; on a narrow view they shrink, and below 4 are left out.
     On the spare line over them, a caption says how to choose their blocks (not in swell mode: the LPG bar is there). */
  int px0 = lx + 16, pw = (v->cols - px0 - 1) / 4;                           /* right against the piano, 5 columns a pad at most */
  if (pw > 5) pw = 5;
  if (pw >= 3) for (int p = 0; p < 4; p++) {
    double light = pad_light(s, p);
    int x = v->x + (px0 + p * pw) * v->cw, y = v->y + ly * v->rh;
    gfx_fill(&d->cv, x, y, (pw - 1) * v->cw, 4 * v->rh, gfx_mix(gfx_colour(COL_PNL), gfx_colour(COL_MAG), light));
    char lab[8], key[2] = { KB_KEYS_PAD[p], 0 };
    desk_pad_label(s, p, lab, sizeof lab);
    view_text(v, px0 + p * pw + 1, ly + 1, lab, light > 0.5 ? COL_BG : COL_FG);
    view_text(v, px0 + p * pw + 1, ly + 2, key, light > 0.5 ? COL_BG : COL_DIM);
    gfx_frame(&d->cv, x, y, (pw - 1) * v->cw, 4 * v->rh, gfx_colour(COL_LINE));   /* the box, so an unlit pad still shows */
  }
  static const char HOW[] = "PADS (Shift: blocks)";
  if (pw >= 3 && fez_reg_read(s, REG_KBMODE) != 1 && v->cols - px0 >= (int)sizeof HOW) view_text(v, px0, ly - 1, HOW, COL_DIM);
}

/* ---------------------------------------------------------------- the stick (handheld, or a gamepad on the desktop)

   On the STICKS tab the left stick and the D-pad play a scale (play_stick and play_dpad in core/play.c). Here is only
   when they do: the tab must be in front. */

void tab_devices_stick(Desk *d, int x, int y) { play_stick(&d->stick, d->synth, x, y); }
void tab_devices_stick_release(Desk *d) { play_stick_release(&d->stick, d->synth); }

void desk_gamepad_dpad(Desk *d, int bit, int down) {
  play_dpad_bit(&d->stick, bit, down);
  if (d->layouts[d->layout].tab[d->focus] != TAB_STICKS) return;   /* elsewhere it is only remembered (desk_tick lets go) */
  play_dpad(&d->stick, d->synth);
}

/* A gamepad's sticks, the handheld's or one plugged into a computer (SDL numbers the axes 0 left X, 1 left Y, 2 right X,
   3 right Y). Each direction is a modulation pot, MP0 to MP3, except that on the STICKS tab the left stick plays (above). */
#define STICK_DEADZONE 4096           /* a stick at rest wanders a little: inside this the pot sits exactly at its centre */

void desk_gamepad_axis(Desk *d, int axis, int raw) {
  if (axis < 0 || axis > 3) return;
  int v = raw < -32767 ? -32767 : raw;               /* keep -v in range */
  if (axis & 1) v = -v;                              /* SDL's Y is negative upwards; the pot should rise when you push up */
  if (axis < 2 && d->layouts[d->layout].tab[d->focus] == TAB_STICKS) {   /* the STICKS tab in front: the left stick plays, and MP0/MP1 stay put */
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

/* The stick's picture: the eight directions as a ring of note names (degree numbers for colours) round the centre, the one held lit, and a dot where
   the stick is now. In swell mode a bar along the bottom shows LPG. */
void tab_play_draw_stick(Desk *d, View *v, int x0, int y0, int side, int sx, int sy, int swidth) {
  FezSynth *s = d->synth;
  int sc = d->scale, R = side / 2, cx = x0 + R, cy = y0 + R;       /* a circle: its box is square, side pixels each way */
  int tr = R - v->rh;                                               /* the note names sit on a ring just inside the edge */
  d->circle_x = cx; d->circle_y = cy; d->circle_r = R;              /* where a finger may play it (touch.c) */
  uint32_t edge = gfx_colour(d->stick.dir >= 0 ? COL_AMB : COL_LINE);
  for (int k = 0; k < 64; k++) {                                    /* the outline: 64 short straight lines make a smooth circle */
    double a0 = k * 2 * FEZ_PI / 64, a1 = (k + 1) * 2 * FEZ_PI / 64;
    gfx_line(&d->cv, cx + (int)(sin(a0) * (R - 1)), cy - (int)(cos(a0) * (R - 1)), cx + (int)(sin(a1) * (R - 1)), cy - (int)(cos(a1) * (R - 1)), edge);
  }
  for (int dir = 0; dir < 8; dir++) {
    double a = dir * 45.0 * FEZ_PI / 180.0;
    char name[8];
    if (fez_reg_read(s, REG_STKTYPE)) snprintf(name, sizeof name, "%d", dir);   /* colours are just-intoned: a note name would need an offset, so show the degree */
    else regview_fmt_note(name, sizeof name, play_stick_pitch(s, dir));
    int tx = cx + (int)(sin(a) * tr) - (int)strlen(name) * v->cw / 2, ty = cy - (int)(cos(a) * tr) - v->rh / 2;
    gfx_text(&d->cv, tx, ty, name, sc, gfx_colour(dir == d->stick.dir ? COL_MAG : dir == 0 ? COL_GRN : COL_FG));   /* the root in green */
  }
  int dx = cx + d->stick.x * tr / 2 / 32767, dy = cy - d->stick.y * tr / 2 / 32767;   /* the stick, at half the ring's size */
  gfx_line(&d->cv, cx, cy, dx, dy, gfx_colour(COL_SEL));
  gfx_fill(&d->cv, dx - sc, dy - sc, 3 * sc, 3 * sc, gfx_colour(d->stick.dir >= 0 ? COL_MAG : COL_DIM));
  draw_settings(d, v, DEV_STICK, sx, sy, swidth);
  int n; settings_of(DEV_STICK, &n);
  if (fez_reg_read(s, REG_STKMODE) == 1) {
    view_text(v, sx, sy + n, "LPG", COL_DIM);
    view_bar(v, sx + 8, sy + n, swidth - 8 > 4 ? swidth - 8 : 4, fez_reg_read(s, REG_LPG) / 32767.0, COL_MAG, COL_SEL);
  }
  /* The four face buttons press the pads: one each, with the block it triggers, lit for 200 ms (40 ticks) after a block in
     its set runs. */
  static const char *const BUTTON[4] = { "A", "B", "X", "Y" };
  int py = sy + n + 1, pw = (swidth + 1) / 4;
  for (int p = 0; p < 4; p++) {
    double light = pad_light(s, p);
    int x = v->x + (sx + p * pw) * v->cw, y = v->y + py * v->rh;
    gfx_fill(&d->cv, x, y, (pw - 1) * v->cw, v->rh, gfx_mix(gfx_colour(COL_PNL), gfx_colour(COL_MAG), light));
    char lab[8], buf[16]; desk_pad_label(s, p, lab, sizeof lab); snprintf(buf, sizeof buf, "%s %s", BUTTON[p], lab);
    view_text(v, sx + p * pw + 1, py, buf, light > 0.5 ? COL_BG : COL_FG);
  }
}

/* ---------------------------------------------------------------- PLAY (the desktop)

   The tablet's PLAY deck for a keyboard: eight sliders for the pots, under them sixteen block pads (one key each: the A row
   for blocks 0 to 7, the Z row for 8 to 15), and the state of the pulsers and the mute. The keys are in desk_pot_key
   (desk.c), Space (the bank) in tab_play_text; GATE, PULSERS and MUTE keep their keys from everywhere else (Ctrl+G,
   Ctrl+P, Shift+Esc). */

/* One slider: a panel, the part below the value filled with a dim wash of the ink, a bright line at the value, and the
   name under the travel. Shared with the tablet's deck (touch.c), so both look the same. */
void desk_draw_slider(Canvas *cv, int x, int y, int w, int h, int value, int ink, int lit, const char *label, int scale) {
  if (value < 0) value = 0;                                    /* a gamepad stick pushed down: the bottom */
  int foot = GFX_CELL_H * scale + 3;                           /* the name sits under the travel */
  int travel = h - foot - 4;
  if (travel < 1) travel = 1;
  int level = y + 2 + travel - value * travel / 32767;         /* (32767 x travel fits an int for any screen) */
  gfx_fill(cv, x, y, w, h, gfx_colour(COL_PNL));
  gfx_fill(cv, x + 2, level, w - 4, y + 2 + travel - level, gfx_mix(gfx_colour(COL_PNL), gfx_colour(ink), 0.35));
  gfx_fill(cv, x + 2, level - 1, w - 4, 3, gfx_colour(ink));
  gfx_frame(cv, x, y, w, h, gfx_colour(lit ? COL_AMB : COL_LINE));
  gfx_text(cv, x + (w - (int)strlen(label) * GFX_CELL_W * scale + scale) / 2, y + h - foot, label, scale, gfx_colour(COL_FG));
}

/* The tile, top to bottom: a line saying which bank shows; the sliders; each slider's two keys; two rows of eight block
   pads (two text rows each); a status line. The sliders take whatever height is left. */
void tab_play_draw(Desk *d, View *v) {
  FezSynth *s = d->synth;
  int sc = d->scale;
  /* 1) the top line */
  view_text(v, 0, 0, d->play_bank ? "MP8 TO MP15" : "MP0 TO MP7", COL_CYN);
  view_text(v, 13, 0, "Space: the other eight", COL_DIM);
  /* 2) the sliders: eight equal columns. The first four are magenta and the rest cyan, as on the tablet. The one a key
        moved in the last 300 ms has an amber frame, so a held key shows which slider it is on. */
  int pads = v->rows - 5, keys = pads - 1;                     /* the rows of the pads and of the key pairs */
  int top = v->y + v->rh, bottom = v->y + keys * v->rh - sc, colw = v->w / 8;
  static const char UP[] = "12345678", DOWN[] = "QWERTYUI";
  for (int i = 0; i < 8; i++) {
    int pot = d->play_bank * 8 + i, x = v->x + i * colw;
    int lit = d->play_moved == pot && d->play_moved_at && d->now_ms + 1 - d->play_moved_at < 300;
    char name[16], pair[4] = { UP[i], '/', DOWN[i], '\0' };
    snprintf(name, sizeof name, "MP%d", pot);
    if (bottom - top > 3 * v->rh)                              /* a tile too short for a slider shows only the keys */
      desk_draw_slider(&d->cv, x + sc, top, colw - 2 * sc, bottom - top, fez_reg_read(s, REG_MP0 + pot), i < 4 ? COL_MAG : COL_CYN, lit, name, sc);
    gfx_text(&d->cv, x + (colw - 3 * v->cw) / 2, v->y + keys * v->rh, pair, sc, gfx_colour(lit ? COL_AMB : COL_DIM));
  }
  /* 3) the sixteen block pads, in the sliders' columns: the block's name and its key. Each lights magenta when its block
        runs, whatever triggered it; a block with no code is dim. */
  for (int b = 0; b < NUM_BLOCKS; b++) {
    double light = light_since(s, s->block_last_run[b]);
    int row = pads + 2 * (b / 8), x = v->x + (b % 8) * colw + sc, y = v->y + row * v->rh;
    gfx_fill(&d->cv, x, y, colw - 2 * sc, 2 * v->rh - sc, gfx_mix(gfx_colour(COL_PNL), gfx_colour(COL_MAG), light));
    gfx_frame(&d->cv, x, y, colw - 2 * sc, 2 * v->rh - sc, gfx_colour(COL_LINE));
    char lab[4], key[2] = { PLAY_BLOCK_KEYS[b], 0 };
    if (key[0] >= 'a' && key[0] <= 'z') key[0] = (char)(key[0] - 32);   /* A S D as capitals (the comma stays) */
    snprintf(lab, sizeof lab, "B%X", b);
    int empty = !s->vm.blocks[b].src[0];
    gfx_text(&d->cv, x + 2 * sc, y + sc, lab, sc, gfx_colour(light > 0.5 ? COL_BG : empty ? COL_DIM : COL_AMB));
    gfx_text(&d->cv, x + colw - 2 * sc - 2 * v->cw, y + sc, key, sc, gfx_colour(light > 0.5 ? COL_BG : COL_DIM));
  }
  /* 4) the status line: green while the pulsers run, amber while muted (as the tablet lights its MUTE) */
  int on = desk_pulsers_running(d);
  const struct { const char *word, *key; int colour; } STATUS[3] = {
    { on ? "PULSERS ON" : "PULSERS OFF", "Ctrl+P", on ? COL_GRN : COL_FG },
    { d->muted ? "MUTED" : "MUTE", "Shift+Esc", d->muted ? COL_AMB : COL_FG },
    { "GATE", "Ctrl+G", COL_FG } };
  for (int i = 0, col = 0; i < 3; i++) {                       /* each word, its key after it in grey, then a gap */
    view_text(v, col, v->rows - 1, STATUS[i].word, STATUS[i].colour);
    col += (int)strlen(STATUS[i].word) + 1;
    view_text(v, col, v->rows - 1, STATUS[i].key, COL_DIM);
    col += (int)strlen(STATUS[i].key) + 3;
  }
}

/* Every key the tab uses arrives through desk_pot_key, as physical keys; the typed text that follows is ignored here, so
   a letter never reaches anything else. Space is the one exception: it swaps the bank. */
void tab_play_key(Desk *d, int key, int mods) { (void)d; (void)key; (void)mods; }
void tab_play_text(Desk *d, int ch) { if (ch == ' ') d->play_bank = !d->play_bank; }   /* Space: the other eight pots */
