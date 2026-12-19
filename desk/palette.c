/* The colours every FEZ screen uses: see palette.h. The screen is one ink on black, like a monochrome terminal: three inks to
   choose from, and six shades of the chosen one (a level for each COL_ entry). gfx.c turns a level into a pixel. */
#include "palette.h"

const char *const FEZ_INK_NAMES[FEZ_INKS] = {"white", "amber", "green"};

/* The three inks. The amber is sampled from a photo of a DEC VT320's amber screen (bright text about RGB 240, 165, 30). */
const double FEZ_INK[FEZ_INKS][3] = {
    {235, 240, 255},
    {255, 172, 32 },
    {60,  255, 110}
};

/* A real tube's glass is not black: lit by the room it is a dark warm grey (72, 72, 64 in that photo), and dim phosphor shows
   over it. So every shade is blended from this grey, at about a quarter (dark enough for contrast), up to the ink: dim
   orange over black reads as brown, over grey it reads as faint phosphor. */
const double FEZ_GLASS[3] = {17, 17, 15};

/* How bright each palette entry is, as a level of the ink: the ink itself (text, outlines, fills) is 1. COL_MID (code's
   numbers and note names) is a little under, dim text about half, dotted rules and lines less, and the panel shade behind
   moving pictures just above black. */
const double FEZ_MONO_LEVEL[COL_COUNT] = {
    [COL_BG] = 0,      /* the background: black */
    [COL_FG] = 1.0,    /* the ink: text, outlines, fills */
    [COL_MID] = 0.72,  /* code only: number literals and note names, between the ink and dim (see UI_T_MID in ui.h) */
    [COL_DIM] = 0.56,  /* quiet text */
    [COL_PNL] = 0.06,  /* panels: a shade just above black, behind moving pictures */
    [COL_LINE] = 0.42, /* thin lines and dotted rules */
    [COL_POP] = 0.04   /* the ground of a pop-up box: darker than the dim sub-tab bar, lighter than a panel */
};
