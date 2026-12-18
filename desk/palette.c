/* The colours every FEZ screen uses: see palette.h. The sixteen colours of the IBM EGA/VGA text palette (the
   values from the standard table: 0x55 and 0xaa steps, brown with its green at 0x55), on a pure black ground.
   Every entry is one of those sixteen, so the screens look like a DOS machine. The dim and bright halves of
   the table are used on purpose: bright (0x55 added) for inks that must read on black, dim for backgrounds. */
#include "palette.h"

const unsigned char FEZ_PALETTE[COL_COUNT][3] = {
  { 0x00, 0x00, 0x00 },   /* COL_BG    background (black) */
  { 0xff, 0xff, 0xff },   /* COL_FG    the ink: text, outlines, fills (white) */
  { 0xd2, 0xd2, 0xd2 },   /* COL_MID   code only: number literals and note names, between the ink and dim (see UI_T_MID in ui.h) */
  { 0xaa, 0xaa, 0xaa },   /* COL_DIM   quiet text (light grey) */
  { 0x1b, 0x1b, 0x1b },   /* COL_PNL   panels: a shade just above black, behind moving pictures */
  { 0x55, 0x55, 0x55 }    /* COL_LINE  thin lines and dotted rules (dark grey) */
};

const char *const FEZ_INK_NAMES[FEZ_INKS] = { "white", "amber", "green" };

/* The three inks. The amber is sampled from a photo of a DEC VT320's amber screen (bright text about RGB 240, 165, 30). */
const double FEZ_INK[FEZ_INKS][3] = { { 235, 240, 255 }, { 255, 172, 32 }, { 60, 255, 110 } };

/* A real tube's glass is not black: lit by the room it is a dark warm grey (72, 72, 64 in that photo), and dim phosphor shows
   over it. So every shade is blended from this grey, at about a quarter (dark enough for contrast), up to the ink: dim
   orange over black reads as brown, over grey it reads as faint phosphor. */
const double FEZ_GLASS[3] = { 17, 17, 15 };

/* How bright each palette entry is, as a level of the ink: the ink itself (text, outlines, fills) is 1. COL_MID (code's
   numbers and note names) is a little under, dim text about half, dotted rules and lines less, and the panel shade behind
   moving pictures just above black. */
const double FEZ_MONO_LEVEL[COL_COUNT] = {
  [COL_BG] = 0, [COL_PNL] = 0.06, [COL_LINE] = 0.42, [COL_DIM] = 0.56, [COL_MID] = 0.72, [COL_FG] = 1.0
};
