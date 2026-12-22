/* The desktop UI's frame: layouts and tiles, focus, tabs, the status bar and the keys that work everywhere.
   What goes inside a tile is in tab_*.c. */
#include "desk.h"
#include "ui.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stddef.h>

/* ---------------------------------------------------------------- the tabs */

typedef struct {
  const char *name;
  const char *short_name; /* on the handheld's tab bar, where 256 pixels must hold several */
  void (*draw)(Desk *, View *);
  void (*key)(Desk *, int, int);
  void (*text)(Desk *, int);
  const char *hint; /* shown in the status bar while the tab is focused: items two spaces apart, each a key and
                                   what it does (ui_parse_hints); the details are on the F1 help page */
} TabDef;

static const TabDef TABS[TAB_COUNT] = {
    {"EDITOR",  "EDIT",  tab_editor_draw,  tab_editor_key,  tab_editor_text,
     "Ctrl+Enter apply  Ctrl+R apply+run  Ctrl+B triggers  F3 words"                                                              },
    {"PATCHES", "PATCH", tab_patches_draw, tab_patches_key, tab_patches_text, "Ctrl+S save  Ctrl+D delete  type to filter"        },
    {"CTRL",    "CTRL",  tab_ctrl_draw,    tab_ctrl_key,    tab_ctrl_text,    "Tab units/raw"                                     },
    {"DEVICES", "DEV",   tab_devices_draw, tab_devices_key, tab_devices_text, "Space step/reseed/freeze"                          },
    {"FX",      "FX",    tab_fx_draw,      tab_fx_key,      tab_fx_text,      "Space freeze/type"                                 },
    {"BUFFER",  "BUF",   tab_buffer_draw,  tab_buffer_key,  tab_buffer_text,
     "Space trigger  S stop  R record  F freeze  C clear"                                                                         },
    {"PULSERS", "PULS",  tab_pulsers_draw, tab_pulsers_key, tab_pulsers_text, "Enter adjust BPM  F fire"                          },
    {"SEQ",     "SEQ",   tab_seq_draw,     tab_seq_key,     tab_seq_text,     "Enter clock  R restart  P T pitch/gate  + - length"},
    {"MATRIX",  "MTRX",  tab_matrix_draw,  tab_matrix_key,  tab_matrix_text,  "Backspace delete route"                            },
    {"KEYS",    "KEYS",  tab_keys_draw,    tab_keys_key,    tab_keys_text,
     "Z-M low keys  Q-U high keys  K L ; ' pads  Shift+pad assign  Space all off"                                                 },
    {"PLAY",    "PLAY",  tab_play_draw,    tab_play_key,    tab_play_text,
     "1-8 raise  Q-I lower  A-K blocks 0-7  Z-, blocks 8-F  Space bank"                                                           },
    {"STICKS",  "STCK",  tab_sticks_draw,  tab_sticks_key,  tab_sticks_text,  "left stick plays  A/B/X/Y press the pads"          },
    {"SCOPE",   "SCOPE", tab_scope_draw,   tab_scope_key,   tab_scope_text,
     "the output waveform, and the registers that changed lately"                                                                 },
};

/* ---------------------------------------------------------------- layouts */

/* Five ways to cut the window up, named 1 to 5 like workspaces in a tiling window manager. Rectangles are in thousandths of
   the window (see Frac). Ctrl+Tab cycles through them. Each tile starts on a sensible tab and can be changed with Ctrl+[ ]. */
static void init_layouts(Desk *d) {
  Layout one = {
      "LAYOUT 1",
      3,
      {{0, 0, 580, 1000}, {580, 0, 1000, 400}, {580, 400, 1000, 1000}},
      {TAB_EDITOR,        TAB_SCOPE,           TAB_CTRL              },
      0
  }; /* a tall tile and two small ones */
  Layout two = {
      "LAYOUT 2", 2, {{0, 0, 500, 1000}, {500, 0, 1000, 1000}},
        {TAB_EDITOR,        TAB_CTRL            },
        0
  }; /* a 50/50 split */
  /* (the last number is the layout's fixed tiles: the strip along the top of layout 3 is the scope and stays the scope; not every page is meant for a tile so short) */
  Layout three = {
      "LAYOUT 3",
      3,
      {{0, 0, 1000, 340}, {0, 340, 500, 1000}, {500, 340, 1000, 1000}},
      {TAB_SCOPE,         TAB_CTRL,            TAB_DEVICES           },
      1
  }; /* a wide strip over two halves */
  /* Three equal columns for a big or very wide screen: the editor, the CTRL list, and the scope over the devices. */
  Layout four = {
      "LAYOUT 4",
      4,
      {{0, 0, 340, 1000}, {340, 0, 670, 1000}, {670, 0, 1000, 400}, {670, 400, 1000, 1000}},
      {TAB_EDITOR,        TAB_CTRL,            TAB_SCOPE,           TAB_DEVICES           },
      0
  };
  /* One tile, the whole window: any one tab at its biggest, for a small screen or a projector. */
  Layout five = {"LAYOUT 5", 1, {{0, 0, 1000, 1000}}, {TAB_EDITOR}, 0};
  d->layouts[0] = one;
  d->layouts[1] = two;
  d->layouts[2] = three;
  d->layouts[3] = four;
  d->layouts[4] = five;
  Layout hand = {"HAND", 1, {{0, 0, 1000, 1000}}, {TAB_PATCHES}, 0}; /* the handheld: one tile, the whole screen */
  d->layouts[LAYOUT_HAND] = hand;
}

/* The status line's height (draw_status): two rows on both: the markers and help, then the key hints. */
static int status_row_h(const Desk *d) { return 12 * d->scale; } /* ui_status_row_h, without a UiPage to ask */
int desk_status_height(const Desk *d) {
  int s = d->scale, row = status_row_h(d);
  return d->handheld ? s + 2 * row
                     : 3 * s + 2 * row; /* the rule, then two rows; the desktop has a pixel of air above and below them */
}

/* Turn the layout's fractions into pixel rectangles. Neighbouring tiles share an edge value, so there are no gaps. */
static void compute_rects(Desk *d) {
  const Layout *l = &d->layouts[d->layout];
  int area_h = d->cv.h - desk_status_height(d);
  for (int i = 0; i < l->ntiles; i++) {
    d->rect[i].x = d->cv.w * l->rect[i].x0 / 1000;
    d->rect[i].y = area_h * l->rect[i].y0 / 1000;
    d->rect[i].w = d->cv.w * l->rect[i].x1 / 1000 - d->rect[i].x;
    d->rect[i].h = area_h * l->rect[i].y1 / 1000 - d->rect[i].y;
  }
}

/* The handheld: LAYOUT_HAND, and nothing in the keys cycles away from it (Ctrl+Tab wraps within the desktop layouts). */
void desk_set_handheld(Desk *d) {
  d->handheld = 1;
  d->layout = LAYOUT_HAND;
  d->focus = 0;
  compute_rects(d);
}

/* ---------------------------------------------------------------- set-up */

void desk_init(Desk *d, FezSynth *synth) {
  memset(d, 0, sizeof *d);
  d->synth = synth;
  d->scale = 1;
  d->pulsers_on = 1;
  play_stick_init(&d->stick); /* the stick: nothing held */
  setup_defaults(&d->setup);
  init_layouts(d);
  d->nregs = regview_list(d->regs, MAX_LIST);
  d->npars = regview_params(d->pars, MAX_LIST);
  for (int i = 1; i < d->npars; i++) { /* into address order (an insertion sort), so the MATRIX pick list */
    int a = d->pars[i], k = i;         /* falls under CTRL's group headings; PITCH (100) stays first */
    while (k > 0 && d->pars[k - 1] > a) {
      d->pars[k] = d->pars[k - 1];
      k--;
    }
    d->pars[k] = a;
  }
  ctrl_build_rows(d);
  desk_patches_loaded_blank(d);
  desk_reload_editor(d);
}

void desk_set_scale(Desk *d, int scale) {
  d->scale_user = scale < 0 ? 0 : scale > 4 ? 4 : scale;
  d->scale = d->scale_user ? d->scale_user : (d->cv.w / 480 < 1 ? 1 : d->cv.w / 480 > 4 ? 4 : d->cv.w / 480);
  if (d->handheld)
    d->scale = 1; /* the handheld's screens are laid out for 1; a tablet on its side is 960 wide, which would give 2 */
  compute_rects(d);
}

/* Ctrl+Tab and the F2 page's LAYOUT row. The focused tile stays if the new layout has that many tiles, else the first. */
void desk_set_layout(Desk *d, int layout) {
  d->layout = fez_clamp(layout, 0, DESK_LAYOUTS - 1);
  const Layout *l = &d->layouts[d->layout];
  d->focus = d->focus < l->ntiles ? d->focus : 0;
  /* a fixed tile (layout 3's scope strip) is never where focus starts: the first tile that is not fixed is. The arrows still reach it. */
  if ((l->fixed >> d->focus) & 1)
    for (int i = l->ntiles - 1; i >= 0; i--)
      if (!((l->fixed >> i) & 1)) d->focus = i; /* down to the first free one */
  compute_rects(d);
}

void desk_set_canvas(Desk *d, uint32_t *pixels, int w, int h) {
  d->cv.px = pixels;
  d->cv.w = w;
  d->cv.h = h;
  gfx_unclip(&d->cv);
  desk_set_scale(d, d->scale_user); /* 1024 wide gives scale 2: about 102 columns, as the Pi screen wants */
}

int desk_contains_nocase(const char *hay, const char *needle) {
  size_t n = strlen(needle);
  for (; *hay; hay++) {
    size_t i = 0;
    while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
    if (i == n) return 1;
  }
  return n == 0;
}

void desk_say(Desk *d, const char *msg) {
  snprintf(d->msg, sizeof d->msg, "%s", msg);
  d->msg_since = d->now_ms;
  d->msg_until = d->now_ms + 1600;
}
void desk_tick(Desk *d, double dt_ms) {
  d->now_ms += dt_ms;
  editor_watch_blocks(d);
  devices_watch(d);
  changes_watch(d);
  play_keys_tick(&d->keys, d->synth, dt_ms); /* a KEYS swell opens and closes whichever tab is in front */
  if (d->layouts[d->layout].tab[d->focus] != TAB_STICKS) {
    if (play_stick_active(&d->stick)) tab_devices_stick_release(d); /* STICKS left the front while playing: let go */
  } else play_stick_tick(&d->stick, d->synth, dt_ms);
}
/* The tab's name as the tab bar shows it ("EDITOR", "SEQ", ...). */
const char *desk_tab_name(int tab) { return TABS[tab].name; }

int desk_buttons(const Desk *d) { return d->handheld && !d->typing; }

void desk_fire_gate(Desk *d) { fez_reg_write(d->synth, REG_GATE, 1); }

int desk_pulsers_running(const Desk *d) {
  int any = 0;
  for (int i = 0; i < NUM_PULSERS; i++) any |= d->synth->pulsers[i].on;
  return any;
}

/* Ctrl+P. Anything running: switch it all off, remembering which. Nothing running: bring those back, or switch all four
   on if there is nothing to bring back (a blank patch). pulsers_on is 0 only while there is something remembered. */
void desk_toggle_pulsers(Desk *d) {
  int stop = desk_pulsers_running(d), remembered = 0;
  for (int i = 0; i < NUM_PULSERS; i++) {
    if (d->pulsers_on) d->pul_was[i] = 0; /* forget what is left over from an earlier stop */
    if (stop) d->pul_was[i] |= (unsigned char)d->synth->pulsers[i].on;
    remembered |= d->pul_was[i];
  }
  for (int i = 0; i < NUM_PULSERS; i++) d->synth->pulsers[i].on = !stop && (!remembered || d->pul_was[i]);
  d->pulsers_on = !stop;
  desk_say(d, stop ? "PULSERS OFF" : "PULSERS ON");
}

/* ---------------------------------------------------------------- drawing helpers (character cells) */

void view_text(View *v, int col, int row, const char *s, int colour) {
  gfx_text(&v->d->cv, v->x + col * v->cw, v->y + row * v->rh, s, v->d->scale, gfx_colour(colour));
}

void view_text_right(View *v, int col, int width, int row, const char *s, int colour) {
  int len = (int)strlen(s);
  if (len > width) {
    s += len - width;
    len = width;
  }
  view_text(v, col + width - len, row, s, colour);
}

/* A set of blocks (a trigger set: bit n is block n) as a picture, right-aligned in `width` cells: sixteen 2x2 dots
   (times the scale) a pixel apart, in two rows of eight: blocks 0 to 7 along the top, 8 to F along the bottom, as the
   editor numbers them. A block in the set is a dot in `colour` (the row's ink), one not in it a dark grey dot. The
   picture is 23 x 5 pixels at scale 1, so it fits the 6-character value column the hex "0x0012" used to fill (30 x 9);
   a row of sixteen would need 31 pixels across even with 1-pixel dots. */
void view_blocks(View *v, int col, int width, int row, int set, int colour) {
  int s = v->d->scale;
  int right = v->x + (col + width) * v->cw - s; /* where right-aligned text ends (letters leave their last column blank) */
  ui_block_dots(&v->d->cv, s, right - 23 * s, v->y + row * v->rh, v->rh, (unsigned)set,
                colour); /* the picture is ui.c's (23 pixels wide at scale 1) */
}

void view_fill(View *v, int col, int row, int cols, int rows, int colour) {
  gfx_fill(&v->d->cv, v->x + col * v->cw, v->y + row * v->rh, cols * v->cw, rows * v->rh, gfx_colour(colour));
}

/* A horizontal bar one text row high (with a little air above and below). value is 0..1. */
void view_bar(View *v, int col, int row, int cols, double value, int fg, int bg) {
  int s = v->d->scale, x = v->x + col * v->cw, y = v->y + row * v->rh + 2 * s, w = cols * v->cw, h = v->rh - 4 * s;
  value = value < 0 ? 0 : value > 1 ? 1 : value;
  gfx_fill(&v->d->cv, x, y, w, h, gfx_colour(bg));
  gfx_fill(&v->d->cv, x, y, (int)(value * w + 0.5), h, gfx_colour(fg));
}

/* Text too long for its space scrolls by itself, so nothing has to be cut off: 3 s still at the top (time to start
   reading), then up one line every 1.2 s, 3 s still at the end, and back to the top. The time is d->now_ms, so the
   drawing needs no state of its own: the caller only says when this text first showed. */
#define SCROLL_HOLD_MS 3000.0
#define SCROLL_LINE_MS 1200.0
void view_lines_scroll(View *v, int col, int row, int rows, char lines[][64], const int *colours, int n, double since_ms) {
  if (rows <= 0) return;
  int extra = n - rows, top = 0; /* extra: how many lines do not fit */
  if (extra > 0) {
    double cycle = 2 * SCROLL_HOLD_MS + extra * SCROLL_LINE_MS;
    double t = fmod(v->d->now_ms - since_ms, cycle);
    if (t < 0) t = 0;
    top = t < SCROLL_HOLD_MS ? 0 : (int)((t - SCROLL_HOLD_MS) / SCROLL_LINE_MS);
    if (top > extra) top = extra;
  }
  for (int i = 0; i < rows && top + i < n; i++) view_text(v, col, row + i, lines[top + i], colours[top + i]);
}

/* Break text into lines of at most `width` characters at spaces. Returns the number of lines (at most max_lines). */
int wrap_text(const char *s, int width, char lines[][64], int max_lines) {
  int n = 0, len = 0;
  if (width > 63) width = 63;
  if (max_lines > 0) lines[0][0] = '\0';
  while (*s && max_lines > 0) {
    while (*s == ' ') s++;
    char word[64];
    int k = 0;
    while (*s && *s != ' ' && k < 63) word[k++] = *s++;
    word[k] = '\0';
    if (!k) break;
    if (len > 0 && len + 1 + k > width) {
      if (n + 1 >= max_lines) return n + 1;
      n++;
      lines[n][0] = '\0';
      len = 0;
    }
    if (len > 0) lines[n][len++] = ' ';
    if (len + k > 63) k = 63 - len;
    memcpy(lines[n] + len, word, (size_t)k);
    len += k;
    lines[n][len] = '\0';
  }
  return len > 0 || n > 0 ? n + 1 : 0;
}

/* ---------------------------------------------------------------- drawing */

/* The handheld's picture for a screen of screen_w x screen_h pixels. Pixel text only looks right at a whole-number scale (at
   2.5x some pixels come out twice as wide as others), so: the largest whole scale that still leaves at least 256x192, the
   size the handheld screens were laid out for, and then a picture of screen / scale, so the screen is filled rather than
   bordered. The screens are drawn in proportion, so a picture larger than 256x192 just gets more room. Examples: the Brick,
   1024x768: 4x, 256x192. 720x480: 2x, 360x240. 640x480: 2x, 320x240. 320x240: 1x, 320x240. A screen smaller than 256x192
   still gets 256x192 at 1x (cropped by SDL; no such device is known). */
void desk_hand_size(int screen_w, int screen_h, int *w, int *h, int *scale) {
  int k = screen_w / 256 < screen_h / 192 ? screen_w / 256 : screen_h / 192;
  if (k < 1) k = 1;
  *scale = k;
  *w = screen_w / k < 256 ? 256 : screen_w / k;
  *h = screen_h / k < 192 ? 192 : screen_h / k;
}

/* KEYS plays the computer keyboard as a piano, which a handheld does not have, and PLAY moves the pots from it (the tablet
   has its own PLAY deck of sliders, touch.c); STICKS plays a gamepad's left stick: always
   on the handheld, and on the desktop while a gamepad is plugged in. The tablet shows the scope all the time, in a strip of
   its own (touch_init), so it has no SCOPE screen. */
int desk_tab_shown(const Desk *d, int t) {
  return t == TAB_KEYS || t == TAB_PLAY ? !d->handheld
         : t == TAB_STICKS              ? d->handheld || d->gamepads > 0
         : t == TAB_SCOPE               ? !d->tablet
                                        : 1;
}

/* The tablet: a finger on the screen. The places come from the last drawing (d->bar, d->list, the editor's chips), so what
   a finger finds is what it saw. */
int desk_tap(Desk *d, int x, int y) {
  d->drag.w = 0; /* a new finger: no drag until a CTRL bar starts one */
  if (d->tp.mode != TP_CLOSED) {
    trigpick_close(d);
    return -1;
  } /* the trigger pop-up's boxes are on the deck: a finger on the screen closes it */
  if (y >= d->bar.y && y < d->bar.y + d->bar.h)
    for (int i = 0; i < d->bar.n; i++)
      if (x >= d->bar.x0[i] && x < d->bar.x1[i]) return d->bar.tab[i];
  switch (d->layouts[d->layout].tab[d->focus]) {
  case TAB_EDITOR: desk_editor_tap(d, x, y); break;
  case TAB_CTRL: tab_ctrl_tap(d, x, y); break;
  case TAB_PATCHES: tab_patches_tap(d, x, y); break;
  case TAB_SEQ: tab_seq_tap(d, x, y); break;
  case TAB_MATRIX: tab_matrix_tap(d, x, y); break;
  case TAB_PULSERS: tab_pulsers_tap(d, x, y); break;
  case TAB_BUFFER: tab_buffer_tap(d, x, y); break;
  case TAB_FX: tab_fx_tap(d, x, y); break;
  case TAB_DEVICES: tab_devices_tap(d, x, y); break;
  default: break;
  }
  return -1;
}

/* Relative, not absolute: the value moves by how far the finger has gone, so landing on a row never changes it. The whole
   bar's width is worth drag.span, the range the bar shows, so the bar's end follows the finger. A few pixels of wobble are
   ignored, so a tap stays a tap. The screen that started the drag (drag.tab) must still be in front. */
void desk_drag(Desk *d, int dx) {
  if (!d->drag.w || d->layouts[d->layout].tab[d->focus] != d->drag.tab) return;
  if (dx > -4 && dx < 4) dx = 0;
  /* 0) a weight bar (curve 3) is drawn at the cube root of the weight, so the finger moves in that space: x is the bar's position, -1 to 1
        (the whole width is 2), and the weight is 32767 x x^3. A small weight then takes a good stretch of the bar's middle. */
  if (d->drag.route >= 0 && d->drag.curve == 3) {
    double x0 = cbrt(d->drag.from / 32768.0), x = x0 + 2.0 * dx / d->drag.w;
    x = x < -1 ? -1 : x > 1 ? 1 : x;
    if (d->drag.route < d->synth->nroutes)
      d->synth->routes[d->drag.route].w = fez_clamp((int)floor(32767.0 * x * x * x + 0.5), d->drag.lo, d->drag.hi);
    return;
  }
  /* 1) the value under the finger: long long, since dx x span can pass an int's range on a wide screen */
  long long v = d->drag.from + (long long)dx * d->drag.span / d->drag.w;
  /* 2) rounded to the step (the SEQ's whole notes), half up (fez_floor_div keeps negative values right) */
  if (d->drag.snap > 1) v = (long long)fez_floor_div((int)v + d->drag.snap / 2, d->drag.snap) * d->drag.snap;
  int val = fez_clamp((int)(v < -100000 ? -100000 : v > 100000 ? 100000 : v), d->drag.lo, d->drag.hi);
  /* 3) where it goes */
  if (d->drag.route >= 0) {
    if (d->drag.route < d->synth->nroutes) d->synth->routes[d->drag.route].w = val;
  } else regview_write(d->synth, d->drag.addr, val);
}

/* A tab calls this while it draws with the help of the setting under its cursor; the status line shows it. Only the
   focused tile counts: the others are only looking. The text must stay valid until the frame ends (a table's string). */
void desk_page_help(View *v, const char *help) {
  if (v->focused) v->d->page_help = help;
}

static void draw_tile(Desk *d, int i) {
  Canvas *cv = &d->cv;
  int tab = d->layouts[d->layout].tab[i], focused = i == d->focus,
      tile_fixed = (int)((d->layouts[d->layout].fixed >> i) & 1);
  int x = d->rect[i].x, y = d->rect[i].y, w = d->rect[i].w, h = d->rect[i].h;
  /* No tab bar on the tablet: its deck's PAGE button changes screen, and a bar of small names was too small a target for a
     finger. (The tablet's scope strip, a tile that is never focused, never had one either.) The handheld keeps its bar. */
  int bare = d->handheld && (!focused || d->tablet);
  int s = d->scale;

  gfx_clip(cv, x, y, w, h);
  gfx_fill(cv, x, y, w, h, gfx_colour(COL_BG));
  UiPage bar; /* the tab bar, drawn with the UI toolkit */
  ui_begin(&bar, d, x, y, w, h);
  bar.ink = focused ? COL_FG : COL_DIM; /* the focused tile's bar in full ink, the others' dimmer */
  int th = bare ? 0 : ui_tab_h(&bar, 0);
  if (focused) {
    d->bar.n = 0;
    d->bar.y = y;
    d->bar.h = th;
  } /* where each tab name lands, for a finger (desk_tap) */
  if (!bare) {

    /* 1. the tab bar: the tabs that fit, always including the showing one. When some are hidden, "<" and ">" mark which side.
     Each tab takes its name plus two cells (ui_tab pads it a cell each side). We start with the showing tab and add its
     neighbours (right first, then left) for as long as the bar has room. The handheld uses the short names. */
    ui_tab_bar(&bar, x, y, w, 0);
#define TAB_NAME(t) (d->handheld ? TABS[t].short_name : TABS[t].name)
    int list[TAB_COUNT], n = 0, at = 0; /* the tabs this machine has, and where the showing one is among them */
    for (int t = 0; t < TAB_COUNT; t++)
      if (desk_tab_shown(d, t) || t == tab) {
        if (t == tab) at = n;
        list[n++] = t;
      }                                               /* the showing tab always (a gamepad unplugged while STICKS shows) */
    int cw = GFX_CELL_W * s, room = (w - 2 * s) / cw; /* the bar's width in cells */
    int first = at, last = at, used = (int)strlen(TAB_NAME(tab)) + 2;
    for (int grew = 1; grew;) {
      grew = 0;
      if (last + 1 < n && used + (int)strlen(TAB_NAME(list[last + 1])) + 2 <= room - (first > 0 ? 1 : 0)) {
        last++;
        used += (int)strlen(TAB_NAME(list[last])) + 2;
        grew = 1;
      }
      if (first > 0 && used + (int)strlen(TAB_NAME(list[first - 1])) + 2 <= room - (last + 1 < n ? 1 : 0)) {
        first--;
        used += (int)strlen(TAB_NAME(list[first])) + 2;
        grew = 1;
      }
    }
    int px = x + s, ty = y + (th - 6 * s) / 2 - s; /* ty: where "<" and ">" go, centred as ui_tab centres its names */
#define BAR_SPAN(t, from, to)                                                                                               \
  do {                                                                                                                      \
    if (focused && !tile_fixed) {                                                                                           \
      int k = d->bar.n++;                                                                                                   \
      d->bar.tab[k] = (t);                                                                                                  \
      d->bar.x0[k] = (from);                                                                                                \
      d->bar.x1[k] = (to);                                                                                                  \
    }                                                                                                                       \
  } while (0)
    if (first > 0) {
      gfx_text(cv, px, ty, "<", s, gfx_colour(COL_BG));
      BAR_SPAN(list[first - 1], px, px + cw);
      px += cw;
    }
    for (int i = first; i <= last; i++) {
      int t = list[i], tw = ui_tab(&bar, px, y, TAB_NAME(t), t == tab, 0);
      BAR_SPAN(t, px, px + tw);
      px += tw;
    }
    if (last + 1 < n) {
      gfx_text(cv, px, ty, ">", s, gfx_colour(COL_BG));
      BAR_SPAN(list[last + 1], px, px + cw);
    }
#undef BAR_SPAN
#undef TAB_NAME
  }

  /* 2. the tab's own content, in a view inside the tile */
  View v;
  v.d = d;
  v.focused = focused;
  v.cw = GFX_CELL_W * s;
  v.rh = GFX_CELL_H * s;
  v.x = x + 5;
  v.y = y + th + 3;
  v.w = w - 10;
  v.h = h - th - 6;
  v.cols = v.w / v.cw;
  v.rows = v.h / v.rh;
  gfx_clip(cv, v.x - 1, v.y - 1, v.w + 2, v.h + 2);
  TABS[tab].draw(d, &v);

  /* 3. the border. The focused tile gets a thick frame in the ink (2 pixels, more at larger text scales); the others a thin
     dim one, so the focused tile is plain at a glance. The content starts 5 pixels in, so a frame up to 4 thick never covers it. */
  gfx_clip(cv, x, y, w, h);
  if (focused) {
    int t = s < 2 ? 2 : s > 4 ? 4 : s, round = gfx_round(w, h);
    /* each ring one level less round than the one outside it, so the rings fit inside each other with no gaps at the corners */
    for (int k = 0; k < t; k++)
      gfx_round_frame(cv, x + k, y + k, w - 2 * k, h - 2 * k, round - k < 0 ? 0 : round - k, gfx_colour(COL_FG));
  } else gfx_frame(cv, x, y, w, h, gfx_colour(COL_LINE));
}

/* The status line, along the bottom, drawn with the UI toolkit (ui.c). A rule over it, then:
     desktop   row 1: the layout, patch and pulsers, the MUTED and REC markers, and the latest message; at the right the
                      CLIP and NAN flags and the CPU meter.
               row 2: the focused tab's key hints, from the left.
     handheld  row 1: the markers, then the message or the selected setting's help, then the CPU meter.
               row 2: the button hints, from the left.
   Row 1 shows the message while one is up, otherwise the help the focused page gave to desk_page_help.
   Hints too wide for their space slide along, and so does a long message, so nothing is cut off for good. */

/* How far (in pixels) text `extra` pixels too wide has slid, `t` ms after it first showed: still for `hold` ms, then a
   character's width every `step` ms, then still at the end. Returns 0 if it fits. */
static int slide(int extra, int cw, double t, double hold, double step) {
  if (extra <= 0 || t < hold) return 0;
  int steps = (int)((t - hold) / step), most = (extra + cw - 1) / cw;
  return (steps > most ? most : steps) * cw;
}

/* An inverted chip (ink, with the text in the ground): MUTED, REC 0:12, CLIP, NAN. Returns its width. */
static int status_chip(UiPage *p, int x, int y, const char *text) {
  int w = ((int)strlen(text) + 1) * p->cw + p->s;
  gfx_round_fill(p->cv, x, y, w, status_row_h(p->d), 3, gfx_colour(COL_FG));
  gfx_text(p->cv, x + p->cw / 2 + p->s, y + 2 * p->s, text, p->s, gfx_colour(COL_BG));
  return w;
}

static void draw_status(Desk *d) {
  Canvas *cv = &d->cv;
  int s = d->scale, sh = desk_status_height(d), y = cv->h - sh, row = status_row_h(d), cw = GFX_CELL_W * s;
  UiPage p;
  gfx_unclip(cv);
  ui_begin(&p, d, 0, y, cv->w, sh);
  gfx_fill(cv, 0, y, cv->w, sh, gfx_colour(COL_BG));
  if (!d->handheld)
    gfx_fill(cv, 0, y, cv->w, s, gfx_colour(COL_FG)); /* the rule (the handheld's one tile has its own frame just above) */
  int y1 = y + (d->handheld ? s : 2 * s),
      y2 = y1 + row; /* the rows' tops (the handheld's rule is one pixel thinner above) */

  /* 1. the right end of row 1: the CPU meter, and the CLIP and NAN flags left of it.
     The meter is how much of real time the audio callback uses: full is 100 percent, the point where the sound crackles.
     The fill is the recent average; the tick is the worst of the last few seconds plus the time the UI held the audio
     lock (main.c; drawing does not hold it), which is what predicts a dropout. */
  int meter_w = (d->handheld ? 6 : 10) * cw, label_w = 4 * cw;
  int mx = cv->w - meter_w - 2 * s;
  UiRect mr = {mx, y1, meter_w, row};
  ui_meter(&p, mr, d->cpu > 1 ? 1 : d->cpu, d->cpu_peak > 1 ? 1 : d->cpu_peak, 0);
  gfx_text(cv, mx - label_w + cw / 2, y1 + 2 * s, "CPU", s, gfx_colour(COL_DIM));
  int right = mx - label_w; /* where the flags end */
  /* NAN: the sound went bad (a number that is not a number) and the core silenced it. That is a bug in the synth or a
     runaway patch, never normal, so it is flagged for 3 s after each new one. The core counts them; we watch the count. */
  if (d->synth->audio.nan_count != d->nan_seen) {
    d->nan_seen = d->synth->audio.nan_count;
    d->nan_until = d->now_ms + 3000;
  }
  if (d->clip)
    right -=
        status_chip(&p, right - 5 * cw - s, y1, "CLIP") + cw; /* CLIP: the output reached full scale in the last second */
  if (d->nan_until > d->now_ms) right -= status_chip(&p, right - 4 * cw - s, y1, "NAN") + cw;

  /* 2. the left end of row 1: the head (desktop only: 256 pixels leave no room), then the markers */
  int hx = 0;
  if (!d->handheld) {
    char head[96];
    snprintf(head, sizeof head, " %s ",
             d->loaded_name); /* just the patch: the layout shows in the tiles, the pulsers on PULSERS and PLAY */
    gfx_text(cv, 0, y1 + 2 * s, head, s, gfx_colour(COL_FG)); /* the ink, so the dim help beside it reads as another thing */
    hx = (int)strlen(head) * cw;
  } else hx = s;
  if (d->muted) hx += status_chip(&p, hx, y1, "MUTED") + cw; /* the global mute (Shift+Esc), so it cannot be missed */
  if (!d->pulsers_on && !desk_pulsers_running(d))            /* Ctrl+P stopped them all: said only while it is so */
    hx += status_chip(&p, hx, y1, d->handheld ? "PULS OFF" : "PULSERS OFF") + cw;
  if (d->recording) { /* a take is being recorded: how long so far */
    char rec[32];
    int secs = (int)d->rec_secs;
    snprintf(rec, sizeof rec, "REC %d:%02d", secs / 60, secs % 60);
    hx += status_chip(&p, hx, y1, rec) + cw;
  }

  /* 3. the hints: what the focused tab's keys do (or the setup page's, the trigger pop-up's, the handheld buttons') */
  const char *text = d->tp.mode != TP_CLOSED ? trigpick_hint(d)
                     : d->setup_open
                         ? (desk_buttons(d) ? "A use  X mode  NEXT/PREV tab  B close" : "Enter use device  Space mode")
                     : d->hint_override ? d->hint_override
                                        : TABS[d->layouts[d->layout].tab[d->focus]].hint;
  if (strcmp(text, d->hint_shown) != 0) {
    snprintf(d->hint_shown, sizeof d->hint_shown, "%s", text);
    d->hint_since = d->now_ms;
  }
  int msg_on = d->msg_until > d->now_ms;

  /* 4. row 1 after the markers: the message while one shows, else the page's help for the selected setting. A message
     slides if it is too long (1 s still, then along), and stays up until it has been seen to its end; help is cut to fit. */
  int mroom = right - cw - hx;
  int gap = d->handheld ? 0 : 2 * cw; /* set the help apart from the head on the desktop */
  const char *page_help =
      d->help_override ? d->help_override : d->page_help; /* (the handheld's open palette: its word's help) */
  if (!msg_on && page_help && mroom - gap > 0) {
    /* The page's help, too long for its room (a word's stack picture and sentence): it slides over and over like the hints, 2 s
       still at each end. The glow (phosphor) smears moving text, so with it on the slide steps are slower, to stay readable. */
    if (strncmp(page_help, d->help_shown, sizeof d->help_shown - 1) != 0) {
      snprintf(d->help_shown, sizeof d->help_shown, "%s", page_help);
      d->help_since = d->now_ms;
    }
    double step = d->setup.glow ? 160.0 : 80.0;
    int extra = (int)strlen(page_help) * cw - cw + s - (mroom - gap), shift = 0;
    if (extra > 0) {
      double period = 2000 + ((extra + cw - 1) / cw) * step + 2000;
      shift = slide(extra, cw, fmod(d->now_ms - d->help_since, period), 2000, step);
    }
    gfx_clip(cv, hx + gap, y1, mroom - gap, row);
    gfx_text(cv, hx + gap - shift, y1 + 2 * s, page_help, s, gfx_colour(COL_DIM));
    gfx_unclip(cv);
  }
  if (msg_on && mroom > 0) {
    int extra = (int)strlen(d->msg) * cw - mroom;
    int shift = slide(extra, cw, d->now_ms - d->msg_since, 1000, 80);
    if (extra > 0) {
      double need = d->msg_since + 1000 + ((extra + cw - 1) / cw) * 80.0 + 1500;
      if (d->msg_until < need) d->msg_until = need;
    }
    gfx_clip(cv, hx, y1, mroom, row);
    gfx_text(cv, hx - shift, y1 + 2 * s, d->msg, s, gfx_colour(COL_FG));
    gfx_unclip(cv);
  }

  /* 5. the hints, in row 2, from the left. Too wide, they slide over and
     over: 3 s still at the start, along, 3 s still at the end. */
  UiHint hints[16];
  char buf[200];
  int n = ui_parse_hints(text, hints, 16, buf, sizeof buf), buttons = desk_buttons(d);
  int hy = y2, hx0 = d->handheld ? s : cw, room = cv->w - hx0 - s; /* the desktop lines up with row 1, a character in */
  int hw = ui_hints_width(&p, hints, n, buttons), extra = hw - room;
  int shift = 0;
  if (extra > 0) {
    double period = 3000 + ((extra + cw - 1) / cw) * 80.0 + 3000;
    shift = slide(extra, cw, fmod(d->now_ms - d->hint_since, period), 3000, 80);
  }
  gfx_clip(cv, hx0, hy, room, row);
  ui_hints(&p, hx0 - shift, hy, hints, n, buttons); /* from the left, on every screen */
  gfx_unclip(cv);
}

/* The "quit?" dialog: a centred box over whatever is showing, at the text size of the rest of the screen. */
static void draw_quit_dialog(Desk *d) {
  Canvas *cv = &d->cv;
  UiPage p;
  ui_begin(&p, d, 0, 0, cv->w, cv->h);
  int s = d->scale, cw = p.cw, ch = p.ch;
  const char *hint = "Enter or Ctrl+Q  quit        Esc  stay";
  int w = ((int)strlen(hint) + 4) * cw, h = ch * 4;
  if (w > cv->w) w = cv->w; /* a very small window: the text is cut, not the box */
  UiRect r = {(cv->w - w) / 2, (cv->h - h) / 2, w, h};
  ui_popup_frame(&p, r);
  gfx_text(cv, r.x + 2 * cw, r.y + ch - s, "QUIT FEZ?", s, gfx_colour(COL_FG));
  gfx_text(cv, r.x + 2 * cw, r.y + ch * 5 / 2 - s, hint, s, gfx_colour(COL_DIM));
}

void desk_draw(Desk *d) {
  gfx_unclip(&d->cv);
  d->circle_r = 0;     /* set again below if the STICKS circle is drawn */
  d->page_help = NULL; /* the tabs set it as they draw (desk_page_help); the status line shows it */
  gfx_fill(&d->cv, 0, 0, d->cv.w, d->cv.h, gfx_colour(COL_BG));
  if (d->uitest) {
    desk_uitest_draw(d);
    return;
  } /* fez --uitest: the toolkit's test page, and nothing else */
  const Layout *l = &d->layouts[d->layout];
  if (d->focus >= l->ntiles) d->focus = 0;
  for (int i = 0; i < l->ntiles; i++) draw_tile(d, i);
  if (d->help) desk_help_draw(d);             /* F1: the help page covers the tiles */
  else if (d->setup_open) desk_setup_draw(d); /* F2: so does the setup page */
  draw_status(d);
  trigpick_draw(d);                         /* the trigger pop-up, over the screen (when open) */
  if (d->quit_ask) draw_quit_dialog(d);     /* Ctrl+Q: on top of everything */
  if (d->setup.backdrop) scope_backdrop(d); /* last: it only paints what is still bare background */
}

/* ---------------------------------------------------------------- keys */

/* Move focus to the nearest tile in a direction. "Nearest" is measured between tile centres, counting sideways
   distance double so that Ctrl+Right prefers the tile straight across over one far above or below. */
static void move_focus(Desk *d, int dx, int dy) {
  if (d->handheld) return; /* one screen (the tablet's scope strip is never focused) */
  int n = d->layouts[d->layout].ntiles, best = -1, best_cost = 0;
  int fx = d->rect[d->focus].x + d->rect[d->focus].w / 2, fy = d->rect[d->focus].y + d->rect[d->focus].h / 2;
  for (int i = 0; i < n; i++) {
    if (i == d->focus) continue;
    int cx = d->rect[i].x + d->rect[i].w / 2 - fx, cy = d->rect[i].y + d->rect[i].h / 2 - fy;
    int along = dx ? cx * dx : cy * dy, across = dx ? cy : cx;
    if (along <= 0) continue; /* not in that direction */
    if (across < 0) across = -across;
    int cost = along + 2 * across;
    if (best < 0 || cost < best_cost) {
      best = i;
      best_cost = cost;
    }
  }
  if (best >= 0) d->focus = best;
}

/* ---------------------------------------------------------------- the keyboard device's keys */

/* The tracker layout, the one trackers and many DAWs use for "musical typing": two rows of piano. The bottom row's white
   keys are Z X C V B N M with the black keys S D G H J above; the next row up repeats it an octave higher (Q W E R T Y U
   with 2 3 5 6 7). A key's position in these strings is its distance in semitones above the bottom C. The characters are
   physical positions (the app converts scancodes), so it works on any keyboard layout. */
const char KB_KEYS_LOW[13] = "zsxdcvgbhnjm";
const char KB_KEYS_HIGH[13] = "q2w3er5t6y7u";

const char KB_KEYS_PAD[4] = {'k', 'l', ';', '\''};
const char PLAY_BLOCK_KEYS[NUM_BLOCKS + 1] = "asdfghjkzxcvbnm,";

static int kb_semitones(int ch) {
  for (int i = 0; i < 12; i++) {
    if (KB_KEYS_LOW[i] == ch) return i;
    if (KB_KEYS_HIGH[i] == ch) return 12 + i;
  }
  return -1;
}

/* A computer key went down or up. Which keys play, and when, is the desktop's business (only the KEYS tab plays, never under
   a dialog); what they play is the keyboard device's (play_key in core/play.c). */
int desk_note_key(Desk *d, int ch, int down, int mods) {
  if (ch < 0 || ch >= 128) return 0;
  int front = d->layouts[d->layout].tab[d->focus];
  for (int p = 0; p < 4; p++)
    if (ch == KB_KEYS_PAD[p]) { /* k l ; ' press pads 0..3, on the KEYS tab only (PLAY has a key per block) */
      if (!down) {
        int was = (d->pad_held >> p) & 1;
        d->pad_held &= (unsigned char)~(1 << p);
        return was;
      }
      if (d->help || d->setup_open || d->quit_ask || d->tp.mode != TP_CLOSED || front != TAB_KEYS)
        return 0;                                                     /* (the pop-up: the key goes to it) */
      if (mods & MOD_SHIFT) trigpick_open_source(d, REG_PADBLK0 + p); /* Shift: choose the pad's blocks instead */
      else if (!((d->pad_held >> p) & 1)) fez_pad(d->synth, p);       /* key repeat: already down, press once */
      d->pad_held |= (unsigned char)(1 << p);
      return 1;
    }
  if (!down)
    return play_key(&d->keys, d->synth, ch, 0,
                    0); /* a key up is always honoured, even if the page was left meanwhile, or the note would hang */
  if (d->help || d->setup_open || d->quit_ask) return 0; /* a page or the quit dialog is open: no notes */
  int semi = kb_semitones(ch);
  const Layout *l = &d->layouts[d->layout];
  if (semi < 0 || l->tab[d->focus] != TAB_KEYS) return 0; /* only the KEYS tab plays */
  return play_key(&d->keys, d->synth, ch, semi, 1);
}

/* The PLAY tab: the number row raises a slider and the letter row under it lowers it (1 and Q for the first, 8 and I for the
   eighth), so each slider has a pair of keys one above the other. The step is the CTRL bars' (regview_step): a tap is fine,
   a held key's repeats move faster, Shift jumps, and a second tap of the same key within DOUBLE_TAP_MS sends the slider
   all the way (top or bottom). B swaps the sliders between MP0..7 and MP8..15. These come as physical keys,
   not typed text, because only a key event says whether it is a repeat (main.c). */
#define DOUBLE_TAP_MS 350 /* about a double click's time; the clock is the frame's, so it is good to about 32 ms */

int desk_pot_key(Desk *d, int ch, int mods) {
  static const char UP[] = "12345678", DOWN[] = "qwertyui";
  if (d->help || d->setup_open || d->quit_ask || d->tp.mode != TP_CLOSED || d->layouts[d->layout].tab[d->focus] != TAB_PLAY)
    return 0;
  /* the block keys: the A row triggers blocks 0 to 7 and the Z row 8 to 15, each block runs at the next tick. A held key's
     repeats trigger nothing more. Shift opens the block's trigger pop-up instead (what else triggers it). */
  const char *bk = ch ? strchr(PLAY_BLOCK_KEYS, ch) : NULL;
  if (bk) {
    int b = (int)(bk - PLAY_BLOCK_KEYS);
    if (mods & MOD_SHIFT) trigpick_open_block(d, b);
    else if (!(mods & MOD_REPEAT)) fez_trigger(d->synth, 1 << b);
    return 1;
  }
  const char *u = ch ? strchr(UP, ch) : NULL,
             *w = ch ? strchr(DOWN, ch) : NULL; /* (strchr finds the ending '\0' too: ch 0 is no key) */
  if (!u && !w) return 0;
  int pot = d->play_bank * 8 + (int)(u ? u - UP : w - DOWN), dir = u ? 1 : -1;
  int now = fez_reg_read(d->synth, REG_MP0 + pot);
  if (now < 0) now = 0; /* a stick left it below 0: the slider starts from its bottom */
  /* a double tap: the same key pressed afresh twice, close together. A held key's repeats are not taps, so holding never
     jumps, and nor are Shift presses (Shift has its own jump); the jump forgets the tap, so a third quick tap is a plain
     step again. */
  int tap = !(mods & (MOD_REPEAT | MOD_SHIFT));
  int twice = tap && ch == d->play_tap && d->play_tap_at && d->now_ms + 1 - d->play_tap_at < DOUBLE_TAP_MS;
  if (tap) {
    d->play_tap = twice ? 0 : ch;
    d->play_tap_at = d->now_ms + 1;
  } /* + 1: 0 means never */
  else
    d->play_tap = 0; /* anything else between two taps breaks them up */
  int to = twice ? (dir > 0 ? 32767 : 0) : now + dir * regview_step(512, 4096, desk_step_size(mods));
  fez_set_pot(d->synth, pot, fez_clamp(to, 0, 32767));
  d->play_moved = pot;
  d->play_moved_at = d->now_ms + 1; /* + 1: 0 means never */
  return 1;
}

void desk_all_notes_off(Desk *d) {
  play_keys_off(&d->keys, d->synth);
  d->pad_held = 0;
} /* also forget held pad keys: their key-ups may never come */

void desk_key(Desk *d, int key, int mods) {
  Layout *l = &d->layouts[d->layout];
  int *tab = &l->tab[d->focus];
  int fixed = (int)((l->fixed >> d->focus) & 1); /* this tile's tab cannot change */
  /* PANIC: Shift+Esc toggles the global mute from any tab, even in the middle of typing a number. Plain Esc is left alone,
     because most tabs use it to cancel an entry. */
  if (key == KEY_ESC && (mods & MOD_SHIFT)) {
    d->muted = !d->muted;
    return;
  }
  if (d->quit_ask) { /* the quit dialog takes every key: Enter or Ctrl+Q again says yes, the rest say no */
    if (key == KEY_ENTER || (key == 'q' && (mods & (MOD_CTRL | MOD_ALT)))) d->quit = 1;
    d->quit_ask = 0;
    return;
  }
  if (d->tp.mode != TP_CLOSED) {
    trigpick_key(d, key, mods);
    return;
  } /* the trigger pop-up takes every key until Esc closes it */
  if (key == KEY_F2 && !d->help && (!d->handheld || d->tablet) && !d->setup_open) {
    desk_setup_open(d);
    return;
  } /* F2 opens the setup page ... */
  if (d->setup_open) {
    desk_setup_key(d, key, mods);
    return;
  } /* ... which takes every key until F2 or Esc closes it */
  if (key == KEY_F1 && !d->help && (!d->handheld || d->tablet)) {
    d->help = 1;
    d->help_top = 0;
    return;
  } /* F1 opens the help page ... */
  if (d->help) {
    desk_help_key(d, key);
    return;
  }              /* ... which takes every key until F1 or Esc closes it */
  switch (key) { /* F5 to F9 jump the focused tile straight to a tab */
  case KEY_F5:
    if (!fixed) *tab = TAB_EDITOR;
    return;
  case KEY_F6:
    if (!fixed) *tab = TAB_CTRL;
    return;
  case KEY_F7:
    if (!fixed) *tab = TAB_DEVICES;
    return;
  case KEY_F8:
    if (!fixed) *tab = TAB_MATRIX;
    return;
  case KEY_F9:
    if (!fixed && !d->handheld) *tab = TAB_KEYS;
    return; /* KEYS is desktop only */
  default: break;
  }
  if (mods & (MOD_CTRL | MOD_ALT)) {
    switch (key) {
    case KEY_LEFT: move_focus(d, -1, 0); return;
    case KEY_RIGHT: move_focus(d, 1, 0); return;
    case KEY_UP: move_focus(d, 0, -1); return;
    case KEY_DOWN: move_focus(d, 0, 1); return;
    case '[':
      if (fixed) return;
      do *tab = (*tab + TAB_COUNT - 1) % TAB_COUNT;
      while (!desk_tab_shown(d, *tab));
      return;
    case ']':
      if (fixed) return;
      do *tab = (*tab + 1) % TAB_COUNT;
      while (!desk_tab_shown(d, *tab));
      return;
    case KEY_TAB:
      if (d->handheld) return;                            /* one screen: no other layouts (a tablet has a keyboard) */
      desk_set_layout(d, (d->layout + 1) % DESK_LAYOUTS); /* no message: the new tiles say which layout it is */
      return;
    case '=':
    case '+':
      if (!d->handheld) desk_set_scale(d, d->scale + 1);
      return; /* the small screens are laid out for 1 */
    case '-':
      if (!d->handheld) desk_set_scale(d, d->scale > 1 ? d->scale - 1 : 1);
      return;                            /* never 0: desk_set_scale reads 0 as "automatic" */
    case 't': d->rec_toggle = 1; return; /* record a take of the output: main.c does the work (Ctrl+R is the editor's run) */
    case 'g': desk_fire_gate(d); return;
    case 'p': desk_toggle_pulsers(d); return;
    case '7':
    case '8':
    case '9':
    case '0': /* fire pulser P0..P3 from any tab, on the next tick (as TRIG does) */
      fez_pulse(d->synth, key == '0' ? 3 : key - '7');
      return;
    case 'n':
    case 's':
      if (fixed) { /* the Patches tab goes in another tile */
        int t = 0;
        while (t < l->ntiles && ((l->fixed >> t) & 1)) t++;
        if (t >= l->ntiles) return;
        d->focus = t;
        tab = &l->tab[t];
      }
      *tab = TAB_PATCHES;
      if (key == 'n') desk_patches_begin_new(d);
      else desk_patches_begin_save(d);
      return; /* new blank patch: asks first, in the Patches tab */
    case 'q':
      d->quit_ask = 1;
      return;       /* ask first: a stray Ctrl+Q must not end a performance (on the USB image it powers off) */
    default: break; /* other chords go to the tab (the editor has several) */
    }
  }
  TABS[*tab].key(d, key, mods);
}

void desk_text(Desk *d, int ch) {
  if (d->help || d->quit_ask) return; /* a page or the quit dialog is open: typing does nothing */
  if (d->tp.mode != TP_CLOSED) {
    trigpick_text(d, ch);
    return;
  }
  if (d->setup_open) {
    desk_setup_text(d, ch);
    return;
  }
  TABS[d->layouts[d->layout].tab[d->focus]].text(d, ch);
}

/* Copy the control state and the audio fields used by register reads and meters. Skip the reverb
   arrays and both large sample rings. The two ring pointers still refer to live samples (see desk_wave). */
void desk_snapshot(FezSynth *view, const FezSynth *live) {
  memcpy(view, live, offsetof(FezSynth, audio));
  view->audio.nz_state = live->audio.nz_state;
  view->audio.amp_env = live->audio.amp_env;
  view->audio.comp_env = live->audio.comp_env;
  view->audio.nan_count = live->audio.nan_count;
  view->audio.buf = live->audio.buf;
  view->audio.dly = live->audio.dly;
  view->audio.dly_w = live->audio.dly_w;
  view->audio.dly_rp = live->audio.dly_rp;
}

/* Read at most 64 samples per column, 64 columns at a time. Even a wide window on a 30 second
   tape holds the lock for at most 4096 sample reads at once. Paint after releasing it. */
void desk_wave(Desk *d, Canvas *cv, const float *samples, int length, int x, int mid, int width, int height) {
  enum { BATCH = 64 };
  float lo[BATCH], hi[BATCH];
  for (int start = 0; start < width; start += BATCH) {
    int count = width - start < BATCH ? width - start : BATCH;
    if (d->audio_lock) d->audio_lock();
    for (int j = 0; j < count; j++) {
      int col = start + j;
      int first = (int)((long long)col * length / width);
      int end = (int)((long long)(col + 1) * length / width);
      if (end <= first) end = first + 1;
      int step = (end - first) / 64 + 1;
      float low = 0, high = 0;
      for (int i = first; i < end; i += step) {
        float v = samples[i];
        if (v < low) low = v;
        if (v > high) high = v;
      }
      lo[j] = low;
      hi[j] = high;
    }
    if (d->audio_unlock) d->audio_unlock();
    for (int j = 0; j < count; j++) {
      int top = mid - (int)(fminf(hi[j], 1) * (height / 2 - 1));
      int bottom = mid - (int)(fmaxf(lo[j], -1) * (height / 2 - 1));
      gfx_fill(cv, x + start + j, top, 1, bottom - top + 1, gfx_colour(COL_FG));
    }
  }
}

/* ---------------------------------------------------------------- typed entries (see Entry in desk.h) */

int entry_number(const Entry *e, int low, int high) {
  long value = strtol(e->buf, NULL, 10);
  if (value < low) return low;
  if (value > high) return high;
  return (int)value;
}

void entry_clear(Entry *e) {
  e->len = 0;
  e->buf[0] = '\0';
  e->editing = 0;
}

/* max is the longest entry the cell takes, e.g. 5 for 0..32767 or 6 for -32768. It is capped by the buffer's size. */
void entry_add(Entry *e, int ch, int max) {
  if (max > (int)sizeof e->buf - 1) max = (int)sizeof e->buf - 1;
  if (e->len >= max) return;
  e->buf[e->len++] = (char)ch;
  e->buf[e->len] = '\0';
  e->editing = 1;
}

void entry_backspace(Entry *e) {
  if (e->len > 0) e->buf[--e->len] = '\0';
  if (e->len == 0) e->editing = 0;
}

/* A Left/Right press's step size: Shift jumps, a held key's repeats move at the normal pace, a fresh press is a fine tap. */
int desk_step_size(int mods) { return mods & MOD_SHIFT ? STEP_COARSE : mods & MOD_REPEAT ? STEP_HELD : STEP_TAP; }
