#include "gfx.h"
#include "palette.h"
#include "tables.h"      /* FONT5 */
#include <stdlib.h>
#include <string.h>

uint32_t gfx_colour(int i) {
  const unsigned char *c = FEZ_PALETTE[i];
  return 0xff000000u | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
}

uint32_t gfx_mix(uint32_t a, uint32_t b, double t) {
  uint32_t out = 0xff000000u;
  for (int shift = 0; shift <= 16; shift += 8) {
    double ca = (a >> shift) & 255, cb = (b >> shift) & 255;
    out |= (uint32_t)(ca + (cb - ca) * t + 0.5) << shift;
  }
  return out;
}

void gfx_unclip(Canvas *c) { c->clip_x0 = 0; c->clip_y0 = 0; c->clip_x1 = c->w; c->clip_y1 = c->h; }

void gfx_clip(Canvas *c, int x, int y, int w, int h) {
  c->clip_x0 = x < 0 ? 0 : x;            c->clip_y0 = y < 0 ? 0 : y;
  c->clip_x1 = x + w > c->w ? c->w : x + w;  c->clip_y1 = y + h > c->h ? c->h : y + h;
}

static void put(Canvas *c, int x, int y, uint32_t rgb) {
  if (x >= c->clip_x0 && x < c->clip_x1 && y >= c->clip_y0 && y < c->clip_y1) c->px[y * c->w + x] = rgb;
}

void gfx_fill(Canvas *c, int x, int y, int w, int h, uint32_t rgb) {
  /* Clip the box once, then write rows straight into memory (much faster than a put() per pixel). */
  int x0 = x < c->clip_x0 ? c->clip_x0 : x, x1 = x + w > c->clip_x1 ? c->clip_x1 : x + w;
  int y0 = y < c->clip_y0 ? c->clip_y0 : y, y1 = y + h > c->clip_y1 ? c->clip_y1 : y + h;
  for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) c->px[j * c->w + i] = rgb;
}

/* Rounded corners, drawn the way the old black-and-white Macintosh drew its buttons: no blending, just a staircase of
   whole pixels. CORNER[level] says, for the top rows of a box, how far in from the side each row starts; the rows after
   the list start at the side itself. The bottom rows are the same, upside down. For example level 3, {3, 1, 1}:

       ...#######...      row 0 starts 3 in
       .##.......##.      row 1 starts 1 in (and joins on to row 0)
       .#.........#.      row 2 starts 1 in
       #...........#      every row after that is the plain side
*/
static const unsigned char CORNER[GFX_ROUND_MAX + 1][GFX_ROUND_MAX] = { { 0 }, { 1 }, { 2, 1 }, { 3, 1, 1 } };

static int corner_inset(int level, int row) { return row < level ? CORNER[level][row] : 0; }

int gfx_round(int w, int h) {
  int side = w < h ? w : h, level = side / 6;          /* a 14-pixel button gets level 2, a big panel level 3 */
  return level < 0 ? 0 : level > GFX_ROUND_MAX ? GFX_ROUND_MAX : level;
}

void gfx_round_fill(Canvas *c, int x, int y, int w, int h, int level, uint32_t rgb) {
  if (level > gfx_round(w, h)) level = gfx_round(w, h);   /* a small box cannot take a big corner */
  for (int j = 0; j < h; j++) {
    int from_edge = j < h - 1 - j ? j : h - 1 - j;          /* rows from the nearer of the top and bottom */
    int in = corner_inset(level, from_edge);
    gfx_fill(c, x + in, y + j, w - 2 * in, 1, rgb);
  }
}

void gfx_round_frame(Canvas *c, int x, int y, int w, int h, int level, uint32_t rgb) {
  if (level > gfx_round(w, h)) level = gfx_round(w, h);
  for (int j = 0; j < h; j++) {
    int from_edge = j < h - 1 - j ? j : h - 1 - j;
    int lo = corner_inset(level, from_edge);
    if (from_edge == 0) { gfx_fill(c, x + lo, y + j, w - 2 * lo, 1, rgb); continue; }   /* the top or bottom edge */
    /* A side pixel, plus enough pixels towards the row before's start that the staircase has no gaps in it. */
    int above = corner_inset(level, from_edge - 1), hi = above - 1 > lo ? above - 1 : lo;
    gfx_fill(c, x + lo, y + j, hi - lo + 1, 1, rgb);                  /* left side */
    gfx_fill(c, x + w - 1 - hi, y + j, hi - lo + 1, 1, rgb);          /* right side, mirrored */
  }
}

void gfx_frame(Canvas *c, int x, int y, int w, int h, uint32_t rgb) { gfx_round_frame(c, x, y, w, h, gfx_round(w, h), rgb); }

void gfx_square_frame(Canvas *c, int x, int y, int w, int h, uint32_t rgb) { gfx_round_frame(c, x, y, w, h, 0, rgb); }

void gfx_box(Canvas *c, int x, int y, int w, int h, uint32_t fill, uint32_t edge) {
  gfx_round_fill(c, x, y, w, h, gfx_round(w, h), fill);
  gfx_frame(c, x, y, w, h, edge);
}

void gfx_panel(Canvas *c, int x, int y, int w, int h) { gfx_box(c, x, y, w, h, gfx_colour(COL_BG), gfx_colour(COL_AMB)); }

/* Bresenham's line: walk from one end to the other one pixel at a time, always stepping along the longer axis and
   stepping along the shorter one when the accumulated error says it is time. Integer maths only. */
void gfx_line(Canvas *c, int x0, int y0, int x1, int y1, uint32_t rgb) {
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    put(c, x0, y0, rgb);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

/* Each character is 8 rows of 5 bits; bit 4 of a row is the leftmost pixel. Anything outside ASCII 32..126 shows as '?'. */
int gfx_mono;
const char *const GFX_MONO_NAMES[GFX_MONO_MODES] = { "colour", "white", "amber", "green" };

/* Saturation (0 grey .. 1 pure hue) and value (the brightest channel, 0..1) of a pixel: the HSV model's S and V. */
static void sat_val(uint32_t rgb, double *s, double *v) {
  int r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
  int hi = r > g ? (r > b ? r : b) : (g > b ? g : b), lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
  *v = hi / 255.0; *s = hi ? (double)(hi - lo) / hi : 0;
}

void gfx_text(Canvas *c, int x, int y, const char *s, int scale, uint32_t rgb) {
  /* In mono mode red (errors) is as bright as amber (selection), so error text is underlined to tell them apart. */
  if (gfx_mono && rgb == gfx_colour(COL_RED)) gfx_fill(c, x, y + 8 * scale, (int)strlen(s) * GFX_CELL_W * scale, scale > 1 ? scale / 2 : 1, rgb);
  for (int k = 0; s[k]; k++) {
    int ch = (unsigned char)s[k];
    const unsigned char *g = FONT5[ch >= 32 && ch < 127 ? ch - 32 : 31];
    int gx = x + k * GFX_CELL_W * scale;
    if (gx + GFX_CELL_W * scale < c->clip_x0 || gx >= c->clip_x1) continue;      /* wholly outside: skip the glyph */
    for (int r = 0; r < 8; r++) for (int b = 0; b < 5; b++)
      if ((g[r] >> (4 - b)) & 1) gfx_fill(c, gx + b * scale, y + r * scale, scale, scale, rgb);
  }
}

/* The mono picture: every pixel becomes a brightness of one phosphor ink. Each palette ink has its own step, so the
   jobs the hues did survive as intensity. Any other colour
   (a blend made by gfx_mix) gets the value squared, times 0.72 for a grey and 1.0 for a full colour. Screens repeat a few
   colours, so the last answer is kept and most pixels cost one comparison. */
/* The inks for waves, names, notes and movement (CYN, GRN, MAG) sit above 1, part of the way to HOT: a richer, more golden
   amber than plain text (which is how they looked with the glow on, without its blur). Selection and errors stay at 2.
   COL_AMBD is only ever a selection background, so it sits well below DIM text (0.56) and FG (0.80) to keep them readable on it. */
static const double MONO_LEVEL[COL_COUNT] = {
  [COL_BG] = 0, [COL_PNL] = 0.06, [COL_SEL] = 0.32, [COL_LINE] = 0.42, [COL_AMBD] = 0.16, [COL_DIM] = 0.56,
  [COL_FG] = 0.80, [COL_CYN] = 1.5, [COL_GRN] = 1.5, [COL_MAG] = 1.5, [COL_HELP] = 0.56, [COL_AMB] = 2.0, [COL_RED] = 2.0
};

static double mono_level(uint32_t p) {
  for (int i = 0; i < COL_COUNT; i++) if ((p | 0xff000000u) == gfx_colour(i)) return MONO_LEVEL[i];
  double sat, val; sat_val(p, &sat, &val);
  return val * val * (0.72 + 0.28 * sat);
}

/* The amber is sampled from a photo of a DEC VT320's amber screen (bright text about RGB 240, 165, 30). A real tube's glass
   is not black: lit by the room it is a dark warm grey (72, 72, 64 in that photo), and dim phosphor shows over it. So
   every shade is blended from GLASS (level 0) up to the ink (level 1), not from black: dim orange over black reads as
   brown, over grey it reads as faint phosphor. GLASS is that grey at about a quarter, dark enough for contrast.
   The background itself (level 0) is black, as on the colour screens: only what is drawn on it is blended from GLASS. */
void gfx_mono_pass(Canvas *c) {
  static const double INK[GFX_MONO_MODES][3] = { { 0, 0, 0 }, { 235, 240, 255 }, { 255, 172, 32 }, { 60, 255, 110 } };
  /* HOT: the top shade (selection, errors), level 2. Amber's is Jon's terminal yellow (255, 255, 0); white's is white;
     green's is a paler green, kept well short of white so it still reads as green. */
  static const double HOT[GFX_MONO_MODES][3] = { { 0, 0, 0 }, { 255, 255, 255 }, { 255, 255, 0 }, { 140, 255, 150 } };
  static const double GLASS[3] = { 17, 17, 15 };
  if (!gfx_mono) return;
  const double *ink = INK[gfx_mono], *hot = HOT[gfx_mono];
  uint32_t last_in = 0, last_out = 0;                         /* 0 has no alpha, so it never matches a pixel: the first one is worked out */
  for (int i = 0; i < c->w * c->h; i++) {
    uint32_t p = c->px[i];
    if (p != last_in) {
      double k = mono_level(p);
      last_in = p;
      last_out = 0xff000000u;
      for (int ch = 0; ch < 3; ch++) {
        /* 0..1 blends glass to ink; 1..2 blends ink to HOT, so the top shade (selection, errors) is a hotter colour than
           everything else, not just a little brighter, as the brightest phosphor on a tube is */
        double v = k <= 0 ? 0 : k <= 1 ? GLASS[ch] + (ink[ch] - GLASS[ch]) * k : ink[ch] + (hot[ch] - ink[ch]) * (k - 1);
        last_out |= (uint32_t)(v + 0.5) << (16 - 8 * ch);
      }
    }
    c->px[i] = last_out;
  }
}

/* Phosphor glow, done on the CPU because the app draws into a pixel array and has no shader stage. (A real shader would
   need OpenGL, which SDL's renderer does not give us, and would be a separate path for macOS, the Pi and the Brick: the
   very dependency trouble this project avoids. The same blur done at a fraction of the size costs little here.) Two steps:
   1) Persistence: a real phosphor keeps glowing after the beam has passed. We keep the last picture in `prev`, fade it
      (PERSIST/256 a frame, about 53 percent: a tail of under a tenth of a second at 60 frames a second), and each
      channel of the new picture is the brighter of the new pixel and the faded old one. `prev` holds this result.
   2) Halo (bloom): shrink `prev` by HALO_SHRINK in width and height (each small pixel is the average of a HALO_SHRINK square block),
      blur that small picture, and stretch it back up smoothly. Blurring the small picture is cheap and, because each
      small pixel covers HALO_SHRINK real ones, a three-pixel blur there spreads light about 3 * HALO_SHRINK (now 6) real pixels. Then each pixel gets
      the halo by a "screen" blend (self + halo * (1 - self)): a lit pixel, such as text, hardly changes, and the glow shows
      in the dark around it, so the text keeps its contrast. The halo is read from `prev`, never from the picture being
      changed, so it does not feed back into the next frame's trail.
   The buffers are static and remade when the picture's size changes. */
#define PERSIST 154
#define HALO_SHRINK 2                                    /* the halo is worked out at 1/HALO_SHRINK size in each direction */
#define HALO_GAIN 1                                      /* the small picture is multiplied by this before blending (text is mostly dark between strokes, so it needs a lift) */

/* One channel (sh = 0, 8 or 16) of the small picture, blurred along one direction: out = (a + 2*b + c) / 4 of the three
   neighbours, the edges repeating themselves. `across` is 1 to blur along the rows, 0 to blur down the columns. */
static void halo_blur(const uint32_t *in, uint32_t *out, int lw, int lh, int across) {
  for (int y = 0; y < lh; y++) for (int x = 0; x < lw; x++) {
    int i = y * lw + x;
    int a = across ? (x > 0 ? i - 1 : i) : (y > 0 ? i - lw : i);
    int b = across ? (x < lw - 1 ? i + 1 : i) : (y < lh - 1 ? i + lw : i);
    uint32_t o = 0;
    for (int sh = 0; sh <= 16; sh += 8) o |= ((((in[a] >> sh) & 255) + 2 * ((in[i] >> sh) & 255) + ((in[b] >> sh) & 255)) / 4) << sh;
    out[i] = o;
  }
}

/* The smooth stretch-up: small pixel j covers real pixels HALO_SHRINK * j onwards, and its centre is taken as
   HALO_SHRINK * j + HALO_SHRINK / 2, so real pixel x lies (x - HALO_SHRINK / 2) / HALO_SHRINK small pixels along. This gives the
   small pixel on its left (clamped to the picture) and how far, in HALO_SHRINKths, towards the next. */
static void halo_at(int x, int n, int *j0, int *j1, int *frac) {
  int t = x - HALO_SHRINK / 2 + HALO_SHRINK;                               /* shifted up so it is never negative before the divide */
  *j0 = t / HALO_SHRINK - 1; *frac = t % HALO_SHRINK; *j1 = *j0 + 1;
  if (*j0 < 0) *j0 = 0;
  if (*j1 > n - 1) *j1 = n - 1;
  if (*j0 > n - 1) *j0 = n - 1;
}

void gfx_phosphor(Canvas *c) {
  static uint32_t *prev, *lo, *tmp; static int pw, ph;
  int w = c->w, h = c->h, lw = (w + HALO_SHRINK - 1) / HALO_SHRINK, lh = (h + HALO_SHRINK - 1) / HALO_SHRINK;
  if (w != pw || h != ph) {
    free(prev); free(lo); free(tmp);
    prev = calloc((size_t)w * (size_t)h, sizeof *prev);
    lo = calloc((size_t)lw * (size_t)lh, sizeof *lo); tmp = calloc((size_t)lw * (size_t)lh, sizeof *tmp);
    pw = w; ph = h;
  }
  if (!prev || !lo || !tmp) return;
  /* 1) persistence */
  for (int i = 0; i < w * h; i++) {
    uint32_t cur = c->px[i], old = prev[i], out = 0xff000000u;
    for (int sh = 0; sh <= 16; sh += 8) {                    /* blue, green, red */
      uint32_t a = (cur >> sh) & 255, b = (((old >> sh) & 255) * PERSIST) >> 8;
      out |= (a > b ? a : b) << sh;
    }
    prev[i] = out;
  }
  /* 2) halo: average each block of HALO_SHRINK x HALO_SHRINK pixels into the small picture... */
  for (int ly = 0; ly < lh; ly++) for (int lx = 0; lx < lw; lx++) {
    uint32_t sum[3] = { 0, 0, 0 }, n = 0;
    for (int y = ly * HALO_SHRINK; y < (ly + 1) * HALO_SHRINK && y < h; y++)
      for (int x = lx * HALO_SHRINK; x < (lx + 1) * HALO_SHRINK && x < w; x++, n++)
        for (int k = 0; k < 3; k++) sum[k] += (prev[y * w + x] >> (8 * k)) & 255;
    uint32_t o = 0;
    for (int k = 0; k < 3; k++) o |= (sum[k] / n) << (8 * k);
    lo[ly * lw + lx] = o;
  }
  /* ... blur it three times each way (a bigger spread than one pass, still smooth) ... */
  for (int pass = 0; pass < 3; pass++) { halo_blur(lo, tmp, lw, lh, 1); halo_blur(tmp, lo, lw, lh, 0); }
  /* ... and blend the stretched-up result over every pixel. */
  for (int y = 0; y < h; y++) {
    int y0, y1, fy; halo_at(y, lh, &y0, &y1, &fy);
    for (int x = 0; x < w; x++) {
      int x0, x1, fx; halo_at(x, lw, &x0, &x1, &fx);
      uint32_t out = 0xff000000u;
      for (int sh = 0; sh <= 16; sh += 8) {
        /* bilinear: blend left/right on both rows, then the rows; weights are in HALO_SHRINKths, so divide by HALO_SHRINK squared at the end */
        uint32_t top = ((lo[y0 * lw + x0] >> sh) & 255) * (HALO_SHRINK - fx) + ((lo[y0 * lw + x1] >> sh) & 255) * fx;
        uint32_t bot = ((lo[y1 * lw + x0] >> sh) & 255) * (HALO_SHRINK - fx) + ((lo[y1 * lw + x1] >> sh) & 255) * fx;
        uint32_t halo = (top * (HALO_SHRINK - fy) + bot * fy) * HALO_GAIN / (HALO_SHRINK * HALO_SHRINK);
        if (halo > 255) halo = 255;
        uint32_t self = (prev[y * w + x] >> sh) & 255;
        out |= (self + halo * (255 - self) / 255) << sh;       /* "screen" blend */
      }
      c->px[y * w + x] = out;
    }
  }
}
