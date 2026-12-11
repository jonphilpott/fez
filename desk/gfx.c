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

void gfx_frame(Canvas *c, int x, int y, int w, int h, uint32_t rgb) {
  gfx_fill(c, x, y, w, 1, rgb); gfx_fill(c, x, y + h - 1, w, 1, rgb);
  gfx_fill(c, x, y, 1, h, rgb); gfx_fill(c, x + w - 1, y, 1, h, rgb);
}

void gfx_panel(Canvas *c, int x, int y, int w, int h) {
  gfx_fill(c, x, y, w, h, gfx_colour(COL_BG));
  gfx_frame(c, x, y, w, h, gfx_colour(COL_AMB));
}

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
/* COL_AMBD is only ever a selection background, so it sits well below DIM text (0.56) and FG (0.80) to keep them readable on it. */
static const double MONO_LEVEL[COL_COUNT] = {
  [COL_BG] = 0, [COL_PNL] = 0.06, [COL_SEL] = 0.32, [COL_LINE] = 0.42, [COL_AMBD] = 0.16, [COL_DIM] = 0.56,
  [COL_FG] = 0.80, [COL_CYN] = 0.90, [COL_GRN] = 0.96, [COL_MAG] = 0.96, [COL_HELP] = 0.56, [COL_AMB] = 2.0, [COL_RED] = 2.0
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
