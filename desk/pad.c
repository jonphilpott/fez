/* The handheld's controls: see pad.h. Everything the buttons can do ends up as a call into the desktop UI
   (desk_key, desk_text), so a fix to a desktop tab is a fix to the handheld too. */
#include "pad.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

static int cur_tab(const Pad *p) { return p->d->layouts[p->d->layout].tab[p->d->focus]; }
/* The analogue sticks: the same as a gamepad's on the desktop (desk_gamepad_axis in tab_devices.c). */
void pad_stick(Pad *p, int axis, int raw) { desk_gamepad_axis(p->d, axis, raw); }

static int held(const Pad *p, Button b) { return (p->held >> b) & 1; }

/* The editor's palette of words is open (wordpick.c): while it is, the buttons are its. */
static int picking(const Pad *p) {
  return p->pick.open && (cur_tab(p) == TAB_EDITOR || p->pick.reg >= 0);
} /* (or the dial, setting a CTRL register) */

/* The buttons in the palette: the D-pad moves, L2/R2 change the list, A puts a word in, B closes, X applies, Y deletes. */
static void pick_button(Pad *p, Button b) {
  static const struct {
    Button b;
    WordMove m;
  } MAP[] = {
      {BTN_UP,    WM_UP    },
      {BTN_DOWN,  WM_DOWN  },
      {BTN_LEFT,  WM_LEFT  },
      {BTN_RIGHT, WM_RIGHT },
      {BTN_L2,    WM_PREV  },
      {BTN_R2,    WM_NEXT  },
      {BTN_A,     WM_PUT   },
      {BTN_B,     WM_CLOSE },
      {BTN_X,     WM_APPLY },
      {BTN_Y,     WM_DELETE}
  };
  for (unsigned i = 0; i < sizeof MAP / sizeof *MAP; i++)
    if (MAP[i].b == b) {
      wordpick_move(&p->pick, MAP[i].m);
      return;
    }
}

/* ---------------------------------------------------------------- menu */

enum { MENU_CLOSED = -1, MENU_MAIN = 0, MENU_GOTO = 1, MENU_ACTIONS = 2 };

/* What a tab can do that a plain button does not reach: each is a key the desktop tab already understands. */
/* text: send the key as typed text, not a key press. deck: the short label of its button on the tablet's deck, or NULL when the
   deck needs none (a face or page button already does it; the editor's deck has its own buttons). page: on DEVICES, the
   one page it belongs to, as ON(DEV_x) or ON(FX_x); 0 is every page. */
typedef struct {
  const char *label;
  int key, mods, text;
  const char *deck;
  int page;
} Action;
#define ON(dev_page) ((dev_page) + 1)
static const Action A_EDITOR[] = {
    {"Apply and run",   'r',       MOD_CTRL, 0, NULL, 0},
    {"Undo",            'z',       MOD_CTRL, 0, NULL, 0},
    {"Redo",            'y',       MOD_CTRL, 0, NULL, 0},
    {"Copy",            'c',       MOD_CTRL, 0, NULL, 0},
    {"Cut",             'x',       MOD_CTRL, 0, NULL, 0},
    {"Paste",           'v',       MOD_CTRL, 0, NULL, 0},
    {"New line",        KEY_ENTER, 0,        0, NULL, 0},
    {"Clear block",     0,         0,        0, NULL, 0},
    {"Reference",       KEY_F3,    0,        0, NULL, 0},
    {"Triggered by...", 'b',       MOD_CTRL, 0, NULL, 0}
};
static const Action A_PATCHES[] = {
    {"Save patch",       's', MOD_CTRL, 0, NULL,               0},
    {"Delete patch",     'd', MOD_CTRL, 0, NULL,               0},
    {"New blank patch",  'n', MOD_CTRL, 0, "NEW BLANK",        0},
    {"Files / examples", '[', 0,        1, "FILES / EXAMPLES", 0}
};
/* "Set value": not a desktop key (the desktop types digits); run_action opens the number dial on the selected register */
#define KEY_DIAL KEY_F4
/* "Lorenz: blocks", "Pad A blocks" and the like: not desktop keys either (the desktop uses Enter on a BLOCKS setting, and
   Shift with a pad's key); run_action opens the trigger pop-up on the set in register key - KEY_SET */
#define KEY_SET 0x1000
static const Action A_CTRL[] = {
    {"Set value (dial)", KEY_DIAL, 0, 0, "SET VALUE", 0},
    {"Units / raw",      KEY_TAB,  0, 0, NULL,        0}
};
static const Action A_DEVICES[] = {
    {"Next page",             ']',                 0, 1, NULL,          0               },
    {"Previous page",         '[',                 0, 1, NULL,          0               },
    {"Lorenz: reset",         'r',                 0, 1, NULL,          ON(DEV_LORENZ)  },
    {"Lorenz: blocks...",     KEY_SET + REG_LZBLK, 0, 0, "BLOCKS",      ON(DEV_LORENZ)  },
    {"Cellular: new row",     'n',                 0, 1, "NEW ROW",     ON(DEV_CELLULAR)},
    {"Cellular: single cell", 'c',                 0, 1, "SINGLE CELL", ON(DEV_CELLULAR)},
    {"Cellular: blocks...",   KEY_SET + REG_CABLK, 0, 0, "BLOCKS",      ON(DEV_CELLULAR)},
    {"Turing: new bits",      'n',                 0, 1, "NEW BITS",    ON(DEV_TURING)  }
};
static const Action A_FX[] = {
    {"Freeze / unfreeze", ' ', 0, 1, NULL, ON(FX_DELAY) },
    {"Spring / Fezverb",  ' ', 0, 1, NULL, ON(FX_SPRING)}
};
static const Action A_BUFFER[] = {
    {"Trigger voice",     ' ', 0, 1, NULL,          0},
    {"Stop voice",        's', 0, 1, "STOP VOICE",  0},
    {"Record one-shot",   'r', 0, 1, "ONE-SHOT",    0},
    {"Freeze / run head", 'f', 0, 1, "FREEZE HEAD", 0},
    {"Clear tape",        'c', 0, 1, "CLEAR TAPE",  0}
};
static const Action A_PULSERS[] = {
    {"Fire pulser", 'f', 0, 1, "FIRE",   0},
    {"Rate up",     '+', 0, 1, "RATE +", 0},
    {"Rate down",   '-', 0, 1, "RATE -", 0}
};
static const Action A_SEQ[] = {
    {"Clock one step", KEY_ENTER, 0, 0, NULL,        0},
    {"Length up",      '+',       0, 1, "LENGTH +",  0},
    {"Length down",    '-',       0, 1, "LENGTH -",  0},
    {"Pitch drive",    'p',       0, 1, "PITCH DRV", 0},
    {"Trigger drive",  't',       0, 1, "TRIG DRV",  0},
    {"Restart",        'r',       0, 1, "RESTART",   0}
};
static const Action A_MATRIX[] = {
    {"Delete route", KEY_BACKSPACE, 0, 0, NULL, 0}
};
static const Action A_STICKS[] = {
    {"Next mode",       ' ',                   0, 1, "NEXT MODE", 0},
    {"Stick blocks...", KEY_SET + REG_KBBLK,   0, 0, "BLOCKS",    0}, /* the handheld has no room for a BLOCKS row */
    {"Pad A blocks...", KEY_SET + REG_PADBLK0, 0, 0, NULL,        0},
    {"Pad B blocks...", KEY_SET + REG_PADBLK1, 0, 0, NULL,        0},
    {"Pad X blocks...", KEY_SET + REG_PADBLK2, 0, 0, NULL,        0},
    {"Pad Y blocks...", KEY_SET + REG_PADBLK3, 0, 0, NULL,        0}
};
#define ACT(a) a, (int)(sizeof a / sizeof *a)
static const struct {
  const Action *a;
  int n;
} ACTIONS[TAB_COUNT] = {
    [TAB_EDITOR] = {ACT(A_EDITOR)},
      [TAB_PATCHES] = {ACT(A_PATCHES)},
      [TAB_CTRL] = {ACT(A_CTRL)},
    [TAB_DEVICES] = {ACT(A_DEVICES)},
      [TAB_FX] = {ACT(A_FX)},
      [TAB_BUFFER] = {ACT(A_BUFFER)},
    [TAB_PULSERS] = {ACT(A_PULSERS)},
      [TAB_SEQ] = {ACT(A_SEQ)},
      [TAB_MATRIX] = {ACT(A_MATRIX)},
    [TAB_KEYS] = {NULL, 0},
      [TAB_PLAY] = {NULL, 0},
      [TAB_STICKS] = {ACT(A_STICKS)},
    [TAB_SCOPE] = {NULL, 0}
};

/* Which page of its screen is showing: the DEVICES or FX page, or -1 for a screen with no pages. */
static int page_of(const Pad *p, int tab) { return tab == TAB_DEVICES ? p->d->dev.sub : tab == TAB_FX ? p->d->fx.sub : -1; }

/* The current screen's actions: on DEVICES and FX, only those of the page showing. Returns how many. */
#define MAX_ACTIONS 16
static int actions_here(const Pad *p, const Action *out[MAX_ACTIONS]) {
  int tab = cur_tab(p), n = 0;
  for (int i = 0; i < ACTIONS[tab].n && n < MAX_ACTIONS; i++) {
    const Action *a = &ACTIONS[tab].a[i];
    /* The tablet's deck does this its own way: Reference opens the handheld's palette (the deck has its own word lists) */
    if (p->d->tablet && a->key == KEY_F3) continue;
    if (!a->page || a->page == ON(page_of(p, tab))) out[n++] = a;
  }
  return n;
}

static int desk_page(const Pad *p);

static const char *const TAB_NAMES[TAB_COUNT] = {"Editor",    "Patches", "Control", "Devices", "FX",     "Buffer", "Pulsers",
                                                 "Sequencer", "Matrix",  "Keys",    "Play",    "Sticks", "Scope"};

/* Go to screen lists the screens this machine has (no KEYS on the handheld): row r of the list is tab goto_tab(r). */
static int goto_count(const Pad *p) {
  int n = 0;
  for (int t = 0; t < TAB_COUNT; t++) n += desk_tab_shown(p->d, t);
  return n;
}
static int goto_tab(const Pad *p, int row) {
  for (int t = 0; t < TAB_COUNT; t++)
    if (desk_tab_shown(p->d, t) && row-- == 0) return t;
  return TAB_EDITOR;
}
static int goto_row(const Pad *p, int tab) {
  int r = 0;
  for (int t = 0; t < tab; t++) r += desk_tab_shown(p->d, t);
  return r;
}

/* The MENU tab's rows. (The other tab, ACTIONS, lists what the current screen can do; see ACTIONS above.) */
enum {
  MM_GOTO,
  MM_RECORD,
  MM_PULSERS,
  MM_SWAP,
  MM_AUDIO,
  MM_SCREEN,
  MM_GLOW,
  MM_BACKDROP,
  MM_TEXT,
  MM_FULL,
  MM_SWITCH,
  MM_SPEED,
  MM_HELP,
  MM_QUIT,
  MM_CLOSE,
  MM_COUNT
};
static const char *main_label(const Pad *p, int row) {
  switch (row) {
  case MM_GOTO: return "Go to screen";
  case MM_RECORD: return p->d->recording ? "Stop recording" : "Record to WAV";
  case MM_PULSERS: return desk_pulsers_running(p->d) ? "Pulsers: switch off" : "Pulsers: switch on";
  case MM_SWAP: return p->d->setup.pad_swap ? "[x] Swap A/B and X/Y" : "[ ] Swap A/B and X/Y";
  case MM_AUDIO: {
    static char b[32];
    snprintf(b, sizeof b, "Audio buffer: %d", p->d->setup.audio_buf);
    return b;
  }
  case MM_SCREEN: {
    static char b[32];
    snprintf(b, sizeof b, "Screen: %s", GFX_MONO_NAMES[p->d->setup.mono]);
    return b;
  }
  case MM_TEXT: return p->d->setup.big_text ? "Text: large" : "Text: normal";
  case MM_FULL: return p->d->fullscreen ? "[x] Full screen" : "[ ] Full screen";
  case MM_GLOW: return p->d->setup.glow ? "[x] Glow (phosphor)" : "[ ] Glow (phosphor)";
  case MM_BACKDROP: return p->d->setup.backdrop ? "[x] Scope backdrop" : "[ ] Scope backdrop";
  case MM_SWITCH: return p->d->setup.switch_p3 ? "[x] Switch presses pad 3" : "[ ] Switch presses pad 3";
  case MM_SPEED: {
    static char b[40];
    if (p->d->bench_score > 0) snprintf(b, sizeof b, "Speed test: %.1fx", p->d->bench_score);
    else snprintf(b, sizeof b, "Speed test");
    return b;
  } /* short: the menu is 150 pixels wide */
  case MM_HELP: return "Button help";
  case MM_QUIT: return "Quit";
  default: return "Close";
  }
}

/* Some MENU tab rows are not on every machine. "Switch presses pad 3" is there only where the launch script found the slide
   switch (KNULLI). "Swap A/B and X/Y" is not on the tablet or the DAP: it is for a handheld's own buttons, and they have none.
   Nor is "Audio buffer" on the tablet, which sets it on its Setup page. */
static int main_shown(const Pad *p, int mm) {
  if (mm == MM_SWITCH) return p->d->has_switch;
  if (mm == MM_SWAP) return !p->d->tablet && !p->d->dap;
  if (mm == MM_AUDIO) return !p->d->tablet;
  if (mm == MM_TEXT) return p->d->tablet; /* the Brick's screen has one size; the desktop has Ctrl+= and F2 */
  if (mm == MM_FULL) return p->d->tablet; /* the Brick is always full screen; the desktop has Ctrl+F */
  return 1;
}

/* A row that is left out takes no space, so these two turn a row on screen into its MM_ number (MM_COUNT past the last
   row) and an MM_ number into its row on screen. */
static int main_row(const Pad *p, int row) {
  for (int mm = 0; mm < MM_COUNT; mm++)
    if (main_shown(p, mm) && row-- == 0) return mm;
  return MM_COUNT;
}
static int main_row_of(const Pad *p, int mm) {
  int row = 0;
  for (int m = 0; m < mm; m++) row += main_shown(p, m);
  return row;
}

/* The rows in the open menu level, as a count. */
static int menu_rows(const Pad *p) {
  if (p->menu == MENU_GOTO) return goto_count(p);
  const Action *here[MAX_ACTIONS];
  int n = actions_here(p, here);
  if (p->menu == MENU_ACTIONS) return n ? n : 1; /* one row saying there is nothing, so the list is never empty */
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

static const char *menu_label(const Pad *p, int row) {
  if (p->menu == MENU_GOTO) return TAB_NAMES[goto_tab(p, row)];
  if (p->menu == MENU_ACTIONS) {
    const Action *here[MAX_ACTIONS];
    if (!actions_here(p, here)) return "(none on this screen)";
    return here[row]->label;
  }
  return main_label(p, main_row(p, row));
}

static void run_action(Pad *p, const Action *a) {
  Desk *d = p->d;
  if (!a->key) { /* Clear block */
    /* Select the whole block and delete it as the editor would, so Undo brings it back, then apply. (It used to set the block
       and reload the editor, which emptied the undo history and threw away unapplied edits in every other block.) */
    d->ed.anchor = 0;
    d->ed.cursor = (int)strlen(d->ed.text[d->ed.blk]);
    desk_key(d, KEY_BACKSPACE, 0);
    desk_key(d, KEY_ENTER, MOD_CTRL);
    desk_say(d, "BLOCK CLEARED (UNDO BRINGS IT BACK)");
    return;
  }
  if (a->key == KEY_F3) {
    wordpick_open(&p->pick, 1);
    return;
  } /* Reference: the palette with each word's help, as F3 gives on the desktop */
  if (a->key >= KEY_SET) {
    trigpick_open_source(d, a->key - KEY_SET);
    return;
  } /* a set of blocks: the trigger pop-up */
  if (a->key == KEY_DIAL && cur_tab(p) == TAB_CTRL) { /* Set value: the dial, on the selected register */
    int addr = tab_ctrl_settable(d);
    if (addr >= 0) wordpick_open_value(&p->pick, addr);
    else desk_say(d, "THIS ROW CANNOT BE SET");
    return;
  }
  if (a->text) desk_text(d, a->key);
  else desk_key(d, a->key, a->mods);
}

static void menu_key(Pad *p, Button b) {
  Desk *d = p->d;
  int n = menu_rows(p);
  if (b == BTN_UP) p->msel = (p->msel + n - 1) % n;
  else if (b == BTN_DOWN) p->msel = (p->msel + 1) % n;
  else if ((b == BTN_LEFT || b == BTN_RIGHT || b == BTN_L1 || b == BTN_R1) &&
           p->menu != MENU_GOTO) { /* the two tabs: ACTIONS and MENU */
    p->menu = p->menu == MENU_MAIN ? MENU_ACTIONS : MENU_MAIN;
    p->msel = 0;
  } else if (b == BTN_B || b == BTN_MENU) {
    if (p->menu == MENU_GOTO) {
      p->menu = MENU_MAIN;
      p->msel = MM_GOTO;
    } else p->menu = MENU_CLOSED;
  } else if (b == BTN_A) {
    int row = p->msel;
    if (p->menu == MENU_GOTO) {
      d->layouts[d->layout].tab[d->focus] = goto_tab(p, row);
      p->pick.open = 0;
      p->menu = MENU_CLOSED;
    } else if (p->menu == MENU_ACTIONS) {
      const Action *here[MAX_ACTIONS];
      if (!actions_here(p, here)) return;
      const Action *a = here[row];
      p->menu = MENU_CLOSED;
      run_action(p, a);
    } else switch (main_row(p, row)) {
      case MM_GOTO:
        p->menu = MENU_GOTO;
        p->msel = goto_row(p, cur_tab(p));
        break;
      case MM_RECORD:
        d->rec_toggle = 1;
        p->menu = MENU_CLOSED;
        break;
      case MM_PULSERS:
        desk_toggle_pulsers(d);
        p->menu = MENU_CLOSED;
        break;
      case MM_SWAP: /* a gamepad's button layout (see controller_to_button in main.c); the menu stays open */
        d->setup.pad_swap = !d->setup.pad_swap;
        if (d->setup_apply) d->setup_apply(d, SETUP_SAVE); /* main.c writes setup.txt */
        break;
      case MM_AUDIO: /* the next size up, then round to the smallest; the menu stays open. main.c reopens the output */
        d->setup.audio_buf = d->setup.audio_buf >= AUDIO_BUF_MAX ? AUDIO_BUF_MIN : d->setup.audio_buf * 2;
        if (d->setup_apply) d->setup_apply(d, SETUP_AUDIO);
        break;
      case MM_SCREEN: /* white, amber, green in turn; the menu stays open to see each */
        d->setup.mono = (d->setup.mono + 1) % GFX_MONO_MODES;
        if (d->setup_apply) d->setup_apply(d, SETUP_SAVE);
        break;
      case MM_GLOW: /* phosphor trails and halo (gfx_phosphor, run by main.c); the menu stays open to see it */
        d->setup.glow = !d->setup.glow;
        if (d->setup_apply) d->setup_apply(d, SETUP_SAVE);
        break;
      case MM_BACKDROP: /* the waveform behind the screens (scope_backdrop); the menu stays open to see it */
        d->setup.backdrop = !d->setup.backdrop;
        if (d->setup_apply) d->setup_apply(d, SETUP_SAVE);
        break;
      case MM_TEXT: /* the tablet's picture one scale larger or back (main.c sizes it every frame); stays open */
        d->setup.big_text = !d->setup.big_text;
        if (d->setup_apply) d->setup_apply(d, SETUP_SAVE);
        break;
      case MM_FULL: /* main.c does it and sets d->fullscreen, which ticks the box; stays open. Not saved: --fullscreen decides */
        d->full_toggle = 1;
        break;
      case MM_SWITCH: /* the slide switch (see main.c); the menu stays open */
        d->setup.switch_p3 = !d->setup.switch_p3;
        if (d->setup_apply) d->setup_apply(d, SETUP_SAVE);
        break;
      case MM_SPEED:
        desk_bench_ask(d);
        p->menu = MENU_CLOSED;
        break; /* closed, so the status bar's message shows */
      case MM_HELP:
        p->menu = MENU_CLOSED;
        p->help = 1;
        p->help_top = 0;
        break;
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
    "FX         tape delay, spring or Fezverb,",
    "           level (L2/R2: page)",
    "Buffer     the tape and its voices",
    "Pulsers    four timers that trigger blocks",
    "Sequencer  eight steps",
    "Matrix     modulation routes",
    "Sticks     the left stick and D-pad play;",
    "           A B X Y press pads (Menu: blocks)",
    "Scope      the output waveform",
};
#define HELP_N    ((int)(sizeof HELP_LINES / sizeof *HELP_LINES))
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
  DO_NOTHING,     /* the button is not used here */
  DO_KEY,         /* press the desktop key `key` with the modifiers `mods`, as a keyboard would */
  DO_TEXT,        /* type the character `key` (Space, for example) */
  DO_HELD,        /* Y: held, it makes the D-pad take big steps or select (screen_key's first lines); a tap does nothing */
  DO_WORDS,       /* the editor: open the palette of words, on the number dial if a number chip is selected */
  DO_DELETE_WORD, /* the editor: delete the selected chip, or the one before the gap */
  DO_STEP_UP,     /* CTRL: one step up (a big one with Y held); on a write-only register it also fires it */
  DO_STEP_DOWN,   /* CTRL: one step down */
  DO_PAD          /* STICKS: press pad number `key` (it triggers the blocks in its set) */
} Does;

typedef struct {
  const char *caption; /* the label on the tablet's button; NULL: the button does nothing here */
  const char *hint;    /* the word after the button's letter in the status bar; NULL: left out of the hint */
  Does does;
  int key, mods;
} Rule;

typedef struct {
  int tab, page;    /* the screen, and for DEVICES and FX the page (-1: any) */
  Rule abxy[4];     /* A, B, X, Y */
  const char *more; /* the end of the hint: what the buttons above do not say (pages, for example) */
} ScreenRules;

#define NONE   {NULL, NULL, DO_NOTHING, 0, 0}
#define COARSE {"COARSE", NULL, DO_HELD, 0, 0} /* Y is coarse everywhere, so no hint word */
#define BACK   {"BACK", NULL, DO_KEY, KEY_ESC, 0}
/* on the DEVICES pages and FX, A does the same as X (the hint names only X) */
#define MAIN(cap, word) {cap, NULL, DO_KEY, KEY_ENTER, 0}, NONE, {cap, word, DO_TEXT, ' ', 0}, COARSE

static const ScreenRules SCREEN_RULES[] = {
    {TAB_EDITOR,
     -1,
     {{"WORDS", "words", DO_WORDS, 0, 0},
      {"DELETE", "del", DO_DELETE_WORD, 0, 0},
      {"APPLY", "apply", DO_KEY, KEY_ENTER, MOD_CTRL},
      {"LINE/SEL", "line", DO_HELD, 0, 0}},
     NULL                                                                                                                           },
    {TAB_PATCHES,
     -1,
     {{"LOAD", "load", DO_KEY, KEY_ENTER, 0},
      {"DELETE", "delete", DO_KEY, 'd', MOD_CTRL},
      {"SAVE", "save", DO_KEY, 's', MOD_CTRL},
      {"COARSE", NULL, DO_HELD, 0, 0}},
     NULL                                                                                                                           },
    {TAB_CTRL,
     -1,
     {{"STEP UP", "+", DO_STEP_UP, 0, 0},
      {"STEP DOWN", "-", DO_STEP_DOWN, 0, 0},
      {"UNITS/RAW", "units", DO_KEY, KEY_TAB, 0},
      COARSE},
     NULL                                                                                                                           },
    {TAB_DEVICES, DEV_LORENZ,    {MAIN("RESTART", "restart")},                                                                  NULL},
    {TAB_DEVICES, DEV_CELLULAR,  {MAIN("STEP", "step")},                                                                        NULL},
    {TAB_DEVICES, DEV_TURING,    {MAIN("STEP", "step")},                                                                        NULL},
    {TAB_DEVICES, DEV_QUANTISER, {MAIN("ON/OFF", "on/off")},                                                                    NULL},
    {TAB_FX,      FX_DELAY,      {MAIN("FREEZE", "freeze")},                                                                    NULL},
    {TAB_FX,      FX_SPRING,     {MAIN("TYPE", "type")},                                                                        NULL},
    {TAB_FX,      FX_LEVEL,      {NONE, NONE, NONE, COARSE},                                                                    NULL},
    {TAB_BUFFER,
     -1,
     {{"ADJUST", "adjust", DO_KEY, KEY_ENTER, 0},
      BACK,
      {"TRIGGER", "trigger", DO_TEXT, ' ', 0},
      {"COARSE", NULL, DO_HELD, 0, 0}},
     NULL                                                                                                                           },
    {TAB_PULSERS, -1,            {{"EDIT", "edit", DO_KEY, KEY_ENTER, 0}, BACK, {"TOGGLE", "toggle", DO_TEXT, ' ', 0}, COARSE}, NULL},
    {TAB_SEQ,
     -1,
     {{"CLOCK", "clock", DO_KEY, KEY_ENTER, 0}, BACK, {"ON/OFF", "on/off", DO_TEXT, ' ', 0}, {"SNAP", NULL, DO_HELD, 0, 0}},
     NULL                                                                                                                           },
    {TAB_MATRIX,
     -1,
     {{"PICK", "pick", DO_KEY, KEY_ENTER, 0},
      {"BACK", "back", DO_KEY, KEY_ESC, 0},
      {"DELETE", "delete", DO_KEY, KEY_BACKSPACE, 0},
      COARSE},
     NULL                                                                                                                           },
    {TAB_STICKS,
     -1,
     {{"PAD A", NULL, DO_PAD, 0, 0},
      {"PAD B", NULL, DO_PAD, 1, 0},
      {"PAD X", NULL, DO_PAD, 2, 0},
      {"PAD Y", NULL, DO_PAD, 3, 0}},
     "Dpad play  R2+Dpad set  ABXY pads"                                                                                            },
};

/* The Patches screen's questions (overwrite? delete? a new patch?): A says yes, B no. */
static const ScreenRules QUESTION_RULES = {
    TAB_PATCHES, -1, {{"YES", "yes", DO_KEY, KEY_ENTER, 0}, {"NO", "no", DO_KEY, KEY_ESC, 0}, NONE, NONE},
      NULL
};
/* Any other screen (SCOPE): the buttons do nothing. */
static const ScreenRules NO_RULES = {
    -1, -1, {NONE, NONE, NONE, NONE},
      "Menu: more"
};

#undef NONE
#undef COARSE
#undef BACK
#undef MAIN

static const ScreenRules *rules_here(const Pad *p) {
  int tab = cur_tab(p);
  if (tab == TAB_PATCHES && p->d->pat.mode != PAT_NORMAL) return &QUESTION_RULES; /* (naming has its own keys: name_key) */
  for (int i = 0; i < (int)(sizeof SCREEN_RULES / sizeof *SCREEN_RULES); i++)
    if (SCREEN_RULES[i].tab == tab && (SCREEN_RULES[i].page < 0 || SCREEN_RULES[i].page == page_of(p, tab)))
      return &SCREEN_RULES[i];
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
  int tab = cur_tab(p), shift = held(p, BTN_Y) && tab != TAB_STICKS ? MOD_SHIFT : 0; /* on STICKS, Y is a pad */
  int rep = p->repeating ? MOD_REPEAT : 0; /* a held button's repeat: values step faster (regview_step) */
  switch (b) {
  case BTN_UP: desk_key(d, KEY_UP, shift); return;
  case BTN_DOWN: desk_key(d, KEY_DOWN, shift); return;
  case BTN_LEFT: desk_key(d, KEY_LEFT, shift | rep); return;
  case BTN_RIGHT: desk_key(d, KEY_RIGHT, shift | rep); return;
  case BTN_L2:
    if (tab != TAB_STICKS) desk_text(d, '[');
    return; /* STICKS has no pages: R2 is held for its settings */
  case BTN_R2:
    if (tab != TAB_STICKS) desk_text(d, ']');
    return;
  default: break;
  }
  if (b < BTN_A || b > BTN_Y) return;
  const Rule *r = &rules_here(p)->abxy[b - BTN_A];
  switch (r->does) {
  case DO_NOTHING:
  case DO_HELD: break;
  case DO_KEY: desk_key(d, r->key, r->mods); break;
  case DO_TEXT: desk_text(d, r->key); break;
  case DO_WORDS:
    wordpick_open(&p->pick, 0);
    break; /* on a chip: on the dial for a number, else on the list its word is from */
  case DO_DELETE_WORD: desk_key(d, KEY_BACKSPACE, MOD_CTRL); break; /* the whole word (Ctrl+Backspace: tab_editor.c) */
  case DO_STEP_UP:
    desk_key(d, KEY_RIGHT, shift | rep);
    desk_key(d, KEY_ENTER, 0);
    break; /* Enter fires a write-only register */
  case DO_STEP_DOWN: desk_key(d, KEY_LEFT, shift | rep); break;
  case DO_PAD: fez_pad(d->synth, r->key); break;
  }
}

/* The tablet's help and setup pages (the desktop's F1 and F2; the Brick cannot open them). */
static int desk_page(const Pad *p) { return p->d->help || p->d->setup_open; }

static void page_button(Pad *p, Button b) {
  Desk *d = p->d;
  switch (b) {
  case BTN_UP: desk_key(d, KEY_UP, 0); break;
  case BTN_DOWN: desk_key(d, KEY_DOWN, 0); break;
  case BTN_LEFT: desk_key(d, KEY_LEFT, 0); break;
  case BTN_RIGHT: desk_key(d, KEY_RIGHT, 0); break;
  case BTN_A: desk_key(d, KEY_ENTER, 0); break;
  case BTN_B: desk_key(d, KEY_ESC, 0); break;
  case BTN_X: desk_text(d, ' '); break;
  case BTN_L2: desk_text(d, '['); break;
  case BTN_R2: desk_text(d, ']'); break;
  case BTN_START: desk_fire_gate(d); break;
  default: break;
  }
}

static void press(Pad *p, Button b) {
  Desk *d = p->d;
  if (desk_page(p) || d->tp.mode != TP_CLOSED) {
    page_button(p, b);
    return;
  } /* (the trigger pop-up: the D-pad moves, A or X toggles, B closes) */
  if (p->help) {
    help_key(p, b);
    return;
  }
  if (p->menu != MENU_CLOSED) {
    menu_key(p, b);
    return;
  }
  if (b == BTN_MENU) {
    p->menu = ACTIONS[cur_tab(p)].n ? MENU_ACTIONS : MENU_MAIN;
    p->msel = 0;
    return;
  } /* opens on this screen's actions, if it has any */
  if (b == BTN_SELECT) {
    d->muted = !d->muted;
    return;
  }
  if (b == BTN_VOLU || b == BTN_VOLD) {
    d->synth->master_level = fez_clamp(d->synth->master_level + (b == BTN_VOLU ? 1 : -1) * 1500, 0, 32767);
    say_volume(p);
    return;
  }
  if (b == BTN_L1 || b == BTN_R1) {
    p->pick.open = 0;
    if (d->pat.mode == PAT_NAMING) desk_key(d, KEY_ESC, 0); /* leaving the Patches tab drops an unfinished name */
    desk_key(d, b == BTN_R1 ? ']' : '[', MOD_CTRL);
    return;
  }
  if (cur_tab(p) == TAB_PATCHES && d->pat.mode == PAT_NAMING) {
    name_key(p, b);
    return;
  }
  if (picking(p)) {
    pick_button(p, b);
    return;
  }
  if (b == BTN_START) {
    desk_fire_gate(d);
    return;
  }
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
  int i = (int)b - BTN_A; /* 0 to 3: A B X Y */
#define CAPS(a, b_, x, y)                                                                                                   \
  do {                                                                                                                      \
    static const char *const c[4] = {a, b_, x, y};                                                                          \
    return c[i];                                                                                                            \
  } while (0)
  if (d->setup_open) CAPS("USE", "CLOSE", "MODE", NULL);
  if (d->help) CAPS(NULL, "CLOSE", NULL, NULL);
  if (d->tp.mode != TP_CLOSED) CAPS("TOGGLE", "DONE", "TOGGLE", NULL);
  if (p->help) CAPS("CLOSE", "CLOSE", NULL, NULL);
  if (p->menu == MENU_GOTO) CAPS("CHOOSE", "BACK", NULL, NULL);
  if (p->menu != MENU_CLOSED) CAPS("CHOOSE", "CLOSE", NULL, NULL);
  if (cur_tab(p) == TAB_PATCHES && d->pat.mode == PAT_NAMING) CAPS("ADD", "DELETE", "SAVE", "CANCEL");
  if (picking(p) && p->pick.reg >= 0) CAPS("SET", "CLOSE", NULL, NULL);
  if (picking(p)) CAPS("INSERT", "CLOSE", "APPLY", "DELETE");
#undef CAPS
  return i >= 0 && i < 4 ? rules_here(p)->abxy[i].caption : NULL; /* an ordinary screen: its row in SCREEN_RULES */
}

/* The current screen's deck buttons: their labels, and how many. */
int pad_deck_actions(const Pad *p, const char **labels, int max) {
  const Action *here[MAX_ACTIONS];
  int all = actions_here(p, here), n = 0;
  for (int i = 0; i < all && n < max; i++)
    if (here[i]->deck) labels[n++] = here[i]->deck;
  return n;
}

/* Do the n-th of them, as choosing it in the menu would. */
void pad_deck_action(Pad *p, int n) {
  const Action *here[MAX_ACTIONS];
  int all = actions_here(p, here);
  for (int i = 0; i < all; i++)
    if (here[i]->deck && n-- == 0) {
      run_action(p, here[i]);
      return;
    }
}

/* Straight to a screen, tidying up what L1/R1 tidy up. */
void pad_goto(Pad *p, int tab) {
  Desk *d = p->d;
  p->pick.open = 0;
  if (d->pat.mode == PAT_NAMING) desk_key(d, KEY_ESC, 0); /* leaving the Patches tab drops an unfinished name */
  d->layouts[d->layout].tab[d->focus] = tab;
}

/* The tablet's menu is one list: this screen's actions, then the MENU tab's rows, without "Go to screen" (the deck has
   PAGE), "Button help" (it describes the Brick's buttons) and "Close". Choosing one goes through menu_key, so it does
   exactly what the handheld's menu does. */
static int tablet_row(const Pad *p, int mm) { return mm != MM_GOTO && mm != MM_HELP && mm != MM_CLOSE && main_shown(p, mm); }

/* The k-th of those MENU tab rows as an MM_ number, or MM_COUNT past the last. */
static int tablet_main(const Pad *p, int k) {
  for (int mm = 0; mm < MM_COUNT; mm++)
    if (tablet_row(p, mm) && k-- == 0) return mm;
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
  return i < n ? here[i]->label : i == n ? "Setup" : main_label(p, tablet_main(p, i - n - 1));
}

int pad_menu_is_quit(const Pad *p, int i) {
  const Action *here[MAX_ACTIONS];
  int n = actions_here(p, here);
  return i > n && tablet_main(p, i - n - 1) == MM_QUIT;
}

int pad_menu_choose(Pad *p, int i) {
  const Action *here[MAX_ACTIONS];
  int n = actions_here(p, here);
  if (i == n) {
    p->pick.open = 0;
    desk_setup_open(p->d);
    return 0;
  }
  if (i > n && tablet_main(p, i - n - 1) == MM_SPEED) { /* the handheld closes its menu to show the message; the */
    desk_bench_ask(p->d);
    return 1; /* deck's covers nothing, and its button shows the score */
  }
  if (i < n) {
    p->menu = MENU_ACTIONS;
    p->msel = i;
  } else {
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
  p->y_alone = 0; /* so the release is not taken for a tap */
}

/* ---------------------------------------------------------------- set-up, repeat, input */

void pad_init(Pad *p, Desk *d) {
  memset(p, 0, sizeof *p); /* the sticks' pots start at 0, which is where a stick rests */
  p->d = d;
  p->menu = MENU_CLOSED;
  wordpick_init(&p->pick, d);
}

/* On the STICKS screen, with nothing open over it and R2 not held, the D-pad plays (desk_gamepad_dpad) instead of moving. */
static int dpad_plays(const Pad *p, Button b) {
  if (b != BTN_UP && b != BTN_DOWN && b != BTN_LEFT && b != BTN_RIGHT) return 0;
  if (p->dpad_edits) return 0;
  return cur_tab(p) == TAB_STICKS && p->menu == MENU_CLOSED && !p->help && !p->pick.open && p->d->tp.mode == TP_CLOSED &&
         !held(p, BTN_R2); /* (the trigger pop-up: the D-pad moves in it) */
}

/* The d-pad repeats when held; so do A and B on the Control screen, where they step a value. */
static int repeatable(const Pad *p, Button b) {
  if (p->menu != MENU_CLOSED || p->help || p->pick.open || desk_page(p) ||
      p->d->tp.mode != TP_CLOSED) /* (the trigger pop-up: a held A must not keep toggling) */
    return b == BTN_UP || b == BTN_DOWN || b == BTN_LEFT || b == BTN_RIGHT;
  if (b == BTN_UP || b == BTN_DOWN || b == BTN_LEFT || b == BTN_RIGHT)
    return !dpad_plays(p, b); /* a held note does not repeat */
  if (b < BTN_A || b > BTN_Y) return 0;
  Does does = rules_here(p)->abxy[b - BTN_A].does;
  return does == DO_STEP_UP || does == DO_STEP_DOWN; /* CTRL's A and B, held, keep stepping */
}

void pad_button(Pad *p, Button b, int down) {
  if (dpad_plays(p, b) || (!down && cur_tab(p) == TAB_STICKS &&
                           (p->d->stick.dpad & (b == BTN_UP      ? DPAD_UP
                                                : b == BTN_RIGHT ? DPAD_RIGHT
                                                : b == BTN_DOWN  ? DPAD_DOWN
                                                : b == BTN_LEFT  ? DPAD_LEFT
                                                                 : 0)))) {
    int bit = b == BTN_UP ? DPAD_UP : b == BTN_RIGHT ? DPAD_RIGHT : b == BTN_DOWN ? DPAD_DOWN : DPAD_LEFT;
    if (down) p->held |= 1u << b;
    else p->held &= ~(1u << b);
    desk_gamepad_dpad(p->d, bit,
                      down); /* (a release always reaches it, even with R2 held by then, or the note would hang) */
    return;
  }
  if (!down) {
    p->held &= ~(1u << b);
    /* A tap of Y in the editor (down and up with nothing pressed between) starts a new line at the cursor; Y held with
       the D-pad still selects. The tap acts on release, because only then is it known that no D-pad press came. */
    if (b == BTN_Y && p->y_alone && cur_tab(p) == TAB_EDITOR && !p->pick.open && !p->help && !desk_page(p) &&
        p->menu == MENU_CLOSED)
      desk_key(p->d, KEY_ENTER, 0);
    if (b == BTN_Y) p->y_alone = 0;
    return;
  }
  if (held(p, b)) return; /* the operating system's own key repeat: ignore, we do our own */
  p->y_alone = b == BTN_Y && cur_tab(p) == TAB_EDITOR && !p->pick.open && !p->help && !desk_page(p) &&
               p->menu == MENU_CLOSED; /* any other press while Y is down makes Y a Shift, not a tap */
  p->held |= 1u << b;
  press(p, b);
  p->repeat_at[b] = p->d->now_ms + 380;
}

void pad_tick(Pad *p) {
  p->d->hint_override = tab_hint(p); /* the status bar's button hints for whatever is on screen now */
  /* While the palette is open in the editor, the status line's help is the highlighted word's, not the word at the
     editor's cursor. Reference shows that help in its own box, so there the status line has none. */
  p->d->help_override = NULL;
  if (picking(p) && p->pick.reg < 0) {
    if (p->pick.ref) p->pick_help[0] = '\0';
    else wordpick_help(&p->pick, p->pick_help, sizeof p->pick_help);
    p->d->help_override = p->pick_help;
  }
  for (int b = 0; b < BTN_COUNT; b++)
    if (held(p, (Button)b) && repeatable(p, (Button)b) && p->d->now_ms >= p->repeat_at[b]) {
      p->repeating = 1;
      press(p, (Button)b);
      p->repeating = 0; /* marked, so a held value steps faster than a tap */
      p->repeat_at[b] = p->d->now_ms + 70;
    }
}

/* ---------------------------------------------------------------- drawing the overlays */

static const char *tab_hint(const Pad *p) {
  const Desk *d = p->d;
  if (p->help) return "B close";
  if (p->menu == MENU_GOTO) return "A choose  B back";
  if (p->menu != MENU_CLOSED) return "L/R tab  A choose  B close";
  if (cur_tab(p) == TAB_PATCHES && d->pat.mode == PAT_NAMING) return "L/R letter  A add  B del  X ok  Y no";
  if (picking(p)) return wordpick_hint(&p->pick);
  return screen_hint(p);
}

/* The menus: a pop-up box (frame, outline, shadow) with a header, then one row per entry, the chosen row inverted. The header of
   the main and screen menus is two tabs (the screen's own actions, and MENU); the go-to list has a title instead. */
static void draw_menu(Pad *p) {
  Desk *d = p->d;
  Canvas *cv = &d->cv;
  UiPage u;
  ui_begin(&u, d, 0, 0, cv->w, cv->h);
  int s = u.s, ih = ui_popup_item_h(&u), n = menu_rows(p), head = (p->menu == MENU_GOTO ? ih : ui_tab_h(&u, 1)) + 2 * s;
  int room = (cv->h - desk_status_height(d) - 4 * s - head - 4 * s) / ih; /* rows that fit above the status line */
  int vis = n < 12 ? n : 12;
  if (vis > room) vis = room;
  if (vis < 1) vis = 1;
  int w = 150 * s, h = head + vis * ih + 4 * s;
  UiRect r = {(cv->w - w) / 2, 2 * s, w, h};
  p->menu_top = fez_clamp(p->msel - vis / 2, 0, n - vis);
  ui_popup_frame(&u, r);
  if (p->menu == MENU_GOTO) {
    gfx_text(cv, r.x + 4 * s, r.y + 3 * s, "GO TO SCREEN", s, gfx_colour(COL_FG));
  } else { /* two tabs; the open one is lit */
    const char *names[2] = {desk_tab_name(cur_tab(p)), "MENU"};
    UiTabs tabs;
    u.x = r.x + 2 * s;
    u.w = r.w - 4 * s;
    u.y = r.y + 2 * s;
    ui_sub_tabs(&u, names, 2, p->menu == MENU_ACTIONS ? 0 : 1, &tabs);
    if (p->menu == MENU_MAIN) { /* on the MENU tab: which FEZ this is, at the right, on the strip */
      const char *v = "v" FEZ_VERSION;
      gfx_text(cv, r.x + r.w - 4 * s - (int)strlen(v) * u.cw, tabs.y + (tabs.h - 8 * s) / 2, v, s, gfx_colour(COL_BG));
    }
  }
  for (int i = 0; i < vis; i++) {
    int row = p->menu_top + i;
    UiRect line = {r.x + 2 * s, r.y + head + 2 * s + i * ih, r.w - 4 * s, ih};
    ui_item(&u, line, pad_caps(menu_label(p, row)), row == p->msel);
  }
}

/* Naming a patch: a pop-up above the status line with the name so far, and the letter picker under it, the chosen letter boxed. */
static void draw_name(Pad *p) {
  Desk *d = p->d;
  Canvas *cv = &d->cv;
  UiPage u;
  ui_begin(&u, d, 0, 0, cv->w, cv->h);
  int s = u.s, w = cv->w - 8 * s, h = 46 * s, x = 4 * s, y = cv->h - desk_status_height(d) - h - 2 * s;
  UiRect r = {x, y, w, h};
  ui_popup_frame(&u, r);
  gfx_text(cv, x + 4 * s, y + 4 * s, "SAVE PATCH AS", s, gfx_colour(COL_DIM));
  char buf[PATCH_NAME_MAX + 2];
  snprintf(buf, sizeof buf, "%s_", d->pat.name);
  gfx_text(cv, x + 4 * s, y + 15 * s, buf, s, gfx_colour(COL_FG));
  /* the picker: the letter under the cursor in the middle, its neighbours either side */
  for (int k = -8; k <= 8; k++) {
    int i = (p->letter + k + NLETTERS * 4) % NLETTERS;
    char c[2] = {LETTERS[i] == ' ' ? '_' : LETTERS[i], 0};
    gfx_text(cv, x + w / 2 - 2 * s + k * 10 * s, y + 30 * s, c, s, gfx_colour(k == 0 ? COL_FG : COL_DIM));
  }
  UiRect box = {x + w / 2 - 5 * s, y + 28 * s, 11 * s, 11 * s};
  ui_box(&u, box);
}

/* The button help: a page of text over the screen, headings in a group rule, the rest in the ink. */
static void draw_help(Pad *p) {
  Desk *d = p->d;
  Canvas *cv = &d->cv;
  UiPage u;
  ui_begin(&u, d, 0, 0, cv->w, cv->h);
  int s = u.s;
  UiRect r = {4 * s, 2 * s, cv->w - 8 * s, cv->h - desk_status_height(d) - 4 * s};
  ui_popup_frame(&u, r);
  for (int i = 0; i < HELP_ROWS && p->help_top + i < HELP_N; i++) {
    const char *l = HELP_LINES[p->help_top + i];
    int head =
        l[0] >= 'A' && l[0] <= 'Z' && l[1] >= 'A' && l[1] <= 'Z'; /* a line that starts with two capitals is a heading */
    UiRect line = {r.x + 4 * s, r.y + 6 * s + i * 10 * s, r.w - 8 * s, 10 * s};
    if (head) {
      UiPage g = u;
      g.x = line.x;
      g.w = line.w;
      g.y = line.y;
      g.pitch = line.h;
      ui_group(&g, l, NULL);
    } else gfx_text(cv, line.x, line.y + s, l, s, gfx_colour(COL_FG));
  }
}

/* A question with two answers, in the middle of the screen: "Start a blank patch?" and the like. A is yes and B is no, as the hint line says. */
static void draw_confirm(Pad *p) {
  Desk *d = p->d;
  Canvas *cv = &d->cv;
  const char *title, *line1, *line2; /* set by the switch below, which returns for any other mode */
  char buf[PATCH_NAME_MAX + 8];
  switch (d->pat.mode) {
  case PAT_CONFIRM_NEW:
    title = "START A BLANK PATCH?";
    line1 = "This patch will be discarded.";
    line2 = "";
    break;
  case PAT_CONFIRM_DELETE:
    title = "DELETE PATCH?";
    snprintf(buf, sizeof buf, "\"%.30s\"", d->pat.name);
    line1 = buf;
    line2 = "";
    break;
  case PAT_CONFIRM_LOAD:
    title = "LOAD PATCH?";
    line1 = "Unsaved changes!";
    line2 = "";
    break;
  case PAT_CONFIRM_OVERWRITE:
    title = "REPLACE PATCH?";
    snprintf(buf, sizeof buf, "\"%.30s\"", d->pat.name);
    line1 = buf;
    line2 = "";
    break;
  default: return;
  }
  UiPage u;
  ui_begin(&u, d, 0, 0, cv->w, cv->h);
  int s = u.s, w = 192 * s, h = 64 * s, x = (cv->w - w) / 2, y = (cv->h - h) / 2;
  UiRect r = {x, y, w, h};
  ui_popup_frame(&u, r);
  gfx_text(cv, x + 8 * s, y + 6 * s, title, s, gfx_colour(COL_FG));
  gfx_text(cv, x + 8 * s, y + 20 * s, line1, s, gfx_colour(COL_FG));
  gfx_text(cv, x + 8 * s, y + 30 * s, line2, s, gfx_colour(COL_DIM));
  /* the two answers, drawn alike as the buttons they are: neither is selected, as Left/Right does not choose */
  UiRect yes = {x + 12 * s, y + 44 * s, 80 * s, 14 * s}, no = {x + 100 * s, y + 44 * s, 80 * s, 14 * s};
  ui_button(&u, yes, "A  Yes", 0);
  ui_button(&u, no, "B  No", 0);
}

void pad_draw(Pad *p) {
  Desk *d = p->d;
  gfx_unclip(&d->cv);
  if (p->help) draw_help(p);
  else if (cur_tab(p) == TAB_PATCHES && d->pat.mode == PAT_NAMING) draw_name(p);
  else if (cur_tab(p) == TAB_PATCHES && d->pat.mode != PAT_NORMAL) draw_confirm(p);
  else if (picking(p)) wordpick_draw(&p->pick, 1, p->pick.ref ? 7 : 4); /* Reference: taller, with the help */
  if (p->menu != MENU_CLOSED) draw_menu(p);
}
