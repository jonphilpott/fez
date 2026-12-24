/* The editor's palette of words: see wordpick.h. Every word it puts in ends up as calls into the desktop editor
   (desk_text, desk_key, desk_editor_replace), so the palette never edits the text itself. */
#include "wordpick.h"
#include "ui.h"
#include "words.h"
#include "tables.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h> /* strcasecmp: POSIX, and glibc hides it from <string.h> under -std=c99 */

static int cur_tab(const WordPick *w) { return w->d->layouts[w->d->layout].tab[w->d->focus]; }

/* ---------------------------------------------------------------- the lists */

/* A program is built by picking words. Each list is words, except NUMS, which is a dial for a number (see "the number
   dial" below). Every word is kept apart from its neighbours, with a line break after the words that end a statement. */
typedef struct {
  const char *name;
  const char *const *items;
  int n;
} PickList;
#define LIST(a) a, (int)(sizeof a / sizeof *a)
static const char *const P_STK[] = {"DUP", "DROP", "SWAP", "OVER", "ROT", "?"};
static const char *const P_MTH[] = {"+",   "-",   "*",  "F*", "/",      "*/",    "NEG",  "ABS",   "MIN",
                                    "MAX", "MOD", "ST", "HZ", "COLOUR", "SCALE", "LERP", "EUCLID"};
static const char *const P_LOG[] = {"AND", "OR", "XOR", "NOT", "SHL", "SHR", "ROL", "ROR", "=", "<", ">", "U<"};
static const char *const P_CHC[] = {"RND", "P"};
static const char *const P_MEM[] = {"@", "!", "INC", "DEC", "BSET", "BCLR", "BFLP", "TRIG", "ROUTE", "STEP"};
static const char *const P_FLW[] = {"L", "JMP", "JZ", "JNZ", "DJNZ", "SKIP", "EXIT", "YIELD"};
/* S0..S15 are scratch registers every block shares; P0..P15 are private: each block has its own (the list was once
   called PULSERS, wrongly: P0 is a register, not pulser 0) */
static const char *const P_SCR[] = {"S0",  "S1",  "S2",  "S3",  "S4",  "S5",  "S6",  "S7",  "S8",  "S9",  "S10",
                                    "S11", "S12", "S13", "S14", "S15", "P0",  "P1",  "P2",  "P3",  "P4",  "P5",
                                    "P6",  "P7",  "P8",  "P9",  "P10", "P11", "P12", "P13", "P14", "P15", "CTR"};
static char note_text[60][5]; /* C1 to B5, built once */
static const char *note_items[60];
static const PickList LISTS[PICK_LISTS] = {
    {"STACK", LIST(P_STK)},
    {"MATHS", LIST(P_MTH)},
    {"CHANCE", LIST(P_CHC)},
    {"LOGIC", LIST(P_LOG)},
    {"MEMORY", LIST(P_MEM)},
    {"FLOW", LIST(P_FLW)},
    {"NOTES", note_items, 60},
    {"NUMS", NULL, 0},
    {"REGS", NULL, 0},
    {"SCRATCH", LIST(P_SCR)}
};
#define PICK_COLS 6

static int list_count(const WordPick *w, int list) { return list == PT_REGS ? w->ncells : LISTS[list].n; }
static const char *list_item(const WordPick *w, int list, int i) {
  if (list == PT_REGS) return w->cells[i].name;
  return LISTS[list].items[i];
}

/* ---------------------------------------------------------------- putting a word in */

/* After these words a new line starts, so a program reads like Forth source (the same list the old handheld editor used). */
static int ends_statement(const char *s) {
  static const char *const B[] = {"L", "!", "JMP", "JZ", "JNZ", "EXIT", "YIELD", "TRIG", "ROUTE"};
  for (unsigned i = 0; i < sizeof B / sizeof *B; i++)
    if (!strcmp(s, B[i])) return 1;
  return 0;
}

static void type_string(Desk *d, const char *s) {
  for (; *s; s++) desk_text(d, *s);
}

/* The editor's text is a plain string with a cursor, but the palette puts in whole words, so an insertion must keep the
   words apart wherever the cursor is. Without this, a 1 put in front of CASTEP would give 1CASTEP. */
static int blank(char c) { return c == ' ' || c == '\n' || c == '\0'; }

/* The desktop's F3 palette: the cursor is a text cursor there, so it is left after a separator, ready for typing.
     1) a space before the word unless one is there already;  2) the word;
     3) a space after it is stepped over; otherwise one is made (a line break after a word that ends a statement).
   A line break is never stepped over: that would carry the cursor onto the next line. */
static void insert_token(Desk *d, const char *s, int newline_after) {
  const char *t = d->ed.text[d->ed.blk];
  char before = d->ed.cursor > 0 ? t[d->ed.cursor - 1] : '\0';
  if (!blank(before)) desk_text(d, ' '); /* 1) */
  type_string(d, s);                     /* 2) */
  t = d->ed.text[d->ed.blk];
  if (t[d->ed.cursor] == ' ') {
    desk_key(d, KEY_RIGHT, 0);
    return;
  } /* 3) */
  desk_text(d, newline_after ? '\n' : ' ');
}

/* The handheld's and tablet's insertion, into a gap (see the chips in tab_editor.c). Its cursor stops only just after a
   word or at the start of a line, and it stays that way after an insertion: the cursor ends right after the new word, in
   the gap after its chip, ready for the next word. There is no hidden separator to step over.
     1) a space before the word, unless it starts a line or follows a blank;
     2) the word;
     3) after a word that ends a statement, the rest of the line moves to a new line (unless a space follows: then the
        word went into the middle of a line, which is left as it is); otherwise a space if a word follows directly. */
static void insert_hand(Desk *d, const char *s, int stmt) {
  const char *t = d->ed.text[d->ed.blk];
  char before = d->ed.cursor > 0 ? t[d->ed.cursor - 1] : '\0';
  if (!blank(before)) desk_text(d, ' '); /* 1) */
  type_string(d, s);                     /* 2) */
  t = d->ed.text[d->ed.blk];
  char after = t[d->ed.cursor];
  if (stmt && after != ' ') desk_key(d, KEY_ENTER, 0); /* 3) a new line (newline() in tab_editor.c) */
  else if (!blank(after)) {
    desk_text(d, ' ');
    d->ed.cursor--;
  } /*    or a space, with the cursor kept right after the word */
}

void wordpick_insert(WordPick *w, const char *s) {
  Desk *d = w->d;
  if (desk_editor_replace(d, s)) {
    w->open = 0;
    return;
  } /* a chip is selected (the handheld, the tablet): the word takes its place */
  /* The word goes in a character at a time, and the editor refuses each character once the block's text is full, so check
     first that the word and its two separators fit: otherwise half a word (CUTO) would go in. */
  if ((int)(strlen(d->ed.text[d->ed.blk]) + strlen(s)) + 2 >= BLOCK_SRC_MAX - 1) {
    desk_say(d, "BLOCK TEXT IS FULL");
    return;
  }
  if (desk_buttons(d)) insert_hand(d, s, ends_statement(s));
  else insert_token(d, s, ends_statement(s));
}

/* Delete the word before the cursor, all of it (Ctrl+Backspace in tab_editor.c: one undo step). */
static void delete_word(WordPick *w) { desk_key(w->d, KEY_BACKSPACE, MOD_CTRL); }

/* Show the list that holds word s, with it highlighted, so changing a chip starts from where it came from.
   A word in no list (a note outside the list, say) leaves the palette where it was. */
static void show_word(WordPick *w, const char *s) {
  for (int list = 0; list < PICK_LISTS; list++) {
    if (list == PT_NUMS) continue; /* the dial has no list of words */
    for (int i = 0; i < list_count(w, list); i++)
      if (!strcasecmp(list_item(w, list, i), s)) {
        w->list = list;
        w->sel = i;
        return;
      }
  }
}

/* Is a chip selected, so that a word put in takes its place? (See the chips in tab_editor.c.) */
static int replacing(const WordPick *w) {
  int start, len;
  return desk_editor_chip(w->d, &start, &len);
}

/* ---------------------------------------------------------------- the number dial (the NUMS list)

   A number is not built from digit buttons: NUMS shows it as five digits (registers and literals run 0 to 32767).
   Left/Right pick a digit, Up/Down turn it, A puts the number in. A in the editor on a selected number chip opens the palette
   here, with that number on the dial, and then A puts the new number in its place, as any word takes the place of a selected
   chip (wordpick_insert). In a gap A adds a new number. Changing a number is turning it. */

/* The number just before the cursor: where it starts, or -1 if the word is not a plain number. */
static int lit_number(Desk *d, int *value) {
  const char *t = d->ed.text[d->ed.blk];
  int c = d->ed.cursor, a = c;
  if (!blank(t[c])) return -1; /* the cursor is not just after a word */
  while (a > 0 && t[a - 1] >= '0' && t[a - 1] <= '9') a--;
  if (a == c || c - a > 5 || (a > 0 && !blank(t[a - 1]))) return -1; /* no digits, too long, or part of a word like S12 */
  *value = atoi(t + a);
  return a;
}

/* Common numbers, in three columns of four on the left of the dial: fractions of full scale (.125 .25 .5 .75, put in as
   written, so the code reads .5 rather than 16384), then 0, 1, 2, 100, then 1000 ... 32767 (half and full scale). Left past
   the dial's biggest digit goes into them: num_digit 5 is the column next to the dial, 6 the middle one, 7 the
   fractions (so Left keeps going left), and num_row the row. Up/Down there move; A puts the number in. Each preset is
   its text and its value (a fraction is that share of 32768, as the compiler reads it). */
typedef struct {
  const char *text;
  int value;
} NumPreset;
static const NumPreset PRESETS[PICK_PRESETS] = {
    {".125",  4096 },
    {".25",   8192 },
    {".5",    16384},
    {".75",   24576},
    {"0",     0    },
    {"1",     1    },
    {"2",     2    },
    {"100",   100  },
    {"1000",  1000 },
    {"4096",  4096 },
    {"16384", 16384},
    {"32767", 32767}
};
#define PRESET_ROWS 4
#define PRESET_COLS 3
#define DIAL_LAST   (4 + PRESET_COLS) /* num_digit of the leftmost column */
/* The preset under the cursor. Only meaningful in the columns (num_digit 5 to 7); on a digit it gives the first preset,
   so the index never leaves the table. */
static const NumPreset *preset_at(const WordPick *w) {
  if (w->num_digit < 5) return &PRESETS[0];
  return &PRESETS[(DIAL_LAST - w->num_digit) * PRESET_ROWS + w->num_row];
}

static void dial_move(WordPick *w, WordMove m) {
  static const int STEP[5] = {1, 10, 100, 1000, 10000};
  if (m == WM_LEFT && w->num_digit < DIAL_LAST)
    w->num_digit++; /* the digits are drawn left to right, biggest first, then the presets */
  else if (m == WM_RIGHT && w->num_digit > 0) w->num_digit--;
  else if ((m == WM_UP || m == WM_DOWN) && w->num_digit >= 5) /* in the presets: a row up or down */
    w->num_row = fez_clamp(w->num_row + (m == WM_DOWN ? 1 : -1), 0, PRESET_ROWS - 1);
  else if (m == WM_UP || m == WM_DOWN) {
    /* Each digit turns on its own, like one wheel of a combination lock: 9 up gives 0 and the digit to its left stays
       put. The ten-thousands digit only turns 0..3, and a number past 32767 stops there. */
    int step = STEP[w->num_digit], base = w->num_digit == 4 ? 4 : 10;
    int old = w->num_val / step % 10, now = (old + (m == WM_UP ? 1 : base - 1)) % base;
    w->num_val = fez_clamp(w->num_val + (now - old) * step, 0, 32767);
  }
}

/* A register's name, as CTRL and the editor write it ("" if it has none). */
static const char *reg_name(int addr) {
  for (int i = 0; i < NAME_COUNT; i++)
    if (NAME_TABLE[i].addr == addr) return NAME_TABLE[i].name;
  return "";
}

/* A on the dial: the number in place of the selected chip (see above), or as a new word in a gap. Opened from CTRL
   (w->reg), it sets that register instead and closes. */
static void dial_put(WordPick *w) {
  char buf[8];
  snprintf(buf, sizeof buf, "%d", w->num_val);
  if (w->num_digit >= 5) { /* a preset goes in as written, and its value onto the dial, to turn from there */
    w->num_val = preset_at(w)->value;
    snprintf(buf, sizeof buf, "%s", preset_at(w)->text);
  }
  if (w->reg >= 0) {
    regview_write(w->d->synth, w->reg, w->num_val);
    char m[48];
    snprintf(m, sizeof m, "%s SET TO %d", reg_name(w->reg),
             regview_read(w->d->synth, w->reg)); /* read back: the register's own limits apply */
    desk_say(w->d, m);
    w->open = 0;
    w->reg = -1;
    return;
  }
  wordpick_insert(w, buf); /* (in place of the selected chip, if one is) */
}

/* ---------------------------------------------------------------- opening and moving */

void wordpick_open(WordPick *w, int ref) {
  Desk *d = w->d;
  int v, start, len;
  w->open = 1;
  w->ref = ref;
  w->sel = 0;
  w->reg = -1;
  if (ref || !desk_editor_chip(d, &start, &len)) return; /* Reference, or a gap: the palette as it was left */
  if (lit_number(d, &v) >= 0) {
    w->list = PT_NUMS;
    w->num_val = v;
    w->num_digit = 0;
  } /* a number chip: on the dial */
  else {
    char s[64];
    snprintf(s, sizeof s, "%.*s", len < 63 ? len : 63, d->ed.text[d->ed.blk] + start);
    show_word(w, s);
  }
}

void wordpick_open_value(WordPick *w, int addr) {
  w->open = 1;
  w->ref = 0;
  w->reg = addr;
  w->list = PT_NUMS;
  w->num_val = fez_clamp(regview_read(w->d->synth, addr), 0, 32767);
  w->num_digit = 0;
  w->num_row = 0;
}

void wordpick_move(WordPick *w, WordMove m) {
  if (w->reg >= 0 && m != WM_PUT && m != WM_CLOSE && m > WM_RIGHT) return; /* setting a register: only the dial, A and B */
  if (m == WM_CLOSE) w->reg = -1;
  if (w->list == PT_NUMS && m <= WM_RIGHT) {
    dial_move(w, m);
    return;
  } /* the arrows turn the dial (WM_UP..WM_RIGHT come first) */
  if (w->list == PT_NUMS && m == WM_PUT) {
    dial_put(w);
    return;
  }
  int n = list_count(w, w->list);
  switch (m) {
  case WM_LEFT: w->sel = (w->sel + n - 1) % n; break;
  case WM_RIGHT: w->sel = (w->sel + 1) % n; break;
  case WM_UP:
  case WM_DOWN: {
    int dir = m == WM_DOWN ? 1 : -1;
    if (w->list ==
        PT_REGS) { /* the register grid has headings, so rows are not simply n / PICK_COLS: find the nearest cell in the next row up or down */
      int row = w->cells[w->sel].row, col = w->cells[w->sel].col;
      for (int r = row + dir; r >= 0 && r < w->reg_rows; r += dir) {
        int best = -1, bestd = 0;
        for (int i = 0; i < w->ncells; i++)
          if (w->cells[i].row == r) {
            int dd = abs(w->cells[i].col - col);
            if (best < 0 || dd < bestd) {
              best = i;
              bestd = dd;
            }
          }
        if (best >= 0) {
          w->sel = best;
          break;
        } /* (a heading row has no cells, so it is skipped) */
      }
    } else if (dir < 0 ? w->sel - PICK_COLS >= 0 : w->sel + PICK_COLS < n) w->sel += dir * PICK_COLS;
    break;
  }
  case WM_PREV:
  case WM_NEXT:
    w->list = (w->list + (m == WM_NEXT ? 1 : PICK_LISTS - 1)) % PICK_LISTS;
    w->sel = 0;
    break;
  case WM_PUT: wordpick_insert(w, list_item(w, w->list, w->sel)); break;
  case WM_CLOSE: w->open = 0; break;
  case WM_APPLY: desk_key(w->d, KEY_ENTER, MOD_CTRL); break; /* apply the block */
  case WM_DELETE: delete_word(w); break;
  }
}

const char *wordpick_hint(const WordPick *w) {
  if (w->reg >= 0) return w->num_digit >= 5 ? "U/D pick  A set  R dial  B close" : "L/R digit  U/D turn  A set  B close";
  if (w->list == PT_NUMS)
    return w->num_digit >= 5 ? (replacing(w) ? "U/D pick  A replace  R dial" : "U/D pick  A put in  R dial")
           : replacing(w)    ? "L/R digit  U/D turn  A replace"
                             : "L/R digit  U/D turn  A put in";
  return replacing(w) ? "A replace  B close  X apply  Y del" : "A insert  B close  X apply  Y del";
}

/* ---------------------------------------------------------------- the lists, for the tablet's deck */

const char *wordpick_list_name(int list) { return LISTS[list].name; }
int wordpick_list_count(const WordPick *w, int list) { return list_count(w, list); }
const char *wordpick_list_word(const WordPick *w, int list, int i) { return list_item(w, list, i); }
const char *wordpick_preset(int i) { return PRESETS[i].text; }
int wordpick_reg_groups(const WordPick *w) { return w->nheads; }
const char *wordpick_reg_group_name(const WordPick *w, int group) { return w->heads[group].name; }

/* The cells are in grid order, so a group is the run of them between its heading's row and the next one's. */
void wordpick_reg_group(const WordPick *w, int group, int *first, int *count) {
  int from = w->heads[group].row, to = group + 1 < w->nheads ? w->heads[group + 1].row : w->reg_rows;
  *first = 0;
  *count = 0;
  for (int i = 0; i < w->ncells; i++) {
    if (w->cells[i].row < from) *first = i + 1;
    else if (w->cells[i].row < to) (*count)++;
  }
}

/* Is this row of CTRL's list (an index into d->regs, or a heading) one of the slews' registers, SLT0..SLT3 or SLO0..SLO3? */
static int is_slew(const Desk *d, int c) { return c >= 0 && d->regs[c].addr >= REG_SLT0 && d->regs[c].addr <= REG_SLO3; }

/* CTRL's list of rows in the palette's order, into out (room for d->ncrow); returns how many. It differs in one thing: the
   slews smooth CV0..CV3, so their registers follow CV3, under one heading with the CVs, and lose their own heading. */
static int palette_rows(const Desk *d, int *out) {
  int n = 0;
  for (int i = 0; i < d->ncrow; i++) {
    int c = d->crow[i];
    if (is_slew(d, c)) continue;                                           /* put in after CV3, below */
    if (c < 0 && i + 1 < d->ncrow && is_slew(d, d->crow[i + 1])) continue; /* the slews' heading */
    out[n++] = c;
    if (c >= 0 && d->regs[c].addr == REG_CV3)
      for (int k = 0; k < d->ncrow; k++)
        if (is_slew(d, d->crow[k])) out[n++] = d->crow[k];
  }
  return n;
}

void wordpick_init(WordPick *w, Desk *d) {
  memset(w, 0, sizeof *w);
  w->help_key = -1;
  w->reg = -1; /* the dial puts numbers into the editor */
  w->d = d;
  static const char *const NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  for (int i = 0; i < 60; i++) {
    snprintf(note_text[i], sizeof note_text[i], "%s%d", NN[i % 12], 1 + i / 12);
    note_items[i] = note_text[i];
  }
  int rows[sizeof d->crow / sizeof d->crow[0]], n = palette_rows(d, rows);
  int row = 0, col = 0; /* lay the registers out under their headings */
  for (int i = 0; i < n; i++) {
    int c = rows[i];
    if (c < 0) { /* a heading: a row of its own */
      if (col > 0) {
        row++;
        col = 0;
      }
      if (w->nheads < 40) {
        w->heads[w->nheads].row = row;
        int cv = i + 1 < n && rows[i + 1] >= 0 && d->regs[rows[i + 1]].addr == REG_CV0;
        w->heads[w->nheads].name = cv ? "CV, SLEW" : ctrl_heading_name(-c - 1);
        w->nheads++;
      }
      row++;
    } else if (w->ncells < MAX_LIST) {
      int addr = d->regs[c].addr;
      if (col > 0 && (addr == REG_SLT0 || addr == REG_SLO0)) { /* a row each, so CV0, SLT0 and SLO0 line up */
        row++;
        col = 0;
      }
      snprintf(w->cells[w->ncells].name, sizeof w->cells[0].name, "%.11s", d->regs[c].name);
      w->cells[w->ncells].row = row;
      w->cells[w->ncells].col = col;
      w->ncells++;
      if (++col == PICK_COLS) {
        col = 0;
        row++;
      }
    }
  }
  w->reg_rows = row + (col > 0);
}

/* ---------------------------------------------------------------- drawing */

/* One word's help: a word of the language gives its stack picture and what it does (words.c), a register its line from
   HELP_TABLE, a note its pitch; the NUMS dial explains itself. The same tables feed the manual. */
static void word_help(const WordPick *w, int list, int i, char *out, size_t n) {
  out[0] = 0;
  if (list == PT_NUMS) { /* the dial has no items: check it before list_item */
    const NumPreset *q = preset_at(w);
    if (w->num_digit >= 5 && q->text[0] == '.')
      snprintf(
          out, n,
          "The fraction %s, %d: that share of full scale (32768). A puts it in as written%s; Right goes back to the dial.",
          q->text, q->value, replacing(w) ? ", in place of the selected number" : "");
    else if (w->num_digit >= 5)
      snprintf(out, n, "The number %d, a common one. A puts it in%s; Right goes back to the dial.", q->value,
               replacing(w) ? " in place of the selected number" : "");
    else
      snprintf(out, n,
               "The number %d. Left/Right pick a digit, Up/Down turn it (0 to 32767); A puts it in%s. Left past the first "
               "digit: common numbers and fractions. There is no minus sign: write 5 NEG.",
               w->num_val, replacing(w) ? " in place of the selected number" : "");
    return;
  }
  const char *s = list_item(w, list, i);
  if (list == PT_NOTES) { /* NOTES: C1 is MIDI note 24, and a pitch is 256 to a semitone */
    snprintf(out, n, "%s: a pitch, %d (MIDI note %d times 256). Store it in PITCH to play it, or add ST semitones to it.", s,
             (24 + i) * 256, 24 + i);
    return;
  }
  if (list == PT_SCRATCH) {
    if (!strcmp(s, "CTR"))
      snprintf(out, n,
               "CTR: the block's counter, how many times it has run, read only. 0 on the first run; after 32767 it starts "
               "again at 0, so CTR @ 4 MOD 0 = is 1 every fourth run.");
    else if (s[0] == 'S')
      snprintf(out, n,
               "%s: a scratch register. Every block sees the same S0 to S15, so blocks can leave each other numbers here.",
               s);
    else
      snprintf(out, n,
               "%s: a private register. Each block has its own P0 to P15, for a number kept between its runs (a step "
               "counter, say).",
               s);
    return;
  }
  for (int k = 0; k < WORD_COUNT; k++)
    if (!strcmp(WORD_TABLE[k].name, s)) {
      snprintf(out, n, "%s %s  %s", s, WORD_TABLE[k].stack, WORD_TABLE[k].text);
      return;
    }
  const char *h = regview_help(s); /* an exact row, or a family's ("GPOS#" covers GPOS0..GPOS7) */
  if (h[0]) snprintf(out, n, "%s: %s", s, h);
}

void wordpick_help(const WordPick *w, char *out, size_t n) { word_help(w, w->list, w->sel, out, n); }

/* A small triangle, 5 pixels wide and 3 high (times the scale s), pointing up or down, its top-left corner at (x, y). */
static void triangle(Canvas *cv, int x, int y, int up, int s, uint32_t col) {
  for (int r = 0; r < 3; r++) {
    int wide = up ? r : 2 - r; /* half-width of this pixel row: the point is 1 wide */
    gfx_fill(cv, x + (2 - wide) * s, y + r * s, (2 * wide + 1) * s, s, col);
  }
}

/* The NUMS page, from `top` down (about 33 pixels at scale 1) across the width wd from x. On the left the presets, three
   columns of four, the chosen one inverted as in a word list (only while the cursor is in them). On the right the dial:
   five big digits, each a cell with an arrow above and below it (Up and Down turn it); the chosen digit's cell is inverted.
   Leading zeros are dim: they are not written. */
static void draw_dial(WordPick *w, UiPage *p, int x, int wd, int top, int s) {
  Canvas *cv = &w->d->cv;
  int colw = 32 * s, rh = 10 * s; /* a preset column fits "32767" (5 letters of 5 pixels) and a margin */
  for (int i = 0; i < PRESET_ROWS * PRESET_COLS; i++) {
    int col = i / PRESET_ROWS, row = i % PRESET_ROWS, cx = x + 4 * s + col * colw, cy = top + row * rh;
    int sel = w->num_digit == DIAL_LAST - col && w->num_row == row;
    UiRect r = {cx - 2 * s, cy - s, colw - s, rh};
    ui_item(p, r, PRESETS[i].text, sel);
  }
  char buf[8];
  snprintf(buf, sizeof buf, "%05d", w->num_val);
  int left = x + 4 * s + PRESET_COLS * colw,
      cx = (left + x + wd) / 2; /* the dial is centred in the room right of the presets */
  int lead = 1, pitch = 14 * s, dx = cx - (5 * pitch) / 2 + 2 * s, dy = top + 10 * s;
  UiPage big = *p; /* the digits are drawn at twice the text size */
  big.s = 2 * s;
  big.cw = 2 * p->cw;
  big.ch = 2 * p->ch;
  for (int i = 0; i < 5; i++) {
    int digit = 4 - i, sel = digit == w->num_digit; /* digit: 4 is the ten-thousands, 0 the ones */
    if (buf[i] != '0' || digit == 0) lead = 0;
    char c[2] = {buf[i], 0};
    UiRect cell = {dx + i * pitch - 3 * s, dy - 3 * s, pitch - s, 21 * s};
    ui_chip(&big, cell, c, sel ? UI_SEL : lead ? UI_OFF : UI_PLAIN);
    uint32_t ac = gfx_colour(sel ? COL_FG : COL_DIM);
    triangle(cv, dx + i * pitch + 2 * s, dy - 9 * s, 1, s,
             ac); /* the digit is 8 pixels wide: the arrows sit over its middle */
    triangle(cv, dx + i * pitch + 2 * s, dy + 20 * s, 0, s, ac);
  }
}

/* s is the text scale (1 on the handheld, the desktop's own size there) and rows the number of rows of words shown.
   The handheld draws it full width over its status bar; the desktop over the bottom of the editor's tile (its status
   lines included), with a line of keys at the bottom. It is a pop-up box (ui_popup_groups with nothing in it) holding the
   words as cells, the chosen one inverted. */
void wordpick_draw(WordPick *w, int s, int rows) {
  Desk *d = w->d;
  Canvas *cv = &d->cv;
  int desk = !d->handheld, n = list_count(w, w->list), cw = 41 * s,
      rh = 10 * s; /* cw: a column, 8 letters wide (cut to fit, below) */
  int help = desk     ? 3
             : w->ref ? 5
                      : 0; /* lines for the highlighted word's help: the desktop, and the handheld's Reference */
  int h = rows * rh + 24 * s + (help ? (help + 1) * rh : 0); /* (+1: the line of keys under the help) */
  int x = 4, wd = cv->w - 8, y = cv->h - desk_status_height(d) - h;
  if (desk) {
    x = d->rect[d->focus].x;
    wd = d->rect[d->focus].w;
    y = d->rect[d->focus].y + d->rect[d->focus].h - h;
  }
  /* at the bottom, or at the top of the tile if that would cover the line being edited (both UIs) */
  if (d->ed.cur_y >= 0 && d->ed.cur_y + rh > y) y = d->rect[d->focus].y;
  if (cw > (wd - 8 * s) / PICK_COLS)
    cw = (wd - 8 * s) /
         PICK_COLS; /* the columns fit inside the frame, so the last one's highlight keeps the same margin as the first */
  UiPage p;
  ui_begin(&p, d, x, y, wd, h);
  UiRect box = {x, y, wd - 2 * s, h - 2 * s};
  ui_popup_groups(&p, box, NULL, NULL, 0, -1);
  char t[64];
  if (w->reg >= 0) snprintf(t, sizeof t, "SET %s (raw value)", reg_name(w->reg));
  else if (!desk) snprintf(t, sizeof t, "%s  (L2/R2 tab)", LISTS[w->list].name);
  else snprintf(t, sizeof t, "%s %d/%d", LISTS[w->list].name, w->list + 1, PICK_LISTS);
  ui_glyphs(&p, x + 4 * s, y + 3 * s, rh, t, UI_T_PLAIN);
  if (desk) { /* the letters typed so far, on the right of the title */
    char f[32];
    snprintf(f, sizeof f, "find: %s_", w->find);
    ui_glyphs(&p, x + wd - 6 * s - (int)strlen(f) * GFX_CELL_W * s, y + 3 * s, rh, f, w->find[0] ? UI_T_PLAIN : UI_T_DIM);
  }
  if (help) { /* the keys along the bottom */
    ui_glyphs(&p, x + 4 * s, y + h - rh - 2 * s, rh,
              desk ? "type: find  Tab: list  Enter: put in  Esc: close" : "A put in  L2/R2 list  B close", UI_T_DIM);
    /* the highlighted word's help, wrapped onto its lines over the key line; a longer one scrolls (ui_lines, as on the
       PATCHES tab), from the top each time another word is highlighted */
    char text[512];
    word_help(w, w->list, w->sel, text, sizeof text);
    int key = w->list * 1000 + w->sel, hy = y + h - (help + 1) * rh - 2 * s;
    if (key != w->help_key) {
      w->help_key = key;
      w->help_since = d->now_ms;
    }
    UiRect hr = {x + 4 * s, hy, wd - 12 * s, help * rh};
    static char lines[24][64];
    int dim[24];
    int nl = wrap_text(text, hr.w / p.cw, lines, 24);
    for (int i = 0; i < nl; i++) dim[i] = i != 0;
    ui_lines(&p, hr, lines, dim, nl, w->help_since);
  }
  if (w->list == PT_NUMS) {
    draw_dial(w, &p, x, wd, y + 16 * s, s);
    return;
  }
  if (w->list == PT_REGS) { /* grouped under headings: each cell and heading has its own grid row */
    int sel_row = w->cells[w->sel].row, top = sel_row - rows / 2;
    if (top > w->reg_rows - rows) top = w->reg_rows - rows;
    if (top < 0) top = 0;
    for (int i = 0; i < w->nheads; i++) {
      int r = w->heads[i].row - top;
      if (r < 0 || r >= rows) continue;
      UiPage hp = p; /* a heading with its dotted rule, in a row of its own */
      hp.x = x + 4 * s;
      hp.w = wd - 12 * s;
      hp.y = y + 16 * s + r * rh - s;
      hp.pitch = rh;
      ui_group(&hp, w->heads[i].name, NULL);
    }
    for (int i = 0; i < w->ncells; i++) {
      int r = w->cells[i].row - top;
      if (r < 0 || r >= rows) continue;
      int cx = x + 4 * s + w->cells[i].col * cw, cy = y + 16 * s + r * rh;
      UiRect c = {cx - 2 * s, cy - s, cw - s, rh};
      ui_item(&p, c, w->cells[i].name, i == w->sel);
    }
    return;
  }
  int top = (w->sel / PICK_COLS - rows / 2) < 0 ? 0 : w->sel / PICK_COLS - rows / 2;
  int total_rows = (n + PICK_COLS - 1) / PICK_COLS;
  if (top > total_rows - rows) top = total_rows > rows ? total_rows - rows : 0;
  for (int i = top * PICK_COLS; i < n && i < (top + rows) * PICK_COLS; i++) {
    int cx = x + 4 * s + (i % PICK_COLS) * cw, cy = y + 16 * s + (i / PICK_COLS - top) * rh;
    UiRect c = {cx - 2 * s, cy - s, cw - s, rh};
    ui_item(&p, c, list_item(w, w->list, i), i == w->sel);
  }
}

/* ---------------------------------------------------------------- the desktop's keys */

/* Find the first word that starts with the letters typed so far: in the open list first, then in the others in order,
   so typing CU finds CUTOFF in REGS and COL finds COLOUR in MATHS. Upper and lower case are the same. Returns 0 if none. */
static int starts_with(const char *s, const char *f) {
  for (; *f; f++, s++)
    if (toupper((unsigned char)*s) != toupper((unsigned char)*f)) return 0;
  return 1;
}
static int find_word(WordPick *w) {
  for (int k = 0; k < PICK_LISTS; k++) {
    int list = (w->list + k) % PICK_LISTS;
    for (int i = 0; i < list_count(w, list); i++)
      if (starts_with(list_item(w, list, i), w->find)) {
        w->list = list;
        w->sel = i;
        return 1;
      }
  }
  return 0;
}

int wordpick_desk_key(WordPick *w, int key, int mods) {
  Desk *d = w->d;
  if (d->help || d->setup_open || cur_tab(w) != TAB_EDITOR) {
    w->open = 0;
    return 0;
  } /* the palette belongs to the editor */
  if (key == KEY_F3) {
    w->open = !w->open;
    w->find[0] = 0;
    return 1;
  } /* F3 opens and closes it */
  if (!w->open) return 0;
  if (mods & (MOD_CTRL | MOD_ALT)) return 0;          /* Ctrl+Enter applies, Ctrl+Z undoes ... as usual */
  if (key == KEY_ESC && (mods & MOD_SHIFT)) return 0; /* Shift+Esc still mutes */
  if (key == KEY_F1 || key == KEY_F2 || (key >= KEY_F5 && key <= KEY_F9)) return 0;
  size_t nf = strlen(w->find);
  switch (key) {
  case KEY_ESC: w->open = 0; break;
  case KEY_UP: wordpick_move(w, WM_UP); break;
  case KEY_DOWN: wordpick_move(w, WM_DOWN); break;
  case KEY_LEFT: wordpick_move(w, WM_LEFT); break;
  case KEY_RIGHT: wordpick_move(w, WM_RIGHT); break;
  case KEY_TAB: wordpick_move(w, (mods & MOD_SHIFT) ? WM_PREV : WM_NEXT); break; /* the next list (Shift: the one before) */
  case KEY_ENTER: wordpick_move(w, WM_PUT); break;                               /* put the word in at the cursor */
  case KEY_BACKSPACE: /* takes back a typed letter; with none, deletes the word before the cursor */
    if (nf > 0) {
      w->find[nf - 1] = 0;
      if (nf > 1) find_word(w);
    } else delete_word(w);
    return 1;
  default: return 1; /* any other key does nothing while it is open */
  }
  w->find[0] = 0; /* moving or putting a word in starts a new search */
  return 1;
}

int wordpick_desk_text(WordPick *w, int c) {
  if (!w->open || cur_tab(w) != TAB_EDITOR) return 0;
  if (c == '[' || c == ']') {
    wordpick_move(w, c == ']' ? WM_NEXT : WM_PREV);
    w->find[0] = 0;
    return 1;
  } /* as on the handheld's L2 / R2 */
  if (c == ' ') return 1;
  size_t nf = strlen(w->find);
  if (nf + 1 < sizeof w->find) {
    w->find[nf] = (char)toupper(c);
    w->find[nf + 1] = 0;
    if (!find_word(w)) w->find[nf] = 0; /* no word starts so: the letter is not taken */
  }
  return 1;
}

void wordpick_desk_draw(WordPick *w) {
  if (!w->open || cur_tab(w) != TAB_EDITOR || w->d->help || w->d->setup_open) return;
  gfx_unclip(&w->d->cv);
  wordpick_draw(w, w->d->scale, 6);
}
