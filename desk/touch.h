/* The tablet's touch deck (`fez --tablet`): a portrait screen with the handheld's screens on top and a deck of touch
   controls underneath. The screens are the handheld's own (desk.c and pad.c); this file only draws the deck and turns
   fingers into the same calls the buttons make.

   The DAP (`fez --dap`, a music player with a touch screen and no buttons) is the same idea made smaller: the handheld's
   screens exactly as the handheld has them, tab bar and menu included, over one deck that is just the handheld's buttons.

   There is no SDL here. The shell (main.c) turns its events into finger down / move / up, in pixels of the whole
   picture, and gives this file the part of the picture below the screen to draw in.
   Call every function that changes anything with the audio callback locked out, like the desk's own. */
#ifndef FEZ_TOUCH_H
#define FEZ_TOUCH_H

#include "pad.h"

enum { DECK_PLAY, DECK_EDIT, DECK_DAP, DECK_PAGES }; /* DAP: the DAP's only page; the other two are the tablet's */

/* What a control is. `arg` in TouchCtl says which one: the page, the slider (0..7), the pad (0..3), the screen (a TAB_
   number, or -1 for MENU), the screen's n-th action (-1: the note that there are none) or the handheld Button. */
typedef enum {
  CTL_PAGE,
  CTL_SLIDER,
  CTL_PAD,
  CTL_GATE,
  CTL_MUTE,
  CTL_BANK,
  CTL_PULSERS,
  CTL_SCREEN,
  CTL_ACTION,
  CTL_BUTTON,
  /* the editor's deck: arg is the word list, the word in it, the register group, the register, the octave (1..5), the
     semitone, the common number or the keypad key (0..9, KEY_RUB, KEY_PUT); TOKEN is 0 for @ and 1 for ! */
  CTL_UNDO,
  CTL_LIST,
  CTL_WORD,
  CTL_GROUP,
  CTL_REG,
  CTL_OCTAVE,
  CTL_NOTE,
  CTL_PRESET,
  CTL_KEY,
  CTL_NUMBER,
  CTL_SHIFT,
  CTL_NEWLINE,
  CTL_TOKEN,
  CTL_DROP,
  CTL_MENU,
  CTL_QUIT,
  CTL_CIRCLE,
  CTL_RUNS,
  CTL_TRIG,
  CTL_GO,
  CTL_DRAG,
  CTL_SAVE
} CtlKind; /* DROP: the PAGE button; MENU: the menu's n-th row; QUIT: 0 no, 1 yes, 2 the question;
                              RUNS: the editor's TRIGGERS button (it opens the trigger pop-up, a row of TRIG over itself);
                              TRIG: one cell of the trigger pop-up, shown on the deck (arg: the cell, see trigpick.c);
                              CIRCLE is not on the deck: the STICKS screen's circle (x, y its centre in the picture, w its radius);
                              nor is DRAG: a finger dragging a CTRL bar (x, y where it landed; see desk_drag) */
enum { KEY_RUB = 10, KEY_PUT = 11 };
enum { DROP_NONE, DROP_PAGES, DROP_MENU, DROP_QUIT };

typedef struct {
  CtlKind kind;
  int arg, x, y, w, h;
} TouchCtl; /* x, y: from the deck's top left corner */

#define TOUCH_CTLS    128 /* the most controls a deck page may have */
#define TOUCH_FINGERS 10

typedef struct {
  int down;     /* 1 while this finger is on the glass */
  long long id; /* the shell's number for it */
  int has;      /* 1: it landed on a control, `ctl`, and stays with it until it lifts */
  TouchCtl ctl;
} TouchFinger;

typedef struct {
  Desk *d;
  Pad *pad;
  Canvas cv;      /* the deck's own rows of the picture */
  int top;        /* the picture row where the deck starts (the screen's height) */
  int page, bank; /* the tablet: DECK_PLAY or DECK_EDIT; bank 0: sliders are MP0..7, bank 1: MP8..15 */
  uint32_t *pixels;
  int w, h;                /* the whole picture */
  int list, group, octave; /* the editor's deck: the word list showing, the register group and the octave chosen */
  int number, keyed;       /* the keypad: the number so far, and whether any key has made it (0: the display is empty) */
  int drop;                /* what is open over the EDIT deck: one of the DROP_ values */
  TouchFinger finger[TOUCH_FINGERS];
} Touch;

/* The size of the whole picture for a screen of screen_w x screen_h real pixels. */
int touch_scale(int screen_w, int screen_h,
                int big); /* how many whole times 600 fits in the short side, at least 1; big: one more if it fits */
void touch_size(int screen_w, int screen_h, int big, int *w, int *h);
/* The editor's own deck is showing: EDIT, on the editor, with no menu or palette open on the screen above. */
int touch_coding(const Touch *t);
/* Call once a frame after pad_tick, before drawing: the screen and deck split follows what is showing. */
void touch_tick(Touch *t);

/* The DAP's picture for a screen of screen_w x screen_h real pixels (720x1280: 360x640, drawn at 2). */
void dap_size(int screen_w, int screen_h, int *w, int *h);

void touch_init(Touch *t, Desk *d, Pad *pad);     /* the tablet */
void touch_init_dap(Touch *t, Desk *d, Pad *pad); /* or the DAP */
/* The whole picture (w x h): the desk gets the top rows, the deck the rows below. Call again when the size changes. */
void touch_set_canvas(Touch *t, uint32_t *pixels, int w, int h);

/* The page showing: on the DAP its one page; on the tablet the one chosen, except that EDIT is shown while the handheld's menu or a question is open. */
int touch_page(const Touch *t);
/* The controls of a page for the deck as it is now; returns how many. Drawing and hit testing both use this. */
int touch_layout(const Touch *t, int page, TouchCtl *out);
/* A control's label, which may be two lines ("\n"), or "" for none. */
const char *touch_label(const Touch *t, const TouchCtl *c);

/* A finger (or the mouse) landed, moved or lifted. x, y: pixels of the whole picture. */
void touch_down(Touch *t, long long id, int x, int y);
void touch_move(Touch *t, long long id, int x, int y);
void touch_up(Touch *t, long long id);
void touch_release_all(Touch *t); /* the window lost focus, or the deck changed: let go of everything */

void touch_draw(Touch *t);

#endif
