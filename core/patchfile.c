/* Patch files: see patchfile.h for the format. */
#include "patchfile.h"
#include "regview.h"
#include "scales.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- helpers */

/* Version 7 renumbered the scales: a scale number is now 0xGI, a group and a scale in it (see fez.h). Before, 0 to 7 were
   chromatic, major, natural minor, dorian, major pentatonic, minor pentatonic, blues and whole tone. This is where each
   went: major is ionian (0x00), natural minor aeolian (0x05), dorian 0x01, and the rest are group 1. */
static const int OLD_SCALE[8] = {0x10, 0x00, 0x05, 0x01, 0x11, 0x12, 0x13, 0x14};

/* Old code sometimes has a number typed just before a word whose meaning changed ("4 SCALE", "1 CATRIG"). This finds each
   such pair and writes new text in place of both: new_text[k] for the number k, then new_word (or the word as it was, if
   new_word is NULL). count is how many numbers new_text covers; a bigger number is taken as count - 1 (the old words
   clamped), or wrapped round when `wrap` is 1 (the old SCALE did that). A number the code works out (S0 @ SCALE) cannot
   be found this way and is left alone. If the longer text would not fit, the block is left as it was. */
static void swap_number_before(char *src, const char *word, const char *new_word, char new_text[][24], int count, int wrap) {
  char out[BLOCK_SRC_MAX];
  size_t o = 0, wl = strlen(word);
  const char *p = src;
  while (*p) {
    /* 1) copy any spaces, then find the next token [p, e) and the one after it [n, ne) */
    if (isspace((unsigned char)*p)) {
      if (o + 1 >= sizeof out) return;
      out[o++] = *p++;
      continue;
    }
    const char *e = p;
    while (*e && !isspace((unsigned char)*e)) e++;
    const char *n = e;
    while (*n && isspace((unsigned char)*n)) n++;
    const char *ne = n;
    while (*ne && !isspace((unsigned char)*ne)) ne++;
    /* 2) is it a run of digits, then the word (any case)? */
    int digits = 1, is_word = (size_t)(ne - n) == wl;
    for (const char *q = p; q < e; q++)
      if (!isdigit((unsigned char)*q)) digits = 0;
    for (size_t k = 0; is_word && k < wl; k++)
      if (toupper((unsigned char)n[k]) != word[k]) is_word = 0;
    if (!digits || e - p >= 6 || !is_word) { /* no: copy the token as it is */
      if (o + (size_t)(e - p) >= sizeof out) return;
      memcpy(out + o, p, (size_t)(e - p));
      o += (size_t)(e - p);
      p = e;
      continue;
    }
    /* 3) yes: write the new number, the spaces between, and the new word */
    int k = atoi(p);
    k = wrap ? k % count : fez_clamp(k, 0, count - 1);
    const char *w = new_word ? new_word : n; /* no new word: the old one, as it was typed ("scale" stays lower case) */
    size_t len = strlen(new_text[k]), between = (size_t)(n - e), wlen = new_word ? strlen(new_word) : wl;
    if (o + len + between + wlen >= sizeof out) return;
    memcpy(out + o, new_text[k], len);
    o += len;
    memcpy(out + o, e, between);
    o += between;
    memcpy(out + o, w, wlen);
    o += wlen;
    p = ne;
  }
  out[o] = '\0';
  memcpy(src, out, o + 1);
}

/* In a block written before version 7, a number typed just before SCALE ("4 SCALE") is an old scale number: write the new
   one in its place, so the block plays the notes it did. The old word wrapped its number into 0..7. */
static void renumber_scales(char *src) {
  char text[8][24];
  for (int i = 0; i < 8; i++) snprintf(text[i], sizeof text[i], "%d", OLD_SCALE[i]);
  swap_number_before(src, "SCALE", NULL, text, 8, 1);
}

/* A set of blocks as code that leaves it on the stack. Literals are 0..32767, so a set holding block 15 (bit 15, which
   reads negative) is written as a negative: 65535 is "1 NEG", and block 15 alone, -32768, is "32767 NEG 1 -". */
static void set_as_code(char out[24], int set) {
  set &= 0xffff;
  if (set < 0x8000) snprintf(out, 24, "%d", set);
  else if (set > 0x8000) snprintf(out, 24, "%d NEG", 0x10000 - set);
  else snprintf(out, 24, "32767 NEG 1 -");
}

/* Before version 8 each block held a mask of the pulsers that ran it (BP0..BP15), and the automaton, the attractor and the
   keyboard fired pulsers (CATRIG and LZTRIG: a pulser's number, 4 for none; KBPUL: a mask of pulsers). Now each source
   holds the set of blocks it triggers. The old values were read into `old` (see patchfile_read); this works out the sets
   that run the same blocks:
     - pulser p's set is every block whose old mask had bit p;
     - the automaton, the attractor and the keyboard trigger the blocks of the pulsers they fired;
     - pad p fired pulser p, so it now triggers pulser p's blocks.
   What cannot carry over: a pulser fired by the automaton, the attractor or a key also clocked the sequencer, grains or
   Turing machine if its bit was in SQPUL, GRPUL or TMPUL; the new sets reach blocks only. Code that wrote BPn now fails
   to compile, and shows the error in the editor. Code that wrote a number to CATRIG, LZTRIG or KBPUL is rewritten. */
typedef struct {
  int bp[NUM_BLOCKS], catrig, lztrig, kbpul;
} OldTriggers;

static void convert_triggers(FezSynth *s, const OldTriggers *old) {
  /* 1) each pulser's set */
  int pblk[NUM_PULSERS] = {0};
  for (int b = 0; b < NUM_BLOCKS; b++)
    for (int p = 0; p < NUM_PULSERS; p++)
      if ((old->bp[b] >> p) & 1) pblk[p] |= 1 << b;
  for (int p = 0; p < NUM_PULSERS; p++) {
    s->mem[REG_PBLK0 + p] = (int16_t)fez_i16(pblk[p]);
    s->mem[REG_PADBLK0 + p] = (int16_t)fez_i16(pblk[p]);
  }
  /* 2) a pulser number (4 for none) or a mask of pulsers, as the set of blocks it reached */
  int by_number[NUM_PULSERS + 1], by_mask[16];
  for (int p = 0; p <= NUM_PULSERS; p++) by_number[p] = p < NUM_PULSERS ? pblk[p] : 0;
  for (int m = 0; m < 16; m++) {
    by_mask[m] = 0;
    for (int p = 0; p < NUM_PULSERS; p++)
      if ((m >> p) & 1) by_mask[m] |= pblk[p];
  }
  s->mem[REG_CABLK] = (int16_t)fez_i16(by_number[fez_clamp(old->catrig, 0, NUM_PULSERS)]);
  s->mem[REG_LZBLK] = (int16_t)fez_i16(by_number[fez_clamp(old->lztrig, 0, NUM_PULSERS)]);
  s->mem[REG_KBBLK] = (int16_t)fez_i16(by_mask[fez_clamp(old->kbpul, 0, 15)]);
  /* 3) the same in code: "1 CATRIG" becomes "<pulser 1's set> CABLK" */
  char number_text[NUM_PULSERS + 1][24], mask_text[16][24];
  for (int p = 0; p <= NUM_PULSERS; p++) set_as_code(number_text[p], by_number[p]);
  for (int m = 0; m < 16; m++) set_as_code(mask_text[m], by_mask[m]);
  for (int b = 0; b < NUM_BLOCKS; b++) {
    char src[BLOCK_SRC_MAX];
    memcpy(src, s->vm.blocks[b].src, sizeof src);
    swap_number_before(src, "CATRIG", "CABLK", number_text, NUM_PULSERS + 1, 0);
    swap_number_before(src, "LZTRIG", "LZBLK", number_text, NUM_PULSERS + 1, 0);
    swap_number_before(src, "KBPUL", "KBBLK", mask_text, 16, 0);
    if (strcmp(src, s->vm.blocks[b].src) != 0) vm_set_block(&s->vm, b, src);
  }
}

/* A register by name (any case) or by decimal address. Returns the address, or -1. */
static int addr_of(const char *word) {
  if (isdigit((unsigned char)word[0])) {
    int a = atoi(word);
    return a >= 0 && a < NUM_REGS ? a : -1;
  }
  for (int i = 0; i < NAME_COUNT; i++) {
    const char *n = NAME_TABLE[i].name, *w = word;
    while (*n && *w && toupper((unsigned char)*n) == toupper((unsigned char)*w)) {
      n++;
      w++;
    }
    if (!*n && !*w) return NAME_TABLE[i].addr;
  }
  return -1;
}

/* ---------------------------------------------------------------- writing */

/* A growing output buffer that never overruns: once it is full it only records that it overflowed. */
typedef struct {
  char *p;
  size_t cap, n;
  int over;
} Out;

static void put(Out *o, const char *fmt, ...) {
  if (o->over) return;
  va_list ap;
  va_start(ap, fmt);
  int k = vsnprintf(o->p + o->n, o->cap - o->n, fmt, ap);
  va_end(ap);
  if (k < 0 || (size_t)k >= o->cap - o->n) o->over = 1;
  else o->n += (size_t)k;
}

/* Source text as "> " lines. Source may hold newlines; an empty line becomes a lone ">". */
static void put_source(Out *o, const char *keyword, int index, const char *src) {
  if (!src[0]) return; /* empty blocks and words are not written */
  put(o, "%s %d\n", keyword, index);
  const char *line = src;
  for (;;) {
    const char *end = strchr(line, '\n');
    int len = end ? (int)(end - line) : (int)strlen(line);
    put(o, len ? "> %.*s\n" : ">\n", len, line);
    if (!end) break;
    line = end + 1;
  }
}

int patchfile_write(const FezSynth *s, const PatchInfo *info, char *out, size_t cap) {
  Out o = {out, cap, 0, 0};
  if (cap) out[0] = '\0';
  int16_t def[NUM_REGS] = {0};
  fez_default_registers(def);

  put(&o, "FEZ PATCH %d\n", PATCH_FILE_VERSION);
  put(&o, "name %s\ndesc %s\nlisten %s\n", info->name, info->desc, info->listen);
  put(&o, "level %d\n", s->master_level);
  for (int i = 0; i < NUM_PULSERS; i++)
    put(&o, "pulser %d on %d rate %d\n", i, s->pulsers[i].on ? 1 : 0, s->mem[REG_PRATE0 + i]);
  /* Looping grains that are playing (a grain voice runs only once started by GTRIG, so a load could not know): one mask,
     bit n for voice n. Continuous voices need nothing, they play whenever their level is up. */
  int looping = 0;
  for (int i = 0; i < BUF_VOICES; i++)
    if (s->audio.buf.vo[i].on && s->mem[REG_GLEN0 + i] > 0 && (s->mem[REG_GFLG0 + i] & 8)) looping |= 1 << i;
  if (looping) put(&o, "grains %d\n", looping);

  /* registers: only the named, writable ones, and only those that differ from the defaults */
  RegEntry list[NUM_REGS];
  int n = regview_list(list, NUM_REGS);
  for (int i = 0; i < n; i++) {
    int a = list[i].addr;
    /* TMBITS is the one register whose value lives outside the register file (in s->tm), with its own default */
    int value = a == REG_TMBITS ? (int16_t)s->tm.bits : s->mem[a], dflt = a == REG_TMBITS ? 0x5ac3 : def[a];
    if (list[i].ro || list[i].wo || value == dflt) continue;
    if (a >= REG_PRATE0 && a <= REG_PRATE3) continue; /* the pulser lines above already hold the rates */
    if (a >= REG_OSC0 && a <= REG_OSC15) continue;    /* OSC outputs are messages sent, not settings of the patch */
    if (a == REG_LZRATE) continue;                    /* and the lz line below holds the Lorenz speed */
    put(&o, "reg %s %d\n", list[i].name, value);
  }
  for (int i = 0; i < s->nroutes; i++) {
    const char *dst = fez_reg_name(s->routes[i].dst);
    put(&o, "route %s %s %d\n", SRC_TABLE[s->routes[i].src].name, dst ? dst : "?", s->routes[i].w);
  }
  put(&o, "ca %d %d %d\n", s->ca.rule, s->ca.row,
      s->ca.tap); /* the sets of blocks they trigger, CABLK and LZBLK, are reg lines */
  put(&o, "lz %d %d\n", s->mem[REG_LZRATE], s->lz.rho);
  for (int i = 0; i < NUM_BLOCKS; i++) put_source(&o, "block", i, s->vm.blocks[i].src);
  return o.over ? -1 : (int)o.n;
}

/* ---------------------------------------------------------------- reading */

/* Copy a line of text, cut to fit dst (cap is at least 1). Saying the cut in the format (%.*s) tells gcc it is meant. */
static void copy_text(char *dst, size_t cap, const char *src) { snprintf(dst, cap, "%.*s", (int)cap - 1, src); }

/* What patchfile_read is in the middle of: the settings it was given and what it has gathered so far. */
#define LINE_MAX_LEN (BLOCK_SRC_MAX + 16) /* the longest line kept: a whole block's source on one line, and its "> " */
enum { IN_HEADER, IN_BLOCK, IN_WORD };    /* whose source lines ("> ...") come next: nobody's, a block's, an old word's */
typedef struct {
  FezSynth *s;
  PatchInfo *info;
  int version;
  /* the problems so far: how many, and the first one's text */
  int bad, lineno;
  char *err;
  size_t errcap;
  /* the source being collected */
  int kind, block;
  char src[BLOCK_SRC_MAX];
  size_t srclen;
  int srclines;
  /* things to do once every line is read */
  int grains;      /* looping grains to start again (the "grains" line) */
  int fmrate;      /* FMRATE, which files before version 3 may hold */
  OldTriggers old; /* files before version 8: see convert_triggers */
} Reader;

/* Remember the first problem only: the user fixes that one, then sees the next. */
static void complain(Reader *r, const char *msg, const char *detail) {
  if (r->bad == 0 && r->err && r->errcap) snprintf(r->err, r->errcap, "line %d: %s %s", r->lineno, msg, detail);
  r->bad++;
}

/* A file lists only what differs from the defaults, so when a default has changed since the file's version, a file that used
   the old default does not mention it. Put the old defaults back before reading; a line in the file still wins. */
static void old_defaults(FezSynth *s, int version) {
  if (version < 3) {
    fez_reg_write(s, REG_DLYMIX, 9000);
    fez_reg_write(s, REG_SPRMIX, 8000);
  }
  if (version < 3) fez_reg_write(s, REG_SPRTONE, 0); /* SPRTONE came in version 3: 0 is the spring they were made with */
  if (version < 4)
    fez_reg_write(s, REG_FOLD, 12000); /* FOLD's default was 12000 until version 4, so such a file left it out */
  if (version < 5) {
    fez_reg_write(s, REG_DLYFB, 14000);
    fez_reg_write(s, REG_DLYLP, 24000);
  } /* the delay's feedback and damping defaults until version 5 */
  if (version < 7) {
    fez_reg_write(s, REG_QSCALE, 1);
    fez_reg_write(s, REG_STKSCALE, 1);
  } /* both were major, 1, until version 7 (renumbered in convert_old, step 3) */
  if (version < 10) fez_reg_write(s, REG_MDLPG, 32767); /* the mod voice had no gate until version 10: hold it open */
}

/* A line of source: add it to what is being collected. */
static void read_source(Reader *r, const char *line) {
  if (r->kind == IN_HEADER) {
    complain(r, "source line outside a block:", line);
    return;
  }
  if (r->kind == IN_WORD) return; /* an old word's source: dropped (see "word" in read_setting) */
  const char *t = line[1] == ' ' ? line + 2 : line + 1;
  size_t len = strlen(t), newline = r->srclines > 0;   /* a newline goes before every line but the first */
  if (r->srclen + newline + len + 1 > sizeof r->src) { /* + 1: the closing 0 */
    complain(r, "source too long in", "block");
    return;
  }
  if (newline) r->src[r->srclen++] = '\n';
  memcpy(r->src + r->srclen, t, len + 1);
  r->srclen += len;
  r->srclines++;
}

/* The block's source has ended: hand it to the synth. */
static void end_source(Reader *r) {
  if (r->kind == IN_BLOCK) {
    if (r->version < 7) renumber_scales(r->src);
    vm_set_block(&r->s->vm, r->block, r->src);
  }
  r->kind = IN_HEADER;
}

/* Any other line: a keyword, then its values. */
static void read_setting(Reader *r, const char *line) {
  FezSynth *s = r->s;
  /* split the line into its keyword and the rest. rest is as big as line, so the copy always fits. */
  char word[32] = "", rest[LINE_MAX_LEN] = "";
  sscanf(line, "%31s %[^\n]", word, rest);
  int a, b, c, d, e;
  char nm[32], sn[32];

  if (!strcmp(word, "name")) copy_text(r->info->name, sizeof r->info->name, rest);
  else if (!strcmp(word, "desc")) copy_text(r->info->desc, sizeof r->info->desc, rest);
  else if (!strcmp(word, "listen")) copy_text(r->info->listen, sizeof r->info->listen, rest);
  else if (!strcmp(word, "level") && sscanf(rest, "%d", &a) == 1) s->master_level = fez_clamp(a, 0, 32767);
  else if (!strcmp(word, "cutoff")) {
  } /* files before 0.4.9 carry an unused "cutoff 0" line: read and ignored */
  else if (!strcmp(word, "pulser") && sscanf(rest, "%d on %d rate %d", &a, &b, &c) == 3 && a >= 0 && a < NUM_PULSERS) {
    s->pulsers[a].on = b != 0;
    s->mem[REG_PRATE0 + a] = (int16_t)fez_reg_clamp(REG_PRATE0 + a, c);
  } else if (!strcmp(word, "grains") && sscanf(rest, "%d", &a) == 1) r->grains = a & 255;
  else if (!strcmp(word, "reg") && sscanf(rest, "%31s %d", nm, &a) == 2 && !strcmp(nm, "FMRATE"))
    r->fmrate = a; /* gone: see convert_old, step 1 */
  else if (r->version < 8 && !strcmp(word, "reg") && sscanf(rest, "BP%d %d", &b, &a) == 2 && b >= 0 && b < NUM_BLOCKS)
    r->old.bp[b] = a & 15; /* gone: see convert_triggers */
  else if (r->version < 8 && !strcmp(word, "reg") && sscanf(rest, "%31s %d", nm, &a) == 2 && !strcmp(nm, "KBPUL"))
    r->old.kbpul = a & 15;
  else if (!strcmp(word, "reg") && sscanf(rest, "%31s %d", nm, &a) == 2) {
    int addr = addr_of(nm);
    if (addr < 0) complain(r, "unknown register", nm);
    else {
      /* Through fez_write, like a block's "!": the same range checks, so a file cannot hold a value code could not
         write (BUFMS 0 would divide by zero). Read-only registers are refused. fez_write also handles TMBITS. */
      unsigned f = 0;
      fez_write(s, addr, a, 0, &f);
      if (f) complain(r, "register cannot be written:", nm);
    }
  } else if (!strcmp(word, "route") && sscanf(rest, "%31s %31s %d", sn, nm, &b) == 3) {
    /* Through fez_set_route, like the ROUTE word, so a file and code follow one rule: a repeated source and destination
       updates the first route's weight instead of adding a copy, and GATE (a switch, not a level) is refused. */
    int dst = addr_of(nm);
    unsigned f = 0;
    a = fez_source_index(sn);
    if (dst < 0 || a < 1) f = FAULT_ADDR;
    else fez_set_route(s, SRC_TABLE[a].addr, dst, fez_clamp(b, -32768, 32767), &f);
    if (f) complain(r, "bad route", rest);
  }
  /* the devices: through their own register writers, so the same limits apply as for code (a tap of -1 would shift by -1).
     Before version 8 each line ended with the pulser it fired (see convert_triggers). */
  else if (!strcmp(word, "ca") && sscanf(rest, "%d %d %d", &a, &b, &c) == 3) {
    unsigned f = 0;
    fez_ca_write(s, REG_CARULE, a & 255, &f);
    fez_ca_write(s, REG_CAROW, b, &f);
    fez_ca_write(s, REG_CATAP, c, &f);
    if (r->version < 8 && sscanf(rest, "%d %d %d %d", &a, &b, &c, &d) == 4) r->old.catrig = d;
  } else if (!strcmp(word, "lz") && sscanf(rest, "%d %d", &a, &b) == 2) {
    unsigned f = 0;
    fez_lz_write(s, REG_LZRATE, a, &f);
    fez_lz_write(s, REG_LZRHO, b, &f);
    if (r->version < 8 && sscanf(rest, "%d %d %d", &a, &b, &c) == 3) r->old.lztrig = c;
  } else if (!strcmp(word, "block") && sscanf(rest, "%d", &e) == 1 && e >= 0 && e < NUM_BLOCKS) {
    r->kind = IN_BLOCK;
    r->block = e;
    r->src[0] = '\0';
    r->srclen = 0;
    r->srclines = 0;
  } else if (!strcmp(word, "word"))
    r->kind = IN_WORD; /* words (W) were removed on 28 Nov 2026: an old file's word and its source are read and ignored */
  else complain(r, "cannot read", line);
}

/* Settings whose meaning has changed since the file's version: turn them into what sounds the same now. (Each step looks at
   the file's version, so a new file passes straight through.) */
static void convert_old(Reader *r) {
  FezSynth *s = r->s;
  /* 1) FMRATE, the mod oscillator's speed on its own log scale, is gone (version 3); MDPITCH tunes that oscillator now. An
     older file keeps the frequency it had, as a pitch (8.8 is MIDI note x 256; 69 is A at 440 Hz; below about 8 Hz the
     pitch bottoms out at 0):
     - version 1: one oscillator, set by FMRATE, so always;
     - version 2 (FEZ 0.4.1, when FM and the mod voice had separate oscillators): only if the FM is heard (FMAMT above 0)
       and the mod voice is not (MDLVL 0). If both are heard the mod voice keeps its pitch and the FM moves with it. */
  if (r->version < 2 || (r->version == 2 && s->mem[REG_FMAMT] > 0 && s->mem[REG_MDLVL] == 0)) {
    double hz = fm_hz(r->fmrate);
    fez_reg_write(s, REG_MDPITCH, (int)lround((69.0 + 12.0 * log2(hz / 440.0)) * 256.0));
  }

  /* 2) BWSRC was renumbered in version 6. Before it: 0 the mixer, 1 the voice after the gate, 2 the mod voice after MDLVL,
     3 those two together. Now: 0 the voice after the gate, 1 the raw oscillator, 2 the mod voice before MDLVL, 3 the
     mixer. (0 is the default both times, and a file leaves the default out, so a 0 read here is the old mixer.)
     - old 0, the mixer, is now 3;
     - old 1, the voice after the gate, is now 0, exactly;
     - old 2 stays 2, but the mod voice is now taken before MDLVL, at full level: BIN is turned down by MDLVL's share,
       on the curve the mod voice's VCA uses, x * sqrt(x) (pow15 in audio.c), so it records as loud as it did;
     - old 3, both voices, has no new number: it becomes 0, the voice after the gate, and the mod voice drops out. */
  if (r->version < 6) {
    static const int NEW_SRC[4] = {3, 0, 2, 0};
    int old = fez_clamp(s->mem[REG_BWSRC], 0, 3);
    fez_reg_write(s, REG_BWSRC, NEW_SRC[old]);
    if (old == 2) {
      double lvl = s->mem[REG_MDLVL] / 32767.0;
      fez_reg_write(s, REG_BIN, (int)lround(s->mem[REG_BIN] * lvl * sqrt(lvl)));
    }
  }

  /* 3) the scales were renumbered in version 7 (OLD_SCALE above). The stick's number is a colour, not a scale, when
     STKTYPE is 1, and colours kept their numbers. The old stick read a scale above 7 as 7. */
  if (r->version < 7) {
    fez_reg_write(s, REG_QSCALE, OLD_SCALE[fez_clamp(s->mem[REG_QSCALE], 0, 7)]);
    if (!s->mem[REG_STKTYPE]) fez_reg_write(s, REG_STKSCALE, OLD_SCALE[fez_clamp(s->mem[REG_STKSCALE], 0, 7)]);
  }

  /* 4) the trigger sets came in version 8 (convert_triggers above) */
  if (r->version < 8) convert_triggers(s, &r->old);

  /* 5) BWKP was a crossfade before version 9: new x (1 - keep) + old x keep. Now it is the old tape's level alone, added
     to the new sound, so the new sound (BIN and BWFB, the two parts of it) is turned down by (1 - keep) to match.
     A route to BWKP from the matrix is not converted: it now moves the old tape's level only. */
  if (r->version < 9 && s->mem[REG_BWKP] > 0) {
    double rest = 1 - s->mem[REG_BWKP] / 32767.0;
    fez_reg_write(s, REG_BIN, (int)lround(s->mem[REG_BIN] * rest));
    fez_reg_write(s, REG_BWFB, (int)lround(s->mem[REG_BWFB] * rest));
  }
}

int patchfile_read(FezSynth *s, const char *text, PatchInfo *info, char *err, size_t errcap) {
  if (err && errcap) err[0] = '\0';
  if (strncmp(text, "FEZ PATCH ", 10) != 0) return -1;
  Reader r = {0};
  r.version = atoi(text + 10);
  if (r.version > PATCH_FILE_VERSION) return -1; /* written by a newer program: do not guess */
  r.s = s;
  r.info = info;
  r.err = err;
  r.errcap = errcap;
  r.fmrate = 8000;                 /* its default */
  r.old.catrig = r.old.lztrig = 4; /* 4 was "no pulser" */

  /* 1) start from a blank patch: a file lists only what differs from it */
  fez_load_blank(s);
  old_defaults(s, r.version);
  info->name[0] = info->desc[0] = info->listen[0] = '\0';

  /* 2) one line at a time, from the one after the header */
  r.lineno = 1;
  for (const char *p = strchr(text, '\n'); p && p[1]; p = strchr(p, '\n')) {
    p++; /* past the newline, to the line's first character */
    char line[LINE_MAX_LEN];
    size_t len = strcspn(p, "\n");
    if (len >= sizeof line) len = sizeof line - 1;
    memcpy(line, p, len);
    line[len] = '\0';
    if (len && line[len - 1] == '\r') line[len - 1] = '\0'; /* tolerate files saved with Windows line endings */
    r.lineno++;
    if (line[0] == '>') read_source(&r, line);
    else {
      end_source(&r); /* any other line ends a block's source */
      if (line[0] && line[0] != '#') read_setting(&r, line);
    }
  }
  end_source(&r);

  /* 3) bring an old file's settings up to date */
  convert_old(&r);

  /* 4) state that follows from the registers */
  s->bw.state = s->mem[REG_BWMODE] == 1 ? 1 : 0;
  fez_settle(s);
  if (r.grains)
    fez_push_buf_event(s, EV_TRIG, r.grains); /* after the load's own "empty the tape", so they restart on the new tape */
  return r.bad;
}

void patchfile_info(const char *text, PatchInfo *info) {
  info->name[0] = info->desc[0] = info->listen[0] = '\0';
  static const struct {
    const char *key;
    size_t off, cap;
  } F[] = {
      {"name ",   offsetof(PatchInfo, name),   PATCH_NAME_MAX},
      {"desc ",   offsetof(PatchInfo, desc),   PATCH_TEXT_MAX},
      {"listen ", offsetof(PatchInfo, listen), PATCH_TEXT_MAX}
  };
  for (const char *p = text; *p;) {
    size_t len = strcspn(p, "\n");
    for (int i = 0; i < 3; i++) {
      size_t kl = strlen(F[i].key);
      if (len >= kl && !strncmp(p, F[i].key, kl)) {
        size_t n = len - kl < F[i].cap - 1 ? len - kl : F[i].cap - 1;
        memcpy((char *)info + F[i].off, p + kl, n);
        ((char *)info)[F[i].off + n] = '\0';
      }
    }
    if (!strncmp(p, "block ", 6) || !strncmp(p, "word ", 5)) break; /* the header ends where the code starts */
    p += len;
    if (*p) p++;
  }
}
