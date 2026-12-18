/* The colours every FEZ screen uses (handheld and desktop), so the two look like one instrument.
   Screens store a colour as an index into this table; the platform turns an index into pixels. */
#ifndef FEZ_PALETTE_H
#define FEZ_PALETTE_H

enum { COL_BG, COL_FG, COL_MID, COL_DIM, COL_PNL, COL_LINE, COL_COUNT };

extern const unsigned char FEZ_PALETTE[COL_COUNT][3];   /* red, green, blue */

/* The one-ink screen (gfx_mono_pass, and the manual's page, tools/manual.c): each palette entry becomes a level of one ink,
   blended from FEZ_GLASS (level 0) up to the ink (level 1). The background stays black. */
#define FEZ_INKS 3                                         /* white, amber, green */
extern const char *const FEZ_INK_NAMES[FEZ_INKS];        /* "white", "amber", "green": setup.txt and the manual use them */
extern const double FEZ_INK[FEZ_INKS][3];                 /* red, green, blue, 0..255 */
extern const double FEZ_GLASS[3];
extern const double FEZ_MONO_LEVEL[COL_COUNT];

#endif
