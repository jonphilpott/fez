/* The colours every FEZ screen uses: see palette.h. The sixteen colours of the IBM EGA/VGA text palette (the
   values from the standard table: 0x55 and 0xaa steps, brown with its green at 0x55), on a pure black ground.
   Every entry is one of those sixteen, so the screens look like a DOS machine. The dim and bright halves of
   the table are used on purpose: bright (0x55 added) for inks that must read on black, dim for backgrounds. */
#include "palette.h"

const unsigned char FEZ_PALETTE[COL_COUNT][3] = {
  { 0x00, 0x00, 0x00 },   /* COL_BG    background (black) */
  { 0xff, 0xff, 0xff },   /* COL_FG    normal text (white) */
  { 0xaa, 0xaa, 0xaa },   /* COL_DIM   quiet text (light grey) */
  { 0xff, 0xff, 0x55 },   /* COL_AMB   highlight (yellow) */
  { 0x55, 0xff, 0xff },   /* COL_CYN   register names (light cyan) */
  { 0xff, 0x55, 0x55 },   /* COL_RED   errors (light red) */
  { 0x55, 0xff, 0x55 },   /* COL_GRN   notes, the scope beam (light green) */
  { 0x00, 0x00, 0x00 },   /* COL_PNL   panels (black: EGA has no darker shade to tell it from the ground) */
  { 0x55, 0x55, 0xff },   /* COL_SEL   selected row, empty bars (light blue) */
  { 0xaa, 0x55, 0x00 },   /* COL_AMBD  dark gold behind a selection (brown) */
  { 0x55, 0x55, 0x55 },   /* COL_LINE  thin lines (dark grey) */
  { 0xff, 0x55, 0xff },   /* COL_MAG   movement: modulation, playheads, activity, held keys, group headings (light magenta) */
  { 0x00, 0xaa, 0xaa }    /* COL_HELP  the help text under a setting, register or word (cyan, the dim half: it names what the register names do) */
};
