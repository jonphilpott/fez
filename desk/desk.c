/* The desktop UI's frame: layouts and tiles, focus, tabs, the status bar and the keys that work everywhere.
   What goes inside a tile is in tab_*.c. */
#include "desk.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- the tabs */

typedef struct {
  const char *name;
  void (*draw)(Desk *, View *);
  void (*key)(Desk *, int, int);
  void (*text)(Desk *, int);
  const char *hint;             /* shown in the status bar while the tab is focused */
} TabDef;

static const TabDef TABS[TAB_COUNT] = {
  { "EDITOR",  tab_editor_draw,  tab_editor_key,  tab_editor_text,  "Ctrl+Enter apply  Ctrl+R apply+run  [ ] block  Tab complete  F3 words" },
  { "PATCHES", tab_patches_draw, tab_patches_key, tab_patches_text, "Up/Down pick  [ ] mine/examples  Enter load  Ctrl+S save  Ctrl+D delete  type to filter" },
  { "CTRL",    tab_ctrl_draw,    tab_ctrl_key,    tab_ctrl_text,    "Up/Down pick  Left/Right change (tap: fine, hold: faster, Shift: coarse)  type a number, Enter  Tab units/raw" },
  { "DEVICES", tab_devices_draw, tab_devices_key, tab_devices_text, "[ ] device  Up/Down setting  Left/Right change  Space step/reseed/freeze" },
  { "DELAY",   tab_delay_draw,   tab_delay_key,   tab_delay_text,   "Up/Down setting  Left/Right change (Shift: coarse)  Space freeze" },
  { "BUFFER",  tab_buffer_draw,  tab_buffer_key,  tab_buffer_text,  "[ ] tape/voices  Space trigger  S stop  R record  F freeze  C clear" },
  { "PULSERS", tab_pulsers_draw, tab_pulsers_key, tab_pulsers_text, "Left/Right cell  Space toggle  Enter on BPM: adjust  type BPM, Enter  F fire" },
  { "SEQ",     tab_seq_draw,     tab_seq_key,     tab_seq_text,     "Up/Down step  Left/Right value (Shift: snap to note)  Space on/off  type a note" },
  { "MATRIX",  tab_matrix_draw,  tab_matrix_key,  tab_matrix_text,  "Left/Right cell  Enter pick/adjust  type a weight  Backspace delete route" },
  { "KEYS",    tab_keys_draw,    tab_keys_key,    tab_keys_text,    "Z S X D C V... and Q 2 W 3 E... play  K L ; ' pads (Shift: their blocks)  Space all off  Up/Down Left/Right settings" },
  { "PLAY",    tab_play_draw,    tab_play_key,    tab_play_text,    "1-8 raise  Q-I lower (hold: faster, Shift: coarse, twice: all the way)  A-K Z-, trigger blocks  Space bank" },
  { "STICKS",  tab_sticks_draw,  tab_sticks_key,  tab_sticks_text,  "left stick plays  A B X Y press the pads" },
  { "SCOPE",   tab_scope_draw,   tab_scope_key,   tab_scope_text,   "the output waveform, and the registers that changed lately" },
};

/* ---------------------------------------------------------------- layouts */

/* Five ways to cut the window up, named 1 to 5 like workspaces in a tiling window manager. Rectangles are in thousandths of
   the window (see Frac). Ctrl+Tab cycles through them. Each tile starts on a sensible tab and can be changed with Ctrl+[ ]. */
static void init_layouts(Desk *d) {
  Layout one   = { "LAYOUT 1", 3, { { 0, 0, 580, 1000 }, { 580, 0, 1000, 400 }, { 580, 400, 1000, 1000 } }, { TAB_EDITOR, TAB_SCOPE, TAB_CTRL } };     /* a tall tile and two small ones */
  Layout two   = { "LAYOUT 2", 2, { { 0, 0, 500, 1000 }, { 500, 0, 1000, 1000 } }, { TAB_EDITOR, TAB_CTRL } };                                             /* a 50/50 split */
  Layout three = { "LAYOUT 3", 3, { { 0, 0, 1000, 340 }, { 0, 340, 500, 1000 }, { 500, 340, 1000, 1000 } }, { TAB_SCOPE, TAB_CTRL, TAB_DEVICES } };      /* a wide strip over two halves */
  /* Three equal columns for a big or very wide screen: the editor, the CTRL list, and the scope over the devices. */
  Layout four  = { "LAYOUT 4", 4, { { 0, 0, 340, 1000 }, { 340, 0, 670, 1000 }, { 670, 0, 1000, 400 }, { 670, 400, 1000, 1000 } }, { TAB_EDITOR, TAB_CTRL, TAB_SCOPE, TAB_DEVICES } };
  /* One tile, the whole window: any one tab at its biggest, for a small screen or a projector. */
  Layout five  = { "LAYOUT 5", 1, { { 0, 0, 1000, 1000 } }, { TAB_EDITOR } };
  d->layouts[0] = one; d->layouts[1] = two; d->layouts[2] = three; d->layouts[3] = four; d->layouts[4] = five;
  Layout hand = { "HAND", 1, { { 0, 0, 1000, 1000 } }, { TAB_PATCHES } };   /* the handheld: one tile, the whole screen */
  d->layouts[LAYOUT_HAND] = hand;
}

static int status_height(const Desk *d) { return GFX_CELL_H * d->scale + 4; }

/* Turn the layout's fractions into pixel rectangles. Neighbouring tiles share an edge value, so there are no gaps. */
static void compute_rects(Desk *d) {
  const Layout *l = &d->layouts[d->layout];
  int area_h = d->cv.h - status_height(d);
  for (int i = 0; i < l->ntiles; i++) {
    d->rect[i].x = d->cv.w * l->rect[i].x0 / 1000;
    d->rect[i].y = area_h * l->rect[i].y0 / 1000;
    d->rect[i].w = d->cv.w * l->rect[i].x1 / 1000 - d->rect[i].x;
    d->rect[i].h = area_h * l->rect[i].y1 / 1000 - d->rect[i].y;
  }
}

/* The handheld: LAYOUT_HAND, and nothing in the keys cycles away from it (Ctrl+Tab wraps within the desktop layouts). */
void desk_set_handheld(Desk *d) { d->handheld = 1; d->layout = LAYOUT_HAND; d->focus = 0; compute_rects(d); }

/* ---------------------------------------------------------------- set-up */

void desk_init(Desk *d, FezSynth *synth) {
  memset(d, 0, sizeof *d);
  d->synth = synth;
  d->scale = 1; d->pulsers_on = 1;
  play_stick_init(&d->stick);                             /* the stick: nothing held */
  setup_defaults(&d->setup);
  init_layouts(d);
  d->nregs = regview_list(d->regs, MAX_LIST);
  d->npars = regview_params(d->pars, MAX_LIST);
  for (int i = 1; i < d->npars; i++) {                       /* into address order (an insertion sort), so the MATRIX pick list */
    int a = d->pars[i], k = i;                               /* falls under CTRL's group headings; PITCH (100) stays first */
    while (k > 0 && d->pars[k - 1] > a) { d->pars[k] = d->pars[k - 1]; k--; }
    d->pars[k] = a;
  }
  ctrl_build_rows(d);
  desk_patches_loaded_blank(d);
  desk_reload_editor(d);
}

void desk_set_scale(Desk *d, int scale) {
  d->scale_user = scale < 0 ? 0 : scale > 4 ? 4 : scale;
  d->scale = d->scale_user ? d->scale_user : (d->cv.w / 480 < 1 ? 1 : d->cv.w / 480 > 4 ? 4 : d->cv.w / 480);
  if (d->handheld) d->scale = 1;     /* the handheld's screens are laid out for 1; a tablet on its side is 960 wide, which would give 2 */
  compute_rects(d);
}

/* Ctrl+Tab and the F2 page's LAYOUT row. The focused tile stays if the new layout has that many tiles, else the first. */
void desk_set_layout(Desk *d, int layout) {
  d->layout = fez_clamp(layout, 0, DESK_LAYOUTS - 1);
  d->focus = d->focus < d->layouts[d->layout].ntiles ? d->focus : 0;
  compute_rects(d);
}

void desk_set_canvas(Desk *d, uint32_t *pixels, int w, int h) {
  d->cv.px = pixels; d->cv.w = w; d->cv.h = h;
  gfx_unclip(&d->cv);
  desk_set_scale(d, d->scale_user);      /* 1024 wide gives scale 2: about 102 columns, as the Pi screen wants */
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

void desk_say(Desk *d, const char *msg) { snprintf(d->msg, sizeof d->msg, "%s", msg); d->msg_since = d->now_ms; d->msg_until = d->now_ms + 1600; }
void desk_tick(Desk *d, double dt_ms) {
  d->now_ms += dt_ms; editor_watch_blocks(d); devices_watch(d); changes_watch(d);
  play_keys_tick(&d->keys, d->synth, dt_ms);                   /* a KEYS swell opens and closes whichever tab is in front */
  if (d->layouts[d->layout].tab[d->focus] != TAB_STICKS) {
    if (play_stick_active(&d->stick)) tab_devices_stick_release(d);   /* STICKS left the front while playing: let go */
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
    if (d->pulsers_on) d->pul_was[i] = 0;                     /* forget what is left over from an earlier stop */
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

/* A setting's help as a caption on the tile's very last pixel row (leftover pixels, when the tile is not a whole number of text
   rows tall, go above it, not below), under a rule so it reads apart from the page. One place, so every page does it alike. */
void view_help_foot(View *v, const char *help) {
  Desk *d = v->d;
  int y = v->y + v->h - v->rh;
  gfx_fill(&d->cv, v->x, y - 2 * d->scale, v->w, 1, gfx_colour(COL_LINE));
  gfx_text(&d->cv, v->x, y, help, d->scale, gfx_colour(COL_HELP));
}

void view_text_right(View *v, int col, int width, int row, const char *s, int colour) {
  int len = (int)strlen(s);
  if (len > width) { s += len - width; len = width; }
  view_text(v, col + width - len, row, s, colour);
}

/* A set of blocks (a trigger set: bit n is block n) as a picture, right-aligned in `width` cells: sixteen 2x2 dots
   (times the scale) a pixel apart, in two rows of eight: blocks 0 to 7 along the top, 8 to F along the bottom, as the
   editor numbers them. A block in the set is a dot in `colour` (the row's ink), one not in it a dark grey dot. The
   picture is 23 x 5 pixels at scale 1, so it fits the 6-character value column the hex "0x0012" used to fill (30 x 9);
   a row of sixteen would need 31 pixels across even with 1-pixel dots. */
void view_blocks(View *v, int col, int width, int row, int set, int colour) {
  int s = v->d->scale, dot = 2 * s, step = 3 * s;                            /* a dot and the space it takes with its gap */
  int right = v->x + (col + width) * v->cw - s;                              /* where right-aligned text ends (letters leave their last column blank) */
  int x0 = right - (8 * step - s), y0 = v->y + row * v->rh + (v->rh - (2 * step - s)) / 2;   /* centred in the row's height */
  for (int b = 0; b < 16; b++) {
    int on = (set >> b) & 1;
    gfx_fill(&v->d->cv, x0 + (b % 8) * step, y0 + (b / 8) * step, dot, dot, gfx_colour(on ? colour : COL_LINE));
  }
}

/* Where text of `len` letters starts so it sits centred in a cell drawn `w` pixels wide at pixel x. Most letters leave
   their last column blank, so count it out (+ s) or the text sits a pixel left of centre. The cells and their column
   heads both use this, so a head is centred over its cell whatever its length. */
static int cell_text_x(int x, int w, int len, int s) { return x + (w - len * GFX_CELL_W * s + s) / 2; }

/* A cell as the trigger pop-up draws one: `w` pixels wide (less a gap of a pixel or so to the next) from pixel `x`, in a
   row `h` pixels tall at pixel `y`. It is the text plus VIEW_CELL_PAD above and below, a little taller in a tall row, and
   on the tablet as tall as the row allows, for a finger. Green with dark text when on; an amber frame under the cursor
   (and a dark amber fill when off); `glow` (0..1) mixes in magenta, for something that has just acted. */
void view_cell(View *v, int x, int y, int h, int w, const char *label, int on, int cursor, double glow) {
  Desk *d = v->d;
  int s = d->scale, least = VIEW_CELL_H(s);
  int ch = h - 4 * s;
  if (ch > (d->tablet ? h : least + 2 * s)) ch = d->tablet ? h : least + 2 * s;
  if (ch < least) ch = least;
  w -= 2 * s;
  int cy = y + (h - ch) / 2;                                  /* centred in the row */
  uint32_t fill = gfx_mix(gfx_colour(on ? COL_GRN : cursor ? COL_AMBD : COL_PNL), gfx_colour(COL_MAG), glow);
  gfx_box(&d->cv, x, cy, w, ch, fill, gfx_colour(cursor ? COL_AMB : COL_LINE));
  gfx_text(&d->cv, cell_text_x(x, w, (int)strlen(label), s), cy + (ch - 8 * s) / 2, label, s, gfx_colour(on ? COL_BG : COL_DIM));
}

/* Text at text column `col`, centred in a row `h` pixels tall at pixel `y`: a row taller than a line of text, as PULSERS
   and BUFFER's VOICES draw theirs. Right-aligned in `width` columns if `right` (and cut from the left to fit). */
void view_row_text(View *v, int col, int width, int y, int h, const char *str, uint32_t rgb, int right) {
  int len = (int)strlen(str), sc = v->d->scale;
  if (right && len > width) { str += len - width; len = width; }
  int x = v->x + (right ? col + width - len : col) * v->cw;
  gfx_text(&v->d->cv, x, y + (h - 8 * sc) / 2, str, sc, rgb);
}

void view_cell_head(View *v, int col, int cols, int row, const char *label) {
  int s = v->d->scale;
  int x = cell_text_x(v->x + col * v->cw, cols * v->cw - 2 * s, (int)strlen(label), s);   /* view_cell's width, less its gap */
  gfx_text(&v->d->cv, x, v->y + row * v->rh, label, s, gfx_colour(COL_DIM));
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

/* A thin scrollbar on the right edge of the view, next to `rows` rows that show `visible` of `total` items. */
void view_scrollbar(View *v, int top, int visible, int total, int row, int rows) {
  int x = v->x + v->w - 4, y = v->y + row * v->rh, h = rows * v->rh;
  gfx_fill(&v->d->cv, x, y, 4, h, gfx_colour(COL_SEL));
  if (total <= visible) return;
  int th = h * visible / total; if (th < 8) th = 8;
  int ty = y + (h - th) * top / (total - visible);
  gfx_fill(&v->d->cv, x, ty, 4, th, gfx_colour(COL_AMB));
}

/* Text too long for its space scrolls by itself, so nothing has to be cut off: 3 s still at the top (time to start
   reading), then up one line every 1.2 s, 3 s still at the end, and back to the top. The time is d->now_ms, so the
   drawing needs no state of its own: the caller only says when this text first showed. */
#define SCROLL_HOLD_MS 3000.0
#define SCROLL_LINE_MS 1200.0
void view_lines_scroll(View *v, int col, int row, int rows, char lines[][64], const int *colours, int n, double since_ms) {
  if (rows <= 0) return;
  int extra = n - rows, top = 0;                     /* extra: how many lines do not fit */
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
    char word[64]; int k = 0;
    while (*s && *s != ' ' && k < 63) word[k++] = *s++;
    word[k] = '\0';
    if (!k) break;
    if (len > 0 && len + 1 + k > width) { if (n + 1 >= max_lines) return n + 1; n++; lines[n][0] = '\0'; len = 0; }
    if (len > 0) lines[n][len++] = ' ';
    if (len + k > 63) k = 63 - len;
    memcpy(lines[n] + len, word, (size_t)k); len += k; lines[n][len] = '\0';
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
  return t == TAB_KEYS || t == TAB_PLAY ? !d->handheld : t == TAB_STICKS ? d->handheld || d->gamepads > 0 : t == TAB_SCOPE ? !d->tablet : 1;
}

/* The tablet: a finger on the screen. The places come from the last drawing (d->bar, d->list, the editor's chips), so what
   a finger finds is what it saw. */
int desk_tap(Desk *d, int x, int y) {
  d->drag.w = 0;                                               /* a new finger: no drag until a CTRL bar starts one */
  if (d->tp.mode != TP_CLOSED) { trigpick_close(d); return -1; }   /* the trigger pop-up's boxes are on the deck: a finger on the screen closes it */
  if (y >= d->bar.y && y < d->bar.y + d->bar.h)
    for (int i = 0; i < d->bar.n; i++) if (x >= d->bar.x0[i] && x < d->bar.x1[i]) return d->bar.tab[i];
  switch (d->layouts[d->layout].tab[d->focus]) {
    case TAB_EDITOR:  desk_editor_tap(d, x, y); break;
    case TAB_CTRL:    tab_ctrl_tap(d, x, y); break;
    case TAB_PATCHES: tab_patches_tap(d, x, y); break;
    case TAB_SEQ:     tab_seq_tap(d, x, y); break;
    case TAB_MATRIX:  tab_matrix_tap(d, x, y); break;
    case TAB_PULSERS: tab_pulsers_tap(d, x, y); break;
    case TAB_BUFFER:  tab_buffer_tap(d, x, y); break;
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
  /* 1) the value under the finger: long long, since dx x span can pass an int's range on a wide screen */
  long long v = d->drag.from + (long long)dx * d->drag.span / d->drag.w;
  /* 2) rounded to the step (the SEQ's whole notes), half up (fez_floor_div keeps negative values right) */
  if (d->drag.snap > 1) v = (long long)fez_floor_div((int)v + d->drag.snap / 2, d->drag.snap) * d->drag.snap;
  int val = fez_clamp((int)(v < -100000 ? -100000 : v > 100000 ? 100000 : v), d->drag.lo, d->drag.hi);
  /* 3) where it goes */
  if (d->drag.route >= 0) { if (d->drag.route < d->synth->nroutes) d->synth->routes[d->drag.route].w = val; }
  else regview_write(d->synth, d->drag.addr, val);
}

static void draw_tile(Desk *d, int i) {
  Canvas *cv = &d->cv;
  int tab = d->layouts[d->layout].tab[i], focused = i == d->focus;
  int x = d->rect[i].x, y = d->rect[i].y, w = d->rect[i].w, h = d->rect[i].h;
  /* No tab bar on the tablet: its deck's PAGE button changes screen, and a bar of small names was too small a target for a
     finger. (The tablet's scope strip, a tile that is never focused, never had one either.) The handheld keeps its bar. */
  int bare = d->handheld && (!focused || d->tablet);
  int s = d->scale, th = bare ? 0 : GFX_CELL_H * s + 3;            /* title bar height */

  gfx_clip(cv, x, y, w, h);
  gfx_fill(cv, x, y, w, h, gfx_colour(COL_BG));
  if (focused) { d->bar.n = 0; d->bar.y = y; d->bar.h = th; }     /* where each tab name lands, for a finger (desk_tap) */
  if (!bare) {

  /* 1. the title bar: the tabs that fit, always including the showing one. When some are hidden, "<" and ">" mark which side.
     Each tab is its name plus one cell of padding. We start with the showing tab and add its neighbours (right first, then
     left) for as long as the bar has room. */
  gfx_fill(cv, x, y, w, th, gfx_colour(COL_PNL));
  int list[TAB_COUNT], n = 0, at = 0;                              /* the tabs this machine has, and where the showing one is among them */
  for (int t = 0; t < TAB_COUNT; t++) if (desk_tab_shown(d, t) || t == tab) { if (t == tab) at = n; list[n++] = t; }   /* the showing tab always (a gamepad unplugged while STICKS shows) */
  int cw = GFX_CELL_W * s, room = (w - 8) / cw;                    /* the bar's width in cells */
  int first = at, last = at, used = (int)strlen(TABS[tab].name) + 1;
  for (int grew = 1; grew;) {
    grew = 0;
    if (last + 1 < n && used + (int)strlen(TABS[list[last + 1]].name) + 1 <= room - (first > 0 ? 1 : 0)) { last++; used += (int)strlen(TABS[list[last]].name) + 1; grew = 1; }
    if (first > 0 && used + (int)strlen(TABS[list[first - 1]].name) + 1 <= room - (last + 1 < n ? 1 : 0)) { first--; used += (int)strlen(TABS[list[first]].name) + 1; grew = 1; }
  }
  int px = x + 4;
#define BAR_SPAN(t, from, to) do { if (focused) { int k = d->bar.n++; d->bar.tab[k] = (t); d->bar.x0[k] = (from); d->bar.x1[k] = (to); } } while (0)
  if (first > 0) { gfx_text(cv, px, y + 2, "<", s, gfx_colour(COL_DIM)); BAR_SPAN(list[first - 1], px, px + cw); px += cw; }
  for (int i = first; i <= last; i++) {
    int t = list[i], len = (int)strlen(TABS[t].name), tw = (len + 1) * cw;
    if (t == tab) gfx_fill(cv, px, y + 1, tw, th - 1, gfx_colour(focused ? COL_AMBD : COL_SEL));
    gfx_text(cv, px + cw / 2, y + 2, TABS[t].name, s, gfx_colour(t == tab ? (focused ? COL_AMB : COL_FG) : COL_DIM));
    BAR_SPAN(t, px, px + tw);
    px += tw;
  }
  if (last + 1 < n) { gfx_text(cv, px, y + 2, ">", s, gfx_colour(COL_DIM)); BAR_SPAN(list[last + 1], px, px + cw); }
#undef BAR_SPAN
  gfx_fill(cv, x, y + th - 1, w, 1, gfx_colour(focused ? COL_AMB : COL_LINE));   /* the line under the tabs: amber on the focused tile */
  }

  /* 2. the tab's own content, in a view inside the tile */
  View v;
  v.d = d; v.focused = focused;
  v.cw = GFX_CELL_W * s; v.rh = GFX_CELL_H * s;
  v.x = x + 5; v.y = y + th + 3; v.w = w - 10; v.h = h - th - 6;
  v.cols = v.w / v.cw; v.rows = v.h / v.rh;
  gfx_clip(cv, v.x - 1, v.y - 1, v.w + 2, v.h + 2);
  TABS[tab].draw(d, &v);

  /* 3. the border. The focused tile gets a thick amber frame (2 pixels, more at larger text scales); the others a thin dark
     one, so the focused tile is plain at a glance. The content starts 5 pixels in, so a frame up to 4 thick never covers it. */
  gfx_clip(cv, x, y, w, h);
  if (focused) {
    int t = s < 2 ? 2 : s > 4 ? 4 : s, round = gfx_round(w, h);
    /* each ring one level less round than the one outside it, so the rings fit inside each other with no gaps at the corners */
    for (int k = 0; k < t; k++) gfx_round_frame(cv, x + k, y + k, w - 2 * k, h - 2 * k, round - k < 0 ? 0 : round - k, gfx_colour(COL_AMB));
  } else gfx_frame(cv, x, y, w, h, gfx_colour(COL_SEL));
}

static void draw_status(Desk *d) {
  Canvas *cv = &d->cv;
  int s = d->scale, sh = status_height(d), y = cv->h - sh;
  gfx_unclip(cv);
  gfx_fill(cv, 0, y, cv->w, sh, gfx_colour(COL_PNL));
  gfx_fill(cv, 0, y, cv->w, 1, gfx_colour(COL_LINE));

  int meter_w = (d->handheld ? 9 : 14) * GFX_CELL_W * s;                     /* the load meter sits at the right edge, the CLIP flag just left of it */
  int clip_w = 6 * GFX_CELL_W * s;
  /* NAN: the sound went bad (a number that is not a number) and the core silenced it. That is a bug in the synth or a
     runaway patch, never normal, so it is flagged in red for 3 s after each new one. The core counts them; we watch the count. */
  if (d->synth->audio.nan_count != d->nan_seen) { d->nan_seen = d->synth->audio.nan_count; d->nan_until = d->now_ms + 3000; }
  int nan = d->nan_until > d->now_ms;
  int flags_w = (nan && d->clip ? 2 : 1) * (clip_w + 4);                    /* room for CLIP; for NAN too only while both show (the handheld is narrow) */
  const char *text = d->msg_until > d->now_ms ? d->msg : d->tp.mode != TP_CLOSED ? trigpick_hint(d) : d->setup_open ? (desk_buttons(d) ? "A use  X mode  NEXT/PREV tab  B close" : "Up/Down pick  Enter use device  Left/Right or type CC  Space mode  F2 close")
                   : d->hint_override ? d->hint_override : TABS[d->layouts[d->layout].tab[d->focus]].hint;

  /* The head: layout, patch name, pulsers. The tab's key hints matter more (they are the only reminder of a tab's letter
     keys), so when both do not fit, the head goes and the hint gets the whole bar. */
  char head[96];
  if (d->handheld) snprintf(head, sizeof head, " ");                           /* 256 pixels leave no room for the name: the button hints get the space (the Patches and Play screens show the rest) */
  else snprintf(head, sizeof head, " %s  %s  pulsers %s ", d->layouts[d->layout].name, d->loaded_name, desk_pulsers_running(d) ? "on" : "off");
  int markers = (d->muted ? 8 : 0) + (d->recording ? 11 : 0);                 /* cells the MUTED and REC markers take */
  if ((int)(strlen(head) + strlen(text) + markers) * GFX_CELL_W * s > cv->w - meter_w - flags_w - 4) snprintf(head, sizeof head, " ");
  int hx = (int)strlen(head) * GFX_CELL_W * s;
  gfx_text(cv, 0, y + 3, head, s, gfx_colour(COL_FG));
  if (d->muted) {                                        /* a solid red MUTED marker right after the name, so it cannot be missed */
    int mw = 7 * GFX_CELL_W * s;
    gfx_fill(cv, hx, y + 1, mw, sh - 2, gfx_colour(COL_RED));
    gfx_text(cv, hx + GFX_CELL_W * s / 2, y + 3, "MUTED", s, gfx_colour(COL_BG));
    hx += mw + GFX_CELL_W * s;
  }

  if (d->recording) {                                    /* a red REC marker with the elapsed time */
    char rec[32]; int secs = (int)d->rec_secs;
    snprintf(rec, sizeof rec, "REC %d:%02d", secs / 60, secs % 60);
    int rw = ((int)strlen(rec) + 1) * GFX_CELL_W * s;
    gfx_fill(cv, hx, y + 1, rw, sh - 2, gfx_colour(COL_RED));
    gfx_text(cv, hx + GFX_CELL_W * s / 2, y + 3, rec, s, gfx_colour(COL_BG));
    hx += rw + GFX_CELL_W * s;
  }

  /* A message wider than its space slides left, so none of it is cut off (a recording's file name on the handheld): 1 s
     still, then a cell every 80 ms, then 1.5 s still at the end. The message is kept up until it has been seen in full. */
  int room = cv->w - hx - meter_w - flags_w - 4, cell = GFX_CELL_W * s, shift = 0;
  if (d->msg_until > d->now_ms) {
    int extra = (int)strlen(text) + 1 - room / cell;             /* cells that do not fit (one spare so the end is not on the edge) */
    if (extra > 0) {
      double t = d->now_ms - d->msg_since - 1000;
      shift = t < 0 ? 0 : (int)(t / 80) > extra ? extra : (int)(t / 80);
      double need = d->msg_since + 1000 + extra * 80.0 + 1500;
      if (d->msg_until < need) d->msg_until = need;
    }
  } else {
    /* A key hint wider than its space slides the same way, over and over while it shows: 3 s still at the start, a cell
       every 80 ms, 3 s still at the end, then back to the start (the pauses the other scrolling text uses). The clock
       starts again whenever the hint changes, so a new tab's hint begins at its start. */
    if (strcmp(text, d->hint_shown) != 0) { snprintf(d->hint_shown, sizeof d->hint_shown, "%s", text); d->hint_since = d->now_ms; }
    int extra = (int)strlen(text) + 1 - room / cell;
    if (extra > 0) {
      double period = 3000 + extra * 80.0 + 3000, t = fmod(d->now_ms - d->hint_since, period) - 3000;
      shift = t < 0 ? 0 : (int)(t / 80) > extra ? extra : (int)(t / 80);
    }
  }
  gfx_clip(cv, hx, y, room, sh);
  gfx_text(cv, hx - shift * cell, y + 3, text, s, gfx_colour(d->msg_until > d->now_ms ? COL_AMB : COL_DIM));
  gfx_unclip(cv);
  /* The load bar: how much of real time the audio callback uses. Full bar = 100 percent = the point where the audio crackles.
     The bar is the recent average; a thin marker shows the worst reading of the last few seconds plus the time the UI
     held the audio lock (main.c; drawing does not hold it), which is what predicts a dropout. Colour: green below 70 percent, amber to 90, red above. */
  int mx = cv->w - meter_w - 4;
  double avg = d->cpu > 1 ? 1 : d->cpu, pk = d->cpu_peak > 1 ? 1 : d->cpu_peak;
  gfx_fill(cv, mx, y + 5, meter_w, sh - 10, gfx_colour(COL_SEL));
  gfx_fill(cv, mx, y + 5, (int)(avg * meter_w), sh - 10, gfx_colour(d->cpu > 0.9 ? COL_RED : d->cpu > 0.7 ? COL_AMB : COL_GRN));
  const char *label = "CPU";                               /* inside the bar, at its right end (the peak marker is rarely there): dark over the fill, light over the empty track */
  for (int i = 0; i < 3; i++) {
    int lx = mx + meter_w - GFX_CELL_W * s * (4 - i), covered = (int)(avg * meter_w) > lx - mx + GFX_CELL_W * s / 2;
    char ch[2] = { label[i], 0 };
    gfx_text(cv, lx, y + 3, ch, s, gfx_colour(covered ? COL_BG : COL_FG));
  }
  int px = mx + (int)(pk * (meter_w - 2 * s));
  gfx_fill(cv, px, y + 3, 2 * s, sh - 6, gfx_colour(d->cpu_peak > 0.9 ? COL_RED : COL_FG));
  if (d->clip) {                                           /* CLIP: the output reached full scale in the last second */
    int cx = mx - clip_w - 4;
    gfx_fill(cv, cx, y + 1, clip_w, sh - 2, gfx_colour(COL_RED));
    gfx_text(cv, cx + GFX_CELL_W * s / 2 + s, y + 3, "CLIP", s, gfx_colour(COL_BG));
  }
  if (nan) {                                               /* NAN takes CLIP's place, or sits left of it when both show */
    int nx = mx - (d->clip ? 2 : 1) * (clip_w + 4);
    gfx_fill(cv, nx, y + 1, clip_w, sh - 2, gfx_colour(COL_RED));
    gfx_text(cv, nx + GFX_CELL_W * s, y + 3, "NAN", s, gfx_colour(COL_BG));
  }
}

/* The "quit?" dialog: a centred box over whatever is showing, at the text size of the rest of the screen. */
static void draw_quit_dialog(Desk *d) {
  Canvas *cv = &d->cv;
  int s = d->scale, cw = GFX_CELL_W * s, ch = GFX_CELL_H * s;
  const char *title = "QUIT FEZ?";
  const char *hint = "Enter or Ctrl+Q  quit        Esc  stay";
  int w = ((int)strlen(hint) + 4) * cw, h = ch * 4;
  if (w > cv->w) w = cv->w;                                   /* a very small window: the text is cut, not the box */
  int x = (cv->w - w) / 2, y = (cv->h - h) / 2;
  gfx_panel(cv, x, y, w, h);
  gfx_text(cv, x + 2 * cw, y + ch, title, s, gfx_colour(COL_RED));
  gfx_text(cv, x + 2 * cw, y + ch * 5 / 2, hint, s, gfx_colour(COL_AMB));
}

void desk_draw(Desk *d) {
  gfx_unclip(&d->cv);
  d->circle_r = 0;                                        /* set again below if the STICKS circle is drawn */
  gfx_fill(&d->cv, 0, 0, d->cv.w, d->cv.h, gfx_colour(COL_BG));
  const Layout *l = &d->layouts[d->layout];
  if (d->focus >= l->ntiles) d->focus = 0;
  for (int i = 0; i < l->ntiles; i++) draw_tile(d, i);
  if (d->help) desk_help_draw(d);                         /* F1: the help page covers the tiles */
  else if (d->setup_open) desk_setup_draw(d);             /* F2: so does the setup page */
  draw_status(d);
  trigpick_draw(d);                                       /* the trigger pop-up, over the screen (when open) */
  if (d->quit_ask) draw_quit_dialog(d);                   /* Ctrl+Q: on top of everything */
  if (d->setup.backdrop) scope_backdrop(d);               /* last: it only paints what is still bare background */
}

/* ---------------------------------------------------------------- keys */

/* Move focus to the nearest tile in a direction. "Nearest" is measured between tile centres, counting sideways
   distance double so that Ctrl+Right prefers the tile straight across over one far above or below. */
static void move_focus(Desk *d, int dx, int dy) {
  if (d->handheld) return;                                     /* one screen (the tablet's scope strip is never focused) */
  int n = d->layouts[d->layout].ntiles, best = -1, best_cost = 0;
  int fx = d->rect[d->focus].x + d->rect[d->focus].w / 2, fy = d->rect[d->focus].y + d->rect[d->focus].h / 2;
  for (int i = 0; i < n; i++) {
    if (i == d->focus) continue;
    int cx = d->rect[i].x + d->rect[i].w / 2 - fx, cy = d->rect[i].y + d->rect[i].h / 2 - fy;
    int along = dx ? cx * dx : cy * dy, across = dx ? cy : cx;
    if (along <= 0) continue;                                  /* not in that direction */
    if (across < 0) across = -across;
    int cost = along + 2 * across;
    if (best < 0 || cost < best_cost) { best = i; best_cost = cost; }
  }
  if (best >= 0) d->focus = best;
}

/* ---------------------------------------------------------------- the keyboard device's keys */

/* The tracker layout, the one trackers and many DAWs use for "musical typing": two rows of piano. The bottom row's white
   keys are Z X C V B N M with the black keys S D G H J above; the next row up repeats it an octave higher (Q W E R T Y U
   with 2 3 5 6 7). A key's position in these strings is its distance in semitones above the bottom C. The characters are
   physical positions (the app converts scancodes), so it works on any keyboard layout. */
const char KB_KEYS_LOW[13]  = "zsxdcvgbhnjm";
const char KB_KEYS_HIGH[13] = "q2w3er5t6y7u";

const char KB_KEYS_PAD[4] = { 'k', 'l', ';', '\'' };
const char PLAY_BLOCK_KEYS[NUM_BLOCKS + 1] = "asdfghjkzxcvbnm,";

static int kb_semitones(int ch) {
  for (int i = 0; i < 12; i++) { if (KB_KEYS_LOW[i] == ch) return i; if (KB_KEYS_HIGH[i] == ch) return 12 + i; }
  return -1;
}

/* A computer key went down or up. Which keys play, and when, is the desktop's business (only the KEYS tab plays, never under
   a dialog); what they play is the keyboard device's (play_key in core/play.c). */
int desk_note_key(Desk *d, int ch, int down, int mods) {
  if (ch < 0 || ch >= 128) return 0;
  int front = d->layouts[d->layout].tab[d->focus];
  for (int p = 0; p < 4; p++) if (ch == KB_KEYS_PAD[p]) {        /* k l ; ' press pads 0..3, on the KEYS tab only (PLAY has a key per block) */
    if (!down) { int was = (d->pad_held >> p) & 1; d->pad_held &= (unsigned char)~(1 << p); return was; }
    if (d->help || d->setup_open || d->quit_ask || d->tp.mode != TP_CLOSED || front != TAB_KEYS) return 0;   /* (the pop-up: the key goes to it) */
    if (mods & MOD_SHIFT) trigpick_open_source(d, REG_PADBLK0 + p);   /* Shift: choose the pad's blocks instead */
    else if (!((d->pad_held >> p) & 1)) fez_pad(d->synth, p);    /* key repeat: already down, press once */
    d->pad_held |= (unsigned char)(1 << p);
    return 1;
  }
  if (!down) return play_key(&d->keys, d->synth, ch, 0, 0);    /* a key up is always honoured, even if the page was left meanwhile, or the note would hang */
  if (d->help || d->setup_open || d->quit_ask) return 0;        /* a page or the quit dialog is open: no notes */
  int semi = kb_semitones(ch);
  const Layout *l = &d->layouts[d->layout];
  if (semi < 0 || l->tab[d->focus] != TAB_KEYS) return 0;       /* only the KEYS tab plays */
  return play_key(&d->keys, d->synth, ch, semi, 1);
}

/* The PLAY tab: the number row raises a slider and the letter row under it lowers it (1 and Q for the first, 8 and I for the
   eighth), so each slider has a pair of keys one above the other. The step is the CTRL bars' (regview_step): a tap is fine,
   a held key's repeats move faster, Shift jumps, and a second tap of the same key within DOUBLE_TAP_MS sends the slider
   all the way (top or bottom). B swaps the sliders between MP0..7 and MP8..15. These come as physical keys,
   not typed text, because only a key event says whether it is a repeat (main.c). */
#define DOUBLE_TAP_MS 350        /* about a double click's time; the clock is the frame's, so it is good to about 32 ms */

int desk_pot_key(Desk *d, int ch, int mods) {
  static const char UP[] = "12345678", DOWN[] = "qwertyui";
  if (d->help || d->setup_open || d->quit_ask || d->tp.mode != TP_CLOSED || d->layouts[d->layout].tab[d->focus] != TAB_PLAY) return 0;
  /* the block keys: the A row triggers blocks 0 to 7 and the Z row 8 to 15, each block runs at the next tick. A held key's
     repeats trigger nothing more. Shift opens the block's trigger pop-up instead (what else triggers it). */
  const char *bk = ch ? strchr(PLAY_BLOCK_KEYS, ch) : NULL;
  if (bk) {
    int b = (int)(bk - PLAY_BLOCK_KEYS);
    if (mods & MOD_SHIFT) trigpick_open_block(d, b);
    else if (!(mods & MOD_REPEAT)) fez_trigger(d->synth, 1 << b);
    return 1;
  }
  const char *u = ch ? strchr(UP, ch) : NULL, *w = ch ? strchr(DOWN, ch) : NULL;   /* (strchr finds the ending '\0' too: ch 0 is no key) */
  if (!u && !w) return 0;
  int pot = d->play_bank * 8 + (int)(u ? u - UP : w - DOWN), dir = u ? 1 : -1;
  int now = fez_reg_read(d->synth, REG_MP0 + pot);
  if (now < 0) now = 0;                                        /* a stick left it below 0: the slider starts from its bottom */
  /* a double tap: the same key pressed afresh twice, close together. A held key's repeats are not taps, so holding never
     jumps, and nor are Shift presses (Shift has its own jump); the jump forgets the tap, so a third quick tap is a plain
     step again. */
  int tap = !(mods & (MOD_REPEAT | MOD_SHIFT));
  int twice = tap && ch == d->play_tap && d->play_tap_at && d->now_ms + 1 - d->play_tap_at < DOUBLE_TAP_MS;
  if (tap) { d->play_tap = twice ? 0 : ch; d->play_tap_at = d->now_ms + 1; }   /* + 1: 0 means never */
  else d->play_tap = 0;                                                       /* anything else between two taps breaks them up */
  int to = twice ? (dir > 0 ? 32767 : 0) : now + dir * regview_step(512, 4096, desk_step_size(mods));
  fez_set_pot(d->synth, pot, fez_clamp(to, 0, 32767));
  d->play_moved = pot; d->play_moved_at = d->now_ms + 1;      /* + 1: 0 means never */
  return 1;
}

void desk_all_notes_off(Desk *d) { play_keys_off(&d->keys, d->synth); d->pad_held = 0; }   /* also forget held pad keys: their key-ups may never come */

void desk_key(Desk *d, int key, int mods) {
  Layout *l = &d->layouts[d->layout];
  int *tab = &l->tab[d->focus];
  /* PANIC: Shift+Esc toggles the global mute from any tab, even in the middle of typing a number. Plain Esc is left alone,
     because most tabs use it to cancel an entry. */
  if (key == KEY_ESC && (mods & MOD_SHIFT)) { d->muted = !d->muted; return; }
  if (d->quit_ask) {                                                            /* the quit dialog takes every key: Enter or Ctrl+Q again says yes, the rest say no */
    if (key == KEY_ENTER || (key == 'q' && (mods & (MOD_CTRL | MOD_ALT)))) d->quit = 1;
    d->quit_ask = 0;
    return;
  }
  if (d->tp.mode != TP_CLOSED) { trigpick_key(d, key, mods); return; }          /* the trigger pop-up takes every key until Esc closes it */
  if (key == KEY_F2 && !d->help && (!d->handheld || d->tablet) && !d->setup_open) { desk_setup_open(d); return; }   /* F2 opens the setup page ... */
  if (d->setup_open) { desk_setup_key(d, key, mods); return; }                  /* ... which takes every key until F2 or Esc closes it */
  if (key == KEY_F1 && !d->help && (!d->handheld || d->tablet)) { d->help = 1; d->help_top = 0; return; }       /* F1 opens the help page ... */
  if (d->help) { desk_help_key(d, key); return; }                               /* ... which takes every key until F1 or Esc closes it */
  switch (key) {                                                                 /* F5 to F9 jump the focused tile straight to a tab */
    case KEY_F5: *tab = TAB_EDITOR;  return;
    case KEY_F6: *tab = TAB_CTRL;    return;
    case KEY_F7: *tab = TAB_DEVICES; return;
    case KEY_F8: *tab = TAB_MATRIX;  return;
    case KEY_F9: if (!d->handheld) *tab = TAB_KEYS; return;   /* KEYS is desktop only */
    default: break;
  }
  if (mods & (MOD_CTRL | MOD_ALT)) {
    switch (key) {
      case KEY_LEFT:  move_focus(d, -1, 0); return;
      case KEY_RIGHT: move_focus(d, 1, 0); return;
      case KEY_UP:    move_focus(d, 0, -1); return;
      case KEY_DOWN:  move_focus(d, 0, 1); return;
      case '[': do *tab = (*tab + TAB_COUNT - 1) % TAB_COUNT; while (!desk_tab_shown(d, *tab)); return;
      case ']': do *tab = (*tab + 1) % TAB_COUNT; while (!desk_tab_shown(d, *tab)); return;
      case KEY_TAB:
        if (d->handheld) return;                                  /* one screen: no other layouts (a tablet has a keyboard) */
        desk_set_layout(d, (d->layout + 1) % DESK_LAYOUTS);
        desk_say(d, d->layouts[d->layout].name);
        return;
      case '=': case '+': if (!d->handheld) desk_set_scale(d, d->scale + 1); return;   /* the small screens are laid out for 1 */
      case '-': if (!d->handheld) desk_set_scale(d, d->scale > 1 ? d->scale - 1 : 1); return;     /* never 0: desk_set_scale reads 0 as "automatic" */
      case 't': d->rec_toggle = 1; return;                      /* record a take of the output: main.c does the work (Ctrl+R is the editor's run) */
      case 'g': desk_fire_gate(d); return;
      case 'p': desk_toggle_pulsers(d); return;
      case '7': case '8': case '9': case '0':                    /* fire pulser P0..P3 from any tab, on the next tick (as TRIG does) */
        fez_pulse(d->synth, key == '0' ? 3 : key - '7');
        return;
      case 'n': *tab = TAB_PATCHES; desk_patches_begin_new(d); return;       /* new blank patch: asks first, in the Patches tab */
      case 's': *tab = TAB_PATCHES; desk_patches_begin_save(d); return;     /* save: shows the name prompt in the Patches tab */
      case 'q': d->quit_ask = 1; return;                         /* ask first: a stray Ctrl+Q must not end a performance (on the USB image it powers off) */
      default: break;                                            /* other chords go to the tab (the editor has several) */
    }
  }
  TABS[*tab].key(d, key, mods);
}

void desk_text(Desk *d, int ch) {
  if (d->help || d->quit_ask) return;                           /* a page or the quit dialog is open: typing does nothing */
  if (d->tp.mode != TP_CLOSED) { trigpick_text(d, ch); return; }
  if (d->setup_open) { desk_setup_text(d, ch); return; }
  TABS[d->layouts[d->layout].tab[d->focus]].text(d, ch);
}

/* One column of a waveform picture: the smallest and largest of the samples x[i0] .. x[i1 - 1] (0 if there are none).
   The pictures must be quick, for the frame rate on a small ARM board: a column of a 30 s buffer covers thousands of
   samples, and looking at all of them every frame is millions of reads. So at most 64 evenly spaced
   samples are looked at. ponytail: a short peak between them can be missed; keep a per-column peak if that shows. */
void desk_wave_column(const float *x, int i0, int i1, float *lo, float *hi) {
  int step = (i1 - i0) / 64 + 1;
  *lo = 0; *hi = 0;
  for (int i = i0; i < i1; i += step) { if (x[i] < *lo) *lo = x[i]; if (x[i] > *hi) *hi = x[i]; }
}

/* ---------------------------------------------------------------- typed entries (see Entry in desk.h) */

void entry_clear(Entry *e) { e->len = 0; e->buf[0] = '\0'; e->editing = 0; }

/* max is the longest entry the cell takes, e.g. 5 for 0..32767 or 6 for -32768. It is capped by the buffer's size. */
void entry_add(Entry *e, int ch, int max) {
  if (max > (int)sizeof e->buf - 1) max = (int)sizeof e->buf - 1;
  if (e->len >= max) return;
  e->buf[e->len++] = (char)ch; e->buf[e->len] = '\0';
  e->editing = 1;
}

void entry_backspace(Entry *e) {
  if (e->len > 0) e->buf[--e->len] = '\0';
  if (e->len == 0) e->editing = 0;
}

/* The names of a tab's pages along its top row, the one showing lit in amber. */
void view_pages(View *v, const char *const names[], int n, int showing) {
  int col = 0;
  for (int i = 0; i < n; i++) {
    int len = (int)strlen(names[i]);
    if (i == showing) view_fill(v, col, 0, len + 1, 1, COL_AMBD);
    view_text(v, col, 0, names[i], i == showing ? COL_AMB : COL_DIM);
    col += len + 2;
  }
}

/* A Left/Right press's step size: Shift jumps, a held key's repeats move at the normal pace, a fresh press is a fine tap. */
int desk_step_size(int mods) { return mods & MOD_SHIFT ? STEP_COARSE : mods & MOD_REPEAT ? STEP_HELD : STEP_TAP; }
