/* Handheld controls: buttons in, the right things happen in the desktop UI behind them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "pad.h"
#include "test.h"
#include "userpatch.h"

static FezSynth s;
static Desk d;
static Pad pad;
static uint32_t px[256 * 192];

static void tap(Button b) {
  pad_button(&pad, b, 1);
  pad_button(&pad, b, 0);
  d.now_ms += 1000;
}
static int tab(void) { return d.layouts[d.layout].tab[d.focus]; }
static int saves; /* setup_apply calls: the pad asks main.c to save setup.txt */
static void count_save(Desk *dd, int what) {
  (void)dd;
  if (what == SETUP_SAVE) saves++;
}

static char test_clip[4000];
static void test_clip_set(const char *t) { snprintf(test_clip, sizeof test_clip, "%s", t); }
static int test_clip_get(char *buf, int max) {
  return snprintf(buf, (size_t)max, "%s", test_clip); /* the full length, as main.c's does */
}
/* open the editor's Screen actions and choose the row-th action */
static void editor_action(int row) {
  if (pad.menu == -1) tap(BTN_MENU); /* the menu opens on the actions tab */
  for (int i = 0; i < row; i++) tap(BTN_DOWN);
  tap(BTN_A);
}

void test_pad(void) {
  fez_init(&s, 1);
  desk_init(&d, &s);
  snprintf(d.pat.dir, sizeof d.pat.dir, "%s/", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
  desk_set_canvas(&d, px, 256, 192);
  desk_set_handheld(&d);
  pad_init(&pad, &d);
  d.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;

  /* the editor's Ctrl+/ with a selection comments the line and keeps the text (it once deleted the selection and left the
     cursor past the end, so the next key moved memory with a negative length) */
  {
    Editor *e = &d.ed;
    snprintf(e->text[e->blk], BLOCK_SRC_MAX, "100 PITCH !");
    e->cursor = 11;
    e->anchor = 6; /* "ITCH !" selected */
    tab_editor_key(&d, '/', MOD_CTRL);
    CHECK(!strcmp(e->text[e->blk], "\\ 100 PITCH !") && e->cursor == 13 && e->anchor == -1,
          "Ctrl+/ with a selection comments the line and keeps the text");
    tab_editor_key(&d, '/', MOD_CTRL);
    CHECK(!strcmp(e->text[e->blk], "100 PITCH !") && e->cursor == 11,
          "Ctrl+/ again takes the comment off and the cursor stays put");
    e->text[e->blk][0] = '\0';
    e->cursor = 0;
  }

  /* the desktop completion popup: Down moves the highlight, Enter inserts that word (and no newline); Esc hides the popup,
     so Enter then makes a newline. "DU" offers DUP first; Down picks the next word that starts with DU. */
  {
    Editor *e = &d.ed;
    d.handheld = 0;
    snprintf(e->text[e->blk], BLOCK_SRC_MAX, "PRATE");
    e->cursor = 5;
    e->anchor = -1;
    tab_editor_key(&d, KEY_DOWN, 0);
    tab_editor_key(&d, KEY_ENTER, 0);
    CHECK(!strcmp(e->text[e->blk], "PRATE1 "), "popup: Down then Enter inserts the second word, and no newline");
    snprintf(e->text[e->blk], BLOCK_SRC_MAX, "DU");
    e->cursor = 2;
    tab_editor_key(&d, KEY_ENTER, 0);
    CHECK(!strcmp(e->text[e->blk], "DU\n"), "popup: Enter is a newline until a word has been picked");
    e->text[e->blk][0] = '\0';
    e->cursor = 0;
    d.handheld = 1;
  }

  /* Clear block (the editor Menu's eighth row) empties and applies this block only, and Undo brings the text back. It once
     reloaded the editor, which emptied the undo history and threw away unapplied edits in the other blocks. */
  {
    Editor *e = &d.ed;
    vm_set_block(&s.vm, 0, "1 PITCH !");
    vm_set_block(&s.vm, 1, "2 PITCH !");
    desk_reload_editor(&d);
    snprintf(e->text[1], BLOCK_SRC_MAX, "3 PITCH !"); /* an unapplied edit in another block */
    e->blk = 0;
    editor_action(7);
    CHECK(!e->text[0][0] && !s.vm.blocks[0].src[0], "Clear block empties the block and applies it");
    CHECK(!strcmp(e->text[1], "3 PITCH !"), "Clear block keeps unapplied edits in the other blocks");
    tab_editor_key(&d, 'z', MOD_CTRL);
    CHECK(!strcmp(e->text[0], "1 PITCH !"), "Undo brings a cleared block back");
    vm_set_block(&s.vm, 0, "");
    vm_set_block(&s.vm, 1, "");
    desk_reload_editor(&d);
  }

  /* L1 and R1 walk through every screen the handheld has (all but KEYS and PLAY, the desktop's) and wrap round */
  int seen[TAB_COUNT] = {0};
  for (int i = 0; i < TAB_COUNT - 2; i++) {
    seen[tab()] = 1;
    tap(BTN_R1);
  }
  int all = 1;
  for (int i = 0; i < TAB_COUNT; i++) all &= seen[i] == (i != TAB_KEYS && i != TAB_PLAY);
  CHECK(all && tab() == TAB_EDITOR, "R1 visits every screen but KEYS and PLAY and comes back");
  tap(BTN_L1);
  CHECK(tab() == TAB_SCOPE, "L1 from the first screen wraps to the last");

  /* Select mutes, and again unmutes */
  tap(BTN_SELECT);
  CHECK(d.muted, "Select mutes");
  tap(BTN_SELECT);
  CHECK(!d.muted, "Select unmutes");

  /* the volume buttons move the master level */
  int v0 = s.master_level;
  tap(BTN_VOLD);
  CHECK(s.master_level < v0, "Vol- lowers the level");
  tap(BTN_VOLU);
  CHECK(s.master_level == v0, "Vol+ raises it again");

  /* STICKS: A B X Y press the four pads, which trigger blocks 0 to 3 at first (and fire no pulser) */
  d.layouts[LAYOUT_HAND].tab[0] = TAB_STICKS;
  s.vm.pending = 0;
  s.trig = 0;
  tap(BTN_A);
  CHECK(s.trig == 1, "A presses pad 0: block 0");
  s.trig = 0;
  tap(BTN_B);
  CHECK(s.trig == 2, "B presses pad 1: block 1");
  s.trig = 0;
  tap(BTN_X);
  CHECK(s.trig == 4, "X presses pad 2: block 2");
  s.trig = 0;
  tap(BTN_Y);
  CHECK(s.trig == 8 && s.vm.pending == 0, "Y presses pad 3: block 3");
  s.trig = 0;

  /* the menu opens and closes, and swallows buttons while open */
  tap(BTN_MENU);
  CHECK(pad.menu != -1, "Menu opens the menu");
  s.vm.pending = 0;
  tap(BTN_DOWN);
  tap(BTN_B);
  CHECK(s.vm.pending == 0 && pad.menu == -1, "B closes the menu and does not fire a pulser");

  /* the editor palette: A opens it, A inserts a word into the block's text, B closes it */
  d.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;
  desk_reload_editor(&d);
  vm_set_block(&s.vm, d.ed.blk, "");
  desk_reload_editor(&d);
  tap(BTN_A);
  CHECK(pad.pick.open, "A in the editor opens the palette");
  tap(BTN_A);
  CHECK(!strcmp(d.ed.text[d.ed.blk], "DUP") && d.ed.cursor == 3,
        "A in the palette types the highlighted word, the cursor right after it");
  tap(BTN_Y);
  CHECK(d.ed.text[d.ed.blk][0] == '\0', "Y in the palette deletes the last word");
  {
    tap(BTN_A);
    tap(BTN_RIGHT);
    pad_tick(&pad); /* DUP at the cursor, DROP highlighted */
    const char *w = wordpick_list_word(&pad.pick, pad.pick.list, pad.pick.sel);
    CHECK(d.help_override && strncmp(d.help_override, w, strlen(w)) == 0 && strcmp(w, "DUP") != 0,
          "while the palette is open the status line's help is the highlighted word's, not the word at the cursor");
    tap(BTN_Y);
  }
  tap(BTN_B);
  CHECK(!pad.pick.open, "B closes the palette");
  pad_tick(&pad);
  CHECK(d.help_override == NULL, "closed, the status line shows the page's own help again");

  /* inserting keeps words apart wherever the cursor is: a number put in front of CASTEP must not give 12CASTEP */
  vm_set_block(&s.vm, d.ed.blk, "CASTEP");
  desk_reload_editor(&d);
  tap(BTN_A);
  pad.pick.list = 7;
  pad.pick.num_val = 12;
  tap(BTN_A); /* the NUMS dial, set to 12 */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "12 CASTEP"), "a number put in before a word gets a space after it");
  tap(BTN_B);
  vm_set_block(&s.vm, d.ed.blk, "A B");
  desk_reload_editor(&d);
  desk_key(&d, KEY_RIGHT, 0);
  desk_key(&d, KEY_RIGHT, 0); /* the chip A, then the gap after it */
  tap(BTN_A);
  pad.pick.list = 0;
  pad.pick.sel = 0;
  tap(BTN_A); /* DUP */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "A DUP B"), "a word inserted mid-line gets one space either side, not two");
  tap(BTN_B);
  vm_set_block(&s.vm, d.ed.blk, "");
  desk_reload_editor(&d);
  tap(BTN_A);
  tap(BTN_A);
  tap(BTN_A); /* DUP DUP at the end of an empty block */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "DUP DUP"), "words appended at the end are separated by one space");
  tap(BTN_B);

  /* the NUMS dial on a selected number at the end of a line that has more lines below: everything stays on that line */
  vm_set_block(&s.vm, d.ed.blk, "1\nB");
  desk_reload_editor(&d);
  desk_key(&d, KEY_RIGHT, 0); /* the chip 1 */
  tap(BTN_A);
  CHECK(pad.pick.open && pad.pick.list == 7 && pad.pick.num_val == 1,
        "A on a number chip opens the palette on the dial, holding that number");
  tap(BTN_UP);
  tap(BTN_A);
  CHECK(!strcmp(d.ed.text[d.ed.blk], "2\nB") && d.ed.cursor == 1 && !d.ed.chip_on && !pad.pick.open,
        "A on the dial puts the turned number in place of the chip, leaves the cursor in the gap after it and closes the "
        "palette");
  tap(BTN_A);
  tap(BTN_A); /* in that gap: open the palette and put the dial's number in */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "2 2\nB") && d.ed.cursor == 3,
        "a second A adds a new number after it, on the same line");
  pad.pick.list = 0;
  pad.pick.sel = 0;
  tap(BTN_A); /* DUP */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "2 2 DUP\nB"), "a word at the end of a line stays on that line");
  tap(BTN_B);

  /* the chips: Left/Right step chip, gap, chip, gap, and stop only after words and at line starts; B deletes the whole chip */
  vm_set_block(&s.vm, d.ed.blk, "456 CUTOFF !\nB");
  desk_reload_editor(&d);
  tap(BTN_RIGHT);
  CHECK(d.ed.cursor == 3 && d.ed.chip_on, "Right selects the first chip, a whole word");
  tap(BTN_RIGHT);
  CHECK(d.ed.cursor == 3 && !d.ed.chip_on, "the next step is the gap after it, at the same stop");
  tap(BTN_RIGHT);
  CHECK(d.ed.cursor == 10 && d.ed.chip_on, "then the next chip");
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  CHECK(d.ed.cursor == 13 && !d.ed.chip_on, "a line start is a gap too");
  desk_reload_editor(&d);
  tap(BTN_RIGHT);
  tap(BTN_B);
  CHECK(!strcmp(d.ed.text[d.ed.blk], "CUTOFF !\nB") && d.ed.cursor == 0, "B deletes the whole number before the cursor");
  d.ed.cursor = 2;
  tap(BTN_B); /* inside a word (only the desktop puts it there) */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "!\nB"), "the cursor inside a word deletes all of it, not the left part");
  d.ed.cursor = 2;
  tap(BTN_B); /* at the start of the second line */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "! B") && d.ed.cursor == 1,
        "B at the start of a line joins it to the line above, with a space");
  /* a tap of Y starts a new line at the cursor; Y held with the D-pad still selects */
  pad_button(&pad, BTN_Y, 1);
  pad_button(&pad, BTN_Y, 0);
  CHECK(!strcmp(d.ed.text[d.ed.blk], "!\nB") && d.ed.cursor == 2, "a tap of Y breaks the line after the lit word");
  pad_button(&pad, BTN_Y, 1);
  pad_button(&pad, BTN_LEFT, 1);
  pad_button(&pad, BTN_LEFT, 0);
  pad_button(&pad, BTN_Y, 0);
  CHECK(!strcmp(d.ed.text[d.ed.blk], "!\nB") && d.ed.anchor == 2 && d.ed.cursor == 1,
        "Y held with the D-pad selects and adds no line");
  d.ed.anchor = -1;
  /* the dial: Left/Right pick a digit, Up/Down turn it */
  vm_set_block(&s.vm, d.ed.blk, "456 S12 DUP");
  desk_reload_editor(&d);
  tap(BTN_RIGHT);
  tap(BTN_A);
  CHECK(pad.pick.open && pad.pick.list == 7 && pad.pick.num_val == 456, "A on a number chip opens the dial with it");
  tap(BTN_UP);
  tap(BTN_LEFT);
  tap(BTN_UP);
  tap(BTN_UP);
  tap(BTN_LEFT);
  tap(BTN_DOWN);
  CHECK(pad.pick.num_val == 377, "Up/Down turn the chosen digit: 456 +1 +20 -100");
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  tap(BTN_UP);
  tap(BTN_UP);
  tap(BTN_UP);
  CHECK(pad.pick.num_val == 370, "a digit turns from 9 to 0 on its own, leaving the digit to its left alone");
  tap(BTN_DOWN);
  CHECK(pad.pick.num_val == 379, "and from 0 down to 9");
  tap(BTN_B);
  CHECK(!pad.pick.open && !strcmp(d.ed.text[d.ed.blk], "456 S12 DUP"),
        "B closes the palette and leaves the number as it was");
  tap(BTN_A);
  for (int i = 0; i < 4; i++) tap(BTN_LEFT);
  for (int i = 0; i < 4; i++) tap(BTN_UP);
  CHECK(pad.pick.num_val == 456, "the ten-thousands digit turns 0 to 3 and round");
  tap(BTN_UP);
  tap(BTN_UP);
  tap(BTN_UP);
  tap(BTN_RIGHT);
  tap(BTN_UP);
  tap(BTN_UP);
  tap(BTN_UP);
  CHECK(pad.pick.num_val == 32767, "a number past 32767 stops there");
  tap(BTN_A);
  CHECK(!pad.pick.open && !strcmp(d.ed.text[d.ed.blk], "32767 S12 DUP") && d.ed.cursor == 5,
        "A puts the new number in its place");
  /* the common numbers left of the dial: Left past the biggest digit, Up/Down pick, A puts one in */
  tap(BTN_A); /* the cursor is in the gap after the number: the palette opens to add one */
  tap(BTN_LEFT);
  tap(BTN_LEFT);
  tap(BTN_DOWN);
  tap(BTN_DOWN);
  tap(BTN_DOWN);
  tap(BTN_DOWN);
  CHECK(pad.pick.num_digit == 5 && pad.pick.num_row == 3,
        "Left past the dial goes into the common numbers; Down stops at the last row");
  tap(BTN_A);
  CHECK(!strcmp(d.ed.text[d.ed.blk], "32767 32767 S12 DUP") && pad.pick.num_val == 32767,
        "A puts the common number in at the gap, and onto the dial");
  tap(BTN_LEFT);
  tap(BTN_UP);
  tap(BTN_UP);
  tap(BTN_UP);
  tap(BTN_A);
  CHECK(!strcmp(d.ed.text[d.ed.blk], "32767 32767 0 S12 DUP"), "the first column starts with 0");
  tap(BTN_LEFT);
  tap(BTN_DOWN);
  tap(BTN_A);
  CHECK(!strcmp(d.ed.text[d.ed.blk], "32767 32767 0 .25 S12 DUP") && pad.pick.num_val == 8192,
        "the fractions go in as written, their value onto the dial");
  tap(BTN_LEFT);
  CHECK(pad.pick.num_digit == 7, "the fractions are the last column on the left");
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  CHECK(pad.pick.num_digit == 4, "Right goes back to the dial's biggest digit");
  tap(BTN_B);
  tap(BTN_RIGHT);
  tap(BTN_A);
  CHECK(pad.pick.open, "on a chip that is not a plain number, like S12, A opens the palette to replace it");
  tap(BTN_A);
  CHECK(!pad.pick.open, "and a word put in takes its place and closes it");
  tap(BTN_B);

  /* a word put in while a chip is selected takes its place, as one undo step; in a gap it is added */
  vm_set_block(&s.vm, d.ed.blk, "1 PITCH !");
  desk_reload_editor(&d);
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  tap(BTN_RIGHT); /* chip 1, its gap, chip PITCH */
  tap(BTN_A);
  pad.pick.list = 0;
  pad.pick.sel = 0;
  tap(BTN_A); /* DUP */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "1 DUP !") && !pad.pick.open && !d.ed.chip_on && d.ed.cursor == 5,
        "a word put in over a selected chip replaces it, leaves the cursor in the gap after it and closes the palette");
  desk_key(&d, 'z', MOD_CTRL);
  CHECK(!strcmp(d.ed.text[d.ed.blk], "1 PITCH !") && !d.ed.chip_on,
        "Undo brings the chip back in one step, with the cursor in a gap");
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  tap(BTN_B); /* undo left the cursor in the gap after PITCH: on to chip !, then its gap, where B deletes the chip on its left */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "1 PITCH") && !d.ed.chip_on,
        "B in a gap deletes the chip on its left and stays in a gap");

  /* Paste while a chip is selected puts the text after it and leaves the cursor in a gap, as any insert does */
  vm_set_block(&s.vm, d.ed.blk, "1 2");
  desk_reload_editor(&d);
  d.clip_set = test_clip_set;
  d.clip_get = test_clip_get;
  snprintf(test_clip, sizeof test_clip, "DUP");
  tap(BTN_RIGHT);
  desk_key(&d, 'v', MOD_CTRL); /* chip 1 selected, then Paste */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "1 DUP 2") && d.ed.cursor == 5 && !d.ed.chip_on,
        "Paste on a chip goes in after it and leaves the cursor in a gap");

  /* A on a chip opens the palette on the list its word comes from, with the word highlighted */
  vm_set_block(&s.vm, d.ed.blk, "1 PITCH !");
  desk_reload_editor(&d);
  for (int i = 0; i < 3; i++) tap(BTN_RIGHT); /* chip 1, its gap, chip PITCH */
  pad.pick.list = 0;
  tap(BTN_A);
  CHECK(pad.pick.open && pad.pick.list == PT_REGS &&
            !strcmp(wordpick_list_word(&pad.pick, pad.pick.list, pad.pick.sel), "PITCH"),
        "A on a register chip opens the REGS list with it highlighted");
  tap(BTN_B);

  /* a word that ends a statement, put in at the end of a line, starts the next line */
  vm_set_block(&s.vm, d.ed.blk, "A\nB");
  desk_reload_editor(&d);
  d.ed.cursor = 1;
  tap(BTN_A);
  pad.pick.list = 4;
  pad.pick.sel = 1;
  tap(BTN_A); /* MEMORY, ! */
  CHECK(!strcmp(d.ed.text[d.ed.blk], "A !\n\nB") && d.ed.cursor == 4,
        "! at the end of a line opens a fresh line for the next statement");
  tap(BTN_B);

  /* the palette's register tab is grouped like CTRL: headings take rows of their own, and Up/Down skip them */
  tap(BTN_A);
  pad.pick.list = 8;
  pad.pick.sel = 0;
  CHECK(pad.pick.nheads > 5 && pad.pick.ncells > 100 && pad.pick.cells[0].row == 1,
        "the REGS palette has headings, and the first register sits below the first heading");
  int slews = 0;
  for (int g = 0; g < wordpick_reg_groups(&pad.pick); g++) {
    int first, count;
    wordpick_reg_group(&pad.pick, g, &first, &count);
    if (!strcmp(pad.pick.cells[first].name, "CV0"))
      slews =
          count == 12 && !strcmp(pad.pick.cells[first + 4].name, "SLT0") && !strcmp(pad.pick.cells[first + 11].name, "SLO3");
  }
  CHECK(slews, "the REGS palette has the slews in the CVs' group");
  int r0 = pad.pick.cells[pad.pick.sel].row;
  tap(BTN_DOWN);
  CHECK(pad.pick.cells[pad.pick.sel].row > r0, "Down moves to a later row of registers");
  for (int i = 0; i < 60; i++) tap(BTN_DOWN);
  for (int i = 0; i < 60; i++) tap(BTN_UP);
  CHECK(pad.pick.cells[pad.pick.sel].row <= r0 + 1, "Up retraces the same rows (headings are skipped both ways)");
  tap(BTN_B);

  /* the editor's "Triggered by..." opens the trigger pop-up for the block; the D-pad and A change which sources trigger it */
  d.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;
  for (int i = 0; i < TRIG_SOURCE_COUNT; i++) s.mem[TRIG_SOURCE_TABLE[i].addr] = 0;
  tap(BTN_MENU);
  CHECK(pad.menu == 2, "the menu opens on this screen's actions when it has some");
  tap(BTN_RIGHT);
  CHECK(pad.menu == 0, "Right switches to the MENU tab");
  tap(BTN_L1);
  CHECK(pad.menu == 2, "L1 switches back to the actions");
  tap(BTN_R1);
  tap(BTN_LEFT);
  CHECK(pad.menu == 2, "R1 and Left switch tabs too");
  tap(BTN_RIGHT);
  tap(BTN_A);
  CHECK(pad.menu == 1, "Go to screen opens its list");
  tap(BTN_B);
  CHECK(pad.menu == 0, "B in the list goes back to the MENU tab");
  d.setup_apply = count_save;
  d.setup.pad_swap = 1;
  d.has_switch = 1;                          /* as on KNULLI: the Menu then has the switch row */
  for (int i = 0; i < 3; i++) tap(BTN_DOWN); /* past Go to, Record, Pulsers: the swap checkbox */
  tap(BTN_A);
  CHECK(d.setup.pad_swap == 0 && saves == 1 && pad.menu == 0,
        "the swap checkbox turns the swap off, asks for a save and keeps the menu open");
  tap(BTN_A);
  CHECK(d.setup.pad_swap == 1 && saves == 2, "and A again turns it back on");
  tap(BTN_DOWN);
  d.setup.audio_buf = AUDIO_BUF_MAX / 2;
  tap(BTN_A);
  CHECK(d.setup.audio_buf == AUDIO_BUF_MAX && pad.menu == 0,
        "the Audio buffer row doubles the size and keeps the menu open");
  tap(BTN_A);
  CHECK(d.setup.audio_buf == AUDIO_BUF_MIN, "and goes round from the largest to the smallest");
  saves = 2; /* the two presses above, so the counts below read as before */
  tap(BTN_DOWN);
  tap(BTN_A);
  CHECK(d.setup.mono == 1 && saves == 3 && pad.menu == 0, "the Screen row steps to amber, saves and keeps the menu open");
  tap(BTN_A);
  tap(BTN_A);
  CHECK(d.setup.mono == 0, "three presses go round to white");
  tap(BTN_DOWN);
  tap(BTN_A);
  CHECK(d.setup.glow == 1 && pad.menu == 0, "the Glow checkbox turns the phosphor on and keeps the menu open");
  tap(BTN_A);
  CHECK(d.setup.glow == 0, "and A again turns it off");
  tap(BTN_DOWN);
  tap(BTN_A);
  CHECK(d.setup.backdrop == 1 && pad.menu == 0, "the Scope backdrop checkbox turns it on and keeps the menu open");
  tap(BTN_A);
  CHECK(d.setup.backdrop == 0, "and A again turns it off");
  tap(BTN_DOWN);
  tap(BTN_A);
  CHECK(d.setup.switch_p3 == 1 && pad.menu == 0, "the switch checkbox turns pad 3 presses on and keeps the menu open");
  tap(BTN_A);
  CHECK(d.setup.switch_p3 == 0, "and off again");
  d.setup_apply = NULL;
  pad.msel = 0;
  tap(BTN_LEFT);
  for (int i = 0; i < 9; i++)
    tap(BTN_DOWN); /* past Run, Undo, Redo, Copy, Cut, Paste, New line, Clear, Reference: now on "Triggered by..." */
  tap(BTN_A);
  CHECK(pad.menu == -1 && d.tp.mode == TP_BLOCK && d.tp.target == d.ed.blk,
        "A on Triggered by... closes the menu and opens the pop-up");
  int b = d.ed.blk;
  tap(BTN_A);
  CHECK((s.mem[REG_PBLK0] >> b) & 1, "A ticks the first source, P0: pulser 0 now triggers the block");
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  tap(BTN_X);
  CHECK(fez_block_sources(&s, b) == 5, "Right twice and X tick P2 as well");
  tap(BTN_DOWN);
  tap(BTN_A);
  CHECK((s.mem[REG_KBBLK] >> b) & 1, "Down goes to the devices' row, in the same column: KB");
  tap(BTN_DOWN);
  tap(BTN_A);
  CHECK((s.mem[REG_PADBLK2] >> b) & 1, "and Down again to the pads' row: PAD2");
  tap(BTN_UP);
  tap(BTN_UP);
  tap(BTN_LEFT);
  tap(BTN_LEFT);
  tap(BTN_A);
  CHECK(fez_block_sources(&s, b) == (4 | 64 | 512), "back to P0, and A again unticks it");
  CHECK(!strcmp(pad_caption(&pad, BTN_A), "TOGGLE") && !strcmp(pad_caption(&pad, BTN_B), "DONE"),
        "the tablet's buttons say what they do in the pop-up");
  tap(BTN_B);
  CHECK(d.tp.mode == TP_CLOSED && pad.menu == -1, "B closes the pop-up");
  for (int i = 0; i < TRIG_SOURCE_COUNT; i++) s.mem[TRIG_SOURCE_TABLE[i].addr] = 0;

  /* STICKS: A B X Y press the pads; the menu's "Pad A blocks..." chooses pad 0's set */
  pad_goto(&pad, TAB_STICKS);
  s.mem[REG_PADBLK0] = 1;
  s.mem[REG_PADBLK3] = 8;
  s.trig = 0;
  tap(BTN_Y);
  CHECK(s.trig == 8 && s.vm.pending == 0, "STICKS: Y presses pad 3, which triggers block 3");
  tap(BTN_MENU);
  tap(BTN_DOWN);
  tap(BTN_A);
  CHECK(d.tp.mode == TP_SOURCE && d.tp.target == REG_KBBLK, "STICKS: the menu's Stick blocks... opens the stick's pop-up");
  tap(BTN_B);
  tap(BTN_MENU);
  for (int i = 0; i < 2; i++) tap(BTN_DOWN);
  tap(BTN_A);
  CHECK(d.tp.mode == TP_SOURCE && d.tp.target == REG_PADBLK0, "STICKS: the menu's Pad A blocks... opens pad 0's pop-up");
  tap(BTN_RIGHT);
  tap(BTN_A);
  CHECK(s.mem[REG_PADBLK0] == 3, "and Right, A adds block 1 to pad 0's set");
  tap(BTN_DOWN);
  tap(BTN_DOWN);
  tap(BTN_DOWN);
  tap(BTN_RIGHT);
  tap(BTN_RIGHT);
  tap(BTN_A);
  CHECK(s.mem[REG_PADBLK0] == (int16_t)0x8003, "block 15 (the sign bit) can be added too");
  tap(BTN_B);
  s.mem[REG_PADBLK0] = 1;
  s.trig = 0;
  pad_goto(&pad, TAB_EDITOR);

  /* CTRL: a set of blocks is not stepped (one step down from 0 would be -1, every block); A opens its pop-up instead, and
     holding A does not keep toggling in it */
  pad_goto(&pad, TAB_CTRL);
  {
    int row = -1;
    for (int r = 0; r < d.ncrow && row < 0; r++)
      if (d.crow[r] >= 0 && d.regs[d.crow[r]].addr == REG_PBLK0) row = r;
    d.vl.sel = row;
    s.mem[REG_PBLK0] = 0;
    tap(BTN_B);
    CHECK(s.mem[REG_PBLK0] == 0 && d.tp.mode == TP_CLOSED, "CTRL: STEP DOWN leaves a set alone");
    pad_button(&pad, BTN_A, 1);
    CHECK(s.mem[REG_PBLK0] == 0 && d.tp.mode == TP_SOURCE && d.tp.target == REG_PBLK0,
          "CTRL: A on a set opens its pop-up, unchanged");
    d.now_ms += 2000;
    pad_tick(&pad);
    d.now_ms += 2000;
    pad_tick(&pad);
    pad_button(&pad, BTN_A, 0);
    CHECK(s.mem[REG_PBLK0] == 0, "CTRL: holding A does not repeat into the pop-up");
    tap(BTN_A);
    CHECK(s.mem[REG_PBLK0] == 1, "CTRL: in the pop-up, A ticks block 0");
    tap(BTN_B);
    s.mem[REG_PBLK0] = 0;
  }

  /* CTRL: the Menu's "Set value" opens the number dial on the selected register; A sets it exactly and closes */
  {
    int row = -1;
    for (int r = 0; r < d.ncrow && row < 0; r++)
      if (d.crow[r] >= 0 && d.regs[d.crow[r]].addr == REG_CUTOFF) row = r;
    d.vl.sel = row;
    tap(BTN_MENU);
    tap(BTN_A); /* the screen's tab, first row: Set value */
    CHECK(pad.pick.open && pad.pick.reg == REG_CUTOFF && pad.pick.num_val == s.mem[REG_CUTOFF],
          "CTRL: Set value opens the dial holding the register's value");
    pad.pick.num_val = 12345;
    tap(BTN_A);
    CHECK(!pad.pick.open && s.mem[REG_CUTOFF] == 12345, "CTRL: A on the dial sets the register and closes");
    tap(BTN_MENU);
    tap(BTN_A);
    tap(BTN_B);
    CHECK(!pad.pick.open && pad.pick.reg == -1 && s.mem[REG_CUTOFF] == 12345, "CTRL: B closes the dial and changes nothing");
    d.vl.sel = 0;
    while (d.vl.sel < d.ncrow && d.crow[d.vl.sel] >= 0) d.vl.sel++; /* a heading row */
    tap(BTN_MENU);
    tap(BTN_A);
    CHECK(!pad.pick.open, "CTRL: Set value on a heading opens nothing");
    d.vl.sel = row;
  } /* (the screen never leaves its cursor on a heading) */
  /* CTRL: every register has exactly one row, and scrolling to any of them puts it on show */
  {
    RegEntry all[MAX_LIST];
    int n = regview_list(all, MAX_LIST), seen[MAX_LIST] = {0}, ok = n == d.nregs;
    for (int r = 0; r < d.ncrow; r++)
      if (d.crow[r] >= 0) seen[d.crow[r]]++;
    for (int i = 0; i < n; i++)
      if (seen[i] != 1 || all[i].addr != d.regs[i].addr) ok = 0;
    CHECK(ok, "CTRL: every register appears once in the list");
    int shown = 1;
    for (int r = 0; r < d.ncrow; r++) {
      if (d.crow[r] < 0) continue;
      d.vl.sel = r;
      desk_draw(&d);
      if (r < d.list.top || r >= d.list.top + d.list.rows) shown = 0;
    }
    CHECK(shown, "CTRL: scrolling to any register brings its row on show");
    d.vl.sel = 1;
    d.vl.top = 0;
  }
  pad_goto(&pad, TAB_EDITOR);
  /* Start fires the gate */
  s.env.phase = ENV_IDLE;
  tap(BTN_START);
  CHECK(s.env.phase == ENV_ATT, "Start fires the gate (the envelope starts its attack)");

  /* naming a patch with the letter picker, then saving */
  d.layouts[LAYOUT_HAND].tab[0] = TAB_PATCHES;
  tap(BTN_X);
  CHECK(d.pat.mode == PAT_NAMING, "X on the Patches screen starts a save");
  d.pat.nlen = 0;
  d.pat.name[0] = '\0';
  tap(BTN_A);
  tap(BTN_RIGHT);
  tap(BTN_A); /* "a" then "b" */
  CHECK(strcmp(d.pat.name, "ab") == 0, "the letter picker adds a, then b");
  tap(BTN_B);
  CHECK(strcmp(d.pat.name, "a") == 0, "B removes the last letter");
  tap(BTN_Y);
  CHECK(d.pat.mode == PAT_NORMAL, "Y cancels the name");

  /* every screen draws without trouble, with every overlay */
  for (int t = 0; t < TAB_COUNT; t++) {
    d.layouts[LAYOUT_HAND].tab[0] = t;
    tap(BTN_MENU);
    desk_draw(&d);
    pad_draw(&pad);
    tap(BTN_B);
    desk_draw(&d);
    pad_draw(&pad);
  }

  /* the Devices screen has four pages: R2 walks round them (KEYS and STICKS are screens of their own) */
  d.layouts[LAYOUT_HAND].tab[0] = TAB_DEVICES;
  d.dev.sub = DEV_LORENZ;
  int pages_seen = 0;
  for (int i = 0; i < 12; i++) {
    tap(BTN_R2);
    pages_seen |= 1 << d.dev.sub;
  }
  CHECK(pages_seen == (1 << DEV_PAGES) - 1, "R2 visits the four device pages and no others");
  d.dev.sub = DEV_LORENZ;
  tap(BTN_L2);
  CHECK(d.dev.sub == DEV_QUANTISER, "L2 from the first page wraps to the last");

  /* DEVICES, by finger: a page name turns to that page; a bit of the rule flips; the Turing pulser mask takes a tap; RESTART is there */
  d.dev.sub = DEV_LORENZ;
  desk_draw(&d);
  CHECK(d.dev.button.w > 0, "DEVICES: LORENZ draws a RESTART button");
  desk_tap(&d, d.dev.tabs.x0[DEV_TURING] + 2, d.dev.tabs.y + 2);
  CHECK(d.dev.sub == DEV_TURING, "DEVICES: a finger on a page name turns to it");
  d.dev.sub = DEV_CELLULAR;
  desk_draw(&d);
  {
    int rule = fez_reg_read(&s, REG_CARULE);
    desk_tap(&d, d.dev.rule_bits.x + 2, d.dev.rule_bits.y + 2);
    CHECK(fez_reg_read(&s, REG_CARULE) == (rule ^ 128), "DEVICES: a finger on the rule's leftmost bit flips bit 7");
    fez_reg_write(&s, REG_CARULE, rule);
  }
  d.dev.sub = DEV_LORENZ;
  /* BUFFER: MODE has three buttons, and a finger on the last makes it ONCE */
  d.layouts[LAYOUT_HAND].tab[0] = TAB_BUFFER;
  d.bf.page = BFP_TAPE;
  desk_draw(&d);
  desk_tap(&d, d.bf.ctl[0].x + d.bf.ctl[0].w - 3, d.bf.ctl[0].y + 2);
  CHECK(s.mem[REG_BWMODE] == 2, "BUFFER: a finger on ONCE sets the write head mode");
  s.mem[REG_BWMODE] = 1;
  d.bf.page = BFP_VOICES;
  desk_draw(&d);
  {
    int f0 = s.mem[REG_GFLG0 + 1];
    desk_tap(&d, d.bf.lane[1].x + 2, d.bf.lane[1].y + 2);
    CHECK(d.bf.voice == 1, "BUFFER: a finger on a voice's bar picks the voice");
    desk_draw(&d);
    const Hit *h = &d.bf.ctl[BFV_FLAGS];
    desk_tap(&d, h->x + 2, h->y + 2);
    CHECK(d.bf.row == BFV_FLAGS && s.mem[REG_GFLG0 + 1] != f0, "BUFFER: a finger on a flag switches it");
    s.mem[REG_GFLG0 + 1] = f0;
    /* the keys: Left/Right pick the voice on its row, and change a value on the others */
    d.bf.row = BFV_VOICE;
    tap(BTN_RIGHT);
    CHECK(d.bf.voice == 2, "BUFFER: Right on the VOICE row picks the next voice");
    tap(BTN_DOWN);
    int pos = s.mem[REG_GPOS0 + 2];
    tap(BTN_RIGHT);
    CHECK(s.mem[REG_GPOS0 + 2] > pos, "BUFFER: Right on POS moves the chosen voice");
    s.mem[REG_GPOS0 + 2] = (int16_t)pos;
  }
  d.bf.page = BFP_TAPE;
  d.bf.voice = 0;

  /* the FX screen: R2 turns DELAY, SPRING, LEVEL and round; X freezes or flips the type; a finger finds a bar */
  d.layouts[LAYOUT_HAND].tab[0] = TAB_FX;
  d.fx.sub = FX_DELAY;
  desk_draw(&d);
  tap(BTN_R2);
  CHECK(d.fx.sub == FX_SPRING, "FX: R2 turns to SPRING");
  tap(BTN_R2);
  tap(BTN_R2);
  CHECK(d.fx.sub == FX_DELAY, "FX: R2 wraps round from LEVEL to DELAY");
  fez_reg_write(&s, REG_DLYFRZ, 0);
  tap(BTN_X);
  CHECK(fez_reg_read(&s, REG_DLYFRZ) >= 16384, "FX: X freezes the tape");
  tap(BTN_X);
  CHECK(fez_reg_read(&s, REG_DLYFRZ) < 16384, "FX: X unfreezes it");
  tap(BTN_R2);
  fez_reg_write(&s, REG_SPRTYPE, 0);
  tap(BTN_X);
  CHECK(fez_reg_read(&s, REG_SPRTYPE) >= 16384, "FX: X on SPRING switches to Fezverb");
  tap(BTN_R2);
  s.master_level = 10000;
  desk_draw(&d);
  tap(BTN_RIGHT);
  CHECK(s.master_level > 10000, "FX: Right on LEVEL raises the master level");
  d.fx.sub = FX_DELAY;
  d.fx.sel[FX_DELAY] = 0;
  desk_draw(&d);
  desk_tap(&d, d.fx.row[0].x + 4, d.fx.row[0].y + 2);
  CHECK(d.drag.w > 0 && d.drag.addr == REG_DLYTIME, "FX: a finger on the TIME bar starts a drag of DLYTIME");
  d.drag.w = 0;

  /* the SEQ screen: Down walks the eight steps and on to LENGTH, SENDS and CLOCK; each does its own thing */
  d.layouts[LAYOUT_HAND].tab[0] = TAB_SEQ;
  d.seq.sel = 7;
  s.mem[REG_SQLEN] = 8;
  s.mem[REG_SQDRV] = 0;
  tap(BTN_DOWN);
  CHECK(d.seq.sel == SEQ_LENGTH, "SEQ: Down from step 8 reaches LENGTH");
  tap(BTN_LEFT);
  CHECK(s.mem[REG_SQLEN] == 7, "SEQ: Left on LENGTH shortens the loop");
  tap(BTN_DOWN);
  tap(BTN_RIGHT);
  tap(BTN_X);
  CHECK(d.seq.sel == SEQ_SENDS && s.mem[REG_SQDRV] == 2, "SEQ: on SENDS, Right picks GATE and X switches it on");
  tap(BTN_DOWN);
  s.sq_cur = 3;
  tap(BTN_X);
  CHECK(d.seq.sel == SEQ_CLOCK && s.sq_cur == 7, "SEQ: X on CLOCK restarts");
  tap(BTN_DOWN);
  CHECK(d.seq.sel == 0, "SEQ: Down from CLOCK wraps to step 1");
  s.mem[REG_SQLEN] = 8;
  s.mem[REG_SQDRV] = 3;

  /* the sticks are modulation pots MP0..MP3 */
  CHECK(fez_reg_read(&s, REG_MP0) == 0 && fez_reg_read(&s, REG_MP3) == 0, "the pots start at the sticks' centre, 0");
  pad_stick(&pad, 0, 0);
  CHECK(fez_reg_read(&s, REG_MP0) == 0, "a stick at rest is 0");
  pad_stick(&pad, 0, 3000);
  CHECK(fez_reg_read(&s, REG_MP0) == 0, "a small push is inside the dead zone");
  pad_stick(&pad, 0, 32767);
  CHECK(fez_reg_read(&s, REG_MP0) == 32767, "full right is the top of the pot");
  pad_stick(&pad, 0, -32768);
  CHECK(fez_reg_read(&s, REG_MP0) == -32767, "full left is the bottom of the pot");
  pad_stick(&pad, 1, -32768);
  CHECK(fez_reg_read(&s, REG_MP1) == 32767, "pushing up (SDL's negative Y) raises the pot");
  pad_stick(&pad, 3, 20000);
  CHECK(fez_reg_read(&s, REG_MP3) < 0, "pushing the right stick down lowers MP3 below 0");
  pad_stick(&pad, 2, 6000);
  CHECK(fez_reg_read(&s, REG_MP2) > 0 && fez_reg_read(&s, REG_MP2) < 3000,
        "just outside the dead zone the pot moves only a little");
  pad_stick(&pad, 2, 0);
  pad_stick(&pad, 3, 0);

  /* the STICKS screen: the left stick's direction picks a degree of the scale (C major from C4 by default) */
  d.layouts[LAYOUT_HAND].tab[0] = TAB_STICKS;
  int mp0 = fez_reg_read(&s, REG_MP0), mp2 = fez_reg_read(&s, REG_MP2);
  pad_stick(&pad, 1, -32767);
  CHECK(s.mem[REG_KBGATE] == 1 && s.mem[REG_KBNOTE] == 60 * 256, "up plays the root, C4");
  CHECK(fez_reg_read(&s, REG_MP0) == mp0, "and the left stick's pots do not move");
  pad_stick(&pad, 1, 0);
  pad_stick(&pad, 0, 32767);
  CHECK(s.mem[REG_KBNOTE] == 64 * 256, "right is degree 2, E4");
  pad_stick(&pad, 0, -32767);
  CHECK(s.mem[REG_KBNOTE] == 71 * 256, "left is degree 6, B4");
  pad_stick(&pad, 1, -32767 / 3);
  CHECK(s.mem[REG_KBNOTE] == 71 * 256, "a little up of left stays on left (no chatter at the border)");
  pad_stick(&pad, 0, 0);
  pad_stick(&pad, 1, 0);
  CHECK(s.mem[REG_KBGATE] == 0, "back to the centre lets go");
  pad_stick(&pad, 2, 20000);
  CHECK(fez_reg_read(&s, REG_MP2) != mp2, "the right stick is still a pair of pots");
  pad_stick(&pad, 2, 0);
  fez_reg_write(&s, REG_STKMODE, 1);
  pad_stick(&pad, 0, 32767);
  CHECK(s.mem[REG_KBGATE] == 0 && fez_reg_read(&s, REG_PITCH) == 64 * 256 && fez_reg_read(&s, REG_LPG) == 32767,
        "swell: right sets E4 and opens the gate fully, with no key down");
  pad_stick(&pad, 0, 16000);
  CHECK(fez_reg_read(&s, REG_LPG) > 10000 && fez_reg_read(&s, REG_LPG) < 20000, "half way is about half open");
  tap(BTN_R1);
  desk_tick(&d, 16);
  CHECK(fez_reg_read(&s, REG_LPG) == 0, "leaving the screen closes the gate it opened");
  fez_reg_write(&s, REG_STKMODE, 0);
  d.layouts[LAYOUT_HAND].tab[0] = TAB_STICKS;
  fez_reg_write(&s, REG_STKTYPE, 1);
  fez_reg_write(&s, REG_STKSCALE, 10);
  fez_reg_write(&s, REG_STKROOT, 57 * 256); /* colour 10 from A3 */
  pad_stick(&pad, 0, 32767);
  CHECK(fez_reg_read(&s, REG_PITCH) == 57 * 256 + 1275 && s.mem[REG_KBGATE] == 1,
        "colours: right is degree 2, a just fourth above the root, played exactly");
  pad_stick(&pad, 0, 0);
  CHECK(s.mem[REG_KBGATE] == 0, "and lets go at the centre");
  fez_reg_write(&s, REG_STKTYPE, 0);
  fez_reg_write(&s, REG_STKSCALE, 0x00);
  fez_reg_write(&s, REG_STKROOT, 15360); /* back to C major (ionian) */
  /* the picture for a screen: the largest whole scale leaving 256x192, then filled */
  {
    int w, h, k;
    desk_hand_size(1024, 768, &w, &h, &k);
    CHECK(k == 4 && w == 256 && h == 192, "Brick 1024x768: 4x, 256x192");
    desk_hand_size(720, 480, &w, &h, &k);
    CHECK(k == 2 && w == 360 && h == 240, "720x480: 2x, 360x240");
    desk_hand_size(640, 480, &w, &h, &k);
    CHECK(k == 2 && w == 320 && h == 240, "640x480: 2x, 320x240");
    desk_hand_size(320, 240, &w, &h, &k);
    CHECK(k == 1 && w == 320 && h == 240, "320x240: 1x");
    desk_hand_size(1280, 800, &w, &h, &k);
    CHECK(k == 4 && w == 320 && h == 200, "1280x800: 4x, 320x200");
    desk_hand_size(200, 150, &w, &h, &k);
    CHECK(k == 1 && w == 256 && h == 192, "smaller than 256x192: never less");
  }

  /* the D-pad on STICKS: eight directions with the diagonals, legato; R2 held makes it move through the settings instead */
  {
#define DOWN(b) pad_button(&pad, b, 1)
#define UP(b)   pad_button(&pad, b, 0)
    DOWN(BTN_UP);
    CHECK(s.mem[REG_KBGATE] == 1 && s.mem[REG_KBNOTE] == 60 * 256, "D-pad up plays the root, C4");
    DOWN(BTN_RIGHT);
    CHECK(s.mem[REG_KBNOTE] == 62 * 256 && s.mem[REG_KBGATE] == 1, "up and right together is degree 1, D4, legato");
    UP(BTN_UP);
    CHECK(s.mem[REG_KBNOTE] == 64 * 256, "then right alone is degree 2, E4");
    d.now_ms += 2000;
    pad_tick(&pad);
    CHECK(s.mem[REG_KBNOTE] == 64 * 256, "a held direction does not repeat");
    UP(BTN_RIGHT);
    CHECK(s.mem[REG_KBGATE] == 0, "letting go of the D-pad lets go of the note");
    DOWN(BTN_R2);
    int pitch0 = fez_reg_read(&s, REG_PITCH), mode0 = fez_reg_read(&s, REG_STKMODE);
    for (int k = 0; k < 3; k++) {
      DOWN(BTN_DOWN);
      UP(BTN_DOWN);
    } /* to MODE, the fourth setting */
    DOWN(BTN_RIGHT);
    UP(BTN_RIGHT);
    CHECK(s.mem[REG_KBGATE] == 0 && fez_reg_read(&s, REG_PITCH) == pitch0 && fez_reg_read(&s, REG_STKMODE) != mode0,
          "with R2 held the D-pad edits the settings (here MODE to swell) and plays nothing");
    /* SWELL is a row only in swell mode; picked when the mode changes back, it hands the pick to the row above, GLIDE */
    int rows;
    const Setting *st = settings_of(&d, DEV_STICK, &rows);
    CHECK(st[rows - 1].addr == REG_STKSWELL, "STICKS: swell mode shows the SWELL row");
    d.dev.sel[DEV_STICK] = rows - 1;
    fez_reg_write(&s, REG_STKMODE, 0);
    st = settings_of(&d, DEV_STICK, &rows);
    CHECK(st[rows - 1].addr == REG_GLIDE && d.dev.sel[DEV_STICK] == rows - 1, "STICKS: play mode shows GLIDE, not SWELL");
    for (int k = 0; k < rows; k++) CHECK(st[k].addr != REG_KBBLK, "STICKS: no BLOCKS row on the handheld");
    d.tablet = 1;
    st = settings_of(&d, DEV_STICK, &rows);
    CHECK(st[rows - 1].addr == REG_KBBLK, "STICKS: but the tablet has one");
    d.tablet = 0;
    DOWN(BTN_RIGHT);
    UP(BTN_RIGHT);
    CHECK(fez_reg_read(&s, REG_GLIDE) > 0, "STICKS: Right on GLIDE lengthens it");
    fez_reg_write(&s, REG_GLIDE, 0);
    fez_reg_write(&s, REG_STKMODE, 1);
    UP(BTN_R2);
    /* swell: the time held opens LPG over STKSWELL (default 1000 ms), and letting go closes it over the same time */
    CHECK(fez_reg_read(&s, REG_STKSWELL) == 1000, "STKSWELL defaults to a second");
    DOWN(BTN_LEFT);
    CHECK(fez_reg_read(&s, REG_PITCH) == 71 * 256 && s.mem[REG_KBGATE] == 0, "swell: left sets B4 with no key down");
    for (int k = 0; k < 25; k++) desk_tick(&d, 20); /* half a second */
    int half = fez_reg_read(&s, REG_LPG);
    CHECK(half > 15000 && half < 18000, "held half the swell time: about half open");
    DOWN(BTN_UP);
    UP(BTN_LEFT);
    CHECK(fez_reg_read(&s, REG_PITCH) == 60 * 256 && abs(fez_reg_read(&s, REG_LPG) - half) < 400,
          "a new direction changes the note, not the swell");
    for (int k = 0; k < 40; k++) desk_tick(&d, 20);
    CHECK(fez_reg_read(&s, REG_LPG) == 32767, "held longer than the swell time: fully open");
    UP(BTN_UP);
    for (int k = 0; k < 25; k++) desk_tick(&d, 20);
    CHECK(abs(fez_reg_read(&s, REG_LPG) - 16384) < 1000, "let go: it closes over the same time");
    for (int k = 0; k < 30; k++) desk_tick(&d, 20);
    CHECK(fez_reg_read(&s, REG_LPG) == 0, "and ends closed");
    DOWN(BTN_UP);
    desk_tick(&d, 200);
    tap(BTN_R1);
    desk_tick(&d, 16);
    CHECK(fez_reg_read(&s, REG_LPG) == 0 && d.stick.dpad == 0, "leaving the screen mid-swell closes the gate");
    UP(BTN_UP);
    fez_reg_write(&s, REG_STKMODE, 0);
    d.layouts[LAYOUT_HAND].tab[0] = TAB_DEVICES;
#undef DOWN
#undef UP
  }
  pad_stick(&pad, 9, 32767);
  CHECK(fez_reg_read(&s, REG_MP2) < 3000, "a bad axis is ignored");
  fez_load_patch(&s, 2);
  CHECK(fez_reg_read(&s, REG_MP0) == -32767 && fez_reg_read(&s, REG_MP1) == 32767,
        "loading a patch leaves the pots where they were");

  /* the editor on the handheld: select with Y + D-pad, then copy, cut and paste from the Screen actions menu */
  {
    d.clip_set = test_clip_set;
    d.clip_get = test_clip_get;
    d.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;
    d.ed.blk = 0;
    if (pad.menu != -1) tap(BTN_B);
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "alpha beta");
    d.ed.cursor = 10;
    d.ed.anchor = -1;
    pad_button(&pad, BTN_Y, 1);
    pad_button(&pad, BTN_LEFT, 1);
    pad_button(&pad, BTN_LEFT, 0);
    pad_button(&pad, BTN_Y, 0);
    CHECK(d.ed.anchor == 10 && d.ed.cursor == 5, "holding Y with the D-pad selects a word");
    editor_action(3); /* Copy */
    CHECK(strcmp(test_clip, " beta") == 0 && strcmp(d.ed.text[0], "alpha beta") == 0,
          "Copy puts the selection on the clipboard and leaves the text");
    d.ed.cursor = 0;
    d.ed.anchor = -1;
    editor_action(5); /* Paste */
    CHECK(strcmp(d.ed.text[0], "beta alpha beta") == 0,
          "Paste inserts the clipboard at the cursor, apart from the word after it");
    CHECK(d.ed.cursor == 4,
          "Paste drops the blank at the clipboard's start and leaves the cursor right after the pasted word");
    /* pasted text never joins a neighbour, in the middle of a line, after a word, or at the end */
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "A B");
    snprintf(test_clip, sizeof test_clip, "100");
    d.ed.cursor = 1;
    d.ed.anchor = -1;
    editor_action(5); /* on the gap between A and B */
    CHECK(strcmp(d.ed.text[0], "A 100 B") == 0 && d.ed.cursor == 5,
          "Paste on the gap between two words gives one space each side");
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "DUP");
    d.ed.cursor = 3;
    d.ed.anchor = -1;
    editor_action(5);
    CHECK(strcmp(d.ed.text[0], "DUP 100") == 0 && d.ed.cursor == 7, "Paste at the end of a word is spaced from it");
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "alpha beta");
    /* New line: stand on the gap between words with the D-pad, choose it, and the gap becomes the break */
    d.ed.cursor = 5;
    d.ed.anchor = -1;
    editor_action(6); /* New line, on the space */
    CHECK(strcmp(d.ed.text[0], "alpha\nbeta") == 0 && d.ed.cursor == 6,
          "New line on a gap turns the space into a line break");
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "alpha beta");
    d.ed.cursor = 6;
    d.ed.anchor = -1;
    editor_action(6); /* just after the space */
    CHECK(strcmp(d.ed.text[0], "alpha\nbeta") == 0, "New line just after a space gives the same result");
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "alpha");
    d.ed.cursor = 5;
    d.ed.anchor = -1;
    editor_action(6);
    CHECK(strcmp(d.ed.text[0], "alpha\n") == 0, "New line at the end starts a fresh line");
    /* the cellular picture scrolls on every step, even one that gives the same row (a dead row, a fixed point), and only then */
    fez_reg_write(&s, REG_CARULE, 30);
    fez_reg_write(&s, REG_CAROW, 0);
    d.dev.ca_n = 0;
    devices_watch(&d);
    int n0 = d.dev.ca_n;
    devices_watch(&d);
    CHECK(d.dev.ca_n == n0, "frames with no step add no row");
    fez_reg_write(&s, REG_CASTEP, 1);
    devices_watch(&d);
    CHECK(d.dev.ca_n == n0 + 1 && d.dev.ca_hist[d.dev.ca_n - 1] == 0, "a step of a dead row still scrolls the picture");
    fez_reg_write(&s, REG_CASTEP, 1);
    devices_watch(&d);
    CHECK(d.dev.ca_n == n0 + 2, "and so does the next");
    /* two steps within one frame draw both rows (rule 5 from bits 4 and 11 goes to EBD7 and back, as the patch blank9 does each pulse) */
    fez_reg_write(&s, REG_CARULE, 5);
    fez_reg_write(&s, REG_CAROW, 0x0810);
    devices_watch(&d);
    n0 = d.dev.ca_n;
    fez_reg_write(&s, REG_CASTEP, 2);
    devices_watch(&d);
    CHECK(d.dev.ca_n == n0 + 2 && d.dev.ca_hist[d.dev.ca_n - 2] == 0xEBD7 && d.dev.ca_hist[d.dev.ca_n - 1] == 0x0810,
          "two steps in one frame draw both rows");
    fez_reg_write(&s, REG_CASTEP, 16);
    fez_reg_write(&s, REG_CASTEP, 16);
    devices_watch(&d);
    CHECK(d.dev.ca_n >= n0 + 2 + FEZ_RING, "more steps than the ring holds in one frame draw the ones it kept");
    /* Down off the end of the code opens an empty line below, once */
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "alpha beta\ngamma");
    d.ed.cursor = 0;
    d.ed.anchor = -1;
    tap(BTN_DOWN);
    CHECK(strcmp(d.ed.text[0], "alpha beta\ngamma") == 0 && d.ed.cursor == 11, "Down moves to the next line as before");
    tap(BTN_DOWN);
    CHECK(strcmp(d.ed.text[0], "alpha beta\ngamma\n") == 0 && d.ed.cursor == 17,
          "Down on the last line opens an empty line below and goes to it");
    tap(BTN_DOWN);
    CHECK(strcmp(d.ed.text[0], "alpha beta\ngamma\n") == 0 && d.ed.cursor == 17, "Down on that empty line adds no more");
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "alpha");
    d.ed.cursor = 2;
    d.ed.anchor = -1;
    pad_button(&pad, BTN_Y, 1);
    pad_button(&pad, BTN_DOWN, 1);
    pad_button(&pad, BTN_DOWN, 0);
    pad_button(&pad, BTN_Y, 0);
    CHECK(strcmp(d.ed.text[0], "alpha") == 0 && d.ed.anchor == 2,
          "selecting down (Y held) goes to the end and does not add a line");
    d.ed.anchor = -1;
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "alpha beta");
    snprintf(test_clip, sizeof test_clip, "beta");
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "one two");
    d.ed.cursor = 7;
    d.ed.anchor = 4;
    editor_action(4); /* Cut */
    CHECK(strcmp(test_clip, "two") == 0 && strcmp(d.ed.text[0], "one ") == 0,
          "Cut takes the selection out and puts it on the clipboard");
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "alpha beta");
    d.ed.cursor = 10;
    d.ed.anchor = 6;
    tap(BTN_B);
    CHECK(strcmp(d.ed.text[0], "alpha ") == 0, "B with a selection deletes just the selection, not the word before it");
    snprintf(d.ed.text[0], sizeof d.ed.text[0], "alpha beta");
    d.ed.cursor = 10;
    d.ed.anchor = -1;
    tap(BTN_B);
    CHECK(strcmp(d.ed.text[0], "alpha") == 0, "B with no selection still deletes the last word, and the space before it");
  }

  /* New blank patch: asks first, and changes nothing until the answer is yes */
  {
    if (pad.menu != -1) tap(BTN_B);
    d.layouts[LAYOUT_HAND].tab[0] = TAB_PATCHES;
    desk_patches_loaded_example(&d, 0);
    desk_reload_editor(&d);
    int before = s.mem[REG_PITCH];
    CHECK(before == 14085 && strcmp(d.loaded_name, "Tide Pools") == 0, "Tide Pools is loaded for the test (PITCH 14085)");
    tap(BTN_MENU);
    tap(BTN_DOWN);
    tap(BTN_DOWN);
    tap(BTN_A); /* the PATCHES actions' third row: New blank patch */
    CHECK(tab() == TAB_PATCHES && d.pat.mode == PAT_CONFIRM_NEW, "New blank patch asks first");
    pad_draw(&pad); /* the question box draws (the handheld shows a dialog, not a text line) */
    CHECK(strcmp(d.loaded_name, "Tide Pools") == 0, "nothing is discarded before the answer");
    tap(BTN_B);
    CHECK(d.pat.mode == PAT_NORMAL && strcmp(d.loaded_name, "Tide Pools") == 0, "B says no and keeps the patch");
    desk_key(&d, 'n', MOD_CTRL);
    CHECK(d.pat.mode == PAT_CONFIRM_NEW, "Ctrl+N asks too");
    tap(BTN_A);
    CHECK(d.pat.mode == PAT_NORMAL && strcmp(d.loaded_name, "untitled") == 0 && d.ed.text[0][0] == '\0',
          "A says yes: a blank patch with empty blocks");
    CHECK(s.mem[REG_PITCH] != before && !s.pulsers[0].on, "the registers are back to the defaults and the pulsers are off");
  }

  /* Loading a patch replaces the editor's text, so with an edit not yet applied it asks first; with none it loads at once */
  {
    d.layouts[LAYOUT_HAND].tab[0] = TAB_PATCHES;
    d.pat.sub = SUB_EXAMPLES;
    d.pat.flen = 0;
    d.pat.filter[0] = '\0';
    d.pat.sel[SUB_EXAMPLES] = 1;
    snprintf(d.ed.text[2], BLOCK_SRC_MAX, "1 PITCH !"); /* typed into B2, never applied */
    char un[64];
    CHECK(desk_unapplied(&d, un, sizeof un) == 1 && !strcmp(un, "B2"), "the unapplied block is found");
    tap(BTN_A);
    CHECK(d.pat.mode == PAT_CONFIRM_LOAD && strcmp(d.loaded_name, "untitled") == 0,
          "a load with an unapplied edit asks first and loads nothing yet");
    pad_draw(&pad);
    tap(BTN_B);
    CHECK(d.pat.mode == PAT_NORMAL && !strcmp(d.ed.text[2], "1 PITCH !"), "B says no and keeps the edit");
    tap(BTN_A);
    tap(BTN_A);
    CHECK(d.pat.mode == PAT_NORMAL && strcmp(d.loaded_name, PATCH_TABLE[1].name) == 0, "A says yes and loads the patch");
    tap(BTN_A);
    CHECK(d.pat.mode == PAT_NORMAL, "with nothing unapplied a load does not ask");
    /* applied code that was never saved asks too, also when a file is dropped on the window; saving (or loading) settles it */
    vm_set_block(&s.vm, 2, "1 PITCH !");
    snprintf(d.ed.text[2], BLOCK_SRC_MAX, "1 PITCH !");
    CHECK(desk_unapplied(&d, un, sizeof un) == 0, "the edit is applied");
    tap(BTN_A);
    CHECK(d.pat.mode == PAT_CONFIRM_LOAD, "a load asks before losing applied code that is not saved");
    tap(BTN_B);
    desk_open_path(&d, "/no/such/file.fez");
    CHECK(d.pat.mode == PAT_CONFIRM_LOAD && !strcmp(d.pat.load_path, "/no/such/file.fez"), "a dropped file asks as well");
    tap(BTN_B);
    desk_mark_saved(&d);
    tap(BTN_A);
    CHECK(d.pat.mode == PAT_NORMAL && !d.pat.load_path[0], "once the code is saved a load does not ask");
    /* the file asked about is the file loaded, though the folder changed while the question was open */
    {
      char dir[400], was[sizeof d.pat.dir], path[700];
      snprintf(was, sizeof was, "%s", d.pat.dir);
      snprintf(dir, sizeof dir, "%.300sfez_test_load_%d/", d.pat.dir, (int)getpid());
      CHECK(mkdir(dir, 0755) == 0, "a folder of its own for the load test");
      snprintf(d.pat.dir, sizeof d.pat.dir, "%s", dir);
      CHECK(!userpatch_write(dir, "bbb", "FEZ PATCH 9\nblock 0\n> 2 S0 !\n"), "bbb is written");
      desk_patches_refresh(&d);
      d.pat.sub = SUB_MINE;
      d.pat.sel[SUB_MINE] = 1; /* under the NEW row */
      snprintf(d.ed.text[2], BLOCK_SRC_MAX, "1 PITCH !");
      tap(BTN_A);
      CHECK(d.pat.mode == PAT_CONFIRM_LOAD, "loading bbb asks");
      CHECK(!userpatch_write(dir, "aaa", "FEZ PATCH 9\nblock 0\n> 1 S0 !\n"), "aaa is written");
      desk_patches_refresh(&d); /* aaa now has bbb's row */
      tap(BTN_A);
      CHECK(!strcmp(d.loaded_name, "bbb") && !strcmp(s.vm.blocks[0].src, "2 S0 !"), "yes loads the patch it asked about");
      userpatch_delete(dir, "aaa");
      userpatch_delete(dir, "bbb");
      snprintf(path, sizeof path, "%.*s", (int)strlen(dir) - 1, dir);
      rmdir(path);
      snprintf(d.pat.dir, sizeof d.pat.dir, "%s", was);
      desk_patches_refresh(&d);
      d.pat.sub = SUB_EXAMPLES;
    }
    /* a load while the matrix is half-way through adding a route: Esc there must not delete one of the new patch's routes */
    d.layouts[LAYOUT_HAND].tab[0] = TAB_MATRIX;
    d.mtx.row = s.nroutes;
    desk_key(&d, KEY_ENTER, 0); /* the "+" row: a new route, its source list open */
    CHECK(d.mtx.mode == MTX_PICK_SRC && d.mtx.adding, "Enter on + opens the source list");
    d.layouts[LAYOUT_HAND].tab[0] = TAB_PATCHES;
    tap(BTN_A);
    int loaded = s.nroutes;
    d.layouts[LAYOUT_HAND].tab[0] = TAB_MATRIX;
    desk_key(&d, KEY_ESC, 0);
    CHECK(s.nroutes == loaded && !d.mtx.adding, "a load ends the half-made route, and Esc then deletes nothing");
    /* adding a route by key: Enter on "+ ADD", pick the source (typing narrows the list), then the destination, then the weight */
    d.layouts[LAYOUT_HAND].tab[0] = TAB_MATRIX;
    d.mtx.mode = MTX_NORMAL;
    d.mtx.adding = 0;
    int before = s.nroutes;
    d.mtx.row = before;
    desk_key(&d, KEY_ENTER, 0);
    CHECK(s.nroutes == before + 1 && d.mtx.mode == MTX_PICK_SRC, "key: + ADD makes a route and opens the sources");
    pad_draw(&pad);
    desk_text(&d, 'e');
    desk_text(&d, 'n');
    desk_text(&d, 'v'); /* "env" narrows the sources */
    desk_key(&d, KEY_ENTER, 0);
    CHECK(d.mtx.mode == MTX_PICK_DST && !strcmp(SRC_TABLE[s.routes[before].src].name, "ENV"),
          "key: a typed filter and Enter choose ENV, then the destinations open");
    pad_draw(&pad);
    desk_key(&d, KEY_DOWN, 0);
    desk_key(&d, KEY_ENTER, 0);
    CHECK(d.mtx.mode == MTX_NORMAL && !d.mtx.adding && d.mtx.cell == 2 && s.routes[before].dst == d.pars[1],
          "key: the destination is chosen and the cursor lands on the weight");
    desk_key(&d, KEY_UP, 0);
    desk_key(&d, KEY_DOWN, 0);
    desk_key(&d, KEY_LEFT, 0);
    desk_key(&d, KEY_LEFT, 0);
    desk_key(&d, KEY_ENTER, 0); /* the source cell: open its list again */
    CHECK(d.mtx.mode == MTX_PICK_SRC && !d.mtx.adding,
          "key: Enter on a source opens the list, starting on the current source");
    desk_key(&d, KEY_ESC, 0);
    CHECK(d.mtx.mode == MTX_NORMAL && s.nroutes == before + 1, "key: Esc closes the list and keeps an existing route");
    desk_key(&d, KEY_DELETE, 0);
    CHECK(s.nroutes == before, "key: Delete removes the route");
    d.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;
  }

  /* the editor's FIRED BY row and the Ctrl+B pop-up read and write the same registers: a tap on a cell shows in the pop-up,
     and a toggle in the pop-up shows on the row */
  {
    static Desk de;
    static uint32_t big[1024 * 600];
    CHECK(TRIG_SOURCE_COUNT <= 11, "the FIRED BY row has room for every trigger source");
    desk_init(&de, &s);
    desk_set_canvas(&de, big, 1024, 600);
    desk_set_layout(&de, 4);
    de.focus = 0; /* layout 5: the editor alone */
    de.layouts[4].tab[0] = TAB_EDITOR;
    de.ed.blk = 3;
    desk_draw(&de);
    int src = 5, bit = 1 << 3, before = fez_block_sources(&s, 3);
    const Hit *h = &de.ed.fire[src];
    CHECK(h->w > 0, "the FIRED BY cells are drawn");
    desk_tap(&de, h->x + h->w / 2, h->y + h->h / 2);
    CHECK(fez_block_sources(&s, 3) == (before ^ (1 << src)) &&
              ((s.mem[TRIG_SOURCE_TABLE[src].addr] & bit) != 0) != ((before >> src) & 1),
          "a tap on a FIRED BY cell toggles that source's bit for the block");
    desk_key(&de, 'b', MOD_CTRL);
    CHECK(de.tp.mode == TP_BLOCK && trigpick_cell_on(&de, src) == ((fez_block_sources(&s, 3) >> src) & 1),
          "Ctrl+B's pop-up shows what the row set");
    de.tp.sel = src;
    desk_key(&de, KEY_ENTER, 0);
    CHECK(fez_block_sources(&s, 3) == before, "a toggle in the pop-up changes the row's source set back");
    desk_key(&de, KEY_ESC, 0);
  }

  /* layout 3's strip along the top is the scope and stays the scope: no key or tap changes it; the other tiles still change */
  {
    static Desk d3;
    static uint32_t big3[1024 * 600];
    desk_init(&d3, &s);
    desk_set_canvas(&d3, big3, 1024, 600);
    d3.focus = 0;
    desk_set_layout(&d3, 2);
    CHECK(d3.focus == 1, "layout 3 starts with the left tile focused, not the scope strip");
    d3.focus = 0;
    desk_key(&d3, ']', MOD_CTRL);
    desk_key(&d3, '[', MOD_CTRL);
    desk_key(&d3, ']', MOD_ALT);
    desk_key(&d3, KEY_F6, 0);
    CHECK(d3.layouts[2].tab[0] == TAB_SCOPE, "layout 3: Ctrl+] and the F keys leave the top tile on SCOPE");
    desk_draw(&d3);
    CHECK(d3.bar.n == 0, "layout 3: the top tile's tab names are not touchable");
    d3.focus = 1;
    desk_key(&d3, ']', MOD_CTRL);
    CHECK(d3.layouts[2].tab[1] != TAB_CTRL, "layout 3: the tiles below still change tab");
  }

  /* the desktop palette (F3 in the editor): typed letters find a word in any list, Enter puts it in, Esc closes */
  {
    static Desk dd;
    static WordPick dp;
    static uint32_t big[1024 * 600];
    desk_init(&dd, &s);
    desk_set_canvas(&dd, big, 1024, 600);
    wordpick_init(&dp, &dd);
    dd.layouts[dd.layout].tab[dd.focus] = TAB_EDITOR;
    dd.ed.text[dd.ed.blk][0] = 0;
    dd.ed.cursor = 0;
    CHECK(wordpick_desk_key(&dp, KEY_F3, 0) && dp.open, "F3 opens the palette");
    wordpick_desk_text(&dp, 'c');
    wordpick_desk_text(&dp, 'u');
    wordpick_desk_text(&dp, 't');
    CHECK(!strcmp(dp.find, "CUT"), "the typed letters are kept, in capitals");
    wordpick_desk_text(&dp, 'q');
    CHECK(!strcmp(dp.find, "CUT"), "a letter that finds nothing is not taken");
    CHECK(wordpick_desk_key(&dp, KEY_ENTER, 0) && !strcmp(dd.ed.text[dd.ed.blk], "CUTOFF "),
          "Enter puts the found register in");
    wordpick_desk_text(&dp, 'c');
    wordpick_desk_text(&dp, 'o');
    wordpick_desk_text(&dp, 'l');
    wordpick_desk_key(&dp, KEY_ENTER, 0);
    CHECK(!strcmp(dd.ed.text[dd.ed.blk], "CUTOFF COLOUR "), "COL finds COLOUR in another list");
    {
      char keep[BLOCK_SRC_MAX]; /* a nearly full block takes a whole word or none of it */
      memset(keep, '1', BLOCK_SRC_MAX - 4);
      keep[BLOCK_SRC_MAX - 4] = 0;
      snprintf(dd.ed.text[dd.ed.blk], BLOCK_SRC_MAX, "%s", keep);
      dd.ed.cursor = (int)strlen(keep);
      wordpick_desk_text(&dp, 'c');
      wordpick_desk_text(&dp, 'u');
      wordpick_desk_key(&dp, KEY_ENTER, 0);
      CHECK(!strcmp(dd.ed.text[dd.ed.blk], keep), "a word that does not fit is not put in by halves");
      dd.ed.text[dd.ed.blk][0] = 0;
      dd.ed.cursor = 0;
    }
    CHECK(!wordpick_desk_key(&dp, KEY_ENTER, MOD_CTRL), "Ctrl keys still go to the editor");
    wordpick_desk_key(&dp, KEY_ESC, 0);
    CHECK(!dp.open && !wordpick_desk_text(&dp, 'x'), "Esc closes it, and typing goes to the editor again");
  }

  /* the editor menu's Reference opens the palette taller, with each word's help */
  {
    d.layouts[d.layout].tab[d.focus] = TAB_EDITOR;
    pad.menu = -1;
    pad.pick.open = 0;
    editor_action(8);
    CHECK(pad.pick.open && pad.pick.ref && pad.menu == -1, "Reference opens the palette with help and closes the menu");
    pad_draw(&pad);
    tap(BTN_B);
    CHECK(!pad.pick.open, "B closes it");
    tap(BTN_A);
    CHECK(pad.pick.open && !pad.pick.ref, "A in the editor still opens the plain palette");
    tap(BTN_B);
  }

  /* SCREEN_RULES (pad.c) is read three ways. On every screen: a button with no caption does nothing at all, and the
     status bar's hint is no longer than the longest one written by hand before the table (34 characters). */
  {
    static Desk before;
    static FezSynth synth_before;
    d.pat.mode = PAT_NORMAL;
    pad.menu = -1;
    pad.pick.open = 0;
    pad.help = 0;
    for (int t = 0; t < TAB_COUNT; t++) {
      if (!desk_tab_shown(&d, t)) continue;
      d.layouts[LAYOUT_HAND].tab[0] = t;
      for (int page = 0; page < (t == TAB_DEVICES ? 4 : 1); page++) {
        if (t == TAB_DEVICES) d.dev.sub = page;
        pad_tick(&pad);
        CHECK(d.hint_override && strlen(d.hint_override) <= 34, "pad: every screen's hint fits");
        for (int b = BTN_A; b <= BTN_X; b++) { /* (Y is held, as Shift, where it has no caption) */
          if (pad_caption(&pad, (Button)b)) continue;
          before = d;
          synth_before = s;
          pad_button(&pad, (Button)b, 1);
          pad_button(&pad, (Button)b, 0);
          CHECK(!memcmp(&before, &d, sizeof d) && !memcmp(&synth_before, &s, sizeof s),
                "pad: a button with no caption does nothing");
        }
      }
    }
    d.layouts[LAYOUT_HAND].tab[0] = TAB_PATCHES;
    d.pat.mode = PAT_CONFIRM_NEW;
    pad_tick(&pad);
    CHECK(!strcmp(pad_caption(&pad, BTN_A), "YES") && !strcmp(d.hint_override, "A yes  B no"), "pad: a question's buttons");
    tap(BTN_B);
    CHECK(d.pat.mode == PAT_NORMAL, "pad: B answers no");
  }

  /* a paste or a completion that does not fit changes nothing: no part of it goes in, and the selection stays */
  {
    static char before[BLOCK_SRC_MAX];
    pad.menu = -1;
    d.pat.mode = PAT_NORMAL;
    d.layouts[LAYOUT_HAND].tab[0] = TAB_EDITOR;
    d.ed.blk = 0;
    for (int typing = 0; typing < 2; typing++) { /* the handheld's paste, then the desktop's */
      d.typing = typing;
      memset(d.ed.text[0], 'x', 700);
      d.ed.text[0][700] = '\0';
      d.ed.cursor = 20;
      d.ed.anchor = 5;
      strcpy(before, d.ed.text[0]);
      int undo = d.ed.nundo;
      memset(test_clip, 'y', 700);
      test_clip[700] = '\0';
      desk_key(&d, 'v', MOD_CTRL);
      CHECK(!strcmp(before, d.ed.text[0]) && d.ed.anchor == 5 && d.ed.nundo == undo,
            "a paste that does not fit changes nothing");
      memset(test_clip, 'y', sizeof test_clip - 1); /* longer than the editor's own buffer */
      desk_key(&d, 'v', MOD_CTRL);
      CHECK(!strcmp(before, d.ed.text[0]) && !strcmp(d.msg, "TOO LONG TO PASTE"), "nor does a huge one, and it says so");
    }
    d.ed.anchor = 0; /* everything selected: a paste that fits in its place goes in, a character that never could does not */
    d.ed.cursor = 700;
    memset(test_clip, 'y', BLOCK_SRC_MAX - 2);
    test_clip[BLOCK_SRC_MAX - 2] = '\0';
    desk_key(&d, 'v', MOD_CTRL);
    CHECK(!strcmp(d.ed.text[0], test_clip), "a paste as long as the block replaces a selection of all of it");
    d.typing = 0;
  }

  /* deleting a route ends a drag of a weight: the drag knew the route by its number, and the next one now has that number */
  {
    d.layouts[LAYOUT_HAND].tab[0] = TAB_MATRIX;
    fez_load_blank(&s);
    fez_set_route(&s, REG_LFO, REG_CUTOFF, 1000, &(unsigned){0});
    fez_set_route(&s, REG_LFO, REG_FOLD, 2000, &(unsigned){0});
    d.mtx.mode = MTX_NORMAL;
    d.mtx.row = 0;
    desk_draw(&d);
    desk_tap(&d, d.mtx.bar_x + d.list.bar_w / 2, d.list.y + d.list.rh / 2);
    CHECK(d.drag.w > 0 && d.drag.route == 0, "a finger on the first route's bar starts a drag");
    desk_key(&d, KEY_DELETE, 0);
    CHECK(s.nroutes == 1, "Delete takes the route away");
    desk_drag(&d, 60);
    CHECK(s.routes[0].w == 2000, "the finger still down does not move the route that took its place");
  }
}
