/* The handheld's controls: see pad.h. Everything the buttons can do ends up as a call into the desktop UI
   (desk_key, desk_text), so a fix to a desktop tab is a fix to the handheld too. */
#include "pad.h"
#include "words.h"
#include "tables.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>          /* strcasecmp: POSIX, and glibc hides it from <string.h> under -std=c99 */

static int cur_tab(const Pad *p) { return p->d->layouts[p->d->layout].tab[p->d->focus]; }
/* The analogue sticks: the same as a gamepad's on the desktop (desk_gamepad_axis in tab_devices.c). */
void pad_stick(Pad *p, int axis, int raw) { desk_gamepad_axis(p->d, axis, raw); }

static int held(const Pad *p, Button b) { return (p->held >> b) & 1; }

/* ---------------------------------------------------------------- the editor's palette of words */

/* A program is built by picking words. Each tab is a list, except NUMS, which is a dial for a number (see "the number
   dial" below). Every word is kept apart from its neighbours, with a line break after the words that end a statement. */
typedef struct { const char *name; const char *const *items; int n; } PalTab;
#define LIST(a) a, (int)(sizeof a / sizeof *a)
static const char *const P_STK[] = { "DUP", "DROP", "SWAP", "OVER", "ROT", "?" };
static const char *const P_MTH[] = { "+", "-", "*", "F*", "/", "*/", "NEG", "ABS", "MIN", "MAX", "MOD", "ST", "HZ", "COLOUR", "SCALE" };
static const char *const P_LOG[] = { "AND", "OR", "XOR", "NOT", "SHL", "SHR", "ROL", "ROR", "=", "<", ">", "U<" };
static const char *const P_CHC[] = { "RND", "P" };
static const char *const P_MEM[] = { "@", "!", "INC", "DEC", "BSET", "BCLR", "BFLP", "TRIG", "ROUTE" };
static const char *const P_FLW[] = { "L", "JMP", "JZ", "JNZ", "SKIP", "EXIT", "YIELD" };
/* S0..S15 are scratch registers every block shares; P0..P15 are private: each block has its own (the list was once
   called PULSERS, wrongly: P0 is a register, not pulser 0) */
static const char *const P_SCR[] = { "S0", "S1", "S2", "S3", "S4", "S5", "S6", "S7", "S8", "S9", "S10", "S11", "S12", "S13", "S14", "S15",
  "P0", "P1", "P2", "P3", "P4", "P5", "P6", "P7", "P8", "P9", "P10", "P11", "P12", "P13", "P14", "P15", "CTR" };
static char note_text[60][5];                  /* C1 to B5, built once */
static const char *note_items[60];
static const PalTab PAL[PAD_PAL_TABS] = {
  { "STACK", LIST(P_STK) }, { "MATHS", LIST(P_MTH) }, { "CHANCE", LIST(P_CHC) }, { "LOGIC", LIST(P_LOG) }, { "MEMORY", LIST(P_MEM) }, { "FLOW", LIST(P_FLW) },
  { "NOTES", note_items, 60 }, { "NUMS", NULL, 0 }, { "REGS", NULL, 0 }, { "SCRATCH", LIST(P_SCR) } };
#define PAL_COLS 6

static int pal_count(const Pad *p, int tab) { return tab == PT_REGS ? p->ncells : PAL[tab].n; }
static const char *pal_item(const Pad *p, int tab, int i) {
  if (tab == PT_REGS) return p->cells[i].name;
  return PAL[tab].items[i];
}

/* After these words a new line starts, so a program reads like Forth source (the same list the old handheld editor used). */
static int ends_statement(const char *w) {
  static const char *const B[] = { "L", "!", "JMP", "JZ", "JNZ", "EXIT", "YIELD", "TRIG", "ROUTE" };
  for (unsigned i = 0; i < sizeof B / sizeof *B; i++) if (!strcmp(w, B[i])) return 1;
  return 0;
}

static void type_string(Desk *d, const char *s) { for (; *s; s++) desk_text(d, *s); }

/* The editor's text is a plain string with a cursor, but the palette puts in whole words, so an insertion must keep the
   words apart wherever the cursor is. Without this, a 1 put in front of CASTEP would give 1CASTEP. */
static int blank(char c) { return c == ' ' || c == '\n' || c == '\0'; }

/* The desktop's F3 palette: the cursor is a text cursor there, so it is left after a separator, ready for typing.
     1) a space before the word unless one is there already;  2) the word;
     3) a space after it is stepped over; otherwise one is made (a line break after a word that ends a statement).
   A line break is never stepped over: that would carry the cursor onto the next line. */
static void insert_token(Pad *p, const char *w, int newline_after) {
  Desk *d = p->d;
  const char *t = d->ed.text[d->ed.blk];
  char before = d->ed.cursor > 0 ? t[d->ed.cursor - 1] : '\0';
  if (!blank(before)) desk_text(d, ' ');                                /* 1) */
  type_string(d, w);                                                   /* 2) */
  t = d->ed.text[d->ed.blk];
  if (t[d->ed.cursor] == ' ') { desk_key(d, KEY_RIGHT, 0); return; }    /* 3) */
  desk_text(d, newline_after ? '\n' : ' ');
}

/* The handheld's insertion, into a gap (see the chips in tab_editor.c). Its cursor stops only just after a word or at the
   start of a line, and it stays that way after an insertion: the cursor ends right after the new word, in the gap after
   its chip, ready for the next word. There is no hidden separator to step over.
     1) a space before the word, unless it starts a line or follows a blank;
     2) the word;
     3) after a word that ends a statement, the rest of the line moves to a new line (unless a space follows: then the
        word went into the middle of a line, which is left as it is); otherwise a space if a word follows directly. */
static void insert_hand(Pad *p, const char *w, int stmt) {
  Desk *d = p->d;
  const char *t = d->ed.text[d->ed.blk];
  char before = d->ed.cursor > 0 ? t[d->ed.cursor - 1] : '\0';
  if (!blank(before)) desk_text(d, ' ');                                /* 1) */
  type_string(d, w);                                                   /* 2) */
  t = d->ed.text[d->ed.blk];
  char after = t[d->ed.cursor];
  if (stmt && after != ' ') desk_key(d, KEY_ENTER, 0);                  /* 3) a new line (newline() in tab_editor.c) */
  else if (!blank(after)) { desk_text(d, ' '); d->ed.cursor--; }        /*    or a space, with the cursor kept right after the word */
}

static void insert_word(Pad *p, const char *w) {
  if (desk_editor_replace(p->d, w)) { p->pal = 0; return; }             /* a chip is selected (the handheld, the tablet): the word takes its place */
  /* The word goes in a character at a time, and the editor refuses each character once the block's text is full, so check
     first that the word and its two separators fit: otherwise half a word (CUTO) would go in. */
  if ((int)(strlen(p->d->ed.text[p->d->ed.blk]) + strlen(w)) + 2 >= BLOCK_SRC_MAX - 1) { desk_say(p->d, "BLOCK TEXT IS FULL"); return; }
  if (desk_buttons(p->d)) insert_hand(p, w, ends_statement(w));
  else insert_token(p, w, ends_statement(w));
}

/* Delete the word before the cursor, all of it (Ctrl+Backspace in tab_editor.c: one undo step). */
static void delete_word(Pad *p) { desk_key(p->d, KEY_BACKSPACE, MOD_CTRL); }

/* Open the palette on the list that holds word w, with it highlighted, so changing a chip starts from where it came from.
   A word in no list (a note outside the list, say) leaves the palette where it was. */
static void show_word(Pad *p, const char *w) {
  for (int tab = 0; tab < PAD_PAL_TABS; tab++) {
    if (tab == PT_NUMS) continue;                                       /* the dial has no list of words */
    for (int i = 0; i < pal_count(p, tab); i++)
      if (!strcasecmp(pal_item(p, tab, i), w)) { p->ptab = tab; p->psel = i; return; }
  }
}

/* Is a chip selected, so that a word put in takes its place? (See the chips in tab_editor.c.) */
static int replacing(const Pad *p) { int start, len; return desk_editor_chip(p->d, &start, &len); }

/* ---------------------------------------------------------------- menu */

enum { MENU_CLOSED = -1, MENU_MAIN = 0, MENU_GOTO = 1, MENU_ACTIONS = 2 };

/* What a tab can do that a plain button does not reach: each is a key the desktop tab already understands. */
/* text: send the key as typed text, not a key press. check: a checkbox for "this block runs on pulser (key - '1')": it shows
   its state, and the menu stays open after A. deck: the short label of its button on the tablet's deck, or NULL when the
   deck needs none (a face or page button already does it; the editor's deck has its own buttons). page: on DEVICES, the
   one page it belongs to, as ON(DEV_x); 0 is every page. */
typedef struct { const char *label; int key, mods, text, check; const char *deck; int page; } Action;
#define ON(dev_page) ((dev_page) + 1)
static const Action A_EDITOR[]  = { { "Apply and run", 'r', MOD_CTRL, 0, 0, NULL, 0 }, { "Undo", 'z', MOD_CTRL, 0, 0, NULL, 0 }, { "Redo", 'y', MOD_CTRL, 0, 0, NULL, 0 },
  { "Copy", 'c', MOD_CTRL, 0, 0, NULL, 0 }, { "Cut", 'x', MOD_CTRL, 0, 0, NULL, 0 }, { "Paste", 'v', MOD_CTRL, 0, 0, NULL, 0 }, { "New line", KEY_ENTER, 0, 0, 0, NULL, 0 }, { "Clear block", 0, 0, 0, 0, NULL, 0 }, { "Reference", KEY_F3, 0, 0, 0, NULL, 0 },
  { "Runs on P0", '1', MOD_CTRL, 0, 1, NULL, 0 }, { "Runs on P1", '2', MOD_CTRL, 0, 1, NULL, 0 }, { "Runs on P2", '3', MOD_CTRL, 0, 1, NULL, 0 }, { "Runs on P3", '4', MOD_CTRL, 0, 1, NULL, 0 } };
static const Action A_PATCHES[] = { { "Save patch", 's', MOD_CTRL, 0, 0, NULL, 0 }, { "Delete patch", 'd', MOD_CTRL, 0, 0, NULL, 0 }, { "New blank patch", 'n', MOD_CTRL, 0, 0, "NEW BLANK", 0 }, { "My patches / examples", '[', 0, 1, 0, "MY PATCHES / EXAMPLES", 0 } };
static const Action A_CTRL[]    = { { "Units / raw", KEY_TAB, 0, 0, 0, NULL, 0 } };
static const Action A_DEVICES[] = { { "Next page", ']', 0, 1, 0, NULL, 0 }, { "Previous page", '[', 0, 1, 0, NULL, 0 },
  { "Lorenz: reset", 'r', 0, 1, 0, NULL, ON(DEV_LORENZ) },
  { "Cellular: new row", 'n', 0, 1, 0, "NEW ROW", ON(DEV_CELLULAR) }, { "Cellular: single cell", 'c', 0, 1, 0, "SINGLE CELL", ON(DEV_CELLULAR) },
  { "Turing: new bits", 'n', 0, 1, 0, "NEW BITS", ON(DEV_TURING) } };
static const Action A_DELAY[]   = { { "Freeze / unfreeze", ' ', 0, 1, 0, NULL, 0 } };
static const Action A_BUFFER[]  = { { "Trigger voice", ' ', 0, 1, 0, NULL, 0 }, { "Stop voice", 's', 0, 1, 0, "STOP VOICE", 0 }, { "Record one-shot", 'r', 0, 1, 0, "ONE-SHOT", 0 }, { "Freeze / run head", 'f', 0, 1, 0, "FREEZE HEAD", 0 }, { "Clear tape", 'c', 0, 1, 0, "CLEAR TAPE", 0 } };
static const Action A_PULSERS[] = { { "Fire pulser", 'f', 0, 1, 0, "FIRE", 0 }, { "Rate up", '+', 0, 1, 0, "RATE +", 0 }, { "Rate down", '-', 0, 1, 0, "RATE -", 0 } };
static const Action A_SEQ[]     = { { "Clock one step", KEY_ENTER, 0, 0, 0, NULL, 0 }, { "Length up", '+', 0, 1, 0, "LENGTH +", 0 }, { "Length down", '-', 0, 1, 0, "LENGTH -", 0 }, { "Pitch drive", 'p', 0, 1, 0, "PITCH DRV", 0 }, { "Trigger drive", 't', 0, 1, 0, "TRIG DRV", 0 }, { "Restart", 'r', 0, 1, 0, "RESTART", 0 } };
static const Action A_MATRIX[]  = { { "Delete route", KEY_BACKSPACE, 0, 0, 0, NULL, 0 } };
static const Action A_STICKS[]  = { { "Play / swell", ' ', 0, 1, 0, "PLAY / SWELL", 0 } };
#define ACT(a) a, (int)(sizeof a / sizeof *a)
static const struct { const Action *a; int n; } ACTIONS[TAB_COUNT] = {
  [TAB_EDITOR] = { ACT(A_EDITOR) }, [TAB_PATCHES] = { ACT(A_PATCHES) }, [TAB_CTRL] = { ACT(A_CTRL) }, [TAB_DEVICES] = { ACT(A_DEVICES) }, [TAB_DELAY] = { ACT(A_DELAY) },
  [TAB_BUFFER] = { ACT(A_BUFFER) }, [TAB_PULSERS] = { ACT(A_PULSERS) }, [TAB_SEQ] = { ACT(A_SEQ) }, [TAB_MATRIX] = { ACT(A_MATRIX) },
  [TAB_KEYS] = { NULL, 0 }, [TAB_STICKS] = { ACT(A_STICKS) }, [TAB_SCOPE] = { NULL, 0 } };

/* The current screen's actions: on DEVICES, only those of the page showing. Returns how many. */
#define MAX_ACTIONS 16
static int actions_here(const Pad *p, const Action *out[MAX_ACTIONS]) {
  int tab = cur_tab(p), n = 0;
  for (int i = 0; i < ACTIONS[tab].n && n < MAX_ACTIONS; i++) {
    const Action *a = &ACTIONS[tab].a[i];
    if (!a->page || a->page == ON(p->d->dev.sub)) out[n++] = a;
  }
  return n;
}

static int desk_page(const Pad *p);

static const char *const TAB_NAMES[TAB_COUNT] = { "Editor", "Patches", "Control", "Devices", "Delay", "Buffer", "Pulsers", "Sequencer", "Matrix", "Keys", "Sticks", "Scope" };

/* Go to screen lists the screens this machine has (no KEYS on the handheld): row r of the list is tab goto_tab(r). */
static int goto_count(const Pad *p) { int n = 0; for (int t = 0; t < TAB_COUNT; t++) n += desk_tab_shown(p->d, t); return n; }
static int goto_tab(const Pad *p, int row) { for (int t = 0; t < TAB_COUNT; t++) if (desk_tab_shown(p->d, t) && row-- == 0) return t; return TAB_EDITOR; }
static int goto_row(const Pad *p, int tab) { int r = 0; for (int t = 0; t < tab; t++) r += desk_tab_shown(p->d, t); return r; }

/* The MENU tab's rows. (The other tab, ACTIONS, lists what the current screen can do; see ACTIONS above.) */
enum { MM_GOTO, MM_NEW, MM_RECORD, MM_PULSERS, MM_SWAP, MM_SCREEN, MM_SWITCH, MM_SPEED, MM_HELP, MM_QUIT, MM_CLOSE, MM_COUNT };
static const char *main_label(const Pad *p, int row) {
  switch (row) {
    case MM_GOTO: return "Go to screen";
    case MM_NEW: return "New blank patch";
    case MM_RECORD: return p->d->recording ? "Stop recording" : "Record to WAV";
    case MM_PULSERS: return desk_pulsers_running(p->d) ? "Pulsers: switch off" : "Pulsers: switch on";
    case MM_SWAP: return p->d->setup.pad_swap ? "[x] Swap A/B and X/Y" : "[ ] Swap A/B and X/Y";
    case MM_SCREEN: { static char b[32]; snprintf(b, sizeof b, "Screen: %s", GFX_MONO_NAMES[p->d->setup.mono]); return b; }
    case MM_SWITCH: return p->d->setup.switch_p3 ? "[x] Switch fires P3" : "[ ] Switch fires P3";
    case MM_SPEED: { static char b[40]; if (p->d->bench_score > 0) snprintf(b, sizeof b, "Speed test: %.1fx", p->d->bench_score); else snprintf(b, sizeof b, "Speed test"); return b; }   /* short: the menu is 150 pixels wide */
    case MM_HELP: return "Button help";
    case MM_QUIT: return "Quit";
    default: return "Close";
  }
}

/* Some MENU tab rows are not on every machine. "Switch fires P3" is there only where the launch script found the slide
   switch (KNULLI). "Swap A/B and X/Y" is not on the tablet: it is for a handheld's own buttons, and a tablet has none. */
static int main_shown(const Pad *p, int mm) {
  if (mm == MM_SWITCH) return p->d->has_switch;
  if (mm == MM_SWAP) return !p->d->tablet;
  return 1;
}

/* A row that is left out takes no space, so these two turn a row on screen into its MM_ number (MM_COUNT past the last
   row) and an MM_ number into its row on screen. */
static int main_row(const Pad *p, int row) {
  for (int mm = 0; mm < MM_COUNT; mm++) if (main_shown(p, mm) && row-- == 0) return mm;
  return MM_COUNT;
}
static int main_row_of(const Pad *p, int mm) { int row = 0; for (int m = 0; m < mm; m++) row += main_shown(p, m); return row; }

/* The rows in the open menu level, as a count. */
static int menu_rows(const Pad *p) {
  if (p->menu == MENU_GOTO) return goto_count(p);
  const Action *here[MAX_ACTIONS];
  int n = actions_here(p, here);
  if (p->menu == MENU_ACTIONS) return n ? n : 1;                /* one row saying there is nothing, so the list is never empty */
  return main_row_of(p, MM_COUNT);
}
/* Menu rows are drawn in capitals, like the rest of FEZ's screens (they are written in ordinary case above). */
const char *pad_caps(const char *s) {
  static char b[48];
  int i = 0;
  for (; s[i] && i < (int)sizeof b - 1; i++) b[i] = (char)toupper((unsigned char)s[i]);
  b[i] = '\0';
  return b;
}

/* An action's menu text: a checkbox shows its state. */
static const char *action_label(const Pad *p, const Action *a) {
  if (!a->check) return a->label;
  static char box[40];                                                    /* "[x] Runs on P0": the block's pulser mask bit, read live */
  int on = (p->d->synth->mem[REG_BP0 + p->d->ed.blk] >> (a->key - '1')) & 1;
  snprintf(box, sizeof box, "[%c] %s", on ? 'x' : ' ', a->label);
  return box;
}

static const char *menu_label(const Pad *p, int row) {
  if (p->menu == MENU_GOTO) return TAB_NAMES[goto_tab(p, row)];
  if (p->menu == MENU_ACTIONS) {
    const Action *here[MAX_ACTIONS];
    if (!actions_here(p, here)) return "(none on this screen)";
    return action_label(p, here[row]);
  }
  return main_label(p, main_row(p, row));
}

static void run_action(Pad *p, const Action *a) {
  Desk *d = p->d;
  if (!a->key) {                                                          /* Clear block */
    /* Select the whole block and delete it as the editor would, so Undo brings it back, then apply. (It used to set the block
       and reload the editor, which emptied the undo history and threw away unapplied edits in every other block.) */
    d->ed.anchor = 0; d->ed.cursor = (int)strlen(d->ed.text[d->ed.blk]);
    desk_key(d, KEY_BACKSPACE, 0);
    desk_key(d, KEY_ENTER, MOD_CTRL);
    desk_say(d, "BLOCK CLEARED (UNDO BRINGS IT BACK)");
    return;
  }
  if (a->key == KEY_F3) { p->pal = 1; p->ref = 1; p->psel = 0; return; }   /* Reference: the palette with each word's help, as F3 gives on the desktop */
  if (a->text) desk_text(d, a->key); else desk_key(d, a->key, a->mods);
}

static void menu_key(Pad *p, Button b) {
  Desk *d = p->d;
  int n = menu_rows(p);
  if (b == BTN_UP) p->msel = (p->msel + n - 1) % n;
  else if (b == BTN_DOWN) p->msel = (p->msel + 1) % n;
  else if ((b == BTN_LEFT || b == BTN_RIGHT || b == BTN_L1 || b == BTN_R1) && p->menu != MENU_GOTO) {     /* the two tabs: ACTIONS and MENU */
    p->menu = p->menu == MENU_MAIN ? MENU_ACTIONS : MENU_MAIN; p->msel = 0;
  }
  else if (b == BTN_B || b == BTN_MENU) { if (p->menu == MENU_GOTO) { p->menu = MENU_MAIN; p->msel = MM_GOTO; } else p->menu = MENU_CLOSED; }
  else if (b == BTN_A) {
    int row = p->msel;
    if (p->menu == MENU_GOTO) { d->layouts[d->layout].tab[d->focus] = goto_tab(p, row); p->pal = 0; p->menu = MENU_CLOSED; }
    else if (p->menu == MENU_ACTIONS) {
      const Action *here[MAX_ACTIONS];
      if (!actions_here(p, here)) return;
      const Action *a = here[row];
      if (!a->check) p->menu = MENU_CLOSED;                                /* a checkbox changes in place; everything else closes the menu */
      run_action(p, a);
    }
    else switch (main_row(p, row)) {
      case MM_GOTO: p->menu = MENU_GOTO; p->msel = goto_row(p, cur_tab(p)); break;
      case MM_NEW: d->layouts[d->layout].tab[d->focus] = TAB_PATCHES; desk_patches_begin_new(d); p->pal = 0; p->menu = MENU_CLOSED; break;   /* shows the question on the Patches screen */
      case MM_RECORD: d->rec_toggle = 1; p->menu = MENU_CLOSED; break;
      case MM_PULSERS: desk_toggle_pulsers(d); p->menu = MENU_CLOSED; break;
      case MM_SWAP:                                                   /* a gamepad's button layout (see controller_to_button in main.c); the menu stays open */
        d->setup.pad_swap = !d->setup.pad_swap;
        if (d->setup_apply) d->setup_apply(d, SETUP_SAVE);            /* main.c writes setup.txt */
        break;
      case MM_SCREEN:                                                 /* colour, white, amber, green in turn; the menu stays open to see each */
        d->setup.mono = (d->setup.mono + 1) % GFX_MONO_MODES;
        if (d->setup_apply) d->setup_apply(d, SETUP_SAVE);
        break;
      case MM_SWITCH:                                                 /* the slide switch (see main.c); the menu stays open */
        d->setup.switch_p3 = !d->setup.switch_p3;
        if (d->setup_apply) d->setup_apply(d, SETUP_SAVE);
        break;
      case MM_SPEED: desk_bench_ask(d); p->menu = MENU_CLOSED; break;   /* closed, so the status bar's message shows */
      case MM_HELP: p->menu = MENU_CLOSED; p->help = 1; p->help_top = 0; break;
      case MM_QUIT: d->quit = 1; break;
      default: p->menu = MENU_CLOSED; break;
    }
  }
}

/* ---------------------------------------------------------------- patch names: a letter picker */

static const char LETTERS[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_.";
#define NLETTERS ((int)(sizeof LETTERS - 1))

/* Left/Right move one letter (the picker is drawn as a row, so they move the way it looks), Up/Down jump five.
   A adds the letter, B removes the last one, X saves, Y gives up. */
static void name_key(Pad *p, Button b) {
  Desk *d = p->d;
  if (b == BTN_LEFT) p->letter = (p->letter + NLETTERS - 1) % NLETTERS;
  else if (b == BTN_RIGHT) p->letter = (p->letter + 1) % NLETTERS;
  else if (b == BTN_UP) p->letter = (p->letter + NLETTERS - 5) % NLETTERS;
  else if (b == BTN_DOWN) p->letter = (p->letter + 5) % NLETTERS;
  else if (b == BTN_A) desk_text(d, LETTERS[p->letter]);
  else if (b == BTN_B) desk_key(d, KEY_BACKSPACE, 0);
  else if (b == BTN_X) desk_key(d, KEY_ENTER, 0);
  else if (b == BTN_Y) desk_key(d, KEY_ESC, 0);
}

/* ---------------------------------------------------------------- the number dial (the palette's NUMS tab)

   A number is not built from digit buttons: NUMS shows it as five digits (registers and literals run 0 to 32767).
   Left/Right pick a digit, Up/Down turn it, A puts the number in. A in the editor on a selected number chip opens the palette
   here, with that number on the dial, and then A puts the new number in its place, as any word takes the place of a selected
   chip (insert_word). In a gap A adds a new number. Changing a number is turning it. */

/* The number just before the cursor: where it starts, or -1 if the word is not a plain number. */
static int lit_number(Desk *d, int *value) {
  const char *t = d->ed.text[d->ed.blk];
  int c = d->ed.cursor, a = c;
  if (!blank(t[c])) return -1;                                          /* the cursor is not just after a word */
  while (a > 0 && t[a - 1] >= '0' && t[a - 1] <= '9') a--;
  if (a == c || c - a > 5 || (a > 0 && !blank(t[a - 1]))) return -1;  /* no digits, too long, or part of a word like S12 */
  *value = atoi(t + a);
  return a;
}

/* Common numbers, in three columns of four on the left of the dial: fractions of full scale (.125 .25 .5 .75, put in as
   written, so the code reads .5 rather than 16384), then 0, 1, 2, 100, then 1000 ... 32767 (half and full scale). Left past
   the dial's biggest digit goes into them: p->num_digit 5 is the column next to the dial, 6 the middle one, 7 the
   fractions (so Left keeps going left), and p->num_row the row. Up/Down there move; A puts the number in. Each preset is
   its text and its value (a fraction is that share of 32768, as the compiler reads it). */
typedef struct { const char *text; int value; } NumPreset;
static const NumPreset PRESETS[] = {
  { ".125", 4096 }, { ".25", 8192 }, { ".5", 16384 }, { ".75", 24576 },
  { "0", 0 }, { "1", 1 }, { "2", 2 }, { "100", 100 },
  { "1000", 1000 }, { "4096", 4096 }, { "16384", 16384 }, { "32767", 32767 } };
#define PRESET_ROWS 4
#define PRESET_COLS 3
#define DIAL_LAST (4 + PRESET_COLS)                                         /* num_digit of the leftmost column */
static const NumPreset *preset_at(const Pad *p) { return &PRESETS[(DIAL_LAST - p->num_digit) * PRESET_ROWS + p->num_row]; }

static void dial_key(Pad *p, Button b) {
  static const int STEP[5] = { 1, 10, 100, 1000, 10000 };
  if (b == BTN_LEFT && p->num_digit < DIAL_LAST) p->num_digit++;               /* the digits are drawn left to right, biggest first, then the presets */
  else if (b == BTN_RIGHT && p->num_digit > 0) p->num_digit--;
  else if ((b == BTN_UP || b == BTN_DOWN) && p->num_digit >= 5)        /* in the presets: a row up or down */
    p->num_row = fez_clamp(p->num_row + (b == BTN_DOWN ? 1 : -1), 0, PRESET_ROWS - 1);
  else if (b == BTN_UP || b == BTN_DOWN) {
    /* Each digit turns on its own, like one wheel of a combination lock: 9 up gives 0 and the digit to its left stays
       put. The ten-thousands digit only turns 0..3, and a number past 32767 stops there. */
    int step = STEP[p->num_digit], base = p->num_digit == 4 ? 4 : 10;
    int old = p->num_val / step % 10, now = (old + (b == BTN_UP ? 1 : base - 1)) % base;
    p->num_val = fez_clamp(p->num_val + (now - old) * step, 0, 32767);
  }
}

/* A on the dial: the number in place of the selected chip (see above), or as a new word in a gap. */
static void dial_put(Pad *p) {
  char buf[8]; snprintf(buf, sizeof buf, "%d", p->num_val);
  if (p->num_digit >= 5) {                                              /* a preset goes in as written, and its value onto the dial, to turn from there */
    p->num_val = preset_at(p)->value;
    snprintf(buf, sizeof buf, "%s", preset_at(p)->text);
  }
  insert_word(p, buf);                                                  /* (in place of the selected chip, if one is) */
}

/* ---------------------------------------------------------------- palette keys */

static void palette_key(Pad *p, Button b) {
  Desk *d = p->d;
  if (p->ptab == PT_NUMS && b <= BTN_RIGHT) { dial_key(p, b); return; }   /* the D-pad turns the dial (BTN_UP..BTN_RIGHT come first) */
  if (p->ptab == PT_NUMS && b == BTN_A) { dial_put(p); return; }
  int n = pal_count(p, p->ptab);
  if (b == BTN_LEFT) p->psel = (p->psel + n - 1) % n;
  else if (b == BTN_RIGHT) p->psel = (p->psel + 1) % n;
  else if (b == BTN_UP || b == BTN_DOWN) {
    int dir = b == BTN_DOWN ? 1 : -1;
    if (p->ptab == PT_REGS) {                         /* the register grid has headings, so rows are not simply n / PAL_COLS: find the nearest cell in the next row up or down */
      int row = p->cells[p->psel].row, col = p->cells[p->psel].col;
      for (int r = row + dir; r >= 0 && r < p->reg_rows; r += dir) {
        int best = -1, bestd = 0;
        for (int i = 0; i < p->ncells; i++)
          if (p->cells[i].row == r) { int dd = abs(p->cells[i].col - col); if (best < 0 || dd < bestd) { best = i; bestd = dd; } }
        if (best >= 0) { p->psel = best; break; }     /* (a heading row has no cells, so it is skipped) */
      }
    } else if (dir < 0 ? p->psel - PAL_COLS >= 0 : p->psel + PAL_COLS < n) p->psel += dir * PAL_COLS;
  }
  else if (b == BTN_L2 || b == BTN_R2) { p->ptab = (p->ptab + (b == BTN_R2 ? 1 : PAD_PAL_TABS - 1)) % PAD_PAL_TABS; p->psel = 0; }
  else if (b == BTN_A) insert_word(p, pal_item(p, p->ptab, p->psel));
  else if (b == BTN_B) p->pal = 0;
  else if (b == BTN_X) desk_key(d, KEY_ENTER, MOD_CTRL);           /* apply the block */
  else if (b == BTN_Y) delete_word(p);
}

/* ---------------------------------------------------------------- the button help page */

static const char *const HELP_LINES[] = {
  "BUTTONS",
  "L1 / R1    previous / next screen",
  "L2 / R2    previous / next page",
  "D-pad      move, and change values",
  "Y (held)   take bigger steps / select",
  "A B X      the main actions (shown",
  "           at the bottom of the screen)",
  "Start      fire the gate (play a note)",
  "Select     mute / unmute",
  "Menu       the menu. Two tabs (Left/Right or",
  "           L1/R1): this screen's actions, and",
  "           new patch, go to, record, help, quit",
  "Vol + / -  master volume",
  "Sticks     modulation pots MP0 to MP3",
  "",
  "SCREENS",
  "Editor     each word is a chip. The cursor is",
  "           on a chip or in a gap between two:",
  "           A on a chip changes it, in a gap",
  "           adds a word; B deletes; a tap of Y",
  "           starts a new line. NUMS is a dial:",
  "           L/R digit, U/D turn. A on a number",
  "           chip opens it there, to change it",
  "Patches    load, save (X), delete (B)",
  "Control    every register, in units",
  "Devices    Lorenz, cellular, Turing,",
  "           quantiser (L2/R2: page)",
  "Delay      tape delay, spring or Fezverb",
  "Buffer     the tape and its voices",
  "Pulsers    four timers that run blocks",
  "Sequencer  eight steps",
  "Matrix     modulation routes",
  "Sticks     the left stick and D-pad play;",
  "           A B X Y fire pulsers P0 to P3",
  "Scope      the output waveform",
};
#define HELP_N ((int)(sizeof HELP_LINES / sizeof *HELP_LINES))
#define HELP_ROWS 15

static void help_key(Pad *p, Button b) {
  if (b == BTN_UP) p->help_top = fez_clamp(p->help_top - 1, 0, HELP_N - HELP_ROWS);
  else if (b == BTN_DOWN) p->help_top = fez_clamp(p->help_top + 1, 0, HELP_N - HELP_ROWS);
  else if (b == BTN_B || b == BTN_MENU || b == BTN_A || b == BTN_START) p->help = 0;
}

/* ---------------------------------------------------------------- the buttons on an ordinary screen */

static void say_volume(Pad *p) {
  char m[48], v[16];
  regview_fmt_pct(v, sizeof v, p->d->synth->master_level);
  snprintf(m, sizeof m, "VOLUME %s", v);
  desk_say(p->d, m);
}

/* A, B and X are the three buttons whose job depends on the screen; the others do the same everywhere. */
/* ---------------------------------------------------------------- what A, B, X and Y do on each screen

   One table, read three ways: screen_key does what a row says, pad_caption gives the tablet's buttons their labels, and
   tab_hint builds the status bar's hint from the hint words. To change what a button does, change its row: its label
   and its hint are beside it, so they cannot be forgotten. */

typedef enum {
  DO_NOTHING,       /* the button is not used here */
  DO_KEY,           /* press the desktop key `key` with the modifiers `mods`, as a keyboard would */
  DO_TEXT,          /* type the character `key` (Space, for example) */
  DO_HELD,          /* Y: held, it makes the D-pad take big steps or select (screen_key's first lines); a tap does nothing */
  DO_WORDS,         /* the editor: open the palette of words, on the number dial if a number chip is selected */
  DO_DELETE_WORD,   /* the editor: delete the selected chip, or the one before the gap */
  DO_STEP_UP,       /* CTRL: one step up (a big one with Y held); on a write-only register it also fires it */
  DO_STEP_DOWN,     /* CTRL: one step down */
  DO_PULSER         /* STICKS: fire pulser number `key` */
} Does;

typedef struct {
  const char *caption;   /* the label on the tablet's button; NULL: the button does nothing here */
  const char *hint;      /* the word after the button's letter in the status bar; NULL: left out of the hint */
  Does does;
  int key, mods;
} Rule;

typedef struct {
  int tab, page;         /* the screen, and for DEVICES the page (-1: any) */
  Rule abxy[4];          /* A, B, X, Y */
  const char *more;      /* the end of the hint: what the buttons above do not say (pages, for example) */
} ScreenRules;

#define NONE        { NULL, NULL, DO_NOTHING, 0, 0 }
#define COARSE      { "COARSE", "coarse", DO_HELD, 0, 0 }
#define BACK        { "BACK", NULL, DO_KEY, KEY_ESC, 0 }
/* on the DEVICES pages and DELAY, A does the same as X (the hint names only X) */
#define MAIN(cap, word) { cap, NULL, DO_KEY, KEY_ENTER, 0 }, NONE, { cap, word, DO_TEXT, ' ', 0 }, COARSE

static const ScreenRules SCREEN_RULES[] = {
  { TAB_EDITOR, -1, { { "WORDS", "words", DO_WORDS, 0, 0 }, { "DELETE", "del", DO_DELETE_WORD, 0, 0 },
                      { "APPLY", "apply", DO_KEY, KEY_ENTER, MOD_CTRL }, { "LINE/SEL", "line", DO_HELD, 0, 0 } }, NULL },
  { TAB_PATCHES, -1, { { "LOAD", "load", DO_KEY, KEY_ENTER, 0 }, { "DELETE", "delete", DO_KEY, 'd', MOD_CTRL },
                       { "SAVE", "save", DO_KEY, 's', MOD_CTRL }, { "COARSE", NULL, DO_HELD, 0, 0 } }, "L2 list" },
  { TAB_CTRL, -1, { { "STEP UP", "+", DO_STEP_UP, 0, 0 }, { "STEP DOWN", "-", DO_STEP_DOWN, 0, 0 },
                    { "UNITS/RAW", "units", DO_KEY, KEY_TAB, 0 }, COARSE }, NULL },
  { TAB_DEVICES, DEV_LORENZ,    { MAIN("RESTART", "restart") }, "L2/R2 page" },
  { TAB_DEVICES, DEV_CELLULAR,  { MAIN("STEP", "step") }, "L2/R2 page" },
  { TAB_DEVICES, DEV_TURING,    { MAIN("STEP", "step") }, "L2/R2 page" },
  { TAB_DEVICES, DEV_QUANTISER, { MAIN("ON/OFF", "on/off") }, "L2/R2 page" },
  { TAB_DELAY, -1,   { MAIN("FREEZE", "freeze") }, NULL },
  { TAB_BUFFER, -1,  { { "ADJUST", "adjust", DO_KEY, KEY_ENTER, 0 }, BACK, { "TRIGGER", "trigger", DO_TEXT, ' ', 0 },
                       { "COARSE", NULL, DO_HELD, 0, 0 } }, "L2/R2 page" },
  { TAB_PULSERS, -1, { { "EDIT", "edit", DO_KEY, KEY_ENTER, 0 }, BACK, { "TOGGLE", "toggle", DO_TEXT, ' ', 0 }, COARSE }, NULL },
  { TAB_SEQ, -1,     { { "CLOCK", "clock", DO_KEY, KEY_ENTER, 0 }, BACK, { "ON/OFF", "on/off", DO_TEXT, ' ', 0 },
                       { "SNAP", "snap", DO_HELD, 0, 0 } }, NULL },
  { TAB_MATRIX, -1,  { { "PICK", "pick", DO_KEY, KEY_ENTER, 0 }, { "BACK", "back", DO_KEY, KEY_ESC, 0 },
                       { "DELETE", "delete", DO_KEY, KEY_BACKSPACE, 0 }, COARSE }, NULL },
  { TAB_STICKS, -1,  { { "P0", NULL, DO_PULSER, 0, 0 }, { "P1", NULL, DO_PULSER, 1, 0 }, { "P2", NULL, DO_PULSER, 2, 0 },
                       { "P3", NULL, DO_PULSER, 3, 0 } }, "Dpad play R2+Dpad set ABXY P0-3" },
};

/* The Patches screen's questions (overwrite? delete? a new patch?): A says yes, B no. */
static const ScreenRules QUESTION_RULES = { TAB_PATCHES, -1, { { "YES", "yes", DO_KEY, KEY_ENTER, 0 },
                                                                { "NO", "no", DO_KEY, KEY_ESC, 0 }, NONE, NONE }, NULL };
/* Any other screen (SCOPE): the buttons do nothing. */
static const ScreenRules NO_RULES = { -1, -1, { NONE, NONE, NONE, NONE }, "Menu: more" };

#undef NONE
#undef COARSE
#undef BACK
#undef MAIN

static const ScreenRules *rules_here(const Pad *p) {
  int tab = cur_tab(p);
  if (tab == TAB_PATCHES && p->d->pat.mode != PAT_NORMAL) return &QUESTION_RULES;   /* (naming has its own keys: name_key) */
  for (int i = 0; i < (int)(sizeof SCREEN_RULES / sizeof *SCREEN_RULES); i++)
    if (SCREEN_RULES[i].tab == tab && (SCREEN_RULES[i].page < 0 || SCREEN_RULES[i].page == p->d->dev.sub)) return &SCREEN_RULES[i];
  return &NO_RULES;
}

/* The status bar's hint for the screen: "A load  B delete  X save  L2 list". */
static const char *screen_hint(const Pad *p) {
  static char b[64];
  const ScreenRules *r = rules_here(p);
  int n = 0;
  b[0] = '\0';
  for (int i = 0; i < 4; i++)
    if (r->abxy[i].hint) n += snprintf(b + n, sizeof b - (size_t)n, "%s%c %s", n ? "  " : "", "ABXY"[i], r->abxy[i].hint);
  if (r->more) snprintf(b + n, sizeof b - (size_t)n, "%s%s", n ? "  " : "", r->more);
  return b;
}

/* The buttons on an ordinary screen: the D-pad and L2 / R2 mean the same everywhere, A B X Y follow the table. */
static void screen_key(Pad *p, Button b) {
  Desk *d = p->d;
  int tab = cur_tab(p), shift = held(p, BTN_Y) && tab != TAB_STICKS ? MOD_SHIFT : 0;   /* on STICKS, Y is a pulser */
  int rep = p->repeating ? MOD_REPEAT : 0;                   /* a held button's repeat: values step faster (regview_step) */
  switch (b) {
    case BTN_UP:    desk_key(d, KEY_UP, shift); return;
    case BTN_DOWN:  desk_key(d, KEY_DOWN, shift); return;
    case BTN_LEFT:  desk_key(d, KEY_LEFT, shift | rep); return;
    case BTN_RIGHT: desk_key(d, KEY_RIGHT, shift | rep); return;
    case BTN_L2:    if (tab != TAB_STICKS) desk_text(d, '['); return;   /* STICKS has no pages: R2 is held for its settings */
    case BTN_R2:    if (tab != TAB_STICKS) desk_text(d, ']'); return;
    default: break;
  }
  if (b < BTN_A || b > BTN_Y) return;
  const Rule *r = &rules_here(p)->abxy[b - BTN_A];
  switch (r->does) {
    case DO_NOTHING: case DO_HELD: break;
    case DO_KEY:  desk_key(d, r->key, r->mods); break;
    case DO_TEXT: desk_text(d, r->key); break;
    case DO_WORDS: {
      int v, start, len;
      p->pal = 1; p->ref = 0; p->psel = 0;
      if (desk_editor_chip(d, &start, &len)) {                          /* a chip: open on the dial for a number, else on the list its word is from */
        if (lit_number(d, &v) >= 0) { p->ptab = PT_NUMS; p->num_val = v; p->num_digit = 0; }
        else { char w[64]; snprintf(w, sizeof w, "%.*s", len < 63 ? len : 63, d->ed.text[d->ed.blk] + start); show_word(p, w); }
      }
      break;
    }
    case DO_DELETE_WORD: delete_word(p); break;
    case DO_STEP_UP:   desk_key(d, KEY_RIGHT, shift | rep); desk_key(d, KEY_ENTER, 0); break;   /* Enter fires a write-only register */
    case DO_STEP_DOWN: desk_key(d, KEY_LEFT, shift | rep); break;
    case DO_PULSER:    fez_pulse(d->synth, r->key); break;
  }
}

/* The tablet's help and setup pages (the desktop's F1 and F2; the Brick cannot open them). */
static int desk_page(const Pad *p) { return p->d->help || p->d->setup_open; }

static void page_button(Pad *p, Button b) {
  Desk *d = p->d;
  switch (b) {
    case BTN_UP:    desk_key(d, KEY_UP, 0); break;
    case BTN_DOWN:  desk_key(d, KEY_DOWN, 0); break;
    case BTN_LEFT:  desk_key(d, KEY_LEFT, 0); break;
    case BTN_RIGHT: desk_key(d, KEY_RIGHT, 0); break;
    case BTN_A:     desk_key(d, KEY_ENTER, 0); break;
    case BTN_B:     desk_key(d, KEY_ESC, 0); break;
    case BTN_X:     desk_text(d, ' '); break;
    case BTN_L2:    desk_text(d, '['); break;
    case BTN_R2:    desk_text(d, ']'); break;
    case BTN_START: desk_fire_gate(d); break;
    default: break;
  }
}

static void press(Pad *p, Button b) {
  Desk *d = p->d;
  if (desk_page(p)) { page_button(p, b); return; }
  if (p->help) { help_key(p, b); return; }
  if (p->menu != MENU_CLOSED) { menu_key(p, b); return; }
  if (b == BTN_MENU) { p->menu = ACTIONS[cur_tab(p)].n ? MENU_ACTIONS : MENU_MAIN; p->msel = 0; return; }     /* opens on this screen's actions, if it has any */
  if (b == BTN_SELECT) { d->muted = !d->muted; return; }
  if (b == BTN_VOLU || b == BTN_VOLD) {
    d->synth->master_level = fez_clamp(d->synth->master_level + (b == BTN_VOLU ? 1 : -1) * 1500, 0, 32767);
    say_volume(p);
    return;
  }
  if (b == BTN_L1 || b == BTN_R1) {
    p->pal = 0;
    if (d->pat.mode == PAT_NAMING) desk_key(d, KEY_ESC, 0);                    /* leaving the Patches tab drops an unfinished name */
    desk_key(d, b == BTN_R1 ? ']' : '[', MOD_CTRL);
    return;
  }
  if (cur_tab(p) == TAB_PATCHES && d->pat.mode == PAT_NAMING) { name_key(p, b); return; }
  if (p->pal && cur_tab(p) == TAB_EDITOR) { palette_key(p, b); return; }
  if (b == BTN_START) { desk_fire_gate(d); return; }
  screen_key(p, b);
}

static const char *tab_hint(const Pad *p);

/* ---------------------------------------------------------------- what the tablet's deck asks (touch.c) */

int pad_overlay(const Pad *p) {
  return desk_page(p) || p->help || p->menu != MENU_CLOSED || (cur_tab(p) == TAB_PATCHES && p->d->pat.mode != PAT_NORMAL);
}

/* What A, B, X or Y does now, in a word or two, or NULL if nothing. On an ordinary screen it is the button's row in
   SCREEN_RULES; the overlays (menus, palette, letter picker, pages) are their key functions said in words: change one and
   change the other. */
const char *pad_caption(const Pad *p, Button b) {
  const Desk *d = p->d;
  int i = (int)b - BTN_A;                                       /* 0 to 3: A B X Y */
#define CAPS(a, b_, x, y) do { static const char *const c[4] = { a, b_, x, y }; return c[i]; } while (0)
  if (d->setup_open) CAPS("USE", "CLOSE", "MODE", NULL);
  if (d->help) CAPS(NULL, "CLOSE", NULL, NULL);
  if (p->help) CAPS("CLOSE", "CLOSE", NULL, NULL);
  if (p->menu == MENU_GOTO) CAPS("CHOOSE", "BACK", NULL, NULL);
  if (p->menu != MENU_CLOSED) CAPS("CHOOSE", "CLOSE", NULL, NULL);
  if (cur_tab(p) == TAB_PATCHES && d->pat.mode == PAT_NAMING) CAPS("ADD", "DELETE", "SAVE", "CANCEL");
  if (p->pal && cur_tab(p) == TAB_EDITOR) CAPS("INSERT", "CLOSE", "APPLY", "DELETE");
#undef CAPS
  return i >= 0 && i < 4 ? rules_here(p)->abxy[i].caption : NULL;   /* an ordinary screen: its row in SCREEN_RULES */
}

/* The current screen's deck buttons: their labels, and how many. */
int pad_deck_actions(const Pad *p, const char **labels, int max) {
  const Action *here[MAX_ACTIONS];
  int all = actions_here(p, here), n = 0;
  for (int i = 0; i < all && n < max; i++) if (here[i]->deck) labels[n++] = here[i]->deck;
  return n;
}

/* Do the n-th of them, as choosing it in the menu would. */
void pad_deck_action(Pad *p, int n) {
  const Action *here[MAX_ACTIONS];
  int all = actions_here(p, here);
  for (int i = 0; i < all; i++) if (here[i]->deck && n-- == 0) { run_action(p, here[i]); return; }
}

/* Straight to a screen, tidying up what L1/R1 tidy up. */
void pad_goto(Pad *p, int tab) {
  Desk *d = p->d;
  p->pal = 0;
  if (d->pat.mode == PAT_NAMING) desk_key(d, KEY_ESC, 0);         /* leaving the Patches tab drops an unfinished name */
  d->layouts[d->layout].tab[d->focus] = tab;
}

/* The tablet's menu is one list: this screen's actions, then the MENU tab's rows, without "Go to screen" (the deck has
   PAGE), "Button help" (it describes the Brick's buttons) and "Close". Choosing one goes through menu_key, so it does
   exactly what the handheld's menu does. */
static int tablet_row(const Pad *p, int mm) {
  if (mm == MM_NEW && cur_tab(p) == TAB_PATCHES) return 0;          /* Patches has it among its own actions already */
  return mm != MM_GOTO && mm != MM_HELP && mm != MM_CLOSE && main_shown(p, mm);
}

/* The k-th of those MENU tab rows as an MM_ number, or MM_COUNT past the last. */
static int tablet_main(const Pad *p, int k) {
  for (int mm = 0; mm < MM_COUNT; mm++) if (tablet_row(p, mm) && k-- == 0) return mm;
  return MM_COUNT;
}

/* ... and one row of its own, "Setup", between the two. */
int pad_menu_count(const Pad *p) {
  const Action *here[MAX_ACTIONS];
  int n = actions_here(p, here) + 1;
  for (int k = 0; tablet_main(p, k) < MM_COUNT; k++) n++;
  return n;
}

const char *pad_menu_label(const Pad *p, int i) {
  const Action *here[MAX_ACTIONS];
  int n = actions_here(p, here);
  return i < n ? action_label(p, here[i]) : i == n ? "Setup" : main_label(p, tablet_main(p, i - n - 1));
}

int pad_menu_is_quit(const Pad *p, int i) {
  const Action *here[MAX_ACTIONS];
  int n = actions_here(p, here);
  return i > n && tablet_main(p, i - n - 1) == MM_QUIT;
}

int pad_menu_choose(Pad *p, int i) {
  const Action *here[MAX_ACTIONS];
  int n = actions_here(p, here);
  if (i == n) { p->pal = 0; desk_setup_open(p->d); return 0; }
  if (i > n && tablet_main(p, i - n - 1) == MM_SPEED) {          /* the handheld closes its menu to show the message; the */
    desk_bench_ask(p->d); return 1;                              /* deck's covers nothing, and its button shows the score */
  }
  if (i < n) { p->menu = MENU_ACTIONS; p->msel = i; }
  else {
    int mm = tablet_main(p, i - n - 1);
    p->menu = MENU_MAIN;
    p->msel = main_row_of(p, mm);
  }
  menu_key(p, BTN_A);
  /* menu_key leaves the menu open after a checkbox or a setting; the caller keeps its own list open instead */
  int stays = p->menu != MENU_CLOSED;
  p->menu = MENU_CLOSED;
  return stays;
}

void pad_shift(Pad *p, int down) {
  pad_button(p, BTN_Y, down);
  p->y_alone = 0;                                              /* so the release is not taken for a tap */
}

const char *pad_list_name(int list) { return PAL[list].name; }
int pad_list_count(const Pad *p, int list) { return pal_count(p, list); }
const char *pad_list_word(const Pad *p, int list, int i) { return pal_item(p, list, i); }
const char *pad_preset(int i) { return PRESETS[i].text; }
int pad_reg_groups(const Pad *p) { return p->nheads; }
const char *pad_reg_group_name(const Pad *p, int group) { return p->heads[group].name; }

/* The cells are in grid order, so a group is the run of them between its heading's row and the next one's. */
void pad_reg_group(const Pad *p, int group, int *first, int *count) {
  int from = p->heads[group].row, to = group + 1 < p->nheads ? p->heads[group + 1].row : p->reg_rows;
  *first = 0; *count = 0;
  for (int i = 0; i < p->ncells; i++) {
    if (p->cells[i].row < from) *first = i + 1;
    else if (p->cells[i].row < to) (*count)++;
  }
}

void pad_insert(Pad *p, const char *word) { insert_word(p, word); }

/* ---------------------------------------------------------------- set-up, repeat, input */

void pad_init(Pad *p, Desk *d) {
  pad_palette_init(p, d);                                         /* the sticks' pots start at 0, which is where a stick rests */
}

void pad_palette_init(Pad *p, Desk *d) {
  memset(p, 0, sizeof *p);
  p->help_key = -1;
  p->d = d; p->menu = MENU_CLOSED;
  static const char *const NN[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
  for (int i = 0; i < 60; i++) { snprintf(note_text[i], sizeof note_text[i], "%s%d", NN[i % 12], 1 + i / 12); note_items[i] = note_text[i]; }
  int row = 0, col = 0;                                     /* lay the registers out under CTRL's headings */
  for (int i = 0; i < d->ncrow; i++) {
    int c = d->crow[i];
    if (c < 0) {                                            /* a heading: a row of its own */
      if (col > 0) { row++; col = 0; }
      if (p->nheads < 40) { p->heads[p->nheads].row = row; p->heads[p->nheads].name = ctrl_heading_name(-c - 1); p->nheads++; }
      row++;
    } else if (p->ncells < MAX_LIST) {
      snprintf(p->cells[p->ncells].name, sizeof p->cells[0].name, "%.11s", d->regs[c].name);
      p->cells[p->ncells].row = row; p->cells[p->ncells].col = col; p->ncells++;
      if (++col == PAL_COLS) { col = 0; row++; }
    }
  }
  p->reg_rows = row + (col > 0);
}

/* On the STICKS screen, with nothing open over it and R2 not held, the D-pad plays (desk_gamepad_dpad) instead of moving. */
static int dpad_plays(const Pad *p, Button b) {
  if (b != BTN_UP && b != BTN_DOWN && b != BTN_LEFT && b != BTN_RIGHT) return 0;
  if (p->dpad_edits) return 0;
  return cur_tab(p) == TAB_STICKS && p->menu == MENU_CLOSED && !p->help && !p->pal && !held(p, BTN_R2);
}

/* The d-pad repeats when held; so do A and B on the Control screen, where they step a value. */
static int repeatable(const Pad *p, Button b) {
  if (p->menu != MENU_CLOSED || p->help || p->pal || desk_page(p)) return b == BTN_UP || b == BTN_DOWN || b == BTN_LEFT || b == BTN_RIGHT;
  if (b == BTN_UP || b == BTN_DOWN || b == BTN_LEFT || b == BTN_RIGHT) return !dpad_plays(p, b);   /* a held note does not repeat */
  if (b < BTN_A || b > BTN_Y) return 0;
  Does does = rules_here(p)->abxy[b - BTN_A].does;
  return does == DO_STEP_UP || does == DO_STEP_DOWN;                 /* CTRL's A and B, held, keep stepping */
}

void pad_button(Pad *p, Button b, int down) {
  if (dpad_plays(p, b) || (!down && cur_tab(p) == TAB_STICKS && (p->d->stick.dpad & (b == BTN_UP ? DPAD_UP : b == BTN_RIGHT ? DPAD_RIGHT : b == BTN_DOWN ? DPAD_DOWN : b == BTN_LEFT ? DPAD_LEFT : 0)))) {
    int bit = b == BTN_UP ? DPAD_UP : b == BTN_RIGHT ? DPAD_RIGHT : b == BTN_DOWN ? DPAD_DOWN : DPAD_LEFT;
    if (down) p->held |= 1u << b; else p->held &= ~(1u << b);
    desk_gamepad_dpad(p->d, bit, down);                      /* (a release always reaches it, even with R2 held by then, or the note would hang) */
    return;
  }
  if (!down) {
    p->held &= ~(1u << b);
    /* A tap of Y in the editor (down and up with nothing pressed between) starts a new line at the cursor; Y held with
       the D-pad still selects. The tap acts on release, because only then is it known that no D-pad press came. */
    if (b == BTN_Y && p->y_alone && cur_tab(p) == TAB_EDITOR && !p->pal && !p->help && !desk_page(p) && p->menu == MENU_CLOSED) desk_key(p->d, KEY_ENTER, 0);
    if (b == BTN_Y) p->y_alone = 0;
    return;
  }
  if (held(p, b)) return;                                    /* the operating system's own key repeat: ignore, we do our own */
  p->y_alone = b == BTN_Y && cur_tab(p) == TAB_EDITOR && !p->pal && !p->help && !desk_page(p) && p->menu == MENU_CLOSED;   /* any other press while Y is down makes Y a Shift, not a tap */
  p->held |= 1u << b;
  press(p, b);
  p->repeat_at[b] = p->d->now_ms + 380;
}

void pad_tick(Pad *p) {
  p->d->hint_override = tab_hint(p);                        /* the status bar's button hints for whatever is on screen now */
  for (int b = 0; b < BTN_COUNT; b++)
    if (held(p, (Button)b) && repeatable(p, (Button)b) && p->d->now_ms >= p->repeat_at[b]) {
      p->repeating = 1; press(p, (Button)b); p->repeating = 0;            /* marked, so a held value steps faster than a tap */
      p->repeat_at[b] = p->d->now_ms + 70;
    }
}

/* ---------------------------------------------------------------- drawing the overlays */

static const char *tab_hint(const Pad *p) {
  const Desk *d = p->d;
  if (p->help) return "Up/Down scroll  B close";
  if (p->menu == MENU_GOTO) return "Up/Down  A choose  B back";
  if (p->menu != MENU_CLOSED) return "L/R tab  A choose  B close";
  if (cur_tab(p) == TAB_PATCHES && d->pat.mode == PAT_NAMING) return "L/R A add B del X ok Y no";
  if (p->pal && cur_tab(p) == TAB_EDITOR && p->ptab == PT_NUMS) return p->num_digit >= 5 ? (replacing(p) ? "U/D pick  A replace  R dial" : "U/D pick  A put in  R dial") : replacing(p) ? "L/R digit U/D turn A replace" : "L/R digit U/D turn A put in";
  if (p->pal && cur_tab(p) == TAB_EDITOR) return replacing(p) ? "A replace B close X apply Y del" : "A insert B close X apply Y del";
  return screen_hint(p);
}

/* A framed panel on the dark background. */
static void panel(Desk *d, int x, int y, int w, int h) {
  gfx_fill(&d->cv, x, y, w, h, gfx_colour(COL_BG));
  gfx_frame(&d->cv, x, y, w, h, gfx_colour(COL_AMB));
}

static void draw_menu(Pad *p) {
  Desk *d = p->d; Canvas *cv = &d->cv;
  int n = menu_rows(p), vis = n < 12 ? n : 12, rh = 10, w = 150, h = vis * rh + 16, x = (cv->w - w) / 2, y = 8;
  p->menu_top = fez_clamp(p->msel - vis / 2, 0, n - vis);
  panel(d, x, y, w, h);
  if (p->menu == MENU_GOTO) gfx_text(cv, x + 6, y + 4, "GO TO SCREEN", 1, gfx_colour(COL_MAG));
  else {                                                                  /* two tabs; the open one is lit */
    /* drawn like the main tab bar: the open tab sits on a filled block, the other is dim. The first tab carries the screen's own name. */
    const char *names[2] = { desk_tab_name(cur_tab(p)), "MENU" };
    int tx = x + 4;
    for (int t = 0; t < 2; t++) {
      int on = t == (p->menu == MENU_ACTIONS ? 0 : 1), tw = ((int)strlen(names[t]) + 1) * GFX_CELL_W;
      if (on) gfx_fill(cv, tx, y + 2, tw, 10, gfx_colour(COL_AMBD));
      gfx_text(cv, tx + GFX_CELL_W / 2, y + 4, names[t], 1, gfx_colour(on ? COL_AMB : COL_DIM));
      tx += tw + 4;
    }
    if (p->menu == MENU_MAIN) {                                             /* on the MENU tab: which FEZ this is, at the right */
      const char *v = "v" FEZ_VERSION;
      gfx_text(cv, x + w - 4 - (int)strlen(v) * GFX_CELL_W, y + 4, v, 1, gfx_colour(COL_DIM));
    }
  }
  for (int i = 0; i < vis; i++) {
    int row = p->menu_top + i, yy = y + 14 + i * rh, sel = row == p->msel;
    if (sel) gfx_fill(cv, x + 2, yy - 1, w - 4, rh, gfx_colour(COL_AMBD));
    gfx_text(cv, x + 8, yy, pad_caps(menu_label(p, row)), 1, gfx_colour(sel ? COL_AMB : COL_FG));
  }
}

/* One word's help for the desktop palette: a word of the language gives its stack picture and what it does (words.c), a
   register its line from HELP_TABLE, a note its pitch; the NUMS dial explains itself. The same tables feed the manual. */
static void word_help(const Pad *p, int tab, int i, char *out, size_t n) {
  out[0] = 0;
  if (tab == PT_NUMS) {                                          /* the dial has no items: check it before pal_item */
    const NumPreset *q = preset_at(p);
    if (p->num_digit >= 5 && q->text[0] == '.') snprintf(out, n, "The fraction %s, %d: that share of full scale (32768). A puts it in as written%s; Right goes back to the dial.", q->text, q->value, replacing(p) ? ", in place of the selected number" : "");
    else if (p->num_digit >= 5) snprintf(out, n, "The number %d, a common one. A puts it in%s; Right goes back to the dial.", q->value, replacing(p) ? " in place of the selected number" : "");
    else snprintf(out, n, "The number %d. Left/Right pick a digit, Up/Down turn it (0 to 32767); A puts it in%s. Left past the first digit: common numbers and fractions. There is no minus sign: write 5 NEG.",
                  p->num_val, replacing(p) ? " in place of the selected number" : "");
    return;
  }
  const char *w = pal_item(p, tab, i);
  if (tab == PT_NOTES) {                                         /* NOTES: C1 is MIDI note 24, and a pitch is 256 to a semitone */
    snprintf(out, n, "%s: a pitch, %d (MIDI note %d times 256). Store it in PITCH to play it, or add ST semitones to it.", w, (24 + i) * 256, 24 + i);
    return;
  }
  if (tab == PAD_PAL_TABS - 1) {                            /* SCRATCH */
    if (!strcmp(w, "CTR")) snprintf(out, n, "CTR: the block's counter, how many times it has run, read only. 0 on the first run; after 32767 it starts again at 0, so CTR @ 4 MOD 0 = is 1 every fourth run.");
    else if (w[0] == 'S') snprintf(out, n, "%s: a scratch register. Every block sees the same S0 to S15, so blocks can leave each other numbers here.", w);
    else snprintf(out, n, "%s: a private register. Each block has its own P0 to P15, for a number kept between its runs (a step counter, say).", w);
    return;
  }
  for (int k = 0; k < WORD_COUNT; k++)
    if (!strcmp(WORD_TABLE[k].name, w)) { snprintf(out, n, "%s %s  %s", w, WORD_TABLE[k].stack, WORD_TABLE[k].text); return; }
  const char *h = regview_help(w);                               /* an exact row, or a family's ("GPOS#" covers GPOS0..GPOS7) */
  if (h[0]) snprintf(out, n, "%s: %s", w, h);
}

/* s is the text scale (1 on the handheld, the desktop's own size there) and rows the number of rows of words shown.
   The handheld draws it full width over its status bar; the desktop over the bottom of the editor's tile (its status
   lines included), with a line of keys at the bottom. */
/* A small triangle, 5 pixels wide and 3 high (times the scale s), pointing up or down, its top-left corner at (x, y). */
static void triangle(Canvas *cv, int x, int y, int up, int s, uint32_t col) {
  for (int r = 0; r < 3; r++) {
    int wide = up ? r : 2 - r;                                          /* half-width of this pixel row: the point is 1 wide */
    gfx_fill(cv, x + (2 - wide) * s, y + r * s, (2 * wide + 1) * s, s, col);
  }
}

/* The NUMS page, from `top` down (about 33 pixels at scale 1) across the width w from x. On the left the presets, three
   columns of four, the chosen one highlighted as in a word list (only while the cursor is in them). On the right the dial:
   five big digits, each with an arrow above and below it (Up and Down turn it); the chosen digit is amber in a frame, its
   arrows amber too. Leading zeros are dim: they are not written. */
static void draw_dial(Pad *p, int x, int w, int top, int s) {
  Canvas *cv = &p->d->cv;
  int colw = 32 * s, rh = 10 * s;                                       /* a preset column fits "32767" (5 letters of 5 pixels) and a margin */
  for (int i = 0; i < PRESET_ROWS * PRESET_COLS; i++) {
    int col = i / PRESET_ROWS, row = i % PRESET_ROWS, cx = x + 4 * s + col * colw, cy = top + row * rh;
    int sel = p->num_digit == DIAL_LAST - col && p->num_row == row;
    if (sel) gfx_fill(cv, cx - 1, cy - 1, colw - 1, rh, gfx_colour(COL_AMBD));
    gfx_text(cv, cx, cy, PRESETS[i].text, s, gfx_colour(sel ? COL_AMB : COL_FG));
  }
  char buf[8]; snprintf(buf, sizeof buf, "%05d", p->num_val);
  int left = x + 4 * s + PRESET_COLS * colw, cx = (left + x + w) / 2;             /* the dial is centred in the room right of the presets */
  int lead = 1, pitch = 14 * s, dx = cx - (5 * pitch) / 2 + 2 * s, dy = top + 10 * s;
  for (int i = 0; i < 5; i++) {
    int digit = 4 - i, sel = digit == p->num_digit;                     /* digit: 4 is the ten-thousands, 0 the ones */
    if (buf[i] != '0' || digit == 0) lead = 0;
    char c[2] = { buf[i], 0 };
    gfx_text(cv, dx + i * pitch, dy, c, 2 * s, gfx_colour(sel ? COL_AMB : lead ? COL_DIM : COL_FG));
    if (sel) gfx_frame(cv, dx + i * pitch - 3 * s, dy - 3 * s, pitch - s, 21 * s, gfx_colour(COL_AMB));
    uint32_t ac = gfx_colour(sel ? COL_AMB : COL_DIM);
    triangle(cv, dx + i * pitch + 2 * s, dy - 9 * s, 1, s, ac);         /* the digit is 8 pixels wide: the arrows sit over its middle */
    triangle(cv, dx + i * pitch + 2 * s, dy + 20 * s, 0, s, ac);
  }
}

static void draw_palette(Pad *p, int s, int rows) {
  Desk *d = p->d; Canvas *cv = &d->cv;
  int desk = !d->handheld, n = pal_count(p, p->ptab), cw = 41 * s, rh = 10 * s;   /* cw: a column, 8 letters wide (cut to fit, below) */
  int help = desk ? 3 : p->ref ? 5 : 0;                     /* lines for the highlighted word's help: the desktop, and the handheld's Reference */
  int h = rows * rh + 24 * s + (help ? (help + 1) * rh : 0); /* (+1: the line of keys under the help) */
  int x = 4, w = cv->w - 8, y = cv->h - 13 - h;
  if (desk) { x = d->rect[d->focus].x; w = d->rect[d->focus].w; y = d->rect[d->focus].y + d->rect[d->focus].h - h; }
  /* at the bottom, or at the top of the tile if that would cover the line being edited (both UIs) */
  if (d->ed.cur_y >= 0 && d->ed.cur_y + rh > y) y = d->rect[d->focus].y;
  if (cw > (w - 8 * s) / PAL_COLS) cw = (w - 8 * s) / PAL_COLS;   /* the columns fit inside the frame, so the last one's highlight keeps the same margin as the first */
  panel(d, x, y, w, h);
  char t[64];
  if (!desk) snprintf(t, sizeof t, "%s  (L2/R2 tab)", PAL[p->ptab].name);
  else snprintf(t, sizeof t, "%s %d/%d", PAL[p->ptab].name, p->ptab + 1, PAD_PAL_TABS);
  gfx_text(cv, x + 4 * s, y + 3 * s, t, s, gfx_colour(COL_MAG));
  if (desk) {                                               /* the letters typed so far, on the right of the title */
    char f[32]; snprintf(f, sizeof f, "find: %s_", p->find);
    gfx_text(cv, x + w - 4 * s - (int)strlen(f) * GFX_CELL_W * s, y + 3 * s, f, s, gfx_colour(p->find[0] ? COL_AMB : COL_DIM));
  }
  if (help) {                                               /* the keys along the bottom */
    gfx_text(cv, x + 4 * s, y + h - rh, desk ? "type: find  Tab: list  Enter: put in  Esc: close" : "A put in  L2/R2 list  B close", s, gfx_colour(COL_DIM));
    /* the highlighted word's help, wrapped onto its lines over the key line, under a rule; a longer one scrolls
       (view_lines_scroll, as on the PATCHES tab), from the top each time another word is highlighted */
    char text[512]; word_help(p, p->ptab, p->psel, text, sizeof text);
    int key = p->ptab * 1000 + p->psel, hy = y + h - (help + 1) * rh;
    if (key != p->help_key) { p->help_key = key; p->help_since = d->now_ms; }
    gfx_fill(cv, x + 4 * s, hy - 3 * s, w - 8 * s, 1, gfx_colour(COL_LINE));
    View hv = { d, x + 4 * s, hy, w - 8 * s, help * rh, 0, help, GFX_CELL_W * s, rh, 1 };
    hv.cols = hv.w / hv.cw;
    static char lines[24][64]; int colours[24];
    int nl = wrap_text(text, hv.cols, lines, 24);
    for (int i = 0; i < nl; i++) colours[i] = i == 0 ? COL_CYN : COL_HELP;
    view_lines_scroll(&hv, 0, 0, help, lines, colours, nl, p->help_since);
  }
  if (p->ptab == PT_NUMS) { draw_dial(p, x, w, y + 16 * s, s); return; }
  if (p->ptab == PT_REGS) {                                 /* grouped under CTRL's headings: each cell and heading has its own grid row */
    int sel_row = p->cells[p->psel].row, top = sel_row - rows / 2;
    if (top > p->reg_rows - rows) top = p->reg_rows - rows;
    if (top < 0) top = 0;
    for (int i = 0; i < p->nheads; i++) {
      int r = p->heads[i].row - top;
      if (r < 0 || r >= rows) continue;
      int hy = y + 16 * s + r * rh, len = (int)strlen(p->heads[i].name);
      gfx_text(cv, x + 4 * s, hy, p->heads[i].name, s, gfx_colour(COL_MAG));
      gfx_fill(cv, x + 4 * s + (len + 1) * GFX_CELL_W * s, hy + 4 * s, w - 12 * s - (len + 1) * GFX_CELL_W * s, 1, gfx_colour(COL_LINE));
    }
    for (int i = 0; i < p->ncells; i++) {
      int r = p->cells[i].row - top;
      if (r < 0 || r >= rows) continue;
      int cx = x + 4 * s + p->cells[i].col * cw, cy = y + 16 * s + r * rh, sel = i == p->psel;
      if (sel) gfx_fill(cv, cx - 1, cy - 1, cw - 1, rh, gfx_colour(COL_AMBD));
      gfx_text(cv, cx, cy, p->cells[i].name, s, gfx_colour(sel ? COL_AMB : COL_FG));
    }
    return;
  }
  int top = (p->psel / PAL_COLS - rows / 2) < 0 ? 0 : p->psel / PAL_COLS - rows / 2;
  int total_rows = (n + PAL_COLS - 1) / PAL_COLS;
  if (top > total_rows - rows) top = total_rows > rows ? total_rows - rows : 0;
  for (int i = top * PAL_COLS; i < n && i < (top + rows) * PAL_COLS; i++) {
    int cx = x + 4 * s + (i % PAL_COLS) * cw, cy = y + 16 * s + (i / PAL_COLS - top) * rh, sel = i == p->psel;
    if (sel) gfx_fill(cv, cx - 1, cy - 1, cw - 1, rh, gfx_colour(COL_AMBD));
    gfx_text(cv, cx, cy, pal_item(p, p->ptab, i), s, gfx_colour(sel ? COL_AMB : COL_FG));
  }
}

static void draw_name(Pad *p) {
  Desk *d = p->d; Canvas *cv = &d->cv;
  int w = cv->w - 8, h = 46, x = 4, y = cv->h - 13 - h;
  panel(d, x, y, w, h);
  gfx_text(cv, x + 4, y + 3, "SAVE PATCH AS", 1, gfx_colour(COL_MAG));
  char buf[PATCH_NAME_MAX + 2];
  snprintf(buf, sizeof buf, "%s_", d->pat.name);
  gfx_text(cv, x + 4, y + 15, buf, 1, gfx_colour(COL_AMB));
  /* the picker: the letter under the cursor in the middle, its neighbours either side */
  for (int k = -8; k <= 8; k++) {
    int i = (p->letter + k + NLETTERS * 4) % NLETTERS;
    char c[2] = { LETTERS[i] == ' ' ? '_' : LETTERS[i], 0 };
    gfx_text(cv, x + w / 2 - 2 + k * 10, y + 30, c, 1, gfx_colour(k == 0 ? COL_AMB : COL_DIM));
  }
  gfx_frame(cv, x + w / 2 - 5, y + 28, 11, 11, gfx_colour(COL_AMB));
}

static void draw_help(Pad *p) {
  Desk *d = p->d; Canvas *cv = &d->cv;
  panel(d, 4, 2, cv->w - 8, cv->h - 13 - 4);
  for (int i = 0; i < HELP_ROWS && p->help_top + i < HELP_N; i++) {
    const char *l = HELP_LINES[p->help_top + i];
    int head = l[0] >= 'A' && l[0] <= 'Z' && l[1] >= 'A' && l[1] <= 'Z';          /* a line that starts with two capitals is a heading */
    gfx_text(cv, 10, 8 + i * 10, l, 1, gfx_colour(head ? COL_MAG : COL_FG));
  }
}

/* A question with two answers, in the middle of the screen: "Start a blank patch?" and the like. A is yes and B is no, as the hint line says. */
static void draw_confirm(Pad *p) {
  Desk *d = p->d; Canvas *cv = &d->cv;
  const char *title, *line1, *line2;                         /* set by the switch below, which returns for any other mode */
  char buf[PATCH_NAME_MAX + 8];
  switch (d->pat.mode) {
    case PAT_CONFIRM_NEW:       title = "START A BLANK PATCH?"; line1 = "This patch will be discarded."; line2 = "Unsaved changes are lost."; break;
    case PAT_CONFIRM_DELETE:    title = "DELETE PATCH?"; snprintf(buf, sizeof buf, "\"%.30s\"", d->pat.name); line1 = buf; line2 = "It cannot be brought back."; break;
    case PAT_CONFIRM_LOAD:      title = "LOAD PATCH?"; { char un[40]; desk_unapplied(d, un, sizeof un); snprintf(buf, sizeof buf, "Unapplied: %.17s", un);   /* fits the 192-pixel box */ }
                                line1 = buf; line2 = "Loading loses these edits."; break;
    case PAT_CONFIRM_OVERWRITE: title = "REPLACE PATCH?"; snprintf(buf, sizeof buf, "\"%.30s\"", d->pat.name); line1 = buf; line2 = "A patch with that name exists."; break;
    default: return;
  }
  int w = 192, h = 64, x = (cv->w - w) / 2, y = (cv->h - h) / 2;
  panel(d, x, y, w, h);
  gfx_text(cv, x + 8, y + 6, title, 1, gfx_colour(COL_RED));
  gfx_text(cv, x + 8, y + 20, line1, 1, gfx_colour(COL_FG));
  gfx_text(cv, x + 8, y + 30, line2, 1, gfx_colour(COL_DIM));
  /* the two answers, drawn alike as the buttons they are: amber would mark one as selected, as if Left/Right chose */
  gfx_frame(cv, x + 12, y + 44, 80, 14, gfx_colour(COL_DIM)); gfx_text(cv, x + 20, y + 47, "A  Yes", 1, gfx_colour(COL_FG));
  gfx_frame(cv, x + 100, y + 44, 80, 14, gfx_colour(COL_DIM)); gfx_text(cv, x + 108, y + 47, "B  No", 1, gfx_colour(COL_FG));
}

void pad_draw(Pad *p) {
  Desk *d = p->d;
  gfx_unclip(&d->cv);
  if (p->help) draw_help(p);
  else if (cur_tab(p) == TAB_PATCHES && d->pat.mode == PAT_NAMING) draw_name(p);
  else if (cur_tab(p) == TAB_PATCHES && d->pat.mode != PAT_NORMAL) draw_confirm(p);
  else if (p->pal && cur_tab(p) == TAB_EDITOR) draw_palette(p, 1, p->ref ? 7 : 4);   /* Reference: taller, with the help */
  if (p->menu != MENU_CLOSED) draw_menu(p);
}

/* ---------------------------------------------------------------- the palette on the desktop */

/* Find the first word that starts with the letters typed so far: in the open list first, then in the others in order,
   so typing CU finds CUTOFF in REGS and COL finds COLOUR in MATHS. Upper and lower case are the same. Returns 0 if none. */
static int starts_with(const char *w, const char *f) {
  for (; *f; f++, w++) if (toupper((unsigned char)*w) != toupper((unsigned char)*f)) return 0;
  return 1;
}
static int find_word(Pad *p) {
  for (int k = 0; k < PAD_PAL_TABS; k++) {
    int tab = (p->ptab + k) % PAD_PAL_TABS;
    for (int i = 0; i < pal_count(p, tab); i++)
      if (starts_with(pal_item(p, tab, i), p->find)) { p->ptab = tab; p->psel = i; return 1; }
  }
  return 0;
}

int pad_desk_key(Pad *p, int key, int mods) {
  Desk *d = p->d;
  if (d->help || d->setup_open || cur_tab(p) != TAB_EDITOR) { p->pal = 0; return 0; }   /* the palette belongs to the editor */
  if (key == KEY_F3) { p->pal = !p->pal; p->find[0] = 0; return 1; }                 /* F3 opens and closes it */
  if (!p->pal) return 0;
  if (mods & (MOD_CTRL | MOD_ALT)) return 0;                     /* Ctrl+Enter applies, Ctrl+Z undoes ... as usual */
  if (key == KEY_ESC && (mods & MOD_SHIFT)) return 0;            /* Shift+Esc still mutes */
  if (key == KEY_F1 || key == KEY_F2 || (key >= KEY_F5 && key <= KEY_F9)) return 0;
  size_t nf = strlen(p->find);
  switch (key) {
    case KEY_ESC:   p->pal = 0; break;
    case KEY_UP:    palette_key(p, BTN_UP); break;
    case KEY_DOWN:  palette_key(p, BTN_DOWN); break;
    case KEY_LEFT:  palette_key(p, BTN_LEFT); break;
    case KEY_RIGHT: palette_key(p, BTN_RIGHT); break;
    case KEY_TAB:   palette_key(p, (mods & MOD_SHIFT) ? BTN_L2 : BTN_R2); break;   /* the next list (Shift: the one before) */
    case KEY_ENTER: palette_key(p, BTN_A); break;                                  /* put the word in at the cursor */
    case KEY_BACKSPACE:                                          /* takes back a typed letter; with none, deletes the word before the cursor */
      if (nf > 0) { p->find[nf - 1] = 0; if (nf > 1) find_word(p); }
      else delete_word(p);
      return 1;
    default: return 1;                                           /* any other key does nothing while it is open */
  }
  p->find[0] = 0;                                                /* moving or putting a word in starts a new search */
  return 1;
}

int pad_desk_text(Pad *p, int c) {
  if (!p->pal || cur_tab(p) != TAB_EDITOR) return 0;
  if (c == '[' || c == ']') { palette_key(p, c == ']' ? BTN_R2 : BTN_L2); p->find[0] = 0; return 1; }   /* as on the handheld's L2 / R2 */
  if (c == ' ') return 1;
  size_t nf = strlen(p->find);
  if (nf + 1 < sizeof p->find) {
    p->find[nf] = (char)toupper(c); p->find[nf + 1] = 0;
    if (!find_word(p)) p->find[nf] = 0;                          /* no word starts so: the letter is not taken */
  }
  return 1;
}

void pad_desk_draw(Pad *p) {
  if (!p->pal || cur_tab(p) != TAB_EDITOR || p->d->help || p->d->setup_open) return;
  gfx_unclip(&p->d->cv);
  draw_palette(p, p->d->scale, 6);
}
