/* The handheld's controls. The Brick has a D-pad, A B X Y, four shoulder buttons, Start, Select and Menu, and no
   keyboard. A Pad sits in front of the desktop UI (desk.c) and turns those buttons into the keys the desktop tabs
   already understand, so the handheld shows exactly the screens the desktop shows, at 256x192. It adds the three
   things a keyboard did that buttons cannot: a menu, the palette of words for the code editor (wordpick.c, which the
   desktop's F3 shares; a program is built by picking words, not typing them) and a letter picker for naming a patch.

   The button map, in short:
     L1 / R1    previous / next screen            L2 / R2   previous / next page inside a screen
     D-pad      move                              Y held    coarse steps, or select (Shift)
     A / B / X  per screen: see SCREEN_RULES in pad.c, and the menu's Help page
     Start      fire the gate                     Select    mute
     Menu       the menu                          Vol +/-   master volume
   Call every function with the audio callback locked out, like the desk's own. */
#ifndef FEZ_PAD_H
#define FEZ_PAD_H

#include "desk.h"
#include "wordpick.h"

typedef enum {
  BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_A, BTN_B, BTN_X, BTN_Y,
  BTN_L1, BTN_R1, BTN_L2, BTN_R2, BTN_START, BTN_SELECT, BTN_MENU, BTN_VOLU, BTN_VOLD, BTN_COUNT
} Button;

typedef struct Pad {
  Desk *d;
  unsigned held;                       /* bit n is set while button n is down */
  double repeat_at[BTN_COUNT];         /* when a held button next repeats (now_ms) */
  int repeating;                       /* set while pad_tick replays a held button: its Left/Right carry MOD_REPEAT */
  int menu, msel, menu_top;            /* menu level (-1 closed, 0 main, 1 go to screen, 2 tab actions), the highlighted row, first row shown */
  int help, help_top;                  /* the button help page is open; its scroll */
  WordPick pick;                       /* the editor's palette of words (A in the editor, or the menu's Reference) */
  char pick_help[512];                 /* the highlighted word's help, for the status line while the palette is open */
  int letter;                          /* the patch-name letter picker: index into the letters */
  int dpad_edits;                      /* the tablet (its STICKS circle plays): on STICKS the D-pad moves and changes the settings */
  int y_alone;                         /* Y is down and nothing else has been pressed since: letting go of it is a tap (a new line in the editor) */
} Pad;

void pad_init(Pad *p, Desk *d);
void pad_button(Pad *p, Button b, int down);   /* a button went down (1) or up (0) */
/* An analogue stick moved. axis: 0 left X, 1 left Y, 2 right X, 3 right Y (SDL's numbering); raw: -32768..32767.
   Each axis is modulation pot MP0..MP3: centre is 16384, a push one way raises it, the other lowers it (up is up). */
void pad_stick(Pad *p, int axis, int raw);
void pad_tick(Pad *p);                         /* key repeat for held buttons; call once a frame, after desk_tick */
void pad_draw(Pad *p);                         /* after desk_draw: the menu, palette, picker and help page, and the status hint */

/* For the tablet's touch deck (touch.c), which presses the buttons above and also needs to know what they do. */
int pad_overlay(const Pad *p);                 /* the menu, help page, a question or the name picker is open */
const char *pad_caption(const Pad *p, Button b);   /* BTN_A..BTN_Y: what it does now, or NULL */
int pad_deck_actions(const Pad *p, const char **labels, int max);   /* this screen's extra actions: how many, and their labels */
void pad_deck_action(Pad *p, int n);           /* do one of them */
void pad_goto(Pad *p, int tab);                /* show a screen */
const char *pad_caps(const char *s);           /* a menu row as it is drawn (a shared buffer: use it at once) */
int pad_menu_count(const Pad *p);              /* the menu as one list: this screen's actions, then the general ones */
const char *pad_menu_label(const Pad *p, int i);
int pad_menu_is_quit(const Pad *p, int i);     /* that row is Quit, so a touch screen can ask first */
int pad_menu_choose(Pad *p, int i);            /* do it; 1: a checkbox or setting, so a menu should stay open */
void pad_shift(Pad *p, int down);              /* Y held as Shift: unlike pad_button, letting go never starts a new line */
/* (the deck's own word buttons read the palette's lists from p->pick: see wordpick.h) */

#endif
