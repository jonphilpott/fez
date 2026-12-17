/* The F2 setup page: how the screen looks, where the sound goes, where MIDI comes from, and which MIDI controller moves
   each pot.

   It is a full-window page like F1 help, on the desktop only. Its parts:
     SCREEN         colour, or one ink: white, amber or green (see gfx_mono_pass)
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

/* The cursor's highlight bar on a row. It also notes which screen line that was, so the page can scroll to keep it in view.
   The first row under a heading also notes the heading's line in seen_head, so that scrolling up to that row shows the
   heading too (otherwise the page stops one line short and the heading stays hidden). */
static int seen_line, seen_head;
static int imin(int a, int b) { return a < b ? a : b; }
static void hilite(View *v, int col, int row) { view_fill(v, col, row, COLW - 2, 1, COL_AMBD); seen_line = row; }

/* One row of a device list: a mark on the one in use, the cursor's highlight. head: the line of the list's heading, for
   its first row (-1 for the others). */
static void device_row(Desk *d, View *v, int col, int row, int r, const char *name, int in_use, int head) {
  int sel = r == d->setup_row;
  if (sel) { hilite(v, col, row); seen_head = head; }
  view_text(v, col, row, in_use ? "*" : " ", COL_GRN);
  char buf[COLW]; snprintf(buf, sizeof buf, "%.*s", COLW - 5, name);
  view_text(v, col + 2, row, buf, sel ? COL_AMB : in_use ? COL_GRN : COL_FG);
}

/* The static footer, as on the editor's screen: a rule, then FOOT_ROWS lines that never scroll. GENERAL gives three lines of help;
   every other tab gives two, because its last line is the last MIDI or OSC message, which is what you watch while mapping a knob or
   testing OSC (a third help line there would be drawn over). */
#define FOOT_ROWS 3
static void draw_foot(Desk *d, View *v, int tab) {
  static const char *const HELP[TABS][FOOT_ROWS] = {
    { "Enter: use a device   R: look again", "Buffer: Left/Right halve or double it;", "smaller = less delay, larger = more slack" },
    { "Enter: use a device   R: look again", "Channel: Left/Right", "" },
    { "Type a port or host, then Enter", "Ports: Left/Right (Shift 10); 0 is off", "" },
    { "Left/Right: CC (Shift 10), or type a CC", "Space: mode   Enter, move a knob: learn", "" },
  };
  static const char *const BUTTON_HELP[TABS][FOOT_ROWS] = {          /* the same, for the tablet's deck */
    { "A: use a device", "Buffer: Left/Right halve or double it;", "smaller = less delay, larger = more slack" },
    { "A: use a device", "Channel: Left/Right", "" },
    { "Ports: Left/Right; 0 is off", "Typing a port or host needs a keyboard", "" },
    { "Left/Right: CC", "X: mode   A, move a knob: learn", "" },
  };
  int first = v->rows - FOOT_ROWS;
  gfx_fill(&d->cv, v->x, v->y + first * v->rh - 3, v->w, 1, gfx_colour(COL_LINE));
  for (int i = 0; i < FOOT_ROWS; i++) view_text(v, 0, first + i, (desk_buttons(d) ? BUTTON_HELP : HELP)[tab][i], COL_HELP);
  if (tab != T_GENERAL) {
    view_text(v, 0, v->rows - 1, "LAST MESSAGE", COL_MAG);
    view_text(v, 14, v->rows - 1, d->midi_last[0] ? d->midi_last : "(nothing yet)", d->midi_last[0] ? COL_MAG : COL_DIM);
  }
}

/* One tab's rows, drawn from screen line `row` down (the page's scroll has already been taken off it). The rows are numbered
   across all tabs, so `r` starts at this tab's first row. Returns the line just below the last thing drawn. */
static int draw_tab(Desk *d, View *v, int tab, int row) {
  int r = tab_first(d, tab), sel, found, end = 0, wide = v->cols >= 2 * COLW + 2;
  char buf[64];
  if (tab == T_GENERAL) {
    sel = r == d->setup_row;                                                   /* the theme: Left/Right steps colour, white, amber, green */
    if (sel) hilite(v, 0, row);
    snprintf(buf, sizeof buf, "THEME    < %s >", GFX_MONO_NAMES[d->setup.mono]);
    view_text(v, 0, row++, buf, sel ? COL_AMB : COL_FG);
    r++;
    sel = r == d->setup_row;                                 /* the glow: Left/Right (or Enter) switch it */
    if (sel) hilite(v, 0, row);
    snprintf(buf, sizeof buf, "GLOW     < %s >", d->setup.glow ? "on" : "off");
    view_text(v, 0, row++, buf, sel ? COL_AMB : COL_FG);
    r++;
    sel = r == d->setup_row;                                 /* the scope backdrop: Left/Right (or Enter) switch it */
    if (sel) hilite(v, 0, row);
    snprintf(buf, sizeof buf, "BACKDROP < %s >", d->setup.backdrop ? "on" : "off");
    view_text(v, 0, row++, buf, sel ? COL_AMB : COL_FG);
    r++;
    if (d->handheld) r++;                                    /* the small screen has one text size and one layout: neither row */
    else {
      sel = r == d->setup_row;                                                   /* the text size at start: auto, then 1..4 */
      if (sel) hilite(v, 0, row);
      if (d->setup.scale) snprintf(buf, sizeof buf, "TEXT     < %d >", d->setup.scale);
      else snprintf(buf, sizeof buf, "TEXT     < auto >");
      view_text(v, 0, row++, buf, sel ? COL_AMB : COL_FG);
      r++;
      sel = r == d->setup_row;                                                   /* the layout at start, by its number and name */
      if (sel) hilite(v, 0, row);
      static const char *const LAYOUT_DESC[DESK_LAYOUTS] = {                     /* what each starts with (init_layouts in desk.c) */
        "editor, scope, ctrl", "editor | ctrl", "scope / ctrl, devices", "three columns", "editor, whole window" };
      /* "LAYOUT   < n >  " takes 16 of the highlight's COLW - 2 characters; %.*s cuts a longer description to the rest */
      snprintf(buf, sizeof buf, "LAYOUT   < %d >  %.*s", d->setup.layout + 1, COLW - 2 - 16, LAYOUT_DESC[d->setup.layout]);
      view_text(v, 0, row++, buf, sel ? COL_AMB : COL_FG);
    }
    r++;
    row++;
    view_text(v, 0, row++, "SPEED TEST", COL_MAG);                           /* Enter runs it; the score is x times real time */
    sel = r == d->setup_row;
    if (sel) { hilite(v, 0, row); seen_head = row - 1; }                       /* keep SPEED TEST in view with it */
    if (d->bench_score > 0) { view_text(v, 0, row, "Run again", sel ? COL_AMB : COL_FG); view_text(v, 14, row, desk_bench_text(d), COL_GRN); }
    else view_text(v, 0, row, "Run the speed test", sel ? COL_AMB : COL_FG);
    row++;
    r++;
    view_text(v, 0, row++, desk_buttons(d) ? "A: run (4 s, sound stops)" : "Enter: run (4 s, sound stops)", COL_DIM);      /* always there, so the rows below never move */
    row++;
    int head = row;
    view_text(v, 0, row++, "AUDIO OUTPUT", COL_MAG);
    device_row(d, v, 0, row++, r++, "default (the system's choice)", d->setup.audio[0] == '\0', head);
    found = !d->setup.audio[0];
    for (int i = 0; i < d->n_audio; i++) { int on = !strcmp(d->audio_names[i], d->setup.audio); found |= on; device_row(d, v, 0, row++, r++, d->audio_names[i], on, -1); }
    if (!found) { char b[COLW + 24]; snprintf(b, sizeof b, "  saved %.*s: not found", COLW - 20, d->setup.audio); view_text(v, 0, row++, b, COL_RED); }
    row++;
    sel = r == d->setup_row;                                                   /* the buffer: Left/Right halve or double it */
    if (sel) hilite(v, 0, row);
    snprintf(buf, sizeof buf, "BUFFER   < %d >  %.1f ms", d->setup.audio_buf, 1000.0 * d->setup.audio_buf / FEZ_SAMPLE_RATE);
    view_text(v, 0, row++, buf, sel ? COL_AMB : COL_FG);
  } else if (tab == T_MIDI) {
    int head = row;
    view_text(v, 0, row++, "MIDI INPUT", COL_MAG);
    device_row(d, v, 0, row++, r++, "none", d->setup.midi[0] == '\0', head);
    found = !d->setup.midi[0];
    for (int i = 0; i < d->n_midi; i++) { int on = !strcmp(d->midi_names[i], d->setup.midi); found |= on; device_row(d, v, 0, row++, r++, d->midi_names[i], on, -1); }
    if (!found) { char b[COLW + 24]; snprintf(b, sizeof b, "  saved %.*s: not found", COLW - 20, d->setup.midi); view_text(v, 0, row++, b, COL_RED); }
    row++;
    sel = r == d->setup_row;
    if (sel) hilite(v, 0, row);
    if (d->setup.chan) snprintf(buf, sizeof buf, "CHANNEL  %d", d->setup.chan); else snprintf(buf, sizeof buf, "CHANNEL  every one");
    view_text(v, 0, row++, buf, sel ? COL_AMB : COL_FG);
  } else if (tab == T_OSC) {
    sel = r == d->setup_row;                                                   /* the port listened on, and whether it is open */
    if (sel) hilite(v, 0, row);
    if (sel && d->setup_in.editing) snprintf(buf, sizeof buf, "IN PORT  %s_", d->setup_in.buf);
    else if (d->setup.osc_port) snprintf(buf, sizeof buf, "IN PORT  %d", d->setup.osc_port);
    else snprintf(buf, sizeof buf, "IN PORT  off");
    view_text(v, 0, row, buf, sel ? COL_AMB : COL_FG);
    if (d->setup.osc_port && d->osc_state) view_text(v, 20, row, d->osc_state > 0 ? "listening" : "in use", d->osc_state > 0 ? COL_GRN : COL_RED);
    row++; r++;
    sel = r == d->setup_row;                                                   /* where OSC0..OSC15 are sent */
    if (sel) hilite(v, 0, row);
    if (sel && d->setup_in.editing) snprintf(buf, sizeof buf, "OUT HOST %s_", d->setup_in.buf);
    else snprintf(buf, sizeof buf, "OUT HOST %s", d->setup.osc_out_host);
    view_text(v, 0, row, buf, sel ? COL_AMB : COL_FG);
    if (d->osc_out_state < 0) view_text(v, 26, row, "bad", COL_RED);
    row++; r++;
    sel = r == d->setup_row;
    if (sel) hilite(v, 0, row);
    if (sel && d->setup_in.editing) snprintf(buf, sizeof buf, "OUT PORT %s_", d->setup_in.buf);
    else if (d->setup.osc_out_port) snprintf(buf, sizeof buf, "OUT PORT %d", d->setup.osc_out_port);
    else snprintf(buf, sizeof buf, "OUT PORT off");
    view_text(v, 0, row, buf, sel ? COL_AMB : COL_FG);
    row++;
  } else {
    /* the blocks (the CC that triggers each one) and the pots; side by side when the window is wide enough */
    int col = 0, prow = row;
    view_text(v, col, prow++, "BLOCKS", COL_MAG);
    for (int i = 0; i < NUM_BLOCKS; i++, r++, prow++) {
      sel = r == d->setup_row;
      if (sel) { hilite(v, col, prow); if (i == 0) seen_head = row; }           /* B0 keeps BLOCKS in view */
      snprintf(buf, sizeof buf, "B%X", i);                                    /* the editor's name for the block */
      view_text(v, col, prow, buf, sel ? COL_AMB : COL_CYN);
      if (sel && d->setup_in.editing) snprintf(buf, sizeof buf, "%s_", d->setup_in.buf);
      else if (d->setup.block_cc[i] < 0) snprintf(buf, sizeof buf, "off");
      else snprintf(buf, sizeof buf, "CC %d", d->setup.block_cc[i]);
      view_text_right(v, col + 5, 6, prow, buf, d->setup.block_cc[i] < 0 && !(sel && d->setup_in.editing) ? COL_DIM : COL_FG);
    }
    prow++;
    if (wide) { col = COLW + 2; prow = row; }                                  /* else the pots go underneath */
    int pots_head = prow;
    view_text(v, col, prow++, "POTS", COL_MAG);                               /* CC number, mode, and the pot's value now (watch a knob move it) */
    view_text(v, col, prow++, "pot    CC    mode   now", COL_DIM);
    for (int i = 0; i < NUM_POTS; i++, r++, prow++) {
      sel = r == d->setup_row;
      if (sel) { hilite(v, col, prow); if (i == 0) seen_head = pots_head; }     /* MP0 keeps POTS and its column names in view */
      snprintf(buf, sizeof buf, "MP%d", i);
      view_text(v, col, prow, buf, sel ? COL_AMB : COL_CYN);
      int learning = d->setup_learn == i + 1;
      if (sel && d->setup_in.editing) snprintf(buf, sizeof buf, "%s_", d->setup_in.buf);
      else if (learning) snprintf(buf, sizeof buf, "?");                       /* waiting for a knob */
      else if (d->setup.pot[i].cc < 0) snprintf(buf, sizeof buf, "off");
      else snprintf(buf, sizeof buf, "%d", d->setup.pot[i].cc);
      view_text_right(v, col + 5, 4, prow, buf, learning ? COL_AMB : d->setup.pot[i].cc < 0 && !(sel && d->setup_in.editing) ? COL_DIM : COL_FG);
      view_text(v, col + 13, prow, MODE_NAMES[d->setup.pot[i].mode], COL_FG);
      view_bar(v, col + 20, prow, COLW - 23, fez_reg_read(d->synth, REG_MP0 + i) / 32767.0, COL_MAG, COL_SEL);
    }
    end = prow;
  }
  return tab == T_MAP ? end : row;
}

void desk_setup_draw(Desk *d) {
  Canvas *cv = &d->cv;
  int s = d->scale, status = GFX_CELL_H * s + 4;
  View v;
  v.d = d; v.focused = 1;
  v.cw = GFX_CELL_W * s; v.rh = GFX_CELL_H * s;
  v.x = 8 * s; v.y = 4 * s; v.w = cv->w - 16 * s; v.h = cv->h - status - 8 * s;
  v.cols = v.w / v.cw; v.rows = v.h / v.rh;
  gfx_unclip(cv);
  gfx_fill(cv, 0, 0, cv->w, cv->h - status, gfx_colour(COL_BG));               /* cover the tiles, leave the status bar */
  gfx_frame(cv, 0, 0, cv->w, cv->h - status, gfx_colour(COL_AMB));
  gfx_clip(cv, 0, 0, cv->w, cv->h - status);
  view_text(&v, 0, 0, "FEZ SETUP", COL_AMB);
  view_text_right(&v, 10, v.cols - 10, 0, desk_buttons(d) ? "NEXT/PREV tab   B: close" : "[ ] tab   F2 or Esc: close", COL_DIM);
  gfx_fill(cv, v.x, v.y + v.rh + s, v.w, 1, gfx_colour(COL_LINE));             /* a pixel clear of the title's letters */
  v.y += 4 * s; v.h -= 4 * s; v.rows = v.h / v.rh;                             /* move everything below down, clear of the rule */

  /* 1. the tab bar. The footer (help, last message) is drawn after the rows (draw_foot). */
  int tab = tab_of(d, d->setup_row), tx = 0;
  for (int i = 0; i < TABS; i++) {
    int w = (int)strlen(TAB_NAMES[i]);
    if (i == tab) view_fill(&v, tx, 1, w + 2, 1, COL_AMBD);
    view_text(&v, tx + 1, 1, TAB_NAMES[i], i == tab ? COL_AMB : COL_DIM);
    tx += w + 3;
  }
  /* 2. the rows of the tab, scrolled so the one under the cursor is in view. They are drawn clipped between the tab bar and the
        footer; if the cursor was off screen, the scroll is corrected and the tab drawn again (at most twice). */
  int top = 3, bot = v.rows - FOOT_ROWS - 2, end = 0;      /* the content lines; one blank line above the footer rule */
  for (int pass = 0; pass < 2; pass++) {
    gfx_unclip(cv);
    gfx_fill(cv, v.x, v.y + top * v.rh, v.w, (bot - top + 1) * v.rh, gfx_colour(COL_BG));
    gfx_clip(cv, v.x, v.y + top * v.rh, v.w, (bot - top + 1) * v.rh);
    seen_line = seen_head = -1;
    end = draw_tab(d, &v, tab, top - d->setup_scroll);
    int old = d->setup_scroll;
    int above = seen_head >= 0 ? seen_head : seen_line;                                            /* the highest line to show */
    if (seen_line >= 0 && above < top) d->setup_scroll -= top - above;                             /* cursor (or its heading) above the window */
    else if (seen_line > bot) d->setup_scroll += seen_line - bot;                                  /* below it */
    else if (end <= bot && d->setup_scroll > 0) d->setup_scroll -= imin(d->setup_scroll, bot + 1 - end);   /* room to spare: scroll back */
    if (d->setup_scroll < 0) d->setup_scroll = 0;
    if (d->setup_scroll == old) break;
  }
  gfx_unclip(cv);
  view_scrollbar(&v, d->setup_scroll, bot - top + 1, end - top + d->setup_scroll, top, bot - top + 1);   /* the same bar as the CTRL list */
  draw_foot(d, &v, tab);
  gfx_unclip(cv);
}
