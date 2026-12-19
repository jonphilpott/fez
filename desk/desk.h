/* The desktop UI: a window split into tiles, each showing one tab (patches, parameters, registers, scope ...).
   It is built for a keyboard, and for a 1024x600 screen first (a Raspberry Pi LCD): at text scale 2 that is
   about 102 columns by 33 rows. The code here draws into a Canvas and takes key events; it knows nothing about SDL.

   Keys (Ctrl or Alt works for every Ctrl chord, because some systems keep Ctrl+arrows for themselves):
     Ctrl+arrows       move focus between tiles
     Ctrl+[  Ctrl+]    previous / next tab in the focused tile
     Ctrl+Tab          next layout
     Ctrl+=  Ctrl+-    bigger / smaller text
     In the editor: Ctrl+Enter applies the block, Ctrl+R runs it once, Ctrl+, Ctrl+. change block (see tab_editor.c)
     Ctrl+G            fire the envelope     Ctrl+P  pulsers on/off     Ctrl+F  full screen     Ctrl+Q  quit
   No Home, End, Insert or Page keys are needed anywhere: Shift+Up/Down moves ten rows instead.

   Threading: lock the audio callback for input and tick. Draw from a snapshot. */
#ifndef FEZ_DESK_H
#define FEZ_DESK_H

#include "fez.h"
#include "regview.h"
#include "palette.h"
#include "gfx.h"
#include "patchfile.h"
#include "play.h"

/* Keys the platform layer reports. Printable characters arrive separately, through desk_text(). Letters and symbols
   that are part of a Ctrl/Alt chord arrive in desk_key() as their lower-case ASCII code. */
/* The version, from the file VERSION (the Makefile passes it as -DFEZ_VERSION="0.4.12"); "dev" for a build without it. */
#ifndef FEZ_VERSION
#define FEZ_VERSION "dev"
#endif

enum { KEY_NONE = 0, KEY_UP = 256, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER, KEY_ESC, KEY_BACKSPACE, KEY_TAB, KEY_DELETE, KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9 };
enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4,
       MOD_REPEAT = 8 };   /* a held Left/Right's repeat (not a fresh press): steps grow while a key is held (regview_step) */
int desk_step_size(int mods);   /* STEP_TAP, STEP_HELD or STEP_COARSE for a Left/Right press with these modifiers */

/* The order of the tabs, which is also the order Ctrl+[ ] and the handheld's L1/R1 walk through them. */
enum { TAB_EDITOR, TAB_PATCHES, TAB_CTRL, TAB_DEVICES, TAB_FX, TAB_BUFFER, TAB_PULSERS, TAB_SEQ, TAB_MATRIX, TAB_KEYS, TAB_PLAY, TAB_STICKS, TAB_SCOPE, TAB_COUNT };   /* KEYS and PLAY on the desktop only, STICKS on the handheld only (desk_tab_shown) */

#define MAX_TILES  4
#define DESK_LAYOUTS 5                 /* the layouts Ctrl+Tab cycles through on the desktop (numbered 1 to 5) */
#define LAYOUT_HAND  DESK_LAYOUTS      /* the handheld's layout comes after them */
#define MAX_LIST   256
#define SCOPE_RING 2048         /* frames kept for the scope (each a left and a right sample); a power of two so indexes can wrap with a mask */

/* A rectangle in thousandths of the window, so a layout works at any window size. */
typedef struct { int x0, y0, x1, y1; } Frac;

typedef struct {
  const char *name;
  int ntiles;
  Frac rect[MAX_TILES];
  int tab[MAX_TILES];            /* the tab each tile shows; changed by the user and remembered per layout */
  unsigned fixed;                /* bit i set: tile i always shows its tab (layout 3's scope strip): nothing changes it, though focus can visit */
} Layout;

/* A place on the screen last drawn, for a finger (a tab's rows and cells): x, y, w, h in pixels; w 0 means not drawn. */
typedef struct { int x, y, w, h; } Hit;

/* The block editor's state. Each of the 16 blocks has its own text, which only reaches the running synth when the
   user applies it (Ctrl+Enter), so a half-typed program never changes the sound. */
#define ED_UNDO 40
typedef struct { char text[BLOCK_SRC_MAX]; int cursor; } EdSnap;
typedef struct {
  char text[NUM_BLOCKS][BLOCK_SRC_MAX];
  int blk;                       /* block being edited */
  int cursor, anchor;            /* cursor position (a character index); anchor is the other end of a selection, or -1 */
  int want_col;                  /* column Up/Down try to keep */
  int top;                       /* first visible screen row (long lines wrap) */
  int width;                     /* characters per screen row, set when drawing; Up/Down need it */
  EdSnap undo[ED_UNDO]; int nundo;
  EdSnap redo[ED_UNDO]; int nredo;
  int typing;                    /* the last edit was typing, so the next character joins the same undo step */
  int cycle, cycle_idx, cycle_start, cycle_len; char cycle_prefix[16]; int pick, picked, popup_off;   /* picked: Up or Down has moved the highlight, so Enter takes it */   /* Tab is cycling through completions */
  double last_key_ms;            /* keeps the cursor solid while you type */
  int cur_y;                     /* where the cursor was last drawn: the pixel row of its top, -1 if out of sight (the F3 palette keeps clear of it) */
  int seen_runs[NUM_BLOCKS];     /* each block's run count at the last look, to notice when it runs */
  double flash_at[NUM_BLOCKS];   /* when each block last ran (now_ms), for the flash in the block grid */
  int help_key; double help_since;   /* the help line's word (block * BLOCK_SRC_MAX + cursor) and when it first showed: a long line scrolls from the top */
  /* The chips (the handheld's and tablet's editor, see tab_editor.c). The cursor stays a character position at a stop of the
     word cursor; chip_on says whether the chip that ends there is selected (1) or the gap after it (0). The rest is where the
     chips were last drawn, which Up, Down and a tap on the tablet's screen need. */
  int chip_on;
  int chip_top;                  /* the first row of chips on screen */
  int chip_w, chip_x, chip_y;    /* the width the chips are laid out in, and the pixel where the first row starts */
  int chip_pitch, chip_vis;      /* pixels from one row to the next, and how many rows show */
  Hit fire[11];                  /* the FIRED BY cells as last drawn (w 0: not drawn), for a tap */
  int grid_x, grid_y, grid_pitch, grid_h;   /* the block grid as last drawn (its first cell, its band, the cell spacing): a tap on it picks a block */
} Editor;

/* A number (or a note name) being typed into a cell, shared by every tab that takes typed values. `editing` is 1 from the
   first character until Enter, Esc or a move ends it. See entry_add and friends in desk.c. */
typedef struct { char buf[16]; int len, editing; } Entry;   /* 16: room for an IP address on the setup page */

/* The F2 setup page (setup.c): the audio output, the MIDI input, and which MIDI controller (CC) moves each pot. Saved by
   main.c in ~/FEZ/setup.txt, not in patches: it belongs to the machine and its controllers, not to the sound. */
#define NUM_POTS    16                       /* MP0..MP15 */
#define SETUP_DEVS  16                       /* devices listed */
#define SETUP_NAME  96                       /* characters in a device name */
#define OSC_OUT_PORT 9001                    /* the port a new setup sends OSC to (OSC0..OSC15), on this computer */
#define OSC_MSG     20                       /* bytes in one outgoing OSC message (desk_osc_encode) */
#define OSC_PORT    9000                     /* the OSC port a new setup listens on (osc.c; the F2 page changes it) */
enum { CC_ABS, CC_REL64, CC_REL2C, CC_MODES };   /* a pot's CC: 0..127 is the position; or an encoder's relative steps (see setup.c) */
typedef struct {
  char audio[SETUP_NAME];                    /* the output device's name; "" = the system's default */
  char midi[SETUP_NAME];                     /* the MIDI input's name; "" = none */
  int chan;                                  /* the MIDI channel listened to: 0 = every channel, or 1..16 */
  struct { int cc, mode; } pot[NUM_POTS];    /* cc -1 = no CC moves this pot */
  int block_cc[NUM_BLOCKS];                   /* the CC that triggers each block (any value above 0); -1 = none. Defaults: BLOCK_CC in setup.c */
  int pad_swap;                              /* the handheld UI: swap a gamepad's A with B and X with Y (1, the default: the Brick
                                                needs it; 0 for an Xbox-style pad). A checkbox in the handheld's Menu. */
  int switch_p3;                             /* 1: the handheld's slide switch sets pot MP4 and each flip presses pad 3; 0 (the default): a flip
                                                does nothing in FEZ. A checkbox in the handheld's Menu. */
  int glow;                                  /* 1 = phosphor glow: trails and a soft halo (gfx_phosphor), by CPU, so off by default */
  int mono;                                  /* the screen's ink: 0 white, 1 amber, 2 green (gfx_mono, GFX_MONO_NAMES) */
  int backdrop;                              /* 1 = the output's waveform drawn dimly behind everything (scope_backdrop); off by default */
  int scale;                                 /* the desktop's text scale at start: 0 = pick from the window size, else 1..4 */
  int layout;                                /* the desktop's layout at start: 0..DESK_LAYOUTS-1 (shown and saved as 1..5) */
  int osc_port;                              /* the UDP port OSC arrives on, on 127.0.0.1 only; 0 = off */
  char osc_out_host[16];                     /* where OSC0..OSC15 are sent: an IPv4 address such as 192.168.1.20 */
  int osc_out_port;                          /* ... and the UDP port there; 0 = off */
  int big_text;                              /* the tablet: 1 draws everything one whole-number scale larger (touch_scale); the menu's "Text" row */
  int audio_buf;                             /* the audio buffer in frames: a power of two, AUDIO_BUF_MIN..AUDIO_BUF_MAX. Smaller = less delay
                                                between a key and its sound; larger = more slack for a driver that distorts (a Pi's headphone jack) */
} Setup;
#define AUDIO_BUF_MIN 64
#define AUDIO_BUF_MAX 8192
#define AUDIO_BUF_DEFAULT 512

/* Where a page's sub-tab names were last drawn (ui_sub_tabs), for a finger: the bar's band, and each name's span across. */
typedef struct { int y, h, n, x0[6], x1[6]; } UiTabs;
enum { SEQ_LENGTH = 8, SEQ_SENDS, SEQ_CLOCK, SEQ_ROWS };   /* the SEQ tab's rows after its eight steps */
#define PUL_LINES 11     /* PULSERS: 4 pulsers' RUN and RATE, 3 clocks, 4 pulsers' blocks */

/* One setting on a device or buffer page: its label, register, range, and the step for a key press (coarse with Shift). */
typedef struct { const char *name; int addr, lo, hi, step, coarse; } Setting;

/* A scrolling list of numbers you can step with Left/Right or type into (the CTRL tab). */
typedef struct { int sel, top; Entry in; } ValueList;

#define BF_MAX_ROWS 10                                          /* the TAPE page has ten settings */
enum { BFP_TAPE, BFP_VOICES, BFP_COUNT };                      /* the BUFFER tab's pages */
enum { BFM_NORMAL, BFM_ADJUST, BFM_TYPE };                      /* what the keys do on a voice cell */
enum { DEV_LORENZ, DEV_CELLULAR, DEV_TURING, DEV_QUANTISER, DEV_KEYS, DEV_STICK, DEV_COUNT };
#define DEV_PAGES 4  /* the DEVICES tab's pages are the first four; KEYS and STICK are drawn by the same code as tabs of their own */
enum { FX_DELAY, FX_SPRING, FX_LEVEL, FX_PAGES };               /* the FX tab's pages */
#define FX_MAX_ROWS 8
/* Where one row of the FX tab was last drawn, for a finger (tab_fx_tap): its band, its control, and a selector's two cells. */
typedef struct { int y, h, x, w, addr, kind, cx[2], cw[2]; } FxRow;
#define CA_HIST 64                                        /* generations of the automaton kept for the picture */
#define KB_HIST 480                                       /* frames of the keyboard's note trace (about 8 s) */
#define LZ_HIST 400                                       /* points of the Lorenz trace */
enum { MTX_NORMAL, MTX_PICK_SRC, MTX_PICK_DST, MTX_ADJUST, MTX_TYPE };   /* the MATRIX tab's modes */
enum { SUB_MINE, SUB_EXAMPLES };               /* the Patches tab's two lists, in tab order */
enum { PAT_NORMAL, PAT_NAMING, PAT_CONFIRM_DELETE, PAT_CONFIRM_OVERWRITE, PAT_CONFIRM_NEW, PAT_CONFIRM_LOAD };
#define MAX_USER_PATCHES 512

typedef struct Desk {
  FezSynth *synth;
  Canvas cv;
  int scale, scale_user;         /* text scale now; and the user's own choice (0 = pick from the window size) */

  Layout layouts[DESK_LAYOUTS + 1];   /* the desktop window's layouts, then the handheld's single full-screen tile (LAYOUT_HAND, see desk_set_handheld) */
  int layout, focus;             /* current layout, and the focused tile within it */
  struct { int x, y, w, h; } rect[MAX_TILES];   /* the tiles in pixels, from the layout and the window size */

  char msg[160]; double msg_until, msg_since;   /* msg_since: when it showed, so a long one can slide (draw_status) */
  char help_shown[256]; double help_since;     /* the page help last drawn in the status bar and when it first showed, so a long one can slide */
  char hint_shown[160]; double hint_since;      /* the key hint last drawn in the status bar and when it first showed, so a long one can slide */
  double now_ms;
  const char *page_help;         /* the help of the setting a page has selected, for the status line (desk_page_help); cleared each frame */
  float peak;                    /* recent output level 0..1, for the scope's header (set by the platform layer) */
  float cpu, cpu_peak;           /* audio load: share of real time the callback uses, smoothed; and the worst in 3 s, with the time the
                                    UI held the audio lock added (drawing does not hold it) (1.0 = at the deadline) */
  int clip;                      /* 1 while the output has recently reached full scale */
  unsigned long nan_seen;        /* the core's NaN count when last looked at; a rise lights the NAN flag until nan_until */
  double nan_until;
  int pulsers_on;                /* 0 after Ctrl+P switched them off (pul_was holds which) */
  int help, help_top;            /* the F1 help page is open; how far it is scrolled (narrow windows only) */
  int setup_open, setup_row;     /* the F2 setup page is open; the row under the cursor */
  int setup_learn;               /* MIDI learn on the MIDI MAP tab: the pot number + 1 waiting for a CC, 0 when not learning */
  UiTabs setup_tabs;             /* where the setup page's tab names were last drawn */
  int setup_scroll;              /* lines the current tab is scrolled up (setup.c keeps the cursor in view) */
  int gamepads;                  /* gamepads plugged in (desktop; main.c counts them): any shows the STICKS tab */
  Entry setup_in;                /* a CC number being typed */
  Setup setup;
  char audio_names[SETUP_DEVS][SETUP_NAME]; int n_audio;   /* the devices found when the page opened (host_devices.c fills them) */
  char midi_names[SETUP_DEVS][SETUP_NAME];  int n_midi;
  int midi_status, midi_n; unsigned char midi_data[2];     /* the MIDI byte reader: the message so far (see desk_midi_bytes) */
  int bench_req;                 /* the speed test: 0 idle, 1 asked (the status bar says so for one frame), 2 run it now (main.c does, then clears it) */
  double bench_score;            /* its last result: how many times faster than real time the synth rendered; 0 = not run yet */
  char midi_last[96];            /* the last MIDI or OSC message, shown on the setup page so you can see what a knob sends */
  int osc_state;                 /* set by main.c: 1 listening, 0 off, -1 the port could not be opened (another program has it) */
  int osc_out_state;             /* set by main.c: 1 sending, 0 off, -1 the address is not an IPv4 address (or no sockets here) */
  int rec_toggle;                /* Ctrl+T sets this; main.c starts or stops the recording (it owns the file) and clears it */
  int recording; double rec_secs;/* set by main.c while a take runs: the status bar shows REC and the time */
  int muted;            /* global mute (Shift+Esc): the app fades the output to silence; the synth keeps running. Changed under the audio lock. */
  unsigned char pul_was[NUM_PULSERS];   /* each pulser's own on/off, kept while "all off" is in force */
  char loaded_name[PATCH_NAME_MAX]; int loaded_user;   /* the patch last loaded or saved, and whether it is a user patch (not an example) */
  unsigned char pad_held;         /* KEYS and PLAY: bit n is set while the key for pad n is down (so a held key presses once, not at the key repeat rate) */
  PlayKeys keys;                  /* the keyboard device's computer keys (core/play.h), named by their lower-case ASCII code */
  PlayStick stick;                /* the STICKS tab's left stick and D-pad (core/play.h) */
  int play_bank;                  /* the PLAY tab: 0, its sliders are MP0..7; 1, MP8..15 */
  int play_moved; double play_moved_at;   /* the PLAY tab: the pot a key moved last, and when (now_ms + 1; 0 never), to light it */
  int play_tap; double play_tap_at;       /* the PLAY tab: the last fresh key press (not a repeat) and when, to spot a double tap */
  int circle_x, circle_y, circle_r;   /* the STICKS circle as last drawn, in canvas pixels (r 0: not on screen), so a touch can play it */
  int quit;                      /* set when the user asks to quit */
  int uitest;                    /* 1: the screen shows the UI toolkit's test page instead (fez --uitest; uitest.c), for checking how the controls look */
  int quit_ask;                  /* 1 while the "quit?" dialog is open (Ctrl+Q asks first); Enter or Ctrl+Q again quits, anything else cancels */
  int has_switch;                /* 1 when the launch script found the Brick's slide switch (FEZ_SWITCH; KNULLI only): only then does the Menu show its checkbox */
  int handheld;                  /* 1 on the small screen (256x192): one tile, a shorter status bar, hints supplied by pad.c */
  int tablet;                    /* the handheld UI with a touch deck: unlike the Brick it has the help (F1) and setup (F2) pages */
  int typing;                    /* the tablet: a real keyboard was used last, so the editor and hints behave as on the desktop */
  const char *hint_override;     /* if set, the status bar shows this instead of the tab's own key hint (the handheld's button hints) */
  const char *help_override;     /* if set, the status bar shows this instead of the page's help (the palette's highlighted word) */
  /* A finger on the tablet's screen (desk_tap) needs to know where things were last drawn: the focused tile's tab bar (each
     name's span; "<" and ">" count as the hidden tab next to them; the tablet has none), and the list on CTRL, PATCHES, SEQ,
     MATRIX or PULSERS (its top table; pul.grid_y holds its second). `drag` is a bar being dragged sideways (desk_drag): what it sets (a register, or route `route`'s weight when
     that is 0 or more), the value when the finger landed, the bar's width in pixels (0: no drag), how much the whole width
     is worth (span), the limits, and a step to round to (1: none). */
  struct { int y, h, n, tab[TAB_COUNT + 2], x0[TAB_COUNT + 2], x1[TAB_COUNT + 2]; } bar;
  struct { int tab, x, y, rh, cw, top, rows, bar_w; } list;   /* y: the first row's top; cw: a text column's width; top: the first row's number; rows: how many show */
  struct { int tab, addr, route, from, w, span, lo, hi, snap, curve; } drag;   /* curve 3 (a matrix weight): the bar's position x in -1..1 is worth 32767 x x^3, so small weights get room */
  struct { int last[MAX_LIST]; uint16_t wcount[MAX_LIST]; double at[MAX_LIST]; int seeded; } chg;   /* the SCOPE tab's changes: each CTRL register's value at the last look, and when it last changed (now_ms + 1; 0 never) */

  /* the audio thread's copy of the output, for the scope */
  const float *scope;                       /* 2 * SCOPE_RING floats, interleaved: frame n is scope[2 * (n & (SCOPE_RING - 1))] (left) and the next float (right) */
  const unsigned *scope_head;      /* total frames written so far */

  /* tab state */
  struct {                                   /* PATCHES */
    int sub;                                 /* SUB_MINE or SUB_EXAMPLES */
    int sel[2];                              /* selected row in each list (index into the filtered list) */
    char filter[32]; int flen;               /* typed letters that narrow the list */
    int mode;                                /* PAT_NORMAL, PAT_NAMING, or one of the PAT_CONFIRM_ questions */
    int load_sub, load_index;                /* PAT_CONFIRM_LOAD: the patch to load on yes (a list and its row in the full list) */
    char name[PATCH_NAME_MAX]; int nlen;     /* the name being typed for a save */
    char dir[512];                           /* where user patches live ("" = nowhere: saving is off) */
    char names[MAX_USER_PATCHES][PATCH_NAME_MAX]; int nuser;
    PatchInfo info;                          /* description and listen text of the loaded patch, kept for the next save */
    char shown[PATCH_NAME_MAX]; PatchInfo shown_info;   /* the selected user patch's header, read from disk once, not every frame */
    int text_key; double text_since;    /* which patch's text is shown (list and row), and since when: its scroll starts at the top */
    double drawn_ms;                         /* when the tab was last drawn: a gap means it has just come to the front */
    UiTabs tabs;                             /* where FILES and EXAMPLES were last drawn */
  } pat;
  RegEntry regs[MAX_LIST]; int nregs;
  int pars[MAX_LIST];      int npars;              /* every parameter register except GATE, in address order */
  ValueList vl;                              /* CTRL: the selection and any number being typed */
  int crow[MAX_LIST + 32]; int ncrow;        /* CTRL's rows: a register index, or a group heading as -(n+1) */
  int ctl_raw;                               /* CTRL shows raw numbers (1) or friendly units (0) */
  Editor ed;
  struct {                                   /* SEQ */
    int sel; Entry in;                       /* the selected row (0 to 7 a step, SEQ_LENGTH, SEQ_SENDS, SEQ_CLOCK), and a note being typed */
    int sends;                               /* which SENDS choice Left/Right are on: 0 PITCH, 1 GATE */
    Hit step[8][3];                          /* where each step's gate box, note bar and whole row were last drawn (for a finger) */
    Hit len, pitch, gate, restart;           /* ... and the LENGTH bar, the two CLOCK SENDS boxes and the RESTART button (w 0: not drawn) */
  } seq;
  struct {                                   /* BUFFER */
    int page;                                /* BFP_TAPE or BFP_VOICES */
    int set;                                 /* TAPE: the setting under the cursor */
    int voice, cell;                         /* VOICES: the row, and the cell in it (0 pos, 1 rate, 2 length, 3 level, 4 to 7 the flags) */
    int mode; Entry in;                      /* adjusting a value, or typing one */
    UiTabs tabs;                             /* where the page names were last drawn */
    Hit band[BF_MAX_ROWS], ctl[BF_MAX_ROWS]; /* TAPE: each setting's row and its control, as last drawn (w 0: not drawn) */
    Hit hit[BUF_VOICES][9];                  /* VOICES: each voice's cells (0 to 3 the pos, rate, length and level values, 4 to 7 the flags, 8 the pos bar), as last drawn */
  } bf;
  struct {                                   /* DEVICES */
    int sub;                                 /* which device page */
    int sel[DEV_COUNT];                      /* the setting under the cursor on each page */
    Entry in;                                /* a value being typed */
    uint16_t ca_hist[CA_HIST]; int ca_n;     /* the automaton's rows as they were seen, oldest first */
    uint16_t tm_hist[CA_HIST]; int tm_n;     /* the same for the Turing machine's bits */
    unsigned ca_gen, tm_gen;                 /* the core's step counts at the last look: a change means a step ran, even one that gave the same row */
    int lz_x[LZ_HIST], lz_z[LZ_HIST]; int lz_n, lz_head;   /* the Lorenz trace: a ring of (X, Z) register values */
    int8_t kb_hist[KB_HIST]; int kb_n;       /* the keyboard's note trace, oldest first: the note held that frame, or -1 */
    UiTabs tabs;                             /* where the page names were last drawn */
    Hit band[8], ctl[8];                     /* each setting's row and its control, as last drawn (w 0: not drawn) */
    Hit button, rule_bits;                   /* the page's RESTART or STEP button, and CELLULAR's eight rule-bit cells (w 0: none) */
  } dev;
  struct {                                   /* FX */
    int sub;                                 /* which page: FX_DELAY, FX_SPRING or FX_LEVEL */
    int sel[FX_PAGES];                       /* the row under the cursor on each page */
    Entry in;                                /* a value being typed */
    UiTabs tabs;                             /* where the page names were last drawn */
    int nrow; FxRow row[FX_MAX_ROWS];        /* and the rows of the page showing */
  } fx;
  struct {                                   /* MATRIX */
    int row, cell, mode;                     /* the route under the cursor; its cell (0 source, 1 destination, 2 weight); what the keys do now */
    int adding;                              /* a new route is being built: Esc while picking removes it */
    char filter[24]; int flen, psel;         /* pick lists: typed filter, and the highlighted row of the filtered list */
    Entry in;                                /* a weight being typed */
    int help_key; double help_since;         /* the pick list's note: which entry it shows, and since when (a long one scrolls) */
    int dst_x[MAX_ROUTES + 1], bar_x;        /* where each shown row's DEST name and its bar start, for a finger */
  } mtx;
  struct {                                   /* PULSERS: the screen's lines are the four pulsers' RUN and RATE, then the clocks SEQ TM GRN, then each pulser's blocks */
    int row, field, keep[3];                 /* the line under the cursor and the cell in it; the cell last used in each of the three kinds of line */
    Entry in; int adjusting;                 /* a rate being typed; Left/Right changing the rate */
    int nline; struct { int y, h, n; Hit cell[16]; } line[PUL_LINES];   /* where each line's cells were last drawn, for a finger (h 0: not drawn) */
  } pul;
  struct { int mode, target, sel; } tp;      /* the trigger pop-up (trigpick.c): TP_CLOSED, TP_SOURCE (target: a set's register) or TP_BLOCK (target: a block); sel: the cell under the cursor */

  /* the system clipboard, supplied by the platform layer (may be NULL) */
  void (*setup_scan)(struct Desk *d);               /* the platform layer lists the audio and MIDI devices (NULL: none, e.g. tests) */
  void (*setup_apply)(struct Desk *d, int what);    /* ... and acts on a change: SETUP_AUDIO reopens the output, SETUP_MIDI the input; both save */
  void (*clip_set)(const char *text);
  int  (*clip_get)(char *buf, int max);      /* copies the clipboard text into buf; returns its length */
  /* Let go of the audio lock and take it again (may be NULL: tests, and start-up before the audio opens). The Patches tab wraps
     each disk call in a key handler with them, so a slow card stalls only the screen, never the sound (see disk_begin). */
  void (*audio_unlock)(void);
  void (*audio_lock)(void);
} Desk;

/* A drawing area for one tab: pixel box, and the same box in character cells. */
typedef struct {
  Desk *d;
  int x, y, w, h;
  int cols, rows;
  int cw, rh;                    /* cell size in pixels */
  int focused;
} View;

void desk_init(Desk *d, FezSynth *synth);
void desk_set_canvas(Desk *d, uint32_t *pixels, int w, int h);   /* (re)size: call at start and whenever the window changes */
void desk_set_handheld(Desk *d);                                   /* one full-screen tile, for the handheld; call after desk_init */
void desk_set_scale(Desk *d, int scale);                          /* 0 = automatic */
void desk_set_layout(Desk *d, int layout);                        /* one of the desktop layouts, 0..DESK_LAYOUTS-1 */
void entry_clear(Entry *e);                                       /* stop typing and forget what was typed */
int entry_number(const Entry *e, int low, int high);             /* a decimal integer, limited before conversion to int */
void entry_add(Entry *e, int ch, int max);                        /* add a character if fewer than max are there; typing starts */
void entry_backspace(Entry *e);                                   /* drop the last character; with none left, typing stops */
void desk_snapshot(FezSynth *view, const FezSynth *live);  /* call under the audio lock, for drawing only */
void desk_wave(Desk *d, Canvas *cv, const float *samples, int length, int x, int mid, int width, int height);
void desk_key(Desk *d, int key, int mods);
void desk_text(Desk *d, int ch);                                  /* a typed printable character */
void desk_tick(Desk *d, double dt_ms);
void desk_draw(Desk *d);
/* Driven by buttons (the handheld, or the tablet's deck): the editor's chips, and hints that name buttons. */
int  desk_buttons(const Desk *d);
void desk_editor_snap(Desk *d);   /* back to buttons: move the editor's cursor to where a chip may stand */
/* The chips (tab_editor.c): the selected chip's place in the text (0 if the cursor is in a gap, or the desktop's text cursor is in use),
   a word in place of the selected chip (one undo step; 0 if none is selected), and a finger at picture pixel x, y (on the block grid,
   it picks that block; on the chips, it moves the cursor). */
int  desk_editor_chip(Desk *d, int *start, int *len);
int  desk_editor_replace(Desk *d, const char *word);
void desk_editor_tap(Desk *d, int x, int y);
/* The tablet: a finger landed on the screen at picture pixel x, y. On the tab bar it returns that tab, for the caller to go to
   (through pad_goto, which tidies up); elsewhere the screen takes it (a chip, a CTRL row, a patch) and it returns -1.
   desk_drag: that finger has moved dx pixels sideways since it landed (on a CTRL or SEQ row, a MATRIX weight or a PULSERS rate, the bar follows it). */
int  desk_tap(Desk *d, int x, int y);
void desk_drag(Desk *d, int dx);
void tab_ctrl_tap(Desk *d, int x, int y);      /* select the row; start a drag on its bar */
int  tab_ctrl_settable(const Desk *d);         /* the selected CTRL row's register if the dial can set it, or -1 */
void tab_patches_tap(Desk *d, int x, int y);   /* pick a list or a patch; the picked patch again loads it */
void tab_seq_tap(Desk *d, int x, int y);       /* pick a step; on ON switch it; on the bar start a drag of its note */
void tab_matrix_tap(Desk *d, int x, int y);    /* pick a route and cell (again: open its list), drag a weight; in a list, pick (again: choose) */
void tab_buffer_tap(Desk *d, int x, int y);    /* VOICES: pick a cell, switch a flag; on the position bar start a drag */
void tab_pulsers_tap(Desk *d, int x, int y);   /* pick a cell and toggle it; on the rate bar start a drag of the rate */
void desk_say(Desk *d, const char *msg);
/* The trigger pop-up (trigpick.c): choose which blocks a trigger source triggers. While it is open, desk_key and desk_text
   send everything to it. The tablet draws its cells on the deck (touch.c), and a finger on the screen closes it. */
enum { TP_CLOSED, TP_SOURCE, TP_BLOCK };
void trigpick_open_source(Desk *d, int addr);   /* one source (addr: PBLK0, CABLK, KBBLK, PADBLK0 ...): a cell per block */
void trigpick_open_block(Desk *d, int block);   /* one block: a cell per source that could trigger it */
void trigpick_close(Desk *d);
void trigpick_key(Desk *d, int key, int mods);
void trigpick_text(Desk *d, int ch);
void trigpick_draw(Desk *d);                    /* on top of the screen; nothing when closed, or on the tablet */
const char *trigpick_hint(const Desk *d);       /* the status bar's hint while it is open */
int  trigpick_cells(const Desk *d);             /* the cells, for the tablet's deck: how many (0 when closed), */
const char *trigpick_cell_name(const Desk *d, int i);   /* each one's name ("B3", or "CA"), */
int  trigpick_cell_on(const Desk *d, int i);    /* whether it is ticked, */
void trigpick_toggle_block(Desk *d, int source, int block);   /* flip one source's bit for one block (the editor's FIRED BY row): the register bit the pop-up writes */
void trigpick_toggle(Desk *d, int i);           /* and a finger on it: select it and tick or untick it */
void desk_bench_ask(Desk *d);                           /* start the speed test (main.c runs it a frame later, so the message shows first) */
const char *desk_bench_text(const Desk *d);             /* "41.3x real time" (only once it has run) */
void desk_fire_gate(Desk *d);
int  desk_pulsers_running(const Desk *d);   /* is any pulser on? */
void desk_toggle_pulsers(Desk *d);
void desk_reload_editor(Desk *d);            /* after a patch load: take every block's source from the synth */
int desk_unapplied(const Desk *d, char *out, int cap);   /* blocks whose text differs from the code that runs: how many, and "B3 B5" in out */
void desk_patches_refresh(Desk *d);          /* re-read the user patch folder */
void desk_patches_load_path(Desk *d, const char *path);   /* load a patch file from anywhere (the command line) */
void desk_patches_begin_save(Desk *d);       /* Ctrl+S: ask for a name */
void desk_patches_begin_new(Desk *d);        /* Ctrl+N: ask whether to throw this patch away and start a blank one */
const char *desk_tab_name(int tab);
int desk_status_height(const Desk *d);    /* the status line's height along the bottom: the pages that cover the tiles stop above it */
const char *desk_device_name(int page);   /* a DEVICES page's name as its page bar shows it ("CELLULAR", ...) */
void desk_patches_loaded_blank(Desk *d);     /* start from a blank patch */
void desk_patches_loaded_example(Desk *d, int index);   /* load an example patch into the synth and the UI */
void editor_watch_blocks(Desk *d);           /* once per frame: note which blocks have run since the last frame */

/* drawing helpers in character cells (desk.c) */
void view_text(View *v, int col, int row, const char *s, int colour);
void desk_page_help(View *v, const char *help);   /* the focused tab's selected setting's help, shown on the status line */
void view_text_right(View *v, int col, int width, int row, const char *s, int colour);
void view_fill(View *v, int col, int row, int cols, int rows, int colour);
void view_blocks(View *v, int col, int width, int row, int set, int colour);   /* a set of blocks as 8x2 dots, right-aligned in width cells */
void view_bar(View *v, int col, int row, int cols, double value, int fg, int bg);
/* n lines (each with its colour) in `rows` rows from (col, row). If they do not fit they scroll by themselves, one line at
   a time; since_ms is when this text first showed, so it starts at the top. */
void view_lines_scroll(View *v, int col, int row, int rows, char lines[][64], const int *colours, int n, double since_ms);
int  desk_contains_nocase(const char *hay, const char *needle);   /* does hay contain needle, ignoring case (an empty needle matches) */
int  wrap_text(const char *s, int width, char lines[][64], int max_lines);   /* returns the number of lines */

/* tabs (one file each) */
void tab_editor_draw(Desk *d, View *v);   void tab_editor_key(Desk *d, int key, int mods);   void tab_editor_text(Desk *d, int ch);
void tab_patches_draw(Desk *d, View *v);  void tab_patches_key(Desk *d, int key, int mods);  void tab_patches_text(Desk *d, int ch);
void tab_pulsers_draw(Desk *d, View *v);  void tab_pulsers_key(Desk *d, int key, int mods);  void tab_pulsers_text(Desk *d, int ch);
void tab_devices_tap(Desk *d, int x, int y);   /* a page name: switch; a row: select it; a bar: drag; a choice: make it; BLOCKS (second tap): the pop-up */
void tab_devices_draw(Desk *d, View *v);  void tab_devices_key(Desk *d, int key, int mods);  void tab_devices_text(Desk *d, int ch);
void tab_devices_stick(Desk *d, int x, int y);   /* the STICKS tab: the left stick moved (x right, y up, -32767..32767) */
void tab_devices_stick_release(Desk *d);         /* let go of the stick's note and LPG (leaving the tab) */
extern const char KB_KEYS_LOW[13], KB_KEYS_HIGH[13];   /* the keyboard device's two rows of keys, in semitone order */
extern const char KB_KEYS_PAD[4];     /* the KEYS tab's pad keys, pads 0..3: k l ; ' (by position, like the piano keys); Shift+key opens the pad's pop-up */
extern const char PLAY_BLOCK_KEYS[NUM_BLOCKS + 1];   /* the PLAY tab's block keys: a s d f g h j k trigger blocks 0..7, z x c v b n m , blocks 8..15 */
int  desk_note_key(Desk *d, int ch, int down, int mods);   /* a physical key (lower-case US letter or digit) went down or up: 1 if the keyboard device or a pad took it (Shift on a pad key opens its pop-up) */
int  desk_pot_key(Desk *d, int ch, int mods);    /* the PLAY tab: a physical key went down (mods may hold MOD_REPEAT): 1 if it moved a pot or triggered a block */
void desk_all_notes_off(Desk *d);            /* let go of every key (also when the window loses focus) */
void devices_watch(Desk *d);                 /* once per frame: record what the devices are doing, for their pictures */
void tab_buffer_draw(Desk *d, View *v);   void tab_buffer_key(Desk *d, int key, int mods);   void tab_buffer_text(Desk *d, int ch);
void tab_matrix_draw(Desk *d, View *v);   void tab_matrix_key(Desk *d, int key, int mods);   void tab_matrix_text(Desk *d, int ch);
void tab_seq_draw(Desk *d, View *v);      void tab_seq_key(Desk *d, int key, int mods);      void tab_seq_text(Desk *d, int ch);
void tab_ctrl_draw(Desk *d, View *v);     void tab_ctrl_key(Desk *d, int key, int mods);     void tab_ctrl_text(Desk *d, int ch);
void desk_help_draw(Desk *d);   int desk_help_key(Desk *d, int key);    /* help.c: the F1 page */
void desk_uitest_draw(Desk *d);   /* uitest.c: every control of the UI toolkit in every state, on one page (fez --uitest) */
enum { SETUP_SAVE, SETUP_AUDIO, SETUP_MIDI, SETUP_OSC };
void desk_setup_draw(Desk *d);  void desk_setup_key(Desk *d, int key, int mods);  void desk_setup_text(Desk *d, int ch);   /* setup.c: the F2 page */
void desk_setup_open(Desk *d);
void setup_defaults(Setup *s);
int  setup_write(const Setup *s, char *out, int cap);  /* the setup as text; returns its length */
void setup_read(Setup *s, const char *text);           /* and back (unknown or bad lines are skipped) */
void desk_midi_bytes(Desk *d, const unsigned char *b, int n);   /* MIDI bytes as they arrived: notes play, CCs move pots. Call with the audio locked. */
void desk_osc_packet(Desk *d, const unsigned char *b, int n);   /* one OSC packet: /fez/pot moves a pot, /fez/pulse fires a pulser. Call with the audio locked. */
int desk_osc_encode(unsigned char out[OSC_MSG], int n, int value);   /* the message "/fez/out/N value" as bytes; returns its length */
void ctrl_build_rows(Desk *d);            /* once, after d->regs is filled: the CTRL list with its headings */
const char *ctrl_heading_name(int h);     /* the name of group heading h, where a heading row in d->crow is stored as -(h + 1) */
void tab_scope_draw(Desk *d, View *v);    void tab_scope_key(Desk *d, int key, int mods);    void tab_scope_text(Desk *d, int ch);
void scope_backdrop(Desk *d);                /* the output's waveform, dim, behind every screen (Setup.backdrop; desk_draw calls it last) */
void changes_watch(Desk *d);              /* once per frame: note which registers changed (for the SCOPE tab's list) */
void ctrl_value_text(Desk *d, char *buf, size_t n, int a, int v);   /* a register's value as CTRL shows it */
void tab_fx_draw(Desk *d, View *v);       void tab_fx_key(Desk *d, int key, int mods);       void tab_fx_text(Desk *d, int ch);       /* in tab_fx.c */
void tab_fx_tap(Desk *d, int x, int y);       /* a page name: switch; a row: select it; a bar: start a drag; a selector's choice: make it */
void tab_keys_draw(Desk *d, View *v);     void tab_keys_key(Desk *d, int key, int mods);     void tab_keys_text(Desk *d, int ch);     /* in tab_devices.c */
void tab_sticks_draw(Desk *d, View *v);   void tab_sticks_key(Desk *d, int key, int mods);   void tab_sticks_text(Desk *d, int ch);   /* in tab_devices.c */
const Setting *settings_of(int sub, int *n);   /* a device page's settings rows (tab_devices.c), and how many */
void tab_play_draw_keys(Desk *d, View *v);   /* the KEYS page (tab_play.c); the STICKS picture is tab_play_draw_stick */
void tab_play_draw_stick(Desk *d, View *v);
void tab_play_draw(Desk *d, View *v);     void tab_play_key(Desk *d, int key, int mods);     void tab_play_text(Desk *d, int ch);     /* the desktop's PLAY tab (tab_play.c) */
/* A pot's slider, as the PLAY tab and the tablet's deck draw it: value 0..32767 (below 0 shows as 0), ink its colour, lit
   an amber frame (under a finger, or just moved by a key), label one line under the travel at text size scale. */
void desk_draw_slider(Desk *d, Canvas *cv, int x, int y, int w, int h, int value, int lit, const char *label, int scale);
double pad_light(const FezSynth *s, int n);     /* how lit pad n is: 1 as a block in its set runs, fading to 0 over 200 ms */
void desk_pad_label(const FezSynth *s, int n, char *out, size_t cap);   /* pad n's label: "B3", "B3+" (more blocks) or "--" */
void desk_hand_size(int screen_w, int screen_h, int *w, int *h, int *scale);   /* the handheld's picture for a screen: see desk.c */
int  desk_tab_shown(const Desk *d, int tab);   /* this machine has the tab: KEYS needs a keyboard, STICKS a gamepad (the handheld, or d->gamepads) */
void desk_gamepad_axis(Desk *d, int axis, int raw);   /* a stick moved (SDL axis 0..3, raw -32768..32767): pots MP0..MP3, or the STICKS tab's melody */
void desk_gamepad_button(Desk *d, int button);        /* a gamepad's A B X Y (0..3) on the desktop: pads 0..3 on the STICKS tab */
void desk_gamepad_dpad(Desk *d, int bit, int down);   /* a D-pad direction (1 up, 2 right, 4 down, 8 left) on the STICKS tab: plays like the stick */

#endif
