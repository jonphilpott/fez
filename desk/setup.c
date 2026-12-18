/* The F2 setup page: how the screen looks, where the sound goes, where MIDI comes from, and which MIDI controller moves
   each pot.

   It is a full-window page like F1 help, on the desktop only. Its parts:
     SCREEN         the ink: white, amber or green (see gfx_mono_pass); an old "colour" reads as white
     TEXT, LAYOUT   the text scale (auto or 1..4) and layout (1..5) the desktop starts with
     AUDIO OUTPUT   the output devices SDL found; Enter on one switches to it ("default" follows the system's choice)
     MIDI INPUT     the MIDI inputs found (see midi.c); Enter on one listens to it, "none" stops listening
     CHANNEL        which MIDI channel is heard: every channel, or 1 to 16
     POTS           MP0..MP15: the CC number that moves each one, and how its value is read (the MODE):
                      ABS    an ordinary knob or fader: 0..127 is the position, bottom to top
                      REL64  an endless encoder, "binary offset": 64 means no change, 65 one step up, 63 one step down
                      REL2C  an endless encoder, "two's complement": 1 is one step up, 127 one step down
                    (controllers name these differently: check which one yours sends; the LAST MESSAGE line shows it)
     OSC PORT       the UDP port other programs on this machine send OSC to (see desk_osc_packet); 0 is off
   MIDI notes play nothing (taken out 6 Dec 2026 until it is decided how a MIDI keyboard should play FEZ); the page still
   shows them on its LAST MESSAGE line.

   This file has no system calls: the platform layer (main.c, midi.c) lists the devices into the Desk, opens what is
   chosen, saves the Setup as text (setup_write / setup_read here) and hands over the MIDI bytes as they arrive. */
#include "desk.h"
#include "regview.h"
#include "gfx.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The CC that triggers each block at first: block n on CC 20 + n, so 20 to 35 in one run, easy to set on a controller.
   20 to 31 are undefined in the MIDI standard; 32 to 35 are the fine (LSB) halves of CCs 0 to 3, which only a controller
   sending 14-bit bank select or mod wheel uses. A pot mapped to one of them takes it over (see handle). */
static const int BLOCK_CC[NUM_BLOCKS] = { 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35 };
#define REL_STEP 256        /* one encoder click moves a pot 256 of 32767: 128 clicks from bottom to top. ponytail: fixed; a per-pot speed if anyone asks */
#define COLW 40             /* characters in one column of the page */

static const char *const MODE_NAMES[CC_MODES] = { "abs", "rel64", "rel2c" };

/* ---------------------------------------------------------------- the settings as text */

void setup_defaults(Setup *s) {
  memset(s, 0, sizeof *s);
  for (int i = 0; i < NUM_POTS; i++) s->pot[i].cc = -1;      /* nothing mapped until you choose */
  for (int i = 0; i < NUM_BLOCKS; i++) s->block_cc[i] = BLOCK_CC[i];
  s->pad_swap = 1;
  s->osc_port = OSC_PORT;
  snprintf(s->osc_out_host, sizeof s->osc_out_host, "127.0.0.1");
  s->osc_out_port = OSC_OUT_PORT;
  s->audio_buf = AUDIO_BUF_DEFAULT;
}

int setup_write(const Setup *s, char *out, int cap) {
  int n = snprintf(out, (size_t)cap, "FEZ SETUP 1\naudio %s\nmidi %s\nchannel %d\npadswap %d\nswitchp3 %d\nbigtext %d\nscreen %s\nglow %d\nbackdrop %d\ntextsize %d\nlayout %d\nosc %d\noscout %s %d\nbuffer %d\n",
                   s->audio, s->midi, s->chan, s->pad_swap, s->switch_p3, s->big_text, GFX_MONO_NAMES[s->mono], s->glow, s->backdrop, s->scale, s->layout + 1,
                   s->osc_port, s->osc_out_host, s->osc_out_port, s->audio_buf);
  for (int i = 0; i < NUM_POTS && n < cap; i++) {
    if (s->pot[i].cc < 0) n += snprintf(out + n, (size_t)(cap - n), "pot %d off %s\n", i, MODE_NAMES[s->pot[i].mode]);
    else n += snprintf(out + n, (size_t)(cap - n), "pot %d %d %s\n", i, s->pot[i].cc, MODE_NAMES[s->pot[i].mode]);
  }
  for (int i = 0; i < NUM_BLOCKS && n < cap; i++) {
    if (s->block_cc[i] < 0) n += snprintf(out + n, (size_t)(cap - n), "block %d off\n", i);
    else n += snprintf(out + n, (size_t)(cap - n), "block %d %d\n", i, s->block_cc[i]);
  }
  return n < cap ? n : cap - 1;
}

/* Copy the rest of a line (after the keyword and one space) into a name field. */
static void take_name(char *dst, const char *line, size_t skip) {
  size_t k = 0;
  for (const char *c = line + skip; *c && *c != '\n' && *c != '\r' && k < SETUP_NAME - 1; c++) dst[k++] = *c;
  dst[k] = '\0';
}

void setup_read(Setup *s, const char *text) {
  setup_defaults(s);
  for (const char *line = text; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL) {
    int i, cc, ch; char a[16], m[16];
    if (!strncmp(line, "audio ", 6)) take_name(s->audio, line, 6);
    else if (!strncmp(line, "midi ", 5)) take_name(s->midi, line, 5);
    else if (sscanf(line, "channel %d", &ch) == 1) s->chan = fez_clamp(ch, 0, 16);
    else if (sscanf(line, "padswap %d", &ch) == 1) s->pad_swap = ch != 0;
    else if (sscanf(line, "switchp3 %d", &ch) == 1) s->switch_p3 = ch != 0;
    else if (sscanf(line, "bigtext %d", &ch) == 1) s->big_text = ch != 0;
    else if (sscanf(line, "oscout %15s %d", a, &ch) == 2) { snprintf(s->osc_out_host, sizeof s->osc_out_host, "%s", a); s->osc_out_port = fez_clamp(ch, 0, 65535); }
    else if (sscanf(line, "buffer %d", &ch) == 1) { if (ch >= AUDIO_BUF_MIN && ch <= AUDIO_BUF_MAX && (ch & (ch - 1)) == 0) s->audio_buf = ch; }   /* SDL wants a power of two; anything else keeps 512 */
    else if (sscanf(line, "textsize %d", &ch) == 1) s->scale = fez_clamp(ch, 0, 4);              /* 0 = automatic */
    else if (sscanf(line, "layout %d", &ch) == 1) s->layout = fez_clamp(ch, 1, DESK_LAYOUTS) - 1;  /* written 1..5, kept 0..4 */
    else if (sscanf(line, "osc %d", &ch) == 1) s->osc_port = fez_clamp(ch, 0, 65535);
    else if (sscanf(line, "glow %d", &ch) == 1) s->glow = ch != 0;
    else if (sscanf(line, "backdrop %d", &ch) == 1) s->backdrop = ch != 0;
    else if (sscanf(line, "screen %15s", a) == 1) { for (int k = 0; k < GFX_MONO_MODES; k++) if (!strcmp(a, GFX_MONO_NAMES[k])) s->mono = k; }
    else if ((sscanf(line, "block %d %15s", &i, a) == 2 || sscanf(line, "pulse %d %15s", &i, a) == 2) && i >= 0 && i < NUM_BLOCKS)
      s->block_cc[i] = sscanf(a, "%d", &cc) == 1 ? fez_clamp(cc, 0, 127) : -1;   /* (an older file's "pulse n" line was for pulser n; it is read as block n, a different thing: set it again on the MIDI MAP tab) */
    else if (sscanf(line, "pot %d %15s %15s", &i, a, m) == 3 && i >= 0 && i < NUM_POTS) {
      s->pot[i].cc = sscanf(a, "%d", &cc) == 1 ? fez_clamp(cc, 0, 127) : -1;     /* "off" (or anything not a number) is unmapped */
      for (int k = 0; k < CC_MODES; k++) if (!strcmp(m, MODE_NAMES[k])) s->pot[i].mode = k;
    }
  }
}

/* ---------------------------------------------------------------- MIDI in

   MIDI is a stream of bytes. A byte with its top bit set (0x80 and up) is a STATUS: what the message is (high four bits)
   and its channel (low four bits). The one or two bytes after it are its DATA (each 0..127). A device may leave the status
   out when it repeats ("running status"), so the last status is kept and new data bytes reuse it. Bytes 0xF0..0xF7 start
   system messages (sysex and the like) that FEZ ignores up to the next status; 0xF8 and up are clock ticks, which can
   arrive in the middle of another message and are skipped on the spot. */

static void handle(Desk *d, int status, int d1, int d2) {
  FezSynth *s = d->synth;
  int type = status & 0xF0, ch = (status & 0x0F) + 1;
  int heard = d->setup.chan == 0 || d->setup.chan == ch;
  char note[8];
  /* 1) the message, for the setup page (even from a channel not heard, so you can see why nothing happens) */
  if (type == 0xB0) snprintf(d->midi_last, sizeof d->midi_last, "CC %d = %d  ch %d%s", d1, d2, ch, heard ? "" : " (not heard)");
  else if (type == 0x90 || type == 0x80) {
    regview_fmt_note(note, sizeof note, d1 * 256);
    snprintf(d->midi_last, sizeof d->midi_last, "NOTE %s %s vel %d  ch %d (not used)", note, type == 0x90 && d2 ? "on" : "off", d2, ch);
  } else snprintf(d->midi_last, sizeof d->midi_last, "status %02X  ch %d", status, ch);
  /* MIDI learn: Enter on a pot's row of the MIDI MAP tab, then the first CC that arrives, whatever its number or channel,
     becomes that pot's CC. The message then goes on as normal below, so the knob moves the pot at once (if its channel is heard). */
  if (type == 0xB0 && d->setup_open && d->setup_learn) {
    d->setup.pot[d->setup_learn - 1].cc = d1;
    d->setup_learn = 0;
    if (d->setup_apply) d->setup_apply(d, SETUP_SAVE);                       /* only marks it to be saved: main.c writes the file later, outside the audio lock */
  }
  if (!heard) return;
  /* 2) notes play nothing for now: how a MIDI keyboard should play FEZ (the KEYS tab's modes, colours, swell) is not yet
        decided, and no support is better than support that ignores those modes. Only CCs act. */
  if (type == 0xB0) {
    /* 3) the blocks set to this CC are triggered: they run on the next tick, as OSC's /fez/block does. A value of 0 is a
          button's release and is ignored, so one press triggers once. A CC a pot is mapped to belongs to the pot: a knob
          sends a stream of values, and would run the block on every one (the blocks' default CCs could clash with a pot
          mapped before blocks had CCs). */
    int pot_owns = 0;
    for (int i = 0; i < NUM_POTS; i++) if (d->setup.pot[i].cc == d1) pot_owns = 1;
    for (int i = 0; i < NUM_BLOCKS && !pot_owns; i++)
      if (d->setup.block_cc[i] == d1 && d2 > 0) fez_trigger(s, 1 << i);
    /* 4) every pot mapped to this CC (two pots may share one) */
    for (int i = 0; i < NUM_POTS; i++) {
      if (d->setup.pot[i].cc != d1) continue;
      int mode = d->setup.pot[i].mode, now = fez_reg_read(s, REG_MP0 + i);
      if (mode == CC_ABS) fez_set_pot(s, i, d2 * 32767 / 127);              /* 0 is the bottom, 127 the top */
      else {
        int step = mode == CC_REL64 ? d2 - 64 : d2 < 64 ? d2 : d2 - 128;   /* clicks: up is positive, down negative */
        int v = now + step * REL_STEP;
        fez_set_pot(s, i, v < 0 ? 0 : v);                                    /* a knob stays in 0..32767 (fez_set_pot keeps the top) */
      }
    }
  }
}

void desk_midi_bytes(Desk *d, const unsigned char *b, int n) {
  for (int i = 0; i < n; i++) {
    int x = b[i];
    if (x >= 0xF8) continue;                                                 /* real-time: clock, start, stop. Not used */
    if (x >= 0xF0) { d->midi_status = 0; continue; }                         /* system messages: ignore until the next status */
    if (x & 0x80) { d->midi_status = x; d->midi_n = 0; continue; }
    if (!d->midi_status) continue;                                           /* data with no status yet (we joined mid-stream) */
    d->midi_data[d->midi_n++] = (unsigned char)x;
    int type = d->midi_status & 0xF0, need = type == 0xC0 || type == 0xD0 ? 1 : 2;   /* program change and pressure have one data byte */
    if (d->midi_n == need) { handle(d, d->midi_status, d->midi_data[0], need == 2 ? d->midi_data[1] : 0); d->midi_n = 0; }
  }
}

/* ---------------------------------------------------------------- OSC

   OSC ("Open Sound Control") is a small binary format other programs send over UDP; osc.c hands over each packet. FEZ
   understands three messages:
     /fez/pot   N V    pot MPN (0..15) to V: a float -1..1 (the whole signed range), or an int -32767..32767
     /fez/block N      trigger block N (0..15): it runs on the next tick, as a MIDI CC does
     /fez/pulse N      fire pulser PN (0..3) on the next tick, as TRIG does: the blocks in its set run, and whatever it clocks
                       (sequencer, grains, Turing machine) steps
   For /fez/block and /fez/pulse an optional second argument of 0 is ignored, so a button that sends 1 when pressed and 0
   when let go acts once.
   Each argument may be an int or a float (many OSC apps send only floats). Anything else is ignored.

   A message's layout: the address ("/fez/pot"), then the type tags (",if" = an int then a float), then the arguments, 4
   bytes each, big-endian. Each string ends with a zero byte and is padded with zeros to a multiple of 4 bytes. A "bundle"
   is "#bundle", an 8-byte time (ignored: we act at once), then elements, each a 4-byte size and a message or bundle. */
static unsigned be32(const unsigned char *b) { return (unsigned)b[0] << 24 | (unsigned)b[1] << 16 | (unsigned)b[2] << 8 | b[3]; }

/* The end of the padded string starting at `at`, or -1 if it runs off the packet. */
static int osc_skip_str(const unsigned char *b, int n, int at) {
  int i = at;
  while (i < n && b[i]) i++;
  if (i >= n) return -1;
  return (i + 4) & ~3;                     /* past the zero, rounded up to a multiple of 4 */
}

void desk_osc_packet(Desk *d, const unsigned char *b, int n) {
  /* 1) a bundle: each element in turn (one may itself be a bundle) */
  if (n >= 16 && !memcmp(b, "#bundle", 8)) {
    for (int q = 16; q + 4 <= n; ) {
      int size = (int)be32(b + q);
      if (size <= 0 || size > n - q - 4) return;     /* a bad size: stop rather than read past the end */
      desk_osc_packet(d, b + q + 4, size);
      q += 4 + size;
    }
    return;
  }
  /* 2) a message: the address, then the type tags (they start with a comma) */
  int tags = osc_skip_str(b, n, 0);
  if (tags < 0 || tags >= n || b[tags] != ',') return;
  int q = osc_skip_str(b, n, tags);
  if (q < 0) return;
  /* 3) up to two arguments, each an int or a float, kept as doubles (with which kind it was) */
  double arg[2]; int is_float[2], na = 0;
  for (int t = tags + 1; b[t] && na < 2; t++) {
    if (q + 4 > n || (b[t] != 'i' && b[t] != 'f')) return;
    unsigned u = be32(b + q); q += 4;
    is_float[na] = b[t] == 'f';
    if (is_float[na]) { float f; memcpy(&f, &u, 4); arg[na] = f; }   /* the same 32 bits read as a float (memcpy: the one portable way) */
    else arg[na] = (double)(int)u;                                    /* the same 32 bits read as a signed int */
    na++;
  }
  /* 4) shown on the setup page, whatever it is, so you can see what a program sends */
  const char *addr = (const char *)b;
  if (na == 0) snprintf(d->midi_last, sizeof d->midi_last, "OSC %.30s", addr);
  else if (na == 1) snprintf(d->midi_last, sizeof d->midi_last, "OSC %.30s %g", addr, arg[0]);
  else snprintf(d->midi_last, sizeof d->midi_last, "OSC %.24s %g %g", addr, arg[0], arg[1]);
  /* 5) what it asks for */
  /* The range check comes BEFORE the conversion to int: converting a float too big for an int (1e30) is undefined in C,
     and on x86 it gives a large negative number that would slip past "k < NUM_POTS". (!(x >= 0) also refuses NaN.) */
  if (na < 1 || !(arg[0] >= 0) || arg[0] >= NUM_POTS) return;        /* NUM_POTS (16) is as many as NUM_BLOCKS and more than NUM_PULSERS, so it bounds all three */
  int k = (int)arg[0];
  if (!strcmp(addr, "/fez/pot") && na == 2 && k < NUM_POTS) {
    double v = arg[1];
    if (is_float[1]) {                                                /* -1..1 to the pot's range */
      if (!(v > -1)) v = -1;                                          /* (NaN lands here too) */
      if (v > 1) v = 1;
      fez_set_pot(d->synth, k, fez_round(v * 32767));
    } else fez_set_pot(d->synth, k, (int)v);                         /* fez_set_pot keeps it in range */
  } else if (!strcmp(addr, "/fez/block") && k < NUM_BLOCKS && !(na == 2 && arg[1] == 0))
    fez_trigger(d->synth, 1 << k);
  else if (!strcmp(addr, "/fez/pulse") && k < NUM_PULSERS && !(na == 2 && arg[1] == 0))
    fez_pulse(d->synth, k);
}

/* The message FEZ sends when OSCn is written: the address "/fez/out/n", the type tags ",i" (one int), then the value in 4
   bytes, big-endian. As above, each string ends with a zero and is padded to a multiple of 4: both addresses ("/fez/out/3"
   and "/fez/out/15") pad to 12 bytes, so every message is OSC_MSG (20) bytes long. */
int desk_osc_encode(unsigned char out[OSC_MSG], int n, int value) {
  memset(out, 0, OSC_MSG);                                             /* the padding zeros */
  snprintf((char *)out, 12, "/fez/out/%d", fez_clamp(n, 0, 15));
  memcpy(out + 12, ",i", 2);
  unsigned u = (unsigned)value;                                        /* a negative value becomes its two's complement bits, as OSC wants */
  for (int i = 0; i < 4; i++) out[16 + i] = (unsigned char)(u >> (24 - 8 * i));   /* highest byte first */
  return OSC_MSG;
}

/* ---------------------------------------------------------------- the page

   The rows, top to bottom (Up/Down walks them in this order): the screen; the speed test; "default" and each audio device; "none" and
   each MIDI input; the channel; the OSC port; the OSC output's host and port; the sixteen blocks; the sixteen pots. Their number changes with the devices found, so a row is worked out from its index. */
enum { R_SCREEN, R_GLOW, R_BACKDROP, R_SCALE, R_LAYOUT, R_BENCH, R_AUDIO, R_BUF, R_MIDI, R_CHAN, R_OSC, R_OUTHOST, R_OUTPORT, R_BLOCK, R_POT };
#define FIXED_TOP 6         /* the rows before the audio devices: theme, glow, backdrop, text size, layout, speed test */
static int row_count(const Desk *d) { return FIXED_TOP + (1 + d->n_audio) + 1 + (1 + d->n_midi) + 4 + NUM_BLOCKS + NUM_POTS; }
static int row_kind(const Desk *d, int r, int *index) {                       /* index: -1 for default / none, else the device or pot */
  if (r < FIXED_TOP) { *index = 0; return r; }                               /* R_SCREEN..R_BENCH are 0..5, in this order */
  r -= FIXED_TOP;
  if (r < 1 + d->n_audio) { *index = r - 1; return R_AUDIO; }
  r -= 1 + d->n_audio;
  if (r == 0) { *index = 0; return R_BUF; }
  r -= 1;
  if (r < 1 + d->n_midi) { *index = r - 1; return R_MIDI; }
  r -= 1 + d->n_midi;
  if (r == 0) { *index = 0; return R_CHAN; }
  if (r == 1) { *index = 0; return R_OSC; }
  if (r == 2) { *index = 0; return R_OUTHOST; }
  if (r == 3) { *index = 0; return R_OUTPORT; }
  r -= 4;
  if (r < NUM_BLOCKS) { *index = r; return R_BLOCK; }
  *index = r - NUM_BLOCKS; return R_POT;
}

/* The page has four tabs. Each is one unbroken run of rows, so the tab is worked out from the row under the cursor and
   there is no separate tab state: GENERAL (theme, speed test, output, buffer), MIDI (input, channel), OSC (three rows),
   MIDI MAP (blocks and pots). Up/Down stay inside a tab; [ and ] (or Tab) move to the first row of the next. */
enum { T_GENERAL, T_MIDI, T_OSC, T_MAP, TABS };
static const char *const TAB_NAMES[TABS] = { "GENERAL", "MIDI", "OSC", "MIDI MAP" };
static int tab_first(const Desk *d, int t) {
  int midi = FIXED_TOP + d->n_audio + 1 + 1, osc = midi + 1 + d->n_midi + 1;
  return t == T_GENERAL ? 0 : t == T_MIDI ? midi : t == T_OSC ? osc : osc + 3;
}
static int tab_of(const Desk *d, int row) { int t = TABS - 1; while (t > 0 && row < tab_first(d, t)) t--; return t; }
static void tab_go(Desk *d, int dir) {
  int t = (tab_of(d, d->setup_row) + dir + TABS) % TABS;
  d->setup_row = tab_first(d, t); d->setup_scroll = 0; entry_clear(&d->setup_in);
}

/* The speed test: how many times faster than real time this machine renders a fixed, heavy patch (main.c times it).
   Asked for here and from the handheld's Menu; main.c runs it one frame later so the status bar can say it is coming. */
void desk_bench_ask(Desk *d) {
  d->bench_req = 1;
  desk_say(d, "SPEED TEST: ABOUT 4 SECONDS, THE SOUND STOPS");
}
const char *desk_bench_text(const Desk *d) {
  static char b[32];
  snprintf(b, sizeof b, "%.1fx real time", d->bench_score);
  return b;
}

void desk_setup_open(Desk *d) {
  d->setup_open = 1; d->setup_learn = 0; entry_clear(&d->setup_in);
  if (d->setup_scan) d->setup_scan(d);                                         /* devices may have come and gone since last time */
  if (d->setup_row >= row_count(d)) d->setup_row = 0;
}

static void saved(Desk *d, int what) { if (d->setup_apply) d->setup_apply(d, what); }

void desk_setup_key(Desk *d, int key, int mods) {
  int n = row_count(d), idx, kind = row_kind(d, d->setup_row, &idx);
  int big = (mods & MOD_SHIFT) ? 10 : 1;
  int was_learning = d->setup_learn;
  d->setup_learn = 0;                                                          /* any key stops MIDI learn; Enter on a pot row starts it again below */
  switch (key) {
    case KEY_F2: d->setup_open = 0; break;
    case KEY_ESC: if (d->setup_in.editing) entry_clear(&d->setup_in); else d->setup_open = 0; break;
    case KEY_UP: case KEY_DOWN: {                                              /* wrap round inside the tab */
      int tb = tab_of(d, d->setup_row), lo = tab_first(d, tb), hi = tb + 1 < TABS ? tab_first(d, tb + 1) : n;
      int i;
      do d->setup_row = lo + (d->setup_row - lo + (key == KEY_DOWN ? 1 : hi - lo - 1)) % (hi - lo);
      while (d->handheld && (row_kind(d, d->setup_row, &i) == R_SCALE || row_kind(d, d->setup_row, &i) == R_LAYOUT));   /* not shown there */
      entry_clear(&d->setup_in); break;
    }
    case KEY_TAB: tab_go(d, (mods & MOD_SHIFT) ? -1 : 1); break;
    case KEY_BACKSPACE: entry_backspace(&d->setup_in); break;
    case KEY_LEFT: case KEY_RIGHT: {
      int dir = key == KEY_RIGHT ? 1 : -1;
      if (kind == R_BUF) {                                                     /* halve or double: always a power of two */
        int b = dir > 0 ? d->setup.audio_buf * 2 : d->setup.audio_buf / 2;
        d->setup.audio_buf = fez_clamp(b, AUDIO_BUF_MIN, AUDIO_BUF_MAX); saved(d, SETUP_AUDIO);
      }
      else if (kind == R_CHAN) { d->setup.chan = fez_clamp(d->setup.chan + dir, 0, 16); saved(d, SETUP_SAVE); }
      else if (kind == R_OSC) { d->setup.osc_port = fez_clamp(d->setup.osc_port + dir * big, 0, 65535); entry_clear(&d->setup_in); saved(d, SETUP_OSC); }
      else if (kind == R_OUTPORT) { d->setup.osc_out_port = fez_clamp(d->setup.osc_out_port + dir * big, 0, 65535); entry_clear(&d->setup_in); saved(d, SETUP_OSC); }
      else if (kind == R_GLOW) { d->setup.glow = !d->setup.glow; saved(d, SETUP_SAVE); }
      else if (kind == R_BACKDROP) { d->setup.backdrop = !d->setup.backdrop; saved(d, SETUP_SAVE); }
      else if (kind == R_SCREEN) { d->setup.mono = (d->setup.mono + dir + GFX_MONO_MODES) % GFX_MONO_MODES; saved(d, SETUP_SAVE); }
      /* Text size and layout: what the desktop starts with. Each takes effect at once too, so you see what you chose
         (Ctrl+= / Ctrl+- and Ctrl+Tab still change them for the session without touching the saved choice). */
      else if (kind == R_SCALE) { d->setup.scale = fez_clamp(d->setup.scale + dir, 0, 4); desk_set_scale(d, d->setup.scale); saved(d, SETUP_SAVE); }
      else if (kind == R_LAYOUT) { d->setup.layout = (d->setup.layout + dir + DESK_LAYOUTS) % DESK_LAYOUTS; desk_set_layout(d, d->setup.layout); saved(d, SETUP_SAVE); }
      else if (kind == R_BLOCK) {                                              /* -1 is "off", below CC 0 */
        d->setup.block_cc[idx] = fez_clamp(d->setup.block_cc[idx] + dir * big, -1, 127);
        entry_clear(&d->setup_in); saved(d, SETUP_SAVE);
      }
      else if (kind == R_POT) {
        d->setup.pot[idx].cc = fez_clamp(d->setup.pot[idx].cc + dir * big, -1, 127);
        entry_clear(&d->setup_in); saved(d, SETUP_SAVE);
      }
      break;
    }
    case KEY_ENTER:
      if (kind == R_BENCH) desk_bench_ask(d);
      else if (kind == R_GLOW) { d->setup.glow = !d->setup.glow; saved(d, SETUP_SAVE); }
      else if (kind == R_BACKDROP) { d->setup.backdrop = !d->setup.backdrop; saved(d, SETUP_SAVE); }
      else if (kind == R_AUDIO) { snprintf(d->setup.audio, SETUP_NAME, "%s", idx < 0 ? "" : d->audio_names[idx]); saved(d, SETUP_AUDIO); }
      else if (kind == R_MIDI) { snprintf(d->setup.midi, SETUP_NAME, "%s", idx < 0 ? "" : d->midi_names[idx]); saved(d, SETUP_MIDI); }
      else if (kind == R_BLOCK && d->setup_in.editing) {
        d->setup.block_cc[idx] = fez_clamp(atoi(d->setup_in.buf), 0, 127);
        entry_clear(&d->setup_in); saved(d, SETUP_SAVE);
      } else if (kind == R_POT && d->setup_in.editing) {
        d->setup.pot[idx].cc = fez_clamp(atoi(d->setup_in.buf), 0, 127);
        entry_clear(&d->setup_in); saved(d, SETUP_SAVE);
      } else if (kind == R_POT && !was_learning) d->setup_learn = idx + 1;    /* MIDI learn: the next CC heard (see handle); a second Enter cancels */ else if (kind == R_OUTHOST && d->setup_in.editing) {
        snprintf(d->setup.osc_out_host, sizeof d->setup.osc_out_host, "%s", d->setup_in.buf);
        entry_clear(&d->setup_in); saved(d, SETUP_OSC);
      } else if (kind == R_OUTPORT && d->setup_in.editing) {
        d->setup.osc_out_port = fez_clamp(atoi(d->setup_in.buf), 0, 65535);
        entry_clear(&d->setup_in); saved(d, SETUP_OSC);
      } else if (kind == R_OSC && d->setup_in.editing) {
        d->setup.osc_port = fez_clamp(atoi(d->setup_in.buf), 0, 65535);
        entry_clear(&d->setup_in); saved(d, SETUP_OSC);
      }
      break;
    default: break;
  }
}

void desk_setup_text(Desk *d, int ch) {
  int idx, kind = row_kind(d, d->setup_row, &idx);
  if ((kind == R_POT || kind == R_BLOCK) && ch >= '0' && ch <= '9') entry_add(&d->setup_in, ch, 3);
  else if ((kind == R_OSC || kind == R_OUTPORT) && ch >= '0' && ch <= '9') entry_add(&d->setup_in, ch, 5);
  else if (kind == R_OUTHOST && ((ch >= '0' && ch <= '9') || ch == '.')) entry_add(&d->setup_in, ch, 15);
  else if (kind == R_POT && ch == ' ') { d->setup.pot[idx].mode = (d->setup.pot[idx].mode + 1) % CC_MODES; saved(d, SETUP_SAVE); }
  else if (ch == '[' || ch == ']') tab_go(d, ch == ']' ? 1 : -1);
  else if (ch == 'r' || ch == 'R') desk_setup_open(d);                        /* look for devices again (one was just plugged in) */
}

/* ---------------------------------------------------------------- drawing

   The page is built from the toolkit (ui.c): the title as a group heading, the four tabs as sub-tabs, then the tab's rows. A
   setting is a row (a label, and a control: selector, checkbox, bar or text); a device is a row of a list, the one under the
   cursor inverted and the one in use marked "*". The rows scroll under the tabs when they do not all fit.

   seen_y and seen_head are the pixel row (as drawn, scroll included) of the row under the cursor and of its group's heading, noted
   while drawing so that the page can scroll to keep them in view. */
static int seen_y, seen_head;
static int imin(int a, int b) { return a < b ? a : b; }

/* A row of the tab: the cursor's one is inverted, and noted for the scroll. head_y: the heading above it, for the first row of a group
   (-1 for the others). Returns the control's place. */
static UiRect srow(Desk *d, UiPage *p, int r, const char *label, const char *value, int head_y) {
  int sel = r == d->setup_row;
  if (sel) { seen_y = p->y; seen_head = head_y; }
  return ui_row(p, label, value, sel ? UI_SEL : UI_PLAIN);
}

/* One row of a device list: the one in use marked "*", the one under the cursor inverted. */
static void device_row(Desk *d, UiPage *p, int r, const char *name, int in_use, int head_y) {
  int sel = r == d->setup_row;
  if (sel) { seen_y = p->y; seen_head = head_y; }
  char buf[SETUP_NAME + 4];
  snprintf(buf, sizeof buf, "%s %s", in_use ? "*" : " ", name);
  UiRect row = { p->x, p->y, p->w, p->pitch };
  ui_item(p, row, buf, sel);
  p->y += p->pitch;
}

/* A device that was saved but is not plugged in now: said by shape, a "!" and the words. */
static void missing_row(UiPage *p, const char *name) {
  char b[SETUP_NAME + 32];
  snprintf(b, sizeof b, "! saved %s: not found", name);
  UiRect row = { p->x, p->y, p->w, p->pitch };
  ui_text(p, row, b);
  p->y += p->pitch;
}

/* The help line of each tab, for the status line. */
static const char *tab_help(const Desk *d, int tab) {
  static const char *const HELP[TABS] = {
    "Buffer: smaller = less delay, larger = more slack. R: look for devices again",
    "Enter uses the device; Left/Right changes the channel. R: look for devices again",
    "Type a port or host, then Enter. Ports: Left/Right (Shift 10); 0 is off",
    "Left/Right: CC (Shift 10), or type one. Space: mode. Enter, then move a knob: learn" };
  static const char *const BUTTON_HELP[TABS] = {
    "Buffer: smaller = less delay, larger = more slack",
    "A uses the device; Left/Right changes the channel",
    "Ports: Left/Right; 0 is off. Typing a port or host needs a keyboard",
    "Left/Right: CC. X: mode. A, then move a knob: learn" };
  return (desk_buttons(d) ? BUTTON_HELP : HELP)[tab];
}

/* One tab's rows, drawn from p->y down. The rows are numbered across all tabs, so `r` starts at this tab's first row.
   Returns the pixel row just below the last thing drawn. */
static int draw_tab(Desk *d, UiPage *p, int tab) {
  int r = tab_first(d, tab), found, head, wide = p->w >= 2 * COLW * p->cw;
  char buf[64];
  if (tab == T_GENERAL) {
    static const char *const INKS[3] = { "WHITE", "AMBER", "GREEN" };
    static const char *const SIZES[5] = { "AUTO", "1", "2", "3", "4" };
    static const char *const LAYOUT_NUMS[DESK_LAYOUTS] = { "1", "2", "3", "4", "5" };
    static const char *const LAYOUT_DESC[DESK_LAYOUTS] = {                     /* what each starts with (init_layouts in desk.c) */
      "editor, scope, ctrl", "editor | ctrl", "scope / ctrl, devices", "three columns", "editor, whole window" };
    UiRect c = srow(d, p, r++, "THEME", NULL, -1);                              /* the ink: Left/Right steps white, amber, green */
    ui_selector(p, c, INKS, 3, 1u << d->setup.mono);
    c = srow(d, p, r++, "GLOW", NULL, -1);                                      /* Left/Right (or Enter) switch it */
    ui_checkbox(p, c.x, c, d->setup.glow);
    c = srow(d, p, r++, "BACKDROP", NULL, -1);                                  /* the scope behind the screens */
    ui_checkbox(p, c.x, c, d->setup.backdrop);
    if (d->handheld) r += 2;                                                    /* the small screen has one text size and one layout: neither row */
    else {
      c = srow(d, p, r++, "TEXT", NULL, -1);                                    /* the text size at start: auto, then 1..4 */
      ui_selector(p, c, SIZES, 5, 1u << d->setup.scale);
      c = srow(d, p, r++, "LAYOUT", NULL, -1);                                   /* the layout at start, by its number */
      ui_selector(p, c, LAYOUT_NUMS, DESK_LAYOUTS, 1u << d->setup.layout);
      c = ui_row(p, "", NULL, UI_OFF);                                           /* and what it holds, dim, under the buttons */
      ui_text(p, c, LAYOUT_DESC[d->setup.layout]);
    }
    ui_gap(p);
    head = p->y;
    ui_group(p, "SPEED TEST", d->bench_score > 0 ? desk_bench_text(d) : NULL);   /* Enter runs it; the score is x times real time */
    c = srow(d, p, r++, "", NULL, head);
    UiRect b = { c.x, c.y, 14 * p->cw, c.h };
    ui_button(p, b, d->bench_score > 0 ? "RUN AGAIN" : "RUN", r - 1 == d->setup_row);
    UiRect t = { b.x + b.w + p->cw, c.y, c.w - b.w - p->cw, c.h };
    ui_text(p, t, "4 s, the sound stops");                                     /* always there, so the rows below never move */
    ui_gap(p);
    head = p->y;
    ui_group(p, "AUDIO OUTPUT", NULL);
    device_row(d, p, r++, "default (the system's choice)", d->setup.audio[0] == '\0', head);
    found = !d->setup.audio[0];
    for (int i = 0; i < d->n_audio; i++) { int on = !strcmp(d->audio_names[i], d->setup.audio); found |= on; device_row(d, p, r++, d->audio_names[i], on, -1); }
    if (!found) missing_row(p, d->setup.audio);
    ui_gap(p);
    snprintf(buf, sizeof buf, "%.1f ms", 1000.0 * d->setup.audio_buf / FEZ_SAMPLE_RATE);
    c = srow(d, p, r++, "BUFFER", buf, -1);                                     /* Left/Right halve or double it */
    /* the sizes it can be, in samples: the powers of two from AUDIO_BUF_MIN (64) to AUDIO_BUF_MAX (8192), as a selector; the value says the time */
    static const char *const BUF_SIZES[] = { "64", "128", "256", "512", "1K", "2K", "4K", "8K" };
    int chosen = 0;
    for (int k = 0, b = AUDIO_BUF_MIN; b < d->setup.audio_buf && k < 7; k++, b *= 2) chosen = k + 1;
    ui_selector(p, c, BUF_SIZES, 8, 1u << chosen);
  } else if (tab == T_MIDI) {
    head = p->y;
    ui_group(p, "MIDI INPUT", NULL);
    device_row(d, p, r++, "none", d->setup.midi[0] == '\0', head);
    found = !d->setup.midi[0];
    for (int i = 0; i < d->n_midi; i++) { int on = !strcmp(d->midi_names[i], d->setup.midi); found |= on; device_row(d, p, r++, d->midi_names[i], on, -1); }
    if (!found) missing_row(p, d->setup.midi);
    ui_gap(p);
    if (d->setup.chan) snprintf(buf, sizeof buf, "%d", d->setup.chan); else snprintf(buf, sizeof buf, "every");
    UiRect c = srow(d, p, r++, "CHANNEL", buf, -1);
    ui_bar(p, c, d->setup.chan / 16.0, UI_NO_NOW, 0);
  } else if (tab == T_OSC) {
    head = p->y;
    ui_group(p, "RECEIVE", NULL);                                              /* the port listened on, and whether it is open */
    int sel = r == d->setup_row;
    if (sel && d->setup_in.editing) snprintf(buf, sizeof buf, "%s_", d->setup_in.buf);
    else if (d->setup.osc_port) snprintf(buf, sizeof buf, "%d", d->setup.osc_port);
    else snprintf(buf, sizeof buf, "off");
    UiRect c = srow(d, p, r++, "IN PORT", NULL, head);
    char line[96];
    snprintf(line, sizeof line, "%s%s", buf, d->setup.osc_port && d->osc_state ? (d->osc_state > 0 ? "   listening" : "   in use") : "");
    ui_text(p, c, line);
    ui_gap(p);
    head = p->y;
    ui_group(p, "SEND", NULL);                                                 /* where OSC0..OSC15 are sent */
    sel = r == d->setup_row;
    if (sel && d->setup_in.editing) snprintf(buf, sizeof buf, "%s_", d->setup_in.buf); else snprintf(buf, sizeof buf, "%s", d->setup.osc_out_host);
    c = srow(d, p, r++, "HOST", NULL, head);
    snprintf(line, sizeof line, "%s%s", buf, d->osc_out_state < 0 ? "   bad address" : "");
    ui_text(p, c, line);
    sel = r == d->setup_row;
    if (sel && d->setup_in.editing) snprintf(buf, sizeof buf, "%s_", d->setup_in.buf);
    else if (d->setup.osc_out_port) snprintf(buf, sizeof buf, "%d", d->setup.osc_out_port);
    else snprintf(buf, sizeof buf, "off");
    c = srow(d, p, r++, "PORT", NULL, -1);
    ui_text(p, c, buf);
  } else {
    /* the blocks (the CC that triggers each one) and the pots; side by side when the window is wide enough */
    UiPage left = *p, right = *p;
    if (wide) {
      left.w = p->w / 2 - p->cw; right.x = p->x + p->w / 2 + p->cw; right.w = p->w / 2 - p->cw;
    }
    ui_columns(&left, 5, 10); ui_columns(&right, 5, 10);
    int start_y = p->y;
    head = left.y;
    ui_group(&left, "BLOCKS", NULL);
    for (int i = 0; i < NUM_BLOCKS; i++, r++) {
      int sel = r == d->setup_row, off = d->setup.block_cc[i] < 0 && !(sel && d->setup_in.editing);
      snprintf(buf, sizeof buf, "B%X", i);                                      /* the editor's name for the block */
      if (sel && d->setup_in.editing) snprintf(buf + 8, sizeof buf - 8, "CC %s_", d->setup_in.buf);
      else if (d->setup.block_cc[i] < 0) snprintf(buf + 8, sizeof buf - 8, "off");
      else snprintf(buf + 8, sizeof buf - 8, "CC %d", d->setup.block_cc[i]);
      if (sel) { seen_y = left.y; seen_head = i == 0 ? head : -1; }
      UiRect c = ui_row(&left, buf, NULL, sel ? UI_SEL : off ? UI_OFF : UI_PLAIN);
      ui_text(&left, c, buf + 8);
    }
    UiPage *pp = &right;
    if (!wide) { right = *p; right.y = left.y + left.ch; ui_columns(&right, 5, 10); }
    else right.y = start_y;
    int pots_head = pp->y;
    ui_group(pp, "POTS", "CC, mode, value now");                               /* CC number, mode, and the pot's value now (watch a knob move it) */
    for (int i = 0; i < NUM_POTS; i++, r++) {
      int sel = r == d->setup_row, learning = d->setup_learn == i + 1;
      snprintf(buf, sizeof buf, "MP%d", i);
      char val[24];
      if (sel && d->setup_in.editing) snprintf(val, sizeof val, "%s_", d->setup_in.buf);
      else if (learning) snprintf(val, sizeof val, "? learning");
      else if (d->setup.pot[i].cc < 0) snprintf(val, sizeof val, "off");
      else snprintf(val, sizeof val, "%d %s", d->setup.pot[i].cc, MODE_NAMES[d->setup.pot[i].mode]);
      if (sel) { seen_y = pp->y; seen_head = i == 0 ? pots_head : -1; }
      UiRect c = ui_row(pp, buf, val, sel ? UI_SEL : d->setup.pot[i].cc < 0 && !learning ? UI_OFF : UI_PLAIN);
      ui_bar(pp, c, fez_reg_read(d->synth, REG_MP0 + i) / 32767.0, UI_NO_NOW, 0);
    }
    return left.y > right.y ? left.y : right.y;
  }
  return p->y;
}

void desk_setup_draw(Desk *d) {
  Canvas *cv = &d->cv;
  int s = d->scale, status = desk_status_height(d);
  UiPage p;
  gfx_unclip(cv);
  gfx_fill(cv, 0, 0, cv->w, cv->h - status, gfx_colour(COL_BG));               /* cover the tiles, leave the status bar */
  ui_begin(&p, d, 6 * s, 3 * s, cv->w - 12 * s, cv->h - status - 6 * s);
  UiRect whole = { 0, 0, cv->w, cv->h - status };
  ui_box(&p, whole);
  ui_columns(&p, 9, 10);
  if (d->handheld) ui_columns(&p, 9, 8);
  ui_group(&p, "FEZ SETUP", NULL);

  /* 1. the four tabs */
  int tab = tab_of(d, d->setup_row);
  ui_sub_tabs(&p, TAB_NAMES, TABS, tab, &d->setup_tabs);

  /* 2. the rows of the tab, scrolled so the one under the cursor is in view. They are drawn clipped under the tabs and above the
        last-message line; if the cursor was off screen, the scroll is corrected and the tab drawn again (at most twice). */
  int foot = tab == T_GENERAL ? 0 : p.pitch + 2 * s, top = p.y, bot = p.bottom - foot - s;
  int end = 0;
  UiPage page = p;
  for (int pass = 0; pass < 2; pass++) {
    gfx_unclip(cv);
    gfx_fill(cv, p.x, top, p.w + p.cw, bot - top, gfx_colour(COL_BG));
    gfx_clip(cv, p.x - 2 * s, top, p.w + p.cw + 2 * s, bot - top);
    seen_y = seen_head = -1;
    page = p; page.y = top - d->setup_scroll;
    end = draw_tab(d, &page, tab);
    int old = d->setup_scroll;
    int above = seen_head >= 0 ? seen_head : seen_y;                                               /* the highest line to show */
    if (seen_y >= 0 && above < top) d->setup_scroll -= top - above;                                /* cursor (or its heading) above the window */
    else if (seen_y >= 0 && seen_y + p.pitch > bot) d->setup_scroll += seen_y + p.pitch - bot;    /* below it */
    else if (end <= bot && d->setup_scroll > 0) d->setup_scroll -= imin(d->setup_scroll, bot - end);   /* room to spare: scroll back */
    if (d->setup_scroll < 0) d->setup_scroll = 0;
    if (d->setup_scroll == old) break;
  }
  gfx_unclip(cv);
  ui_scrollbar(&p, p.x + p.w + p.cw, top, bot - top, d->setup_scroll, bot - top, end - top + d->setup_scroll);   /* the same bar as the CTRL list */

  /* 3. the last MIDI message, for the tabs where a knob or an OSC sender is being tried; and the tab's help, on the status line */
  if (tab != T_GENERAL) {
    UiPage q = p;
    q.y = p.bottom - p.pitch - s;
    UiRect c = ui_row(&q, "LAST MSG", NULL, UI_OFF);
    ui_text(&q, c, d->midi_last[0] ? d->midi_last : "(nothing yet)");
  }
  View hv = { d, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
  desk_page_help(&hv, tab_help(d, tab));
}
