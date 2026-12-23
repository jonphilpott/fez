#!/bin/sh
# Remakes the manual's screenshots, docs/shots/*.png, from the real screen-drawing code (no window is opened).
# Run it after a change to how a screen looks, then `make manual` (which embeds the pictures in the page).
# The pictures are drawn as PPM files and converted to PNG by whichever converter it finds first: `sips` (it comes with
# macOS), ImageMagick (`magick`, or `convert` in its older versions), netpbm's `pnmtopng`, or Python with Pillow (PIL).
set -e
cd "$(dirname "$0")/.."
make deskshot padshot tabshot
t=$(mktemp -d)
# conv PPM NAME: converts one picture to docs/shots/NAME.png with the converter found below
if command -v sips >/dev/null 2>&1; then
  conv() { sips -s format png "$1" --out "docs/shots/$2.png" >/dev/null; }
elif command -v magick >/dev/null 2>&1; then
  conv() { magick "$1" "docs/shots/$2.png"; }
elif command -v convert >/dev/null 2>&1; then
  conv() { convert "$1" "docs/shots/$2.png"; }
elif command -v pnmtopng >/dev/null 2>&1; then
  conv() { pnmtopng "$1" > "docs/shots/$2.png"; }
elif python3 -c "import PIL" >/dev/null 2>&1; then
  conv() { python3 -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])" "$1" "docs/shots/$2.png"; }
else
  echo "shots.sh: no picture converter found (sips, ImageMagick, pnmtopng or Python's Pillow)" >&2; exit 1
fi

# the handheld screens, each from the example patch that shows it best
build/padshot 1  "$t/gb"  >/dev/null     # Tide Pools
FEZ_SHOT_TAPS=3 build/padshot 1 "$t/gw" >/dev/null   # the same, with the cursor on a word, so its help shows
build/padshot 3  "$t/r30" >/dev/null     # Rule 30 Rain (the cellular automaton)
build/padshot 5  "$t/lz"  >/dev/null     # Lorenz Walk
build/padshot 7  "$t/sm"  >/dev/null     # Step Melody (the sequencer)
build/padshot 11 "$t/dl"  >/dev/null     # Deep Loop (the buffer)
conv "$t/gw_00_editor.ppm"        pad-editor-word
conv "$t/gb_10_palette.ppm"       pad-palette
conv "$t/gb_11b_palette_regs.ppm" pad-palette-regs
conv "$t/gb_11d_palette_reference.ppm" pad-palette-reference
conv "$t/gb_12_menu.ppm"          pad-menu
conv "$t/gb_12b_actions.ppm"      pad-actions
conv "$t/gb_12d_trigger.ppm"      pad-trigger
conv "$t/gb_12c_menu_main.ppm"    pad-menu-main
conv "$t/gb_14_name.ppm"          pad-name
conv "$t/gb_16_confirm.ppm"       pad-confirm
conv "$t/gb_15_help.ppm"          pad-help
conv "$t/gb_01_patches.ppm"       pad-patches
conv "$t/gb_02_ctrl.ppm"          pad-ctrl
conv "$t/gb_08_matrix.ppm"        pad-matrix
conv "$t/gb_06_pulsers.ppm"       pad-pulsers
conv "$t/gb_08b_matrix_pick.ppm"  pad-matrix-pick
conv "$t/gb_11_sticks.ppm"        pad-sticks
conv "$t/r30_03b_cellular.ppm"   pad-cellular
conv "$t/lz_03_devices.ppm"      pad-lorenz
conv "$t/sm_07_seq.ppm"           pad-seq
conv "$t/dl_04_fx.ppm"            pad-fx
conv "$t/dl_05_buffer.ppm"        pad-buffer
conv "$t/dl_05b_voices.ppm"        pad-buffer-voices

# Harbour, the patch the lessons build (docs/harbour.fez), on the handheld
FEZ_SHOT_BLOCK=0 build/padshot docs/harbour.fez "$t/h0" >/dev/null
FEZ_SHOT_BLOCK=1 build/padshot docs/harbour.fez "$t/h1" >/dev/null
conv "$t/h0_02_ctrl.ppm"    harbour-ctrl
conv "$t/h0_04_fx.ppm"      harbour-fx
conv "$t/h0_06_pulsers.ppm" harbour-pulsers
conv "$t/h0_08_matrix.ppm"  harbour-matrix
conv "$t/h1_00_editor.ppm"  harbour-tune

# the desktop, 972 pixels wide: from 960 the program doubles its text, so the pictures are easy to read
FEZ_SHOT_CLEAN=1 build/deskshot 1 972 570 "$t/dk"  >/dev/null
FEZ_SHOT_CLEAN=1 build/deskshot 3 972 570 "$t/dkc" >/dev/null
conv "$t/dk_layout1.ppm"  desk-layout1
conv "$t/dk_layout2.ppm"  desk-layout2
conv "$t/dkc_layout3.ppm" desk-layout3
FEZ_SHOT_CLEAN=1 build/deskshot 12 1944 570 "$t/dkw" >/dev/null      # layout 4 is for wide screens, so its picture is twice as wide
conv "$t/dkw_layout4.ppm" desk-layout4

# single desktop tabs, one tile filling a 972x570 window (layout 5): the ones the manual describes
FEZ_SHOT_CLEAN=1 build/deskshot 1 972 570 "$t/p6"  6  >/dev/null     # PULSERS
FEZ_SHOT_CLEAN=1 build/deskshot 1 972 570 "$t/p9"  9  >/dev/null     # KEYS
FEZ_SHOT_CLEAN=1 build/deskshot 1 972 640 "$t/p10" 10 >/dev/null     # PLAY
FEZ_SHOT_SETUP=0 build/deskshot 1 972 570 "$t/st"  0  >/dev/null     # the F2 setup page, GENERAL
FEZ_SHOT_PITCH=1 FEZ_SHOT_CLEAN=1 build/deskshot 1 972 570 "$t/mx" 8 >/dev/null   # MATRIX, with a pitch route
conv "$t/p6_layout5.ppm"  desk-pulsers
conv "$t/p9_layout5.ppm"  desk-keys
conv "$t/p10_layout5.ppm" desk-play
conv "$t/st_layout5.ppm"  desk-setup
conv "$t/mx_layout5.ppm"  desk-matrix

# the tablet's decks (fez --tablet), at the default 640x960 picture
build/tabshot 1 "$t/tb" >/dev/null
conv "$t/tb_play.ppm"   tablet-play
conv "$t/tb_editor.ppm" tablet-editor
conv "$t/tb_ctrl.ppm"   tablet-ctrl
rm -rf "$t"
ls -l docs/shots
