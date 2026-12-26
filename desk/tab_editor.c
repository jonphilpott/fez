/* The EDITOR tab: a plain text editor for the 16 blocks.

   A block is Forth-like source (at most 128 slots). Each block's text is kept here, apart from the running synth,
   so a half-typed program never changes the sound: Ctrl+Enter compiles the text and swaps it in.
   While you type, the text is also compiled on the side every frame, so the status line always says whether it
   would work, how many slots it uses, and what is wrong.

   Keys (Ctrl and Alt are interchangeable; nothing needs Home, End or the Page keys):
     arrows            move (with Shift: select)         Ctrl+A / Ctrl+E   start / end of line
     Backspace, Delete erase (Ctrl+Backspace: the word)  Ctrl+K            delete to end of line
     Ctrl+C X V        copy, cut, paste (system clipboard)   Ctrl+Z   undo      Ctrl+Y or Ctrl+Shift+Z   redo
     Ctrl+/            comment or uncomment the line (a backslash starts a comment)
     Tab               complete the word (press again for the next choice); else two spaces
     Up, Down, Enter   while the completion popup shows: Up/Down move the highlight, then Enter inserts it (Esc hides the popup)
     Ctrl+Enter        apply the block        Ctrl+R   apply it and run it once now
     [  ]  (plain)     previous / next block (also Ctrl+, and Ctrl+.)
     Ctrl+B            which trigger sources trigger this block (the pop-up in trigpick.c)
     Note: [ and ] are not typed in the editor. They are the "previous / next page" keys of every tab, and no block needs them. */
#include "desk.h"
#include "ui.h"
#include "words.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h> /* abs */
#include <string.h>
#include <strings.h> /* strcasecmp: POSIX, and glibc hides it from <string.h> under -std=c99 */

#define MAX_CAND         64
#define POPUP_ROWS       6
#define FLASH_MS         250.0 /* how long a block's cell flashes after it runs */
#define TRIG_SOURCES_MAX 11    /* the most trigger sources the FIRED BY row holds (TRIG_SOURCE_COUNT, tested) */

/* ---------------------------------------------------------------- the text and the cursor */

static Editor *ed(Desk *d) { return &d->ed; }
static char *txt(Desk *d) { return d->ed.text[d->ed.blk]; }
static int txt_len(Desk *d) { return (int)strlen(txt(d)); }
static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

static int line_start(const char *t, int c) {
  while (c > 0 && t[c - 1] != '\n') c--;
  return c;
}
static int line_end(const char *t, int c) {
  while (t[c] && t[c] != '\n') c++;
  return c;
}
static int blank_ch(char c) { return c == ' ' || c == '\n' || c == '\0'; }

/* Long lines are wrapped on screen every `width` characters. A screen row is a "chunk" of a line: chunk k covers
   positions [ls + k*width, ls + (k+1)*width). The position just past a line's last character belongs to the chunk
   it would start or continue, so a line has len/width + 1 chunks. */
static int chunk_start(const char *t, int c, int width) {
  int ls = line_start(t, c);
  return ls + (c - ls) / width * width;
}

/* The selection as [a, b), or 0 if there is none. */
static int selection(Desk *d, int *a, int *b) {
  Editor *e = ed(d);
  if (e->anchor < 0 || e->anchor == e->cursor) return 0;
  *a = imin(e->anchor, e->cursor);
  *b = imax(e->anchor, e->cursor);
  return 1;
}

void desk_mark_saved(Desk *d) {
  for (int b = 0; b < NUM_BLOCKS; b++) snprintf(d->pat.saved[b], BLOCK_SRC_MAX, "%s", d->synth->vm.blocks[b].src);
}

/* A load replaces both the running code and the editor's text, so both are compared with what was last loaded or saved. Only
   code counts: registers and routes move by themselves while a patch plays (a block writes them), so a difference there
   would not mean that anyone had changed anything. */
int desk_unsaved_code(const Desk *d) {
  for (int b = 0; b < NUM_BLOCKS; b++)
    if (strcmp(d->synth->vm.blocks[b].src, d->pat.saved[b]) || strcmp(d->ed.text[b], d->pat.saved[b])) return 1;
  return 0;
}

void desk_reload_editor(Desk *d) {
  Editor *e = ed(d);
  desk_mark_saved(d); /* a patch just loaded has nothing to save yet */
  for (int b = 0; b < NUM_BLOCKS; b++) snprintf(e->text[b], BLOCK_SRC_MAX, "%s", d->synth->vm.blocks[b].src);
  e->cursor = 0;
  e->anchor = -1;
  e->top = 0;
  e->nundo = e->nredo = 0;
  e->typing = 0;
  e->cycle = 0;
  e->chip_on = 0;
  e->chip_top = 0;
  /* Every load passes here, so the MATRIX tab lets go of the old patch's routes here too. A pick list left open while
     adding a route (d->mtx.adding) would otherwise, on Esc, delete whatever route of the new patch sits in that row. */
  d->mtx.mode = MTX_NORMAL;
  d->mtx.adding = 0;
  d->mtx.row = 0;
  d->mtx.cell = 0;
  entry_clear(&d->mtx.in);
}

/* The blocks edited but not applied. The synth runs, and a save writes, only applied code, and a load replaces the editor's
   text, so the Patches tab says so before either loses an edit. */
int desk_unapplied(const Desk *d, char *out, int cap) {
  int n = 0, k = 0;
  if (cap > 0) out[0] = '\0';
  for (int b = 0; b < NUM_BLOCKS; b++) {
    if (!strcmp(d->ed.text[b], d->synth->vm.blocks[b].src)) continue;
    if (k < cap) k += snprintf(out + k, (size_t)(cap - k), n ? " B%X" : "B%X", b);
    n++;
  }
  return n;
}

/* Every block counts its runs. If the count went up since the last frame, the block ran: remember when, so the
   block grid can flash it. (A count that went down means a patch was loaded: just resync, no flash.) */
void editor_watch_blocks(Desk *d) {
  Editor *e = ed(d);
  for (int b = 0; b < NUM_BLOCKS; b++) {
    int runs = d->synth->vm.blocks[b].runs;
    if (runs > e->seen_runs[b]) e->flash_at[b] = d->now_ms;
    e->seen_runs[b] = runs;
  }
}

/* ---------------------------------------------------------------- undo and redo */

static void snap_save(Desk *d, EdSnap *s) {
  snprintf(s->text, BLOCK_SRC_MAX, "%s", txt(d));
  s->cursor = ed(d)->cursor;
}
static void snap_load(Desk *d, const EdSnap *s) {
  snprintf(txt(d), BLOCK_SRC_MAX, "%s", s->text);
  ed(d)->cursor = imin(s->cursor, txt_len(d));
  ed(d)->anchor = -1;
  ed(d)->chip_on = 0;
}

static void stack_push(Desk *d, EdSnap *stack, int *n) {
  if (*n == ED_UNDO) {
    memmove(&stack[0], &stack[1], sizeof(EdSnap) * (ED_UNDO - 1));
    (*n)--;
  }
  snap_save(d, &stack[(*n)++]);
}

/* Call before every change. Consecutive typed characters share one undo step; anything else gets its own. */
static void begin_edit(Desk *d, int is_typing) {
  Editor *e = ed(d);
  if (!(is_typing && e->typing)) stack_push(d, e->undo, &e->nundo);
  e->typing = is_typing;
  e->nredo = 0;
}

static void undo(Desk *d) {
  Editor *e = ed(d);
  if (!e->nundo) return;
  stack_push(d, e->redo, &e->nredo);
  snap_load(d, &e->undo[--e->nundo]);
  e->typing = 0;
}

static void redo(Desk *d) {
  Editor *e = ed(d);
  if (!e->nredo) return;
  stack_push(d, e->undo, &e->nundo);
  snap_load(d, &e->redo[--e->nredo]);
  e->typing = 0;
}

/* ---------------------------------------------------------------- editing primitives */

static void delete_range(Desk *d, int a, int b) {
  char *t = txt(d);
  memmove(t + a, t + b, (size_t)(txt_len(d) - b + 1));
  ed(d)->cursor = a;
  ed(d)->anchor = -1;
}

static int delete_selection(Desk *d) {
  int a, b;
  if (!selection(d, &a, &b)) return 0;
  delete_range(d, a, b);
  return 1;
}

/* Would n more characters fit in the block, once the selection (which they replace) is gone? */
static int has_room(Desk *d, int n) {
  int a, b, selected = selection(d, &a, &b) ? b - a : 0;
  return txt_len(d) - selected + n < BLOCK_SRC_MAX - 1;
}

/* Insert n characters at the cursor (replacing the selection). Refuses if the block's text would not fit. */
static void insert_raw(Desk *d, const char *s, int n) {
  if (!has_room(d, n)) { /* before the selection goes: a refusal changes nothing */
    desk_say(d, "BLOCK TEXT IS FULL");
    return;
  }
  delete_selection(d);
  char *t = txt(d);
  int len = txt_len(d), c = ed(d)->cursor;
  memmove(t + c + n, t + c, (size_t)(len - c + 1));
  memcpy(t + c, s, (size_t)n);
  ed(d)->cursor = c + n;
  ed(d)->anchor = -1;
}

/* ---------------------------------------------------------------- completion */

static int prefix_nocase(const char *word, const char *prefix, int plen) {
  for (int i = 0; i < plen; i++)
    if (!word[i] || toupper((unsigned char)word[i]) != toupper((unsigned char)prefix[i])) return 0;
  return 1;
}

/* Operations and register names that start with the prefix (case does not matter). A word that is already
   complete is not offered back to you. */
static int build_candidates(const char *prefix, const char **out) {
  int n = 0, plen = (int)strlen(prefix);
  if (plen < 2) return 0;
  for (int i = 0; i < OP_COUNT && n < MAX_CAND; i++)
    if (prefix_nocase(OP_NAMES[i], prefix, plen) && (int)strlen(OP_NAMES[i]) > plen) out[n++] = OP_NAMES[i];
  for (int i = 0; i < NAME_COUNT && n < MAX_CAND; i++)
    if (prefix_nocase(NAME_TABLE[i].name, prefix, plen) && (int)strlen(NAME_TABLE[i].name) > plen)
      out[n++] = NAME_TABLE[i].name;
  return n;
}

static int in_comment(const char *t, int pos) {
  for (int i = line_start(t, pos); i < pos; i++)
    if (t[i] == '\\') return 1;
  return 0;
}

/* The word being completed: its prefix, where it starts, and how long it is now. Returns 0 if there is no word
   to complete (a selection, the middle of a word, a comment). When Tab is already cycling, it is the original
   prefix and the candidate inserted last. */
static int current_word(Desk *d, char *prefix, int *start, int *cur_len) {
  Editor *e = ed(d);
  if (e->cycle) {
    snprintf(prefix, 16, "%s", e->cycle_prefix);
    *start = e->cycle_start;
    *cur_len = e->cycle_len;
    return 1;
  }
  const char *t = txt(d);
  int c = e->cursor, s = c;
  if (e->anchor >= 0 && e->anchor != c) return 0;
  if (t[c] && !isspace((unsigned char)t[c])) return 0;
  while (s > 0 && !isspace((unsigned char)t[s - 1])) s--;
  if (c - s < 1 || c - s > 15 || in_comment(t, s)) return 0;
  memcpy(prefix, t + s, (size_t)(c - s));
  prefix[c - s] = '\0';
  *start = s;
  *cur_len = c - s;
  return 1;
}

/* The candidates the popup is showing, or 0 if it is hidden. Desktop only: the handheld's cursor always sits after
   a word, so a popup there would show constantly. With one choice left after a Tab, accepting it has closed the popup. */
static int popup_cands(Desk *d, char *prefix, int *start, int *cur_len, const char **cand) {
  if (desk_buttons(d) || ed(d)->popup_off || !current_word(d, prefix, start, cur_len)) return 0;
  int n = build_candidates(prefix, cand);
  return ed(d)->cycle && n == 1 ? 0 : n;
}

/* Put candidate `idx` in place of the word (or of the candidate Tab put there last) and follow it with a space,
   ready for the next word. It leaves the editor "cycling", so the next Tab, Up or Down swaps this word for another. */
static void insert_candidate(Desk *d, int idx) {
  Editor *e = ed(d);
  char prefix[16];
  int start, cur_len;
  const char *cand[MAX_CAND];
  current_word(d, prefix, &start, &cur_len);
  build_candidates(prefix, cand);
  if (!has_room(d, (int)strlen(cand[idx]) + 1 - cur_len)) { /* before the typed word goes: a refusal changes nothing */
    desk_say(d, "BLOCK TEXT IS FULL");
    return;
  }
  begin_edit(d, 0);
  delete_range(d, start, start + cur_len);
  insert_raw(d, cand[idx], (int)strlen(cand[idx]));
  int added = (int)strlen(cand[idx]);
  if (txt(d)[e->cursor] != ' ') {
    insert_raw(d, " ", 1);
    added++;
  } /* no second space if one follows already */
  snprintf(e->cycle_prefix, sizeof e->cycle_prefix, "%s", prefix);
  e->cycle = 1;
  e->cycle_idx = idx;
  e->cycle_start = start;
  e->cycle_len = added;
}

/* Tab: insert the highlighted candidate (the first, unless Up or Down moved the highlight). Pressing Tab again swaps
   the word for the next one. With nothing to complete, Tab indents. */
static void complete(Desk *d) {
  Editor *e = ed(d);
  char prefix[16];
  int start, cur_len;
  const char *cand[MAX_CAND];
  int n = popup_cands(d, prefix, &start, &cur_len, cand);
  if (n == 0) {
    begin_edit(d, 0);
    insert_raw(d, "  ", 2);
    return;
  }
  insert_candidate(d, e->cycle ? (e->cycle_idx + 1) % n : e->pick % n);
}

/* ---------------------------------------------------------------- commands */

static void apply_block(Desk *d) {
  Editor *e = ed(d);
  vm_set_block(&d->synth->vm, e->blk, txt(d));
  const Block *b = &d->synth->vm.blocks[e->blk];
  char m[64];
  if (b->c.ok) snprintf(m, sizeof m, "APPLIED B%X  %d/%d slots", e->blk, b->c.count, BLOCK_SLOTS);
  else snprintf(m, sizeof m, "ERROR: %.50s", b->c.err);
  desk_say(d, m);
}

static void switch_block(Desk *d, int delta) {
  Editor *e = ed(d);
  e->blk = (e->blk + delta + NUM_BLOCKS) % NUM_BLOCKS;
  e->cursor = 0;
  e->anchor = -1;
  e->top = 0;
  e->nundo = e->nredo = 0;
  e->typing = 0;
  e->cycle = 0;
  e->chip_on = 0;
  e->chip_top = 0;
}

static void copy_selection(Desk *d, int cut) {
  int a, b;
  if (!selection(d, &a, &b)) return;
  char buf[BLOCK_SRC_MAX];
  snprintf(buf, sizeof buf, "%.*s", b - a, txt(d) + a);
  if (d->clip_set) d->clip_set(buf);
  if (cut) {
    begin_edit(d, 0);
    delete_range(d, a, b);
  }
}

static void paste(Desk *d) {
  /* 1) the clipboard's text. raw has room to spare for characters dropped below (Windows line endings, accents). */
  char raw[2 * BLOCK_SRC_MAX], clean[2 * sizeof raw];
  int got = d->clip_get ? d->clip_get(raw, sizeof raw) : 0;
  if (got <= 0) return;
  int n = 0;
  for (const char *p = raw; *p; p++) { /* keep printable ASCII and newlines; a tab becomes two spaces */
    if (*p == '\t') {
      clean[n++] = ' ';
      clean[n++] = ' ';
    } else if (*p == '\n' || (*p >= 32 && *p < 127)) clean[n++] = *p;
  }
  if (!n) return;
  /* 2) all of it or none: half a patch pasted without a word would be worse. On the handheld up to two spaces go in with it. */
  if (got >= (int)sizeof raw || !has_room(d, n + (desk_buttons(d) ? 2 : 0))) {
    desk_say(d, "TOO LONG TO PASTE");
    return;
  }
  begin_edit(d, 0);
  if (!desk_buttons(d)) {
    insert_raw(d, clean, n);
    return;
  } /* the desktop pastes exactly what is on the clipboard */
  /* The handheld edits a list of words, so keep the pasted text apart from its neighbours (as inserting a word from the palette
     does), and leave the cursor right after its last word (a stop of the chips' cursor, below). A selection of words made
     with the chips starts with a space, so blanks at either end of the clipboard are dropped first. */
  Editor *e = ed(d);
  char *s = clean;
  while (n > 0 && (*s == ' ' || *s == '\n')) {
    s++;
    n--;
  }
  while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\n')) n--;
  if (!n) return;
  delete_selection(d);
  const char *t = txt(d);
  int c = e->cursor;
  if (c > 0 && t[c - 1] != ' ' && t[c - 1] != '\n') insert_raw(d, " ", 1); /* 1) not glued to the word before */
  insert_raw(d, s, n);                                                     /* 2) the text itself */
  c = e->cursor;
  if (!blank_ch(txt(d)[c])) {
    insert_raw(d, " ", 1);
    e->cursor = c;
  } /* 3) nor to the word after */
  e->chip_on = 0; /* 4) the cursor in the gap after it, as after any insert */
  e->want_col = e->cursor - line_start(txt(d), e->cursor);
}

/* Ctrl+/: put "\ " at the start of the line's text, or take it off if it is there. */
static void toggle_comment(Desk *d) {
  Editor *e = ed(d);
  const char *t = txt(d);
  int ls = line_start(t, e->cursor), p = ls, c = e->cursor; /* c: where the cursor was, to put it back after the edit */
  while (t[p] == ' ') p++;
  begin_edit(d, 0);
  e->anchor = -1; /* acts on the cursor's line only: drop any selection, or insert_raw would replace it */
  if (t[p] == '\\') {
    int n = t[p + 1] == ' ' ? 2 : 1;
    delete_range(d, p, p + n); /* (this moves the cursor to p) */
    e->cursor = c > p ? imax(p, c - n) : c;
  } else {
    int len = txt_len(d);
    e->cursor = p;
    insert_raw(d, "\\ ", 2);
    int added = txt_len(d) - len; /* 2, or 0 if the block was full and insert_raw refused */
    e->cursor = c >= p ? c + added : c;
  }
}

/* ---------------------------------------------------------------- keys */

static void move_to(Desk *d, int pos, int mods, int keep_col) {
  Editor *e = ed(d);
  if (mods & MOD_SHIFT) {
    if (e->anchor < 0) e->anchor = e->cursor;
  } else e->anchor = -1;
  e->cursor = pos;
  if (!keep_col) e->want_col = pos - chunk_start(txt(d), pos, imax(e->width, 8));
  e->typing = 0;
}

static void move_vertical(Desk *d, int dir, int mods) {
  const char *t = txt(d);
  Editor *e = ed(d);
  int width = imax(d->ed.width, 8), want = imin(e->want_col, width - 1);
  int c = e->cursor, cs = chunk_start(t, c, width), ls = line_start(t, c), le = line_end(t, c);
  int target;
  if (dir < 0) {
    if (cs > ls) target = cs - width + want; /* the chunk above, in the same line */
    else if (ls == 0) target = 0;            /* already on the first row */
    else { /* the last chunk of the previous line */ int pe = ls - 1, pcs = chunk_start(t, pe, width);
      target = pcs + imin(want, pe - pcs);
    }
  } else {
    if (cs + width <= le) target = cs + width + imin(want, le - (cs + width)); /* the chunk below, in the same line */
    else if (!t[le]) target = le;                                              /* already on the last row */
    else {
      int nls = le + 1, nle = line_end(t, nls);
      target = nls + imin(want, nle - nls);
    }
  }
  move_to(d, target, mods, 1);
}

/* ---------------------------------------------------------------- the chips

   The handheld and the tablet have no keyboard, so a block is edited a word at a time. Each word is drawn as a chip, a small
   box. The cursor is either ON a chip (the chip is selected: A changes it, B deletes it) or in a GAP between two chips (A puts
   a new word in, B deletes the chip on its left). Left and Right step chip, gap, chip, gap; Up and Down go to the nearest chip
   or gap on the row above or below. The start of a line is a gap too, and a comment is one chip.

   The text stays the one truth: the cursor is still a character position, and it stands only at a "stop", just after a word
   or at the start of a line. A chip and the gap after it are the same stop; `chip_on` says which of the two the cursor is in.
   So insertion (insert_hand in wordpick.c), undo, copy and paste and Apply all work on the plain text, as they always did. A
   stop never falls inside a word, so half a number (the cursor on the 6 of 456) cannot be deleted. */
static int is_stop(const char *t, int c) { return c == 0 || t[c - 1] == '\n' || (!blank_ch(t[c - 1]) && blank_ch(t[c])); }

#define CHIP_PAD 2 /* air between a chip's letters and its border, each side (pixels at scale 1; the border is one more) */
#define CHIP_GAP 4 /* the space between two chips, where the gap cursor (a bar CHIP_GAP / 2 wide) stands */
#define CHIP_ITEMS                                                                                                          \
  (2 * BLOCK_SRC_MAX + 1) /* places the cursor can stand: a chip and a gap per word, a gap per line, so never more */

/* One place the cursor can stand: a gap (chip 0) or a chip, at character position pos (just after the chip). A chip also
   has its start and length in the text. row is the row of chips it is drawn on (a long line wraps), x0..x1 its pixels across. */
typedef struct {
  int pos, start, len, chip, row, x0, x1;
} ChipItem;
static ChipItem chip_buf
    [CHIP_ITEMS]; /* the places, in reading order: for each line its start gap, then each chip and the gap after it */

/* A chip is its letters (a glyph is 7 pixels tall and GFX_CELL_W - 1 wide plus one of space) with the same air on all four
   sides, and a one pixel border. */
static int chip_h(int s) { return (7 + 2 * CHIP_PAD) * s + 2; }
static int chip_w(int s, int len) { return len * GFX_CELL_W * s - s + 2 * CHIP_PAD * s + 2; }

/* 1) Lay the text out in rows `width` pixels wide. Fills chip_buf and returns how many places there are. */
static int chip_layout(const char *t, int width, int s) {
  int n = 0, row = 0, gap = CHIP_GAP * s;
  for (int ls = 0;;) {
    int le = line_end(t, ls), x = gap;
    chip_buf[n++] = (ChipItem){ls, 0, 0, 0, row, 0, x}; /* the line's start */
    for (int i = ls; i < le;) {
      if (t[i] == ' ') {
        i++;
        continue;
      }
      int j = i; /* a comment runs to the end of the line, any other token to the next blank or backslash (as vm_compile) */
      if (t[i] == '\\') {
        j = le;
        while (j > i + 1 && t[j - 1] == ' ') j--;
      } /* (a comment's trailing blanks are not part of its chip) */
      else
        while (j < le && t[j] != ' ' && t[j] != '\\') j++;
      int w = chip_w(s, j - i);
      if (w > width - 2 * gap) w = width - 2 * gap; /* a long comment is cut short */
      if (x + w + gap > width && x > gap) {
        row++;
        x = gap;
      } /* no room left on this row: wrap */
      chip_buf[n++] = (ChipItem){j, i, j - i, 1, row, x, x + w};
      chip_buf[n++] = (ChipItem){j, 0, 0, 0, row, x + w, x + w + gap};
      x += w + gap;
      i = j;
    }
    if (!t[le]) break;
    ls = le + 1;
    row++;
  }
  return n;
}

/* 2) The places for the block as it is now, and which one the cursor is in (*cur). A cursor that is not at a stop of its own
   kind (the chip is not selected, or the text changed under it) falls back to the gap at or just before it. */
static int chips(Desk *d, int *cur) {
  Editor *e = ed(d);
  int n = chip_layout(txt(d), e->chip_w > 40 ? e->chip_w : 240, d->scale),
      best = 0; /* (240: the handheld's, before the first draw) */
  for (int i = 0; i < n; i++) {
    if (chip_buf[i].pos == e->cursor && chip_buf[i].chip == (e->chip_on != 0)) {
      *cur = i;
      return n;
    }
    if (chip_buf[i].pos <= e->cursor && !chip_buf[i].chip) best = i;
  }
  *cur = best;
  return n;
}

static void chip_go(Desk *d, const ChipItem *c) {
  Editor *e = ed(d);
  e->cursor = c->pos;
  e->anchor = -1;
  e->chip_on = c->chip;
  e->typing = 0;
  e->last_key_ms = d->now_ms; /* the blink starts again from "on" */
}

/* Left and Right. With Y held (Shift) they select instead: the cursor goes to the next stop that way, and the chips between
   it and the anchor are the selection. */
static void chip_horizontal(Desk *d, int n, int cur, int dir, int mods) {
  Editor *e = ed(d);
  if (!(mods & MOD_SHIFT)) {
    if (cur + dir >= 0 && cur + dir < n) chip_go(d, &chip_buf[cur + dir]);
    return;
  }
  int to = e->cursor;
  if (dir > 0) {
    for (int i = 0; i < n; i++)
      if (chip_buf[i].pos > e->cursor) {
        to = chip_buf[i].pos;
        break;
      }
  } else {
    for (int i = n - 1; i >= 0; i--)
      if (chip_buf[i].pos < e->cursor) {
        to = chip_buf[i].pos;
        break;
      }
  }
  move_to(d, to, mods, 1);
  e->chip_on = 0;
}

/* Up and Down: the nearest place (by its middle) on the row above or below, a chip for a chip and a gap for a gap when it is
   a tie. Down from the last row opens an empty line below it, once, to go on writing there (with Shift it selects to the end). */
static void chip_vertical(Desk *d, int n, int cur, int dir, int mods) {
  Editor *e = ed(d);
  int row = chip_buf[cur].row + dir, mid = (chip_buf[cur].x0 + chip_buf[cur].x1) / 2, best = -1, best_d = 0;
  for (int i = 0; i < n; i++) {
    if (chip_buf[i].row != row) continue;
    int dist = abs((chip_buf[i].x0 + chip_buf[i].x1) / 2 - mid) * 2 + (chip_buf[i].chip != chip_buf[cur].chip);
    if (best < 0 || dist < best_d) {
      best = i;
      best_d = dist;
    }
  }
  if (best < 0 && dir < 0) best = 0; /* above the first row: its start */
  if (best >= 0) {
    if (mods & MOD_SHIFT) {
      move_to(d, chip_buf[best].pos, mods, 1);
      e->chip_on = 0;
    } else chip_go(d, &chip_buf[best]);
    return;
  }
  int len = txt_len(d);
  if (mods & MOD_SHIFT) {
    move_to(d, len, mods, 1);
    e->chip_on = 0;
  } /* select down to the end, and add no line */
  else if (len > 0 && txt(d)[len - 1] != '\n') {
    begin_edit(d, 0);
    e->cursor = len;
    e->anchor = -1;
    insert_raw(d, "\n", 1);
    e->chip_on = 0;
    e->typing = 0;
  }
}

/* The arrows, with the chips. Returns 1 if the key was one of them. */
static int chip_key(Desk *d, int key, int mods) {
  int cur, n = chips(d, &cur);
  switch (key) {
  case KEY_LEFT:
  case KEY_RIGHT: chip_horizontal(d, n, cur, key == KEY_RIGHT ? 1 : -1, mods); return 1;
  case KEY_UP:
  case KEY_DOWN: chip_vertical(d, n, cur, key == KEY_DOWN ? 1 : -1, mods); return 1;
  default: return 0;
  }
}

/* Delete the whole word before the cursor (Ctrl+Backspace; the handheld's B, and Y in the palette), as one undo step.
   1) A selection: just that.
   2) The cursor inside a word (only the desktop puts it there): the whole word goes, not just the part on the left.
   3) The cursor at the start of a line, with only spaces before it: join this line onto the one above, with one space
      between the two words that meet, so they do not run together.
   4) Otherwise the word and the spaces before it; at the start of a line, the spaces after it too. */
static void delete_word(Desk *d) {
  Editor *e = ed(d);
  begin_edit(d, 0);
  if (delete_selection(d)) return; /* 1) */
  const char *t = txt(d);
  int b = e->cursor;
  if (b > 0 && !blank_ch(t[b - 1]))
    while (!blank_ch(t[b])) b++; /* 2) */
  int a = b;
  while (a > 0 && t[a - 1] == ' ') a--;
  if (a > 0 && t[a - 1] == '\n') { /* 3) only blanks between the line start and the cursor */
    delete_range(d, a - 1, b);
    if (a - 1 > 0 && !blank_ch(txt(d)[a - 2]) && !blank_ch(txt(d)[a - 1])) {
      insert_raw(d, " ", 1);
      e->cursor = a - 1;
    }
  } else { /* 4) */
    while (a > 0 && !blank_ch(t[a - 1])) a--;
    while (a > 0 && t[a - 1] == ' ') a--;
    delete_range(d, a, b);
    if (a == 0 || txt(d)[a - 1] == '\n')
      while (txt(d)[a] == ' ') delete_range(d, a, a + 1);
  }
  e->want_col = e->cursor - line_start(txt(d), e->cursor);
}

void desk_editor_snap(Desk *d) {
  Editor *e = ed(d);
  const char *t = txt(d);
  int c = e->cursor;
  if (c > 0 && !blank_ch(t[c - 1]))
    while (!is_stop(t, c)) c++; /* inside a word: to its end */
  else
    while (!is_stop(t, c)) c--; /* among spaces: back to the word before */
  e->cursor = c;
  e->anchor = -1;
  e->chip_on = 0;
}

/* B on the chips. A selection goes first (delete_word does that); then the chip the cursor is on, or the one on the left of
   the gap it is in, taken out with the spaces before it (and at a line start, the ones after it); the cursor is left in the
   gap where it was. At the start of a line there is no chip on its left: delete_word joins the line to the one above. */
static int chip_remove(Desk *d, int start, int len) {
  const char *t = txt(d);
  int a = start, b = start + len;
  while (a > 0 && t[a - 1] == ' ') a--;
  if (a == 0 || t[a - 1] == '\n')
    while (t[b] == ' ') b++;
  delete_range(d, a, b);
  return a;
}

static void chip_delete(Desk *d) {
  Editor *e = ed(d);
  int cur, n = chips(d, &cur), a, b;
  if (!selection(d, &a, &b))
    for (int i = 0; i < n; i++)
      if (chip_buf[i].chip && chip_buf[i].pos == e->cursor) {
        begin_edit(d, 0);
        chip_remove(d, chip_buf[i].start, chip_buf[i].len);
        e->chip_on = 0;
        return;
      }
  delete_word(d);
  e->chip_on = 0;
}

int desk_editor_chip(Desk *d, int *start, int *len) {
  if (!desk_buttons(d)) return 0;
  int cur;
  chips(d, &cur);
  if (!chip_buf[cur].chip) return 0;
  *start = chip_buf[cur].start;
  *len = chip_buf[cur].len;
  return 1;
}

/* A word in place of the selected chip, as one undo step. The cursor is left in the gap after the new word, so the next word
   is added after it rather than replacing it again (to change it again, step back onto it). */
int desk_editor_replace(Desk *d, const char *word) {
  int start, len, n = (int)strlen(word);
  if (!desk_editor_chip(d, &start, &len)) return 0;
  if (txt_len(d) - len + n >= BLOCK_SRC_MAX - 1) {
    desk_say(d, "BLOCK TEXT IS FULL");
    return 1;
  }
  begin_edit(d, 0);
  delete_range(d, start, start + len);
  insert_raw(d, word, n);
  ed(d)->chip_on = 0;
  return 1;
}

/* A finger (or the mouse) at picture pixel x, y. On the block cells at the top it picks that block; on a FIRED BY cell it toggles
   that source. The rest is the handheld's and tablet's chips: on a chip, it selects the chip (and on the chip already selected,
   it moves to the gap after it, the only way to reach a gap that is a few pixels wide); anywhere else on a row, the nearest
   gap on it. */
void desk_editor_tap(Desk *d, int x, int y) {
  Editor *e = ed(d);
  /* the block cells: the whole band is the target, not just the small cells */
  if (e->grid_pitch > 0 && x >= e->grid_x && y >= e->grid_y && y < e->grid_y + e->grid_h) {
    int b = (x - e->grid_x) / e->grid_pitch;
    if (b < NUM_BLOCKS) switch_block(d, b - e->blk);
    return;
  }
  /* FIRED BY: a cell toggles its source, the register bit the Ctrl+B pop-up writes */
  for (int i = 0; i < TRIG_SOURCES_MAX && i < TRIG_SOURCE_COUNT; i++) {
    const Hit *h = &e->fire[i];
    if (h->w && x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h) {
      trigpick_toggle_block(d, i, e->blk);
      return;
    }
  }
  if (!desk_buttons(d)) return;
  if (e->chip_pitch <= 0 || x < e->chip_x || y < e->chip_y) return;
  int row = (y - e->chip_y) / e->chip_pitch;
  if (row >= e->chip_vis) return;
  row += e->chip_top;
  x -= e->chip_x;
  int cur, n = chips(d, &cur), best = -1, best_d = 0;
  for (int i = 0; i < n; i++) {
    if (chip_buf[i].row != row) continue;
    if (chip_buf[i].chip && x >= chip_buf[i].x0 && x < chip_buf[i].x1) {
      chip_go(d, &chip_buf[i == cur ? i + 1 : i]);
      return;
    }
    int dist = abs((chip_buf[i].x0 + chip_buf[i].x1) / 2 - x);
    if (!chip_buf[i].chip && (best < 0 || dist < best_d)) {
      best = i;
      best_d = dist;
    }
  }
  if (best >= 0) chip_go(d, &chip_buf[best]);
}

static void newline(Desk *d) {
  const char *t = txt(d);
  if (desk_buttons(d)) {
    /* The handheld has no typing, so a line break is made by standing on the gap between two words (D-pad) and choosing New line.
       The gap IS the break: the spaces around the cursor go, so the next line does not start with a stray space. */
    begin_edit(d, 0);
    delete_selection(d);
    int c = ed(d)->cursor;
    while (c > 0 && txt(d)[c - 1] == ' ') {
      delete_range(d, c - 1, c);
      c--;
    }
    while (txt(d)[c] == ' ') delete_range(d, c, c + 1);
    insert_raw(d, "\n", 1);
    ed(d)->want_col = 0;
    return;
  }
  int ls = line_start(t, ed(d)->cursor), ind = 0;
  while (t[ls + ind] == ' ' && ls + ind < ed(d)->cursor) ind++; /* keep the previous line's indentation */
  char buf[64] = "\n";
  if (ind > 60) ind = 60;
  memset(buf + 1, ' ', (size_t)ind);
  begin_edit(d, 0);
  insert_raw(d, buf, 1 + ind);
  ed(d)->want_col = ind;
}

void tab_editor_key(Desk *d, int key, int mods) {
  Editor *e = ed(d);
  e->last_key_ms = d->now_ms;
  /* Up, Down and Enter belong to the completion popup while it shows (steps 1 and 2 below); any other key
     except Tab ends a cycle and puts the highlight back on the first choice. */
  char pfx[16];
  int pstart, plen;
  const char *pcand[MAX_CAND];
  int popup = 0;
  if (!(mods & (MOD_CTRL | MOD_ALT)) && (key == KEY_UP || key == KEY_DOWN || key == KEY_ENTER))
    popup = popup_cands(d, pfx, &pstart, &plen, pcand);
  if (popup && key == KEY_ENTER && !e->cycle && !e->picked)
    popup = 0;                          /* Enter means a newline until you have chosen a word */
  if (key != KEY_ESC) e->popup_off = 0; /* Esc hides the popup until the next key */
  if (!popup && !(key == KEY_TAB && !(mods & (MOD_CTRL | MOD_ALT)))) {
    e->cycle = 0;
    e->pick = 0;
    e->picked = 0;
  }
  if (popup) {
    if (key ==
        KEY_ENTER) { /* 1) Enter takes the highlighted word; if Tab or Up/Down has put it there already, it just stays */
      if (!e->cycle) insert_candidate(d, e->pick % popup);
      e->cycle = 0;
      e->pick = 0;
      e->picked = 0;
    } else { /* 2) Up and Down move the highlight; once a word is in the text, they swap it */
      int step = key == KEY_DOWN ? 1 : popup - 1;
      if (e->cycle) insert_candidate(d, (e->cycle_idx + step) % popup);
      else {
        e->pick = (e->pick + step) % popup;
        e->picked = 1;
      }
    }
    e->want_col = e->cursor - chunk_start(txt(d), e->cursor, imax(e->width, 8));
    return;
  }

  if (mods & (MOD_CTRL | MOD_ALT)) { /* chords */
    const char *t = txt(d);
    switch (key) {
    case 'a': move_to(d, line_start(t, e->cursor), mods, 0); break;
    case 'e': move_to(d, line_end(t, e->cursor), mods, 0); break;
    case 'z':
      if (mods & MOD_SHIFT) redo(d);
      else undo(d);
      break;
    case 'y': redo(d); break;
    case 'c': copy_selection(d, 0); break;
    case 'x': copy_selection(d, 1); break;
    case 'v': paste(d); break;
    case 'k': { /* delete to the end of the line (or the line break itself) */
      int le = line_end(t, e->cursor);
      begin_edit(d, 0);
      delete_range(d, e->cursor, t[le] && le == e->cursor ? le + 1 : le);
      break;
    }
    case '/': toggle_comment(d); break;
    case KEY_BACKSPACE:
      if (desk_buttons(d)) chip_delete(d);
      else delete_word(d);
      break; /* the whole word before the cursor */
    case KEY_ENTER: apply_block(d); break;
    case 'r': /* apply, then run once: one key to hear what you typed */
      apply_block(d);
      if (d->synth->vm.blocks[e->blk].c.ok) {
        vm_run_block(&d->synth->vm, e->blk);
        desk_say(d, "APPLIED AND RAN");
      }
      break; /* a compile error: apply_block has shown it, and nothing runs */
    case ',': switch_block(d, -1); break;
    case '.': switch_block(d, 1); break;
    case 'b': trigpick_open_block(d, e->blk); break; /* which sources trigger this block */
    default: break;
    }
    return;
  }

  if (desk_buttons(d) && chip_key(d, key, mods)) return; /* the arrows move between chips */
  int c = e->cursor, len = txt_len(d);
  switch (key) {
  case KEY_LEFT: move_to(d, c > 0 ? c - 1 : 0, mods, 0); break;
  case KEY_RIGHT: move_to(d, c < len ? c + 1 : len, mods, 0); break;
  case KEY_UP: move_vertical(d, -1, mods); break;
  case KEY_DOWN: move_vertical(d, 1, mods); break;
  case KEY_ENTER:
    newline(d);
    e->chip_on = 0;
    break;
  case KEY_BACKSPACE:
    begin_edit(d, 0);
    if (!delete_selection(d) && c > 0) delete_range(d, c - 1, c);
    e->want_col = e->cursor - chunk_start(txt(d), e->cursor, imax(e->width, 8));
    break;
  case KEY_DELETE:
    begin_edit(d, 0);
    if (!delete_selection(d) && c < len) delete_range(d, c, c + 1);
    break;
  case KEY_TAB:
    complete(d);
    e->want_col = e->cursor - chunk_start(txt(d), e->cursor, imax(e->width, 8));
    break;
  case KEY_ESC:
    e->anchor = -1;
    e->popup_off = 1;
    break;
  default: break;
  }
}

void tab_editor_text(Desk *d, int ch) {
  Editor *e = ed(d);
  if (ch == '[' || ch == ']') {
    switch_block(d, ch == ']' ? 1 : -1);
    return;
  } /* the same keys that change a sub-page in every tab; so a bracket cannot be typed here */
  e->last_key_ms = d->now_ms;
  e->cycle = 0;
  e->pick = 0;
  e->picked = 0;
  e->popup_off = 0;
  char c = (char)ch;
  begin_edit(d, 1);
  insert_raw(d, &c, 1);
  e->want_col = e->cursor - chunk_start(txt(d), e->cursor, imax(e->width, 8));
}

/* ---------------------------------------------------------------- drawing

   The page is built from the toolkit (ui.c):

     BLOCKS ........................ 38/128 - changed       sixteen cells, the block being edited filled
     [0][1][2]...[F]                                          a square top right: unapplied changes; the cell's ground pulses: it just ran
      1  \ a comment                                         the code: line numbers and comments dim, register names underlined,
      2  1 PITCH !                                           the word under the cursor inverted, a word that will not compile boxed
     (!) the alert, when the block will not compile or halted
     TRIGGER ....................
     FIRED BY:  [P0][P1][P2][P3][CA][LZ][KB][PAD0]...        the trigger sources that fire this block; a tap toggles one

   The handheld has no group headings, and draws the code as chips (words in small boxes) instead of plain text. */

/* How a character of code is drawn: plain, a comment (dim), or a register name (underlined). */
enum { ST_PLAIN, ST_COMMENT, ST_REG, ST_NUM };

/* The style of every character of one line. */
static void style_line(const char *t, int ls, int le, unsigned char *out, int max) {
  int i = ls;
  while (i < le) {
    int k = i - ls;
    if (t[i] == ' ') {
      if (k < max) out[k] = ST_PLAIN;
      i++;
      continue;
    }
    int j = i;
    if (t[i] == '\\') { /* a comment runs to the end of the line */
      for (; j < le; j++)
        if (j - ls < max) out[j - ls] = ST_COMMENT;
      return;
    }
    char tok[32];
    int n = 0;
    for (; j < le && t[j] != ' '; j++)
      if (n < 31) tok[n++] = t[j];
    tok[n] = '\0';
    int kind = regview_token_kind(tok);
    int st = kind == TOK_REG                       ? ST_REG
             : kind == TOK_NUM || kind == TOK_NOTE ? ST_NUM
                                                   : ST_PLAIN; /* numbers and notes take the middle shade */
    for (; i < j; i++)
      if (i - ls < max) out[i - ls] = (unsigned char)st;
  }
}

#define BLINK_MS 250 /* the cursor is on for this long, then off for as long: two flashes a second */

/* Is the blinking cursor on just now? The blink is timed from the last key, so each key press starts it again from "on": the
   cursor shows at once where it has moved to, and then goes on blinking at the same rate. */
static int cursor_lit(Desk *d) { return (long)((d->now_ms - ed(d)->last_key_ms) / BLINK_MS) % 2 == 0; }

/* The word the cursor is in (or just after) as [*a, *b). Returns 0 if the cursor is on a space, or in a comment (a backslash
   earlier on the same line starts one). */
static int word_span(const char *t, int c, int *a, int *b) {
  int ls = line_start(t, c);
  for (int i = ls; i < c; i++)
    if (t[i] == '\\') return 0;
  int x = c, y = c;
  while (x > ls && !isspace((unsigned char)t[x - 1])) x--;
  while (t[y] && !isspace((unsigned char)t[y])) y++;
  if (x == y) return 0;
  *a = x;
  *b = y;
  return 1;
}

/* The word under the cursor, copied into out. Returns 0 if there is none. */
static int word_under_cursor(const char *t, int c, char *out, int cap) {
  int a, b;
  if (!word_span(t, c, &a, &b) || b - a >= cap) return 0;
  memcpy(out, t + a, (size_t)(b - a));
  out[b - a] = '\0';
  return 1;
}

/* A register's value now, for the help line: "CUTOFF = 342Hz", "P3 = 5 in B2". The private registers P0..P15 are read
   from the block being edited (each block has its own); a parameter is shown in its units, as CTRL shows it; anything
   else as a plain number. Returns 0 for a register that cannot be read (GATE, CASTEP and the other write-only ones). */
static int reg_value(Desk *d, int a, char *out, size_t n) {
  if (a >= REG_P0 && a <= REG_P15) {
    snprintf(out, n, "%d in B%X", d->synth->priv[d->ed.blk][a - REG_P0], d->ed.blk);
    return 1;
  }
  if (a == REG_CTR) {
    snprintf(out, n, "%d in B%X", d->synth->vm.blocks[d->ed.blk].runs, d->ed.blk);
    return 1;
  }
  for (int k = 0; k < d->nregs; k++) {
    if (d->regs[k].addr != a) continue;
    if (d->regs[k].wo) return 0;
    int v = regview_read(d->synth, a);
    if (d->synth->param_index[a] >= 0 && a != REG_GATE) regview_fmt_param(out, n, a, v);
    else if (!regview_fmt_device(out, n, d->synth, a, v)) snprintf(out, n, "%d", v);
    return 1;
  }
  return 0;
}

/* A line about the word under the cursor, for the status line: "CUTOFF 2.1k: Filter cutoff ..." for a register (its value
   now, so a counter kept in P0 can be watched by standing on it), "SCALE ( index scale -- pitch ): what it does" for an operation (its stack
   picture and sentence, from core/words.c). Drawn every frame, so the value is live. Returns 0 if the word is neither. */
static int word_help(Desk *d, const char *t, int c, char *out, int cap) {
  char w[32], val[64];
  out[0] = '\0';
  if (!word_under_cursor(t, c, w, sizeof w)) return 0;
  for (int i = 0; i < WORD_COUNT; i++)
    if (!strcasecmp(w, WORD_TABLE[i].name)) {
      /* "DUP ( a -- a a ): copy the top". The handheld's status row (not the tablet's) is short (about 38 characters before the CPU meter): if the
         stack picture and the sentence do not both fit, the sentence wins, as "DUP: copy the top". */
      int room = d->handheld && !d->tablet ? 38 : cap;
      snprintf(out, (size_t)cap, "%s %s: %s", WORD_TABLE[i].name, WORD_TABLE[i].stack, WORD_TABLE[i].text);
      if ((int)strlen(out) > room) snprintf(out, (size_t)cap, "%s: %s", WORD_TABLE[i].name, WORD_TABLE[i].text);
      return 1;
    }
  for (int i = 0; i < NAME_COUNT; i++)
    if (!strcasecmp(w, NAME_TABLE[i].name)) {
      if (!reg_value(d, NAME_TABLE[i].addr, val, sizeof val)) val[0] = '\0';
      snprintf(out, (size_t)cap, "%s%s%s: %s", NAME_TABLE[i].name, val[0] ? " " : "", val, regview_help(NAME_TABLE[i].name));
      return 1;
    }
  return 0;
}

/* The block as chips (the handheld and the tablet), in area. Each is a small outlined box with its word (a comment is dim and
   cut short with ".."); the selected chip is filled, a selection is on the panel shade, the chip that would not compile (bad_s)
   has a box round it. The gap cursor is a bar of the ink, blinking like the text cursor. */
static void draw_chips(Desk *d, UiPage *p, UiRect a, int focused, int bad_s) {
  Editor *e = ed(d);
  const char *t = txt(d);
  int s = d->scale, h = chip_h(s), pitch = h + 2 * s;
  int vis = imax(1, a.h / pitch);
  e->chip_w = a.w;
  e->chip_x = a.x;
  e->chip_y = a.y;
  e->chip_pitch = pitch;
  e->chip_vis = vis; /* where they are, for Up, Down and a tap */
  int cur, n = chips(d, &cur), last_row = chip_buf[n - 1].row, sa = 0, sb = 0, has_sel = selection(d, &sa, &sb);
  /* 1) scroll so the cursor's row shows */
  if (chip_buf[cur].row < e->chip_top) e->chip_top = chip_buf[cur].row;
  if (chip_buf[cur].row >= e->chip_top + vis) e->chip_top = chip_buf[cur].row - vis + 1;
  e->cur_y = a.y + (chip_buf[cur].row - e->chip_top) * pitch; /* (the F3 palette keeps clear of it) */
  /* 2) each chip */
  for (int i = 0; i < n; i++) {
    const ChipItem *c = &chip_buf[i];
    int r = c->row - e->chip_top;
    if (!c->chip || r < 0 || r >= vis) continue;
    int sel = i == cur && focused, bad = c->start == bad_s;
    int comment = t[c->start] == '\\';
    int state = sel ? UI_SEL : comment ? UI_OFF : UI_PLAIN;
    if (!sel && has_sel && c->start >= sa && c->pos <= sb) state |= UI_SHADE;
    UiRect box = {a.x + c->x0, a.y + r * pitch, c->x1 - c->x0, h};
    char word[BLOCK_SRC_MAX + 3];
    int room = (box.w - 2 * CHIP_PAD * s - 2 + s) / p->cw, show = imin(c->len, BLOCK_SRC_MAX);
    memcpy(word, t + c->start, (size_t)show);
    word[show] = '\0';
    if (show > room) { /* too long for the chip: cut, and say so with two dots */
      show = imax(room - 2, 0);
      snprintf(word, sizeof word, "%.*s..", show, t + c->start);
    }
    ui_chip(p, box, word, state | (!comment && regview_token_kind(word) >= TOK_NOTE && !(show > room) ? UI_MIDTEXT : 0));
    if (bad) {
      UiRect o = {box.x - s, box.y - s, box.w + 2 * s, box.h + 2 * s};
      ui_box(p, o);
    }
  }
  /* 3) the gap cursor: a bar 2 pixels (times the scale) wide, as tall as a chip and a pixel scale more either side */
  int r = chip_buf[cur].row - e->chip_top;
  if (!chip_buf[cur].chip && focused && cursor_lit(d))
    gfx_fill(&d->cv, a.x + chip_buf[cur].x0 + s, a.y + r * pitch - s, 2 * s, h + 2 * s, gfx_colour(COL_FG));
  /* 4) a scroll bar when the rows do not all fit */
  if (last_row + 1 > vis)
    ui_scrollbar(p, a.x + a.w + p->cw - ui_scrollbar_w(p), a.y, vis * pitch, e->chip_top, vis, last_row + 1);
}

/* The block as plain text (no line numbers) and a character cursor (the desktop, or the tablet while a keyboard types), in
   area. bad_s is where the word to flag starts, or -1. *cx and *cy get the cursor's column and row on screen, for the
   completion pop-up (draw_completion), which is drawn last so nothing covers it. */
static void draw_text(Desk *d, UiPage *p, UiRect a, int focused, int bad_s, int *cx, int *cy) {
  Editor *e = ed(d);
  const char *t = txt(d);
  int lh = p->ch, gut = 0, tx0 = a.x + gut; /* the code starts at the left edge: no line numbers */
  int vis_rows = imax(1, a.h / lh), vis_cols = imax(8, (a.w - gut) / p->cw);

  /* 1. where the cursor is on screen. Lines wrap every `vis_cols` characters (see chunk_start). */
  e->width = vis_cols;
  int cur_row = 0; /* screen rows above the cursor */
  for (int ls = 0; ls <= e->cursor;) {
    int le = line_end(t, ls);
    if (e->cursor <= le) {
      cur_row += (e->cursor - ls) / vis_cols;
      break;
    }
    cur_row += (le - ls) / vis_cols + 1;
    ls = le + 1;
  }
  int cur_col = (e->cursor - line_start(t, e->cursor)) % vis_cols;
  if (cur_row < e->top) e->top = cur_row;
  if (cur_row >= e->top + vis_rows) e->top = cur_row - vis_rows + 1;

  /* 2. what is marked: the word to flag (bad_s: where it starts), the word under the cursor (inverted), a selection (inverted) */
  int bad_e = -1;
  if (bad_s >= 0) {
    bad_e = bad_s;
    while (t[bad_e] && !isspace((unsigned char)t[bad_e]) && t[bad_e] != '\\') bad_e++;
  }
  int sa = 0, sb = 0, has_sel = selection(d, &sa, &sb);
  int wa = -1, wb = -1;
  if (focused && !has_sel && !word_span(t, e->cursor, &wa, &wb)) wa = wb = -1;
  if (e->cursor == wb) wa = wb = -1; /* just after the word is not on it (word_span counts it, for the status line's help) */
  /* while Tab or Up/Down is cycling through the popup, the word it put in the text is still a choice, not settled text: it is boxed */
  int pick_s = -1, pick_e = -1;
  if (focused && e->cycle) {
    char pp[16];
    int ps, pl;
    const char *pc[MAX_CAND];
    if (popup_cands(d, pp, &ps, &pl, pc) > 0) {
      pick_s = e->cycle_start;
      pick_e = pick_s + e->cycle_len;
      if (pick_e > pick_s && t[pick_e - 1] == ' ') pick_e--; /* the space Tab added after the word is not part of it */
    }
  }

  /* 3. the text, one screen row (chunk) at a time */
  int row = 0, ls = 0;
  for (;;) {
    int le = line_end(t, ls);
    unsigned char styles[BLOCK_SRC_MAX];
    memset(styles, ST_PLAIN, sizeof styles);
    style_line(t, ls, le, styles, BLOCK_SRC_MAX);
    for (int cs = ls;; cs += vis_cols, row++) {
      int sr = row - e->top, y = a.y + sr * lh;
      if (sr >= 0 && sr < vis_rows) {
        for (int x = 0; x < vis_cols && cs + x < le; x++) {
          int ci = cs + x;
          int inv = (has_sel && ci >= sa && ci < sb) || (ci >= wa && ci < wb);
          char ch[2] = {t[ci], '\0'};
          int st = styles[ci - ls];
          ui_glyphs(p, tx0 + x * p->cw, y, lh, ch,
                    inv                ? UI_T_INVERT
                    : st == ST_COMMENT ? UI_T_DIM
                    : st == ST_NUM     ? UI_T_MID
                                       : UI_T_PLAIN);
          if (st == ST_REG) ui_underline(p, tx0 + x * p->cw, y, lh, 1);
        }
        /* a box round a word that will not compile, and round the choice Tab has put in: the part of it on this row */
        for (int k = 0; k < 2; k++) {
          int from = k ? pick_s : bad_s, to = k ? pick_e : bad_e;
          int f = imax(from, cs), g = imin(to, imin(cs + vis_cols, le));
          if (from >= 0 && g > f) {
            UiRect b = {tx0 + (f - cs) * p->cw - p->s, y, (g - f) * p->cw + 2 * p->s, lh};
            ui_box(p, b);
          }
        }
      }
      if (cs + vis_cols > le) {
        row++;
        break;
      } /* that was the line's last chunk */
    }
    if (!t[le] || row >= e->top + vis_rows) break;
    ls = le + 1;
  }

  /* 4. the cursor: a block that blinks (cursor_lit). In an unfocused tile it is an outline. On the inverted word, or in a selection, it is the other way round, so it still shows. */
  *cx = cur_col;
  *cy = cur_row - e->top;
  e->cur_y = *cy >= 0 && *cy < vis_rows ? a.y + *cy * lh : -1;
  if (*cy >= 0 && *cy < vis_rows && cursor_lit(d)) {
    int x = tx0 + cur_col * p->cw, y = a.y + *cy * lh;
    char ch[2] = {t[e->cursor] && t[e->cursor] != '\n' ? t[e->cursor] : ' ', '\0'};
    if (focused) {
      int on_ink = (e->cursor >= wa && e->cursor < wb) || (has_sel && e->cursor >= sa && e->cursor < sb);
      /* a plain letter paints no ground of its own, so the ink under it has to be cleared first */
      if (on_ink) gfx_fill(&d->cv, x, y, p->cw, lh, gfx_colour(COL_BG));
      ui_glyphs(p, x, y, lh, ch, on_ink ? UI_T_PLAIN : UI_T_INVERT);
    } else {
      UiRect b = {x, y, p->cw, lh};
      ui_box(p, b);
    }
  }
}

/* The completion pop-up (desktop), under the word being typed (above it if there is no room below). */
static void draw_completion(Desk *d, UiPage *p, UiRect a, int cx, int cy) {
  Editor *e = ed(d);
  char prefix[16];
  int wstart, wlen;
  const char *cand[MAX_CAND];
  int n = popup_cands(d, prefix, &wstart, &wlen, cand);
  if (n <= 0 || cy < 0) return;
  int lh = p->ch, gut = 4 * p->cw, shown = imin(n, POPUP_ROWS);
  int next =
      e->cycle ? e->cycle_idx : e->pick % n; /* highlight the word now in the editor, or the one Tab or Enter will insert */
  int first = next >= shown ? next - shown + 1 : 0, width = 0;
  for (int i = 0; i < n; i++) width = imax(width, (int)strlen(cand[i]));
  UiRect r = {a.x + gut + (cx - wlen) * p->cw - 4 * p->s, a.y + (cy + 1) * lh, (width + 2) * p->cw + 4 * p->s,
              ui_popup_h(p, shown)};
  if (r.y + r.h > a.y + a.h) r.y = a.y + cy * lh - r.h;
  if (r.x + r.w > a.x + a.w) r.x = a.x + a.w - r.w;
  if (r.x < a.x) r.x = a.x;
  if (r.y < a.y) return;
  ui_popup(p, r, &cand[first], shown, next - first);
}

void tab_editor_draw(Desk *d, View *v) {
  Editor *e = ed(d);
  const char *t = txt(d);
  const Block *blk = &d->synth->vm.blocks[e->blk];
  e->cursor = imin(e->cursor, txt_len(d));

  /* 1. whether the text would compile (the trial compile changes nothing until the user applies), and the word to flag: the
        token that will not compile, or (when the text is as applied) the one that halted the block */
  Compiled tmp;
  vm_compile(&tmp, t, BLOCK_SLOTS);
  int dirty = strcmp(t, blk->src) != 0, bad_s = -1;
  /* The word being typed is not an error yet: "du" will become "dup". While the cursor is in or at the end of the
     token that will not compile, show nothing; a space (or moving away) completes the word and the error appears. */
  int typing = 0;
  if (!tmp.ok && tmp.err_pos >= 0 && tmp.err_pos <= e->cursor) {
    int end = tmp.err_pos;
    while (t[end] && t[end] != ' ' && t[end] != '\n' && t[end] != '\t') end++;
    typing = e->cursor <= end;
  }
  if (!tmp.ok && !typing) bad_s = tmp.err_pos;
  else if (blk->halted && !dirty && blk->fault_slot >= 0 && blk->fault_slot < blk->c.count)
    bad_s = blk->c.pos[blk->fault_slot];
  char why[80], alert[160];
  vm_fault_text(blk, why, sizeof why); /* e.g. "! needs 2, stack had 1" */
  alert[0] = '\0';
  if (blk->halted)
    snprintf(alert, sizeof alert, "HALTED: %s%s", why[0] ? why : vm_fault_name(blk->fault),
             dirty ? "" : " (apply to restart)");
  else if (!tmp.ok && !typing) snprintf(alert, sizeof alert, "%s", tmp.err);

  /* 2. the BLOCKS group: the code size and state, and the sixteen cells */
  UiPage p;
  ui_begin_view(&p, v);
  ui_columns(&p, 9, 0);
  if (!d->handheld) {
    char note[40];
    int slots = tmp.ok ? tmp.count : blk->c.count;
    if (!tmp.ok && !typing) snprintf(note, sizeof note, "will not compile");
    else if (!tmp.ok) snprintf(note, sizeof note, "typing...");
    else snprintf(note, sizeof note, dirty ? "%d/%d - changed" : "%d/%d", slots, BLOCK_SLOTS);
    ui_group(&p, "BLOCKS", note);
  }
  UiRect cells = ui_take(&p, p.ctl_h);
  unsigned changed = 0, fired = 0;
  for (int b = 0; b < NUM_BLOCKS; b++) {
    if (strcmp(e->text[b], d->synth->vm.blocks[b].src)) changed |= 1u << b;
    if (e->flash_at[b] > 0 && d->now_ms - e->flash_at[b] < FLASH_MS)
      fired |= 1u << b; /* it just ran: its cell pulses for a quarter of a second */
  }
  ui_blocks(&p, cells, NUM_BLOCKS, NULL, 1u << e->blk, -1);
  ui_block_marks(&p, cells, NUM_BLOCKS, 1u << e->blk, changed, fired);
  UiRect c0 = ui_block_cell(&p, cells, NUM_BLOCKS, NULL, 0), c1 = ui_block_cell(&p, cells, NUM_BLOCKS, NULL, 1);
  e->grid_x = c0.x;
  e->grid_y = cells.y;
  e->grid_pitch = c1.x - c0.x;
  e->grid_h = cells.h; /* for a tap (desk_editor_tap) */

  /* 3. room: the code takes what the alert (if any) and the TRIGGER group leave */
  int alert_h = alert[0] ? ui_alert_h(&p, alert) + 2 * p.s : 0; /* (ui_take leaves 2 pixels of air) */
  int trig_h = (d->handheld ? 0 : p.pitch + p.ch) + p.pitch;
  UiRect code = {p.x, p.y, p.w, p.bottom - p.y - alert_h - trig_h};
  if (code.h < 3 * p.ch) code.h = 3 * p.ch;
  int cx = 0, cy = -1;
  if (desk_buttons(d)) draw_chips(d, &p, code, v->focused, bad_s);
  else draw_text(d, &p, code, v->focused, bad_s, &cx, &cy);
  p.y = code.y + code.h;
  if (alert[0]) ui_alert(&p, alert);

  /* 4. the TRIGGER group: which trigger sources fire this block. Names as trigpick lists them, shortened (PAD0 to D0) if they
        would not fit. A tap toggles one; Ctrl+B opens the pop-up that edits the same registers. */
  if (!d->handheld) {
    ui_gap(&p);
    ui_group(&p, "TRIGGER", NULL);
  }
  static const char *const SHORT[TRIG_SOURCES_MAX] = {"P0", "P1", "P2", "P3", "CA", "LZ", "KB", "D0", "D1", "D2", "D3"};
  const char *full[TRIG_SOURCES_MAX];
  int nsrc = imin(TRIG_SOURCE_COUNT, TRIG_SOURCES_MAX);
  for (int i = 0; i < nsrc; i++) full[i] = TRIG_SOURCE_TABLE[i].name;
  UiRect fr = ui_row(&p, "FIRED BY", NULL, UI_PLAIN);
  const char *const *labels = ui_blocks_width(&p, nsrc, full) <= fr.w ? full : SHORT;
  ui_blocks(&p, fr, nsrc, labels, (unsigned)fez_block_sources(d->synth, e->blk), -1);
  memset(e->fire, 0, sizeof e->fire);
  for (int i = 0; i < nsrc; i++) {
    UiRect c = ui_block_cell(&p, fr, nsrc, labels, i);
    e->fire[i].x = c.x;
    e->fire[i].y = c.y;
    e->fire[i].w = c.w;
    e->fire[i].h = c.h;
  }

  /* 5. the completion pop-up, over everything; and the status line's help: the word under the cursor, or the block's fault */
  if (!desk_buttons(d) && v->focused) draw_completion(d, &p, code, cx, cy);
  static char help[200];
  if (!alert[0] && why[0] && !dirty)
    snprintf(help, sizeof help, "%s", why); /* it ran on, but something went wrong (until re-applied) */
  else if (!word_help(d, t, e->cursor, help, sizeof help)) help[0] = '\0';
  if (help[0]) desk_page_help(v, help);
}
