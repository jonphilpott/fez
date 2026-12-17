/* Software drawing for the desktop app: a canvas of 0xAARRGGBB pixels in memory, and a few primitives.
   Nothing here knows about SDL; the platform layer uploads the canvas to the screen once per frame.

   Text uses the same 5x8 bitmap font as the handheld UI (FONT5), drawn at a whole-number scale: at scale 2 a
   character cell is 10 pixels wide and 18 high (8 rows of glyph plus one blank row, times 2). */
#ifndef FEZ_GFX_H
#define FEZ_GFX_H

#include <stdint.h>

#define GFX_CELL_W 5            /* pixels per character across, at scale 1 */
#define GFX_CELL_H 9            /* pixels per text row, at scale 1 */

typedef struct {
  uint32_t *px;                 /* w * h pixels, row by row */
  int w, h;
  int clip_x0, clip_y0, clip_x1, clip_y1;   /* drawing outside this box is ignored (x1, y1 are exclusive) */
} Canvas;

uint32_t gfx_colour(int palette_index);     /* a COL_ constant from palette.h as a pixel value */

uint32_t gfx_mix(uint32_t a, uint32_t b, double t);   /* blend two colours: t = 0 gives a, t = 1 gives b */

void gfx_clip(Canvas *c, int x, int y, int w, int h);   /* limit drawing to a box (also kept inside the canvas) */
void gfx_unclip(Canvas *c);
void gfx_fill(Canvas *c, int x, int y, int w, int h, uint32_t rgb);
/* Boxes have slightly rounded corners (see CORNER in gfx.c). The roundness is a level, 0 (square) to GFX_ROUND_MAX;
   gfx_round picks it from the box's size, so small cells only lose a pixel at each corner and big panels lose more. */
#define GFX_ROUND_MAX 3
int  gfx_round(int w, int h);
void gfx_frame(Canvas *c, int x, int y, int w, int h, uint32_t rgb);        /* 1 pixel outline, corners rounded to suit its size */
void gfx_square_frame(Canvas *c, int x, int y, int w, int h, uint32_t rgb);  /* square corners: for pictures of square things (cells, keys) */
void gfx_box(Canvas *c, int x, int y, int w, int h, uint32_t fill, uint32_t edge);   /* a filled box with an outline, both rounded */
void gfx_round_fill(Canvas *c, int x, int y, int w, int h, int level, uint32_t rgb);    /* level: at most what gfx_round gives */
void gfx_round_frame(Canvas *c, int x, int y, int w, int h, int level, uint32_t rgb);
void gfx_line(Canvas *c, int x0, int y0, int x1, int y1, uint32_t rgb);
void gfx_text(Canvas *c, int x, int y, const char *s, int scale, uint32_t rgb);
void gfx_panel(Canvas *c, int x, int y, int w, int h);    /* a box over the picture: the background colour, framed in amber */

/* Monochrome screens. 0 is the normal colours; 1 white, 2 amber, 3 green phosphor. The choice is Setup.mono (saved in
   setup.txt; F2 page, the handheld Menu, Ctrl+M); main.c copies it here every frame. While it is on, text in an
   errors (red) are underlined and each palette ink gets its own brightness, so the meaning the hues carried moves to
   intensity; then gfx_mono_pass turns the finished picture into shades of the one ink. */
extern int gfx_mono;
#define GFX_MONO_MODES 4
extern const char *const GFX_MONO_NAMES[GFX_MONO_MODES];   /* "colour", "white", "amber", "green" */
void gfx_mono_pass(Canvas *c);

/* Phosphor glow (Setup.glow): run on the finished picture, after gfx_mono_pass. Each pixel fades over a few frames instead
   of vanishing, so anything that moves leaves a short trail, and bright pixels bleed a little into their neighbours. */
void gfx_phosphor(Canvas *c);

#endif
