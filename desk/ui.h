/* The UI toolkit: the controls every FEZ page is built from, drawn in one style (black ground, one ink, shaded panels).

   A page is laid out top to bottom with a UiPage: begin it on a box, then add groups and rows. Each row is a label on the
   left, a control in the middle and a value on the right; the columns are the same for every row of the page, so every
   bar, meter and selector on it ends at the same x. The functions draw at once (there is no list of widgets to keep in
   step with the synth): a tab calls them from its draw function every frame, as it draws today.

       UiPage p;
       ui_begin_view(&p, v);                                  the tab's area
       ui_group(&p, "DELAY", NULL);                           a heading with a dotted rule
       UiRect r = ui_row(&p, "TIME", "126 ms", UI_SEL);       a row: label, value, and where its control goes
       ui_bar(&p, r, 0.3, UI_NO_NOW, 0);                     the control, drawn into that place

   Every size here is at text scale 1 and is multiplied by the scale (p->s), lines included, so a page at scale 2 looks
   like the same page at twice the size. Only these colours are used: COL_FG (the ink: text, outlines, fills), COL_DIM
   (help, disabled rows), COL_LINE (dotted rules), COL_PNL (the shade behind pictures) and COL_BG (the ground). A thing
   that is selected or on is drawn inverted (ground on ink), so it reads the same in every theme.

   The toolkit only draws. Where a control landed (the UiRect a row returns) is the tab's to remember for a finger, as
   the tabs do now (Desk.list, Desk.drag); ui_selector_cell and ui_block_cell say where each part of a control is. */
#ifndef FEZ_UI_H
#define FEZ_UI_H

#include "desk.h"

typedef struct {
  int x, y, w, h;
} UiRect;

/* A place just drawn, kept for a finger (Hit, desk.h), and whether pixel x, y is in one (never, if it was not drawn). */
Hit ui_hit(UiRect r);
int ui_hit_in(const Hit *h, int x, int y);

/* A row's state: plain, selected (its label inverted), or disabled (the whole row dim). */
enum { UI_PLAIN = 0, UI_SEL = 1, UI_OFF = 2 };
#define UI_FLASH                                                                                                            \
  4 /* OR it into a state: the label shows the other way round for a moment (a pulser firing); a selected row flashes to plain */

typedef struct {
  Desk *d;
  Canvas *cv;
  int s;                /* the text scale */
  int cw, ch;           /* a character cell's width and a text row's height, in pixels */
  int x, w;             /* the page's box, across */
  int y, bottom;        /* where the next row goes, and the box's bottom */
  int pitch;            /* a row's height: a text row and a little air, or a finger's height on the tablet */
  int ctl_h;            /* a control's height inside its row */
  int label_x, label_w; /* the label column (labels are right-aligned in it, and end in a colon) */
  int ctl_x, ctl_w;     /* the control column */
  int value_x, value_w; /* the value column (values are right-aligned in it) */
  int ink;              /* the colour the next control draws in: COL_FG, or COL_DIM in a disabled row (set by ui_row) */
} UiPage;

/* ---- laying out a page */
void ui_begin(UiPage *p, Desk *d, int x, int y, int w, int h); /* a page in this box; columns to suit the screen */
void ui_begin_on(UiPage *p, Desk *d, Canvas *cv, int scale, int x, int y, int w,
                 int h);                /* the same, drawing on another canvas at its own scale (the tablet's deck) */
void ui_begin_view(UiPage *p, View *v); /* the same, on a tab's view */
void ui_columns(UiPage *p, int label_cols,
                int value_cols); /* other column widths, in characters (MATRIX: 15 for "SRC -> DEST") */
void ui_fit_labels(UiPage *p, const char *const labels[],
                   int n);        /* shrink the label column to the longest of these (plus its colon) */
void ui_gap(UiPage *p);           /* one text row of space (between groups) */
UiRect ui_take(UiPage *p, int h); /* the page's full width, h pixels tall, for a panel or a picture */
void ui_rule(
    UiPage *p, int x, int y, int len,
    int vertical); /* a dotted line in COL_LINE (the group headings' rule, with no name), len pixels from (x, y) across or down */
void ui_group(UiPage *p, const char *name,
              const char *note); /* a group heading: name, dotted rule, note (or NULL) at the right */
UiRect ui_row(UiPage *p, const char *label, const char *value,
              int state); /* draws the label and value; returns the control's place */

/* A row whose label is a pair, "A > B" (a modulation route: source > destination), right-aligned in the label column
   and cut to fit it. lit is 1 or 2 to show A or B inverted (the cell the cursor is on), 0 for neither. value as in ui_row.
   *b_x is where B starts, so a finger can tell the two apart. Returns the control's place. */
UiRect ui_row_pair(UiPage *p, const char *a, const char *b, int lit, const char *value, int *b_x);

/* ---- controls, each drawn into the place a row gave it (or any UiRect) */
#define UI_NO_NOW (-2.0) /* a bar with no modulation to show */
void ui_bar(UiPage *p, UiRect r, double value, double now,
            int bipolar); /* a value you set: 0..1, or -1..1 filled from the centre if
                                                                         bipolar; now (same range) ticks where modulation has it, or UI_NO_NOW */
void ui_span_bar(
    UiPage *p, UiRect r, double from, double to,
    double
        now); /* a stretch of a loop (a full one shows a gap where it starts): the fill runs from..to (0..1; either may spill past an end,
                                                                         and it then carries on from the other end), a tick at now (0..1) or UI_NO_NOW */
void ui_item(UiPage *p, UiRect r, const char *text,
             int selected); /* one entry of a list: its text from the left (cut to fit), inverted when selected */
void ui_lines(
    UiPage *p, UiRect r, char lines[][64], const int *dim, int n,
    double
        since_ms); /* lines of text (dim[i]: the dim ink) in r; too many scroll by themselves, starting at the top at since_ms */
int ui_lines_h(const UiPage *p); /* one line's height */
void ui_text(
    UiPage *p, UiRect r,
    const char *
        text); /* plain text in the ink, centred up and down in r and starting at its left (a row's words in place of a control) */
void ui_meter(UiPage *p, UiRect r, double value, double now, int bipolar); /* a value you only read: the same, filled with a
                                                                         checker; now: a second reading as a tick, or UI_NO_NOW */
void ui_selector(UiPage *p, UiRect r, const char *const names[], int n,
                 unsigned chosen);                                /* buttons in a strip; bit i of chosen fills button i */
UiRect ui_selector_cell(const UiPage *p, UiRect r, int n, int i); /* where button i of a selector is */
void ui_blocks(UiPage *p, UiRect r, int n, const char *const labels[], unsigned on,
               int cursor); /* n square cells (labels NULL: 0..F); cursor -1 for none */
void ui_semitones(UiPage *p, UiRect r,
                  unsigned mask); /* twelve cells, 0..11 semitones above the root, filled where bit k of mask is set */
void ui_block_dots(Canvas *cv, int scale, int x, int y, int h, unsigned set,
                   int on_colour); /* the 8x2 dots of a set, left at x, centred in h; off dots COL_LINE */
void ui_block_set(UiPage *p, int x, int y, int h,
                  unsigned set);     /* a set of blocks shown as a value: 8x2 small dots (the ink for on) */
int ui_block_set_w(const UiPage *p); /* how wide that is */
void ui_block_marks(
    UiPage *p, UiRect r, int n, unsigned on, unsigned changed,
    unsigned fired); /* the editor's marks on 0..F cells: a square top right (changed), the ground pulsed (just ran) */
UiRect ui_block_cell(const UiPage *p, UiRect r, int n, const char *const labels[],
                     int i); /* where cell i of a row of blocks is */
int ui_blocks_width(const UiPage *p, int n,
                    const char *const labels[]); /* how wide n cells are (cells widen for long labels) */
/* The waveform panels of FX DELAY and BUFFER TAPE. On a desktop page with the room, both are this tall, so turning from
   one tab to the other does not change their size. 0: no shared height (the handheld, or a short tile), and each page fits
   its own. Call it before anything but the sub-tabs is drawn. */
#define UI_WAVE_MAX_ROWS 20 /* text rows: a panel never grows past this */
int ui_wave_height(const UiPage *p);
UiRect ui_checkbox(UiPage *p, int x, UiRect row, int on); /* a square box at x, centred in the row; returns where it went */
void ui_button(UiPage *p, UiRect r, const char *label, int pressed);
void ui_vslider(UiPage *p, UiRect r, double value,
                int lit); /* a vertical bar filled from the bottom, 0..1; its outline doubled when lit */
void ui_caption(UiPage *p, UiRect r, const char *text,
                int dim);            /* text centred in r (a name under a slider); dim: the dim ink */
void ui_cursor(UiPage *p, UiRect r); /* a ring just outside r, for the cell of a row the cursor is on (a bar, a box) */
/* Styles of text for code (the editor): the plain ink, the dim ink, or inverted (ground on an ink box, for the word under the cursor
   and a selection). */
/* UI_T_MID is a shade between the ink and dim, for the CODE only (number literals and note names in the editor): pages keep to
   the five colours COL_FG, COL_DIM, COL_LINE, COL_PNL and COL_BG. */
enum { UI_T_PLAIN, UI_T_DIM, UI_T_INVERT, UI_T_MID };
void ui_glyphs(UiPage *p, int x, int y, int h, const char *text,
               int style); /* text at x, centred in a row h tall at y; every character is a cell wide */
void ui_underline(UiPage *p, int x, int y, int h,
                  int n); /* a line under n characters of a row drawn by ui_glyphs at x, y, h (register names) */
void ui_box(
    UiPage *p,
    UiRect r); /* a rectangle's outline, one pixel (times the scale) thick, in the ink: a word that will not compile */
void ui_chip(
    UiPage *p, UiRect r, const char *text,
    int state); /* a word as a small rounded box (the handheld's editor): UI_PLAIN outlined, UI_SEL filled (inverted), UI_OFF dim (a comment); a shaded ground when state has UI_SHADE */
#define UI_MIDTEXT 16 /* OR into a chip's state: its text in the middle shade (a number or note in the code; see UI_T_MID) */
#define UI_SHADE   8  /* OR into a chip's state: on the panel shade, as a selection of words is */
void ui_panel_round(UiPage *p, UiRect r); /* the same as a disc (the largest circle in r), for a round picture */
void ui_panel(UiPage *p, UiRect r);       /* the shaded box a moving picture is drawn on */
void ui_scrollbar(UiPage *p, int x, int y, int h, int top, int visible,
                  int total); /* a dotted track with a thumb, ui_scrollbar_w wide */
int ui_scrollbar_w(const UiPage *p);

/* ---- the frame around pages */
void ui_tab_bar(UiPage *p, int x, int y, int w,
                int sub); /* a tab bar's ground (the main one is reversed: an ink strip); draw it first */
int ui_tab(UiPage *p, int x, int y, const char *name, int current,
           int sub); /* one tab name on it (sub: a sub-tab); returns its width */
int ui_tab_h(const UiPage *p, int sub);
void ui_sub_tabs(UiPage *p, const char *const names[], int n, int current,
                 UiTabs *out); /* a page's sub-tab bar at p->y, its spans noted in out; advances the page */
int ui_sub_tab_at(const UiTabs *t, int x, int y);
/* which name a finger is on, or -1 */ /* a tab bar's height, rule included */

/* A key hint on the status line: the key ("[ ]", "Ctrl+S", or a handheld button "A", "L2") and what it does ("page"). */
typedef struct {
  const char *key, *action;
} UiHint;
int ui_status_row_h(const UiPage *p); /* the height of one status-line row (help, or hints) */
int ui_hints_width(const UiPage *p, const UiHint *h, int n, int buttons);
void ui_hints(UiPage *p, int x, int y, const UiHint *h, int n,
              int buttons);                                          /* from x along; buttons: the handheld's round glyphs */
void ui_help_line(UiPage *p, int x, int y, int w, const char *help); /* the status line's help row, cut to fit */
/* Hints kept as text, as the tabs and pad.c keep them: items two spaces apart, each a key and what it does ("Up/Down pick
   [ ] block  A load"). An item that does not start with a key's name ("type to filter") is all action. The strings are
   copied into buf (cap bytes) and the hints point into it. Returns how many there are. */
int ui_parse_hints(const char *text, UiHint *out, int max, char *buf, int cap);

/* ---- things over a page */
int ui_popup_h(const UiPage *p, int n);
int ui_popup_item_h(const UiPage *p);
/* one entry of a pop-up (for a finger: the pop-up's first entry is 2 text pixels in from its top) */ /* the height a pop-up of n items needs */
void ui_popup(UiPage *p, UiRect r, const char *const items[], int n,
              int current); /* a list with a shadow; current inverted */
void ui_popup_frame(
    UiPage *p,
    UiRect
        r); /* just the pop-up's box: ground, outline and shadow (what ui_popup, ui_popup_note and the trigger pop-up share) */
void ui_popup_groups(
    UiPage *p, UiRect r, const char *const items[], const char *heading, int n,
    int current); /* the same, with headings: heading[i] set marks item i as one (drawn dim with a dotted rule, never current) */
void ui_popup_note(
    UiPage *p, UiRect r, const char *title, const char *text,
    double since_ms); /* a box like a pop-up, holding a title and wrapped text (a long text scrolls from since_ms) */
int ui_alert_h(const UiPage *p, const char *msg); /* its height */
int ui_alert(UiPage *p, const char *msg); /* a box with a "!" across the page; advances the page; returns its height */

#endif
