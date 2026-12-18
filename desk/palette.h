/* The colours every FEZ screen uses (handheld and desktop), so the two look like one instrument.
   Screens draw with these indexes; gfx_colour turns one into a pixel, a shade of the chosen ink. */
#ifndef FEZ_PALETTE_H
#define FEZ_PALETTE_H

enum { COL_BG, COL_FG, COL_MID, COL_DIM, COL_PNL, COL_LINE, COL_POP, COL_COUNT };

/* The screen is one ink (gfx_colour and gfx_shade in gfx.c, and the manual's page, tools/manual.c): each palette entry is a
   level of the ink, blended from FEZ_GLASS (just above 0) up to the ink (1). The background stays black. */
#define FEZ_INKS 3                                         /* white, amber, green */
extern const char *const FEZ_INK_NAMES[FEZ_INKS];        /* "white", "amber", "green": setup.txt and the manual use them */
extern const double FEZ_INK[FEZ_INKS][3];                 /* red, green, blue, 0..255 */
extern const double FEZ_GLASS[3];
extern const double FEZ_MONO_LEVEL[COL_COUNT];

#endif
