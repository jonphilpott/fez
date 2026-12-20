#include "gfx.h"
#include "palette.h"
#include "tables.h" /* FONT5 */
#include <stdlib.h>
#include <string.h>

int gfx_mono;

/* A shade of the ink: level 0 is the black background, and anything above it is blended from the glass grey (level just
   above 0) up to the ink (level 1). Not from black: dim orange over black reads as brown, over the glass grey it reads as
   faint phosphor, as on a real tube (see palette.c). The pixel comes out final, so nothing has to recolour the picture. */
uint32_t gfx_shade(double level) {
  if (level <= 0) return 0xff000000u;
  if (level > 1) level = 1;
  int m = gfx_mono >= 0 && gfx_mono < GFX_MONO_MODES ? gfx_mono : 0;
  uint32_t out = 0xff000000u;
  for (int ch = 0; ch < 3; ch++)
    out |= (uint32_t)(FEZ_GLASS[ch] + (FEZ_INK[m][ch] - FEZ_GLASS[ch]) * level + 0.5) << (16 - 8 * ch);
  return out;
}

/* A palette entry: its level of the ink (FEZ_MONO_LEVEL). Worked out once for each ink and kept, since pages ask for
   colours thousands of times a frame. */
uint32_t gfx_colour(int i) {
  static uint32_t table[GFX_MONO_MODES][COL_COUNT];
  static int made[GFX_MONO_MODES];
  int m = gfx_mono >= 0 && gfx_mono < GFX_MONO_MODES ? gfx_mono : 0;
  if (!made[m]) {
    for (int k = 0; k < COL_COUNT; k++) table[m][k] = gfx_shade(FEZ_MONO_LEVEL[k]);
    made[m] = 1;
  }
  return table[m][i >= 0 && i < COL_COUNT ? i : COL_FG];
}

void gfx_unclip(Canvas *c) {
  c->clip_x0 = 0;
  c->clip_y0 = 0;
  c->clip_x1 = c->w;
  c->clip_y1 = c->h;
}

void gfx_clip(Canvas *c, int x, int y, int w, int h) {
  c->clip_x0 = x < 0 ? 0 : x;
  c->clip_y0 = y < 0 ? 0 : y;
  c->clip_x1 = x + w > c->w ? c->w : x + w;
  c->clip_y1 = y + h > c->h ? c->h : y + h;
}

static void put(Canvas *c, int x, int y, uint32_t rgb) {
  if (x >= c->clip_x0 && x < c->clip_x1 && y >= c->clip_y0 && y < c->clip_y1) c->px[y * c->w + x] = rgb;
}

void gfx_fill(Canvas *c, int x, int y, int w, int h, uint32_t rgb) {
  /* Clip the box once, then write rows straight into memory (much faster than a put() per pixel). */
  int x0 = x < c->clip_x0 ? c->clip_x0 : x, x1 = x + w > c->clip_x1 ? c->clip_x1 : x + w;
  int y0 = y < c->clip_y0 ? c->clip_y0 : y, y1 = y + h > c->clip_y1 ? c->clip_y1 : y + h;
  for (int j = y0; j < y1; j++)
    for (int i = x0; i < x1; i++) c->px[j * c->w + i] = rgb;
}

/* Square dots of side s, n of them, the first at (x, y) and each the next (dx, dy) further on: a dotted rule, one pixel write
   at a time with no per-dot call (a page has hundreds of dots a frame). */
void gfx_dots(Canvas *c, int x, int y, int n, int dx, int dy, int s, uint32_t rgb) {
  for (int k = 0; k < n; k++, x += dx, y += dy) {
    int x0 = x < c->clip_x0 ? c->clip_x0 : x, x1 = x + s > c->clip_x1 ? c->clip_x1 : x + s;
    int y0 = y < c->clip_y0 ? c->clip_y0 : y, y1 = y + s > c->clip_y1 ? c->clip_y1 : y + s;
    for (int j = y0; j < y1; j++)
      for (int i = x0; i < x1; i++) c->px[j * c->w + i] = rgb;
  }
}

/* A box filled with a checker of squares of side s, the top-left square coloured: the fill of a read-only meter. */
void gfx_checker(Canvas *c, int x, int y, int w, int h, int s, uint32_t rgb) {
  int x0 = x < c->clip_x0 ? c->clip_x0 : x, x1 = x + w > c->clip_x1 ? c->clip_x1 : x + w;
  int y0 = y < c->clip_y0 ? c->clip_y0 : y, y1 = y + h > c->clip_y1 ? c->clip_y1 : y + h;
  for (int j = y0; j < y1; j++)
    for (int i = x0; i < x1; i++)
      if ((((i - x) / s) + ((j - y) / s)) % 2 == 0) c->px[j * c->w + i] = rgb;
}

/* Rounded corners, drawn the way the old black-and-white Macintosh drew its buttons: no blending, just a staircase of
   whole pixels. CORNER[level] says, for the top rows of a box, how far in from the side each row starts; the rows after
   the list start at the side itself. The bottom rows are the same, upside down. For example level 3, {3, 1, 1}:

       ...#######...      row 0 starts 3 in
       .##.......##.      row 1 starts 1 in (and joins on to row 0)
       .#.........#.      row 2 starts 1 in
       #...........#      every row after that is the plain side
*/
static const unsigned char CORNER[GFX_ROUND_MAX + 1][GFX_ROUND_MAX] = {
    {0},
    {1},
    {2, 1},
    {3, 1, 1}
};

static int corner_inset(int level, int row) { return row < level ? CORNER[level][row] : 0; }

int gfx_round(int w, int h) {
  int side = w < h ? w : h, level = side / 6; /* a 14-pixel button gets level 2, a big panel level 3 */
  return level < 0 ? 0 : level > GFX_ROUND_MAX ? GFX_ROUND_MAX : level;
}

void gfx_round_fill(Canvas *c, int x, int y, int w, int h, int level, uint32_t rgb) {
  if (level > gfx_round(w, h)) level = gfx_round(w, h); /* a small box cannot take a big corner */
  for (int j = 0; j < h; j++) {
    int from_edge = j < h - 1 - j ? j : h - 1 - j; /* rows from the nearer of the top and bottom */
    int in = corner_inset(level, from_edge);
    gfx_fill(c, x + in, y + j, w - 2 * in, 1, rgb);
  }
}

void gfx_round_frame(Canvas *c, int x, int y, int w, int h, int level, uint32_t rgb) {
  if (level > gfx_round(w, h)) level = gfx_round(w, h);
  for (int j = 0; j < h; j++) {
    int from_edge = j < h - 1 - j ? j : h - 1 - j;
    int lo = corner_inset(level, from_edge);
    if (from_edge == 0) {
      gfx_fill(c, x + lo, y + j, w - 2 * lo, 1, rgb);
      continue;
    } /* the top or bottom edge */
    /* A side pixel, plus enough pixels towards the row before's start that the staircase has no gaps in it. */
    int above = corner_inset(level, from_edge - 1), hi = above - 1 > lo ? above - 1 : lo;
    gfx_fill(c, x + lo, y + j, hi - lo + 1, 1, rgb);         /* left side */
    gfx_fill(c, x + w - 1 - hi, y + j, hi - lo + 1, 1, rgb); /* right side, mirrored */
  }
}

void gfx_frame(Canvas *c, int x, int y, int w, int h, uint32_t rgb) { gfx_round_frame(c, x, y, w, h, gfx_round(w, h), rgb); }

void gfx_square_frame(Canvas *c, int x, int y, int w, int h, uint32_t rgb) { gfx_round_frame(c, x, y, w, h, 0, rgb); }

void gfx_box(Canvas *c, int x, int y, int w, int h, uint32_t fill, uint32_t edge) {
  gfx_round_fill(c, x, y, w, h, gfx_round(w, h), fill);
  gfx_frame(c, x, y, w, h, edge);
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
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

/* Each character is 8 rows of 5 bits; bit 4 of a row is the leftmost pixel. Anything outside ASCII 32..126 shows as '?'. */

void gfx_text(Canvas *c, int x, int y, const char *s, int scale, uint32_t rgb) {
  for (int k = 0; s[k]; k++) {
    int ch = (unsigned char)s[k];
    const unsigned char *g = FONT5[ch >= 32 && ch < 127 ? ch - 32 : 31];
    int gx = x + k * GFX_CELL_W * scale;
    if (gx + GFX_CELL_W * scale < c->clip_x0 || gx >= c->clip_x1) continue; /* wholly outside: skip the glyph */
    for (int r = 0; r < 8; r++)
      for (int b = 0; b < 5; b++)
        if ((g[r] >> (4 - b)) & 1) gfx_fill(c, gx + b * scale, y + r * scale, scale, scale, rgb);
  }
}

/* Phosphor glow, done on the CPU because the app draws into a pixel array and has no shader stage. (A real shader would
   need OpenGL, which SDL's renderer does not give us, and would be a separate path for macOS, the Pi and the Brick: the
   very dependency trouble this project avoids.)
   Every pixel on the screen is black or a shade of the one ink (gfx_shade), and each ink has one channel at full 255
   (blue for white, red for amber, green for green). So that channel alone says how bright a pixel is, and the glow works
   on one brightness byte a pixel instead of three colour channels, and turns brightness back into the ink's colour
   through a table indexed by brightness and halo at the end. A pixel the glow leaves alone comes back exactly as it was drawn.
   Three steps:
   1) Persistence: a real phosphor keeps glowing after the beam has passed. We keep the last picture's brightness in
      `prev`, fade it (PERSIST/256 a frame, about 60 percent: a tail of under a tenth of a second at 60 frames a second),
      and each pixel is the brighter of the new one and the faded old one. `prev` holds this result.
   2) Halo (bloom): shrink `prev` by HALO_SHRINK in width and height (each small pixel is the average of a HALO_SHRINK
      square block), blur that small picture, and stretch it back up smoothly. Blurring the small picture is cheap and,
      because each small pixel covers HALO_SHRINK real ones, the blur spreads light several real pixels.
   3) Each pixel gets the halo (at HALO_STRENGTH/256 of its level) by a "screen" blend (self + halo * (1 - self)), done on each colour channel: a lit pixel,
      such as text, hardly changes, and the glow shows in the dark around it, so the text keeps its contrast. Done per
      channel, the channels the ink lacks rise too where the glow is strong, so a bright amber glow runs hot towards
      yellow, as the brightest phosphor on a tube does. The halo is read from `prev`, never from
      the picture being changed, so it does not feed back into the next frame's trail.
   The buffers are static and remade when the picture's size changes. drawbench (tools/drawbench.c) times it. */
#define PERSIST       154
#define HALO_STRENGTH 180 /* how much of the blurred halo is let through, of 256 (a dialled-back bloom) */
#define HALO_SHRINK   2   /* the halo is worked out at 1/HALO_SHRINK size in each direction */

#if HALO_SHRINK != 2
#error "the halo's shrink step below averages 2 x 2 blocks"
#endif

/* The small picture blurred along its rows: out = (left + 2 * self + right) / 4, the edges repeating themselves. The two
   ends are done on their own, so the loop over the middle has no tests in it (and the compiler can do several at once). */
static void halo_blur_rows(const unsigned char *in, unsigned char *out, int lw, int lh) {
  for (int y = 0; y < lh; y++) {
    const unsigned char *r = in + y * lw;
    unsigned char *o = out + y * lw;
    if (lw == 1) {
      o[0] = r[0];
      continue;
    }
    o[0] = (unsigned char)((3 * r[0] + r[1]) / 4);
    for (int x = 1; x < lw - 1; x++) o[x] = (unsigned char)((r[x - 1] + 2 * r[x] + r[x + 1]) / 4);
    o[lw - 1] = (unsigned char)((r[lw - 2] + 3 * r[lw - 1]) / 4);
  }
}

/* The same down the columns: each row mixed with the rows above and below (the first and last repeat themselves). */
static void halo_blur_cols(const unsigned char *in, unsigned char *out, int lw, int lh) {
  for (int y = 0; y < lh; y++) {
    const unsigned char *up = in + (y > 0 ? y - 1 : y) * lw, *mid = in + y * lw, *down = in + (y < lh - 1 ? y + 1 : y) * lw;
    unsigned char *o = out + y * lw;
    for (int x = 0; x < lw; x++) o[x] = (unsigned char)((up[x] + 2 * mid[x] + down[x]) / 4);
  }
}

/* The smooth stretch-up: small pixel j covers real pixels HALO_SHRINK * j onwards, and its centre is taken as
   HALO_SHRINK * j + HALO_SHRINK / 2, so real pixel x lies (x - HALO_SHRINK / 2) / HALO_SHRINK small pixels along. This gives the
   small pixel on its left (clamped to the picture) and how far, in HALO_SHRINKths, towards the next. */
static void halo_at(int x, int n, int *j0, int *j1, int *frac) {
  int t = x - HALO_SHRINK / 2 + HALO_SHRINK; /* shifted up so it is never negative before the divide */
  *j0 = t / HALO_SHRINK - 1;
  *frac = t % HALO_SHRINK;
  *j1 = *j0 + 1;
  if (*j0 < 0) *j0 = 0;
  if (*j1 > n - 1) *j1 = n - 1;
  if (*j0 > n - 1) *j0 = n - 1;
}

/* The colour of each brightness 0..255 (the ink's full channel) in the current ink, one byte for each channel: on the
   line from black to the glass grey below the glass's own brightness, and on gfx_shade's line from the glass to the ink
   above it, so a drawn shade maps back to itself. */
static void ink_table(unsigned char table[3][256], int m) {
  int full = 0; /* the ink's full channel: 0 red, 1 green, 2 blue */
  for (int ch = 1; ch < 3; ch++)
    if (FEZ_INK[m][ch] > FEZ_INK[m][full]) full = ch;
  double glass = FEZ_GLASS[full], top = FEZ_INK[m][full];
  for (int v = 0; v < 256; v++)
    for (int ch = 0; ch < 3; ch++) {
      double c = v < glass ? FEZ_GLASS[ch] * v / glass
                           : FEZ_GLASS[ch] + (FEZ_INK[m][ch] - FEZ_GLASS[ch]) * (v - glass) / (top - glass);
      table[ch][v] = (unsigned char)(c + 0.5);
    }
}

/* Fade each previous pixel exactly once, even where an odd edge is repeated in the halo. */
static unsigned char persist(uint32_t pixel, unsigned char previous, int shift) {
  unsigned now = (pixel >> shift) & 255, old = (previous * PERSIST) >> 8;
  return (unsigned char)(now > old ? now : old);
}

/* Update two rows and shrink them into one while their pixels are still hot in the cache. */
static void halo_pair(const uint32_t *pixels, unsigned char *prev, unsigned char *out, int w, int shift) {
  int x = 0;
  for (; x + 1 < w; x += 2) {
    prev[x] = persist(pixels[x], prev[x], shift);
    prev[x + 1] = persist(pixels[x + 1], prev[x + 1], shift);
    prev[w + x] = persist(pixels[w + x], prev[w + x], shift);
    prev[w + x + 1] = persist(pixels[w + x + 1], prev[w + x + 1], shift);
    out[x / 2] = (unsigned char)((prev[x] + prev[x + 1] + prev[w + x] + prev[w + x + 1]) / 4);
  }
  if (x < w) { /* last column counts twice */
    prev[x] = persist(pixels[x], prev[x], shift);
    prev[w + x] = persist(pixels[w + x], prev[w + x], shift);
    out[x / 2] = (unsigned char)((prev[x] + prev[w + x]) / 2);
  }
}

void gfx_phosphor(Canvas *c) {
  static unsigned char *prev, *lo, *tmp, *row;
  static int pw, ph, table_ink = -1;
  /* Store the finished ARGB pixel for each brightness and halo. One lookup per pixel, 256 KB. */
  static uint32_t blend[256][256];
  int w = c->w, h = c->h, lw = (w + HALO_SHRINK - 1) / HALO_SHRINK, lh = (h + HALO_SHRINK - 1) / HALO_SHRINK;
  if (w <= 0 || h <= 0) return;
  if (w != pw || h != ph) {
    free(prev);
    free(lo);
    free(tmp);
    free(row);
    prev = calloc((size_t)w * (size_t)h, 1);
    lo = calloc((size_t)lw * (size_t)lh, 1);
    tmp = calloc((size_t)lw * (size_t)lh, 1);
    row = calloc((size_t)lw, 1);
    pw = w;
    ph = h;
  }
  if (!prev || !lo || !tmp || !row) return;
  int m = gfx_mono >= 0 && gfx_mono < GFX_MONO_MODES ? gfx_mono : 0;
  if (table_ink != m) {
    unsigned char table[3][256];
    ink_table(table, m);
    table_ink = m;
    for (int a = 0; a < 256; a++)
      for (int b = 0; b < 256; b++) {
        uint32_t pixel = 0xff000000u;
        for (int ch = 0; ch < 3; ch++) {
          unsigned self = table[ch][a];
          unsigned value = self + (table[ch][b] * HALO_STRENGTH / 256) * (255 - self) / 255;
          pixel |= (uint32_t)value << (16 - 8 * ch);
        }
        blend[a][b] = pixel;
      }
  }
  int full = 0;
  for (int ch = 1; ch < 3; ch++)
    if (FEZ_INK[m][ch] > FEZ_INK[m][full]) full = ch;
  int shift = 16 - 8 * full; /* where the full channel sits in a pixel */
  /* 1) Persistence and the half-size halo input. The last row counts twice on an odd height. */
  for (int y = 0; y + 1 < h; y += 2) halo_pair(c->px + y * w, prev + y * w, lo + (y / 2) * lw, w, shift);
  if (h % 2) {
    unsigned char *last = prev + (h - 1) * w, *out = lo + (lh - 1) * lw;
    for (int x = 0; x < w; x++) last[x] = persist(c->px[(h - 1) * w + x], last[x], shift);
    for (int x = 0; x < w; x += 2) out[x / 2] = (unsigned char)((last[x] + last[x + 1 < w ? x + 1 : x]) / 2);
  }
  /* 2) Blur three times each way for a wider halo. */
  for (int pass = 0; pass < 3; pass++) {
    halo_blur_rows(lo, tmp, lw, lh);
    halo_blur_cols(tmp, lo, lw, lh);
  }
  /* 3) ... and blend the stretched-up result over every pixel, then turn brightness back into the ink */
  for (int y = 0; y < h; y++) {
    /* bilinear, in two steps: first the two small rows around this row are mixed into one (`row`), ... */
    int y0, y1, fy;
    halo_at(y, lh, &y0, &y1, &fy);
    const unsigned char *r0 = lo + y0 * lw, *r1 = lo + y1 * lw, *self = prev + y * w;
    for (int lx = 0; lx < lw; lx++)
      row[lx] = (unsigned char)((r0[lx] * (unsigned)(HALO_SHRINK - fy) + r1[lx] * (unsigned)fy) / HALO_SHRINK);
    uint32_t *out = c->px + y * w;
    /* At 2x, odd columns land on a small pixel and even columns halfway between two.
       Column zero repeats the left edge. */
    out[0] = blend[self[0]][row[0]];
    for (int x = 1; x < w; x++) {
      int j = x / 2;
      int halo = x % 2 ? row[j] : (row[j - 1] + row[j]) / 2;
      out[x] = blend[self[x]][halo];
    }
  }
}
