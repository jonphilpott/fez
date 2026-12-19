/* The editor's palette of words: a block is built by picking words from lists (STACK, MATHS ... REGS, SCRATCH) and
   numbers from a dial, not by typing them. Every UI has it:
     the handheld   A in the editor opens it; its buttons move through it (pad.c turns each into a WordMove)
     the desktop    F3 in the editor opens it over the tile; typed letters find a word (wordpick_desk_key, _text)
     the tablet     the deck's word buttons read the lists below and put words in with wordpick_insert (touch.c)
   It knows nothing of buttons or keys: each UI says what it wants with a WordMove.
   Call every function with the audio callback locked out, like the desk's own. */
#ifndef FEZ_WORDPICK_H
#define FEZ_WORDPICK_H

#include "desk.h"

#define PICK_LISTS 10                  /* lists in the palette */
enum { PT_STACK, PT_MATHS, PT_CHANCE, PT_LOGIC, PT_MEMORY, PT_FLOW, PT_NOTES, PT_NUMS, PT_REGS, PT_SCRATCH };   /* in that order */
#define PICK_PRESETS 12                /* the common numbers beside the number dial: three columns of four */

/* What a UI asks the open palette to do. UP to RIGHT come first, in that order: on the dial they turn it. */
typedef enum {
  WM_UP, WM_DOWN, WM_LEFT, WM_RIGHT,   /* move the highlight (on the dial: pick a digit, turn it) */
  WM_PREV, WM_NEXT,                    /* the list before or after */
  WM_PUT,                              /* put the highlighted word (or the dial's number) in at the cursor */
  WM_CLOSE,                            /* close the palette */
  WM_APPLY,                            /* apply the block (as Ctrl+Enter) */
  WM_DELETE                            /* delete the word before the cursor (as Ctrl+Backspace) */
} WordMove;

typedef struct WordPick {
  Desk *d;
  int open, ref;                       /* the palette is open; ref: opened as Reference (the handheld: taller, with each word's help) */
  int list, sel;                       /* the list showing, and the highlighted item in it */
  char find[12];                       /* the desktop: the letters typed so far to find a word (empty: none) */
  int help_key; double help_since;     /* which word's help is shown (list * 1000 + item), and since when: a long one scrolls from the top */
  int num_val, num_digit, num_row;     /* the number dial (NUMS): its number, the digit being turned (0 the ones .. 4 the ten-thousands;
                                          5 to 7 the three columns of common numbers and fractions to its left), and the row in those columns */
  int reg;                             /* -1: the dial puts its number into the editor. Otherwise a register: opened from CTRL
                                          (wordpick_open_value), A sets that register to the number and closes */
  /* The REGS list holds registers under the same group headings as the CTRL screen, laid out on a grid PICK_COLS wide:
     each register has a row and a column, and each heading takes a row of its own. Built once from CTRL's own list. */
  struct { char name[12]; int row, col; } cells[MAX_LIST];
  int ncells;
  struct { int row; const char *name; } heads[40];
  int nheads, reg_rows;                /* headings, and the number of grid rows in all */
} WordPick;

void wordpick_init(WordPick *w, Desk *d);      /* closed, with the lists built; after desk_init */
/* Open it. ref: as Reference, with each word's help. On a selected chip it opens where that word came from: the dial,
   holding the number, for a number; otherwise the word's own list, with the word highlighted. */
void wordpick_open(WordPick *w, int ref);
/* Open just the dial, holding register addr's raw value (0..32767): A sets the register to the dial's number. The handheld's
   and tablet's way to type a value on CTRL, which has no keyboard there. */
void wordpick_open_value(WordPick *w, int addr);
void wordpick_move(WordPick *w, WordMove m);
void wordpick_insert(WordPick *w, const char *word);   /* put a word in at the cursor, or in place of the selected chip */
const char *wordpick_hint(const WordPick *w);  /* the handheld's status bar hint while it is open */
void wordpick_help(const WordPick *w, char *out, size_t n);   /* the highlighted word's help (the handheld's status line shows it) */
void wordpick_draw(WordPick *w, int scale, int rows);   /* scale: text size; rows: rows of words shown */

/* The lists, for the tablet deck's own word buttons. */
const char *wordpick_list_name(int list);      /* PT_STACK .. PT_SCRATCH */
int wordpick_list_count(const WordPick *w, int list);   /* NUMS has none: see wordpick_preset */
const char *wordpick_list_word(const WordPick *w, int list, int i);
const char *wordpick_preset(int i);            /* the i-th common number, column by column */
int wordpick_reg_groups(const WordPick *w);    /* the REGS list is in groups, under CTRL's headings: how many */
const char *wordpick_reg_group_name(const WordPick *w, int group);
void wordpick_reg_group(const WordPick *w, int group, int *first, int *count);   /* a group's words: which of the PT_REGS list */

/* The desktop (and a tablet's keyboard): F3 in the editor opens and closes it. These take a key or a typed letter first
   and return 1 if the palette used it (0: give it to desk_key or desk_text as usual). */
int wordpick_desk_key(WordPick *w, int key, int mods);
int wordpick_desk_text(WordPick *w, int c);
void wordpick_desk_draw(WordPick *w);          /* after desk_draw: over the editor's tile, when open */

#endif
