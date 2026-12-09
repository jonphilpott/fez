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
     [  ]  (plain)     previous / next block (also Ctrl+, and Ctrl+.)   Ctrl+1 to 4   toggle which pulsers run this block
     Note: [ and ] are not typed in the editor. They are the "previous / next page" keys of every tab, and no block needs them. */
#include "desk.h"
#include "words.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>           /* abs */
#include <string.h>
#include <strings.h>          /* strcasecmp: POSIX, and glibc hides it from <string.h> under -std=c99 */

#define MAX_CAND   64
#define POPUP_ROWS 6
#define FLASH_MS 250.0         /* how long a block's cell flashes after it runs */
#define HEADER_ROWS 2          /* screen rows taken by the block grid above the text */

/* ---------------------------------------------------------------- the text and the cursor */

static Editor *ed(Desk *d) { return &d->ed; }
static char *txt(Desk *d) { return d->ed.text[d->ed.blk]; }
static int txt_len(Desk *d) { return (int)strlen(txt(d)); }
static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

static int line_start(const char *t, int c) { while (c > 0 && t[c - 1] != '\n') c--; return c; }
static int line_end(const char *t, int c) { while (t[c] && t[c] != '\n') c++; return c; }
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
  *a = imin(e->anchor, e->cursor); *b = imax(e->anchor, e->cursor);
  return 1;
}

void desk_reload_editor(Desk *d) {
  Editor *e = ed(d);
  for (int b = 0; b < NUM_BLOCKS; b++) snprintf(e->text[b], BLOCK_SRC_MAX, "%s", d->synth->vm.blocks[b].src);
  e->cursor = 0; e->anchor = -1; e->top = 0; e->nundo = e->nredo = 0; e->typing = 0; e->cycle = 0;
  /* Every load passes here, so the MATRIX tab lets go of the old patch's routes here too. A pick list left open while
     adding a route (d->mtx.adding) would otherwise, on Esc, delete whatever route of the new patch sits in that row. */
  d->mtx.mode = MTX_NORMAL; d->mtx.adding = 0; d->mtx.row = 0; d->mtx.cell = 0;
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

static void snap_save(Desk *d, EdSnap *s) { snprintf(s->text, BLOCK_SRC_MAX, "%s", txt(d)); s->cursor = ed(d)->cursor; }
static void snap_load(Desk *d, const EdSnap *s) {
  snprintf(txt(d), BLOCK_SRC_MAX, "%s", s->text);
  ed(d)->cursor = imin(s->cursor, txt_len(d)); ed(d)->anchor = -1;
}

static void stack_push(Desk *d, EdSnap *stack, int *n) {
  if (*n == ED_UNDO) { memmove(&stack[0], &stack[1], sizeof(EdSnap) * (ED_UNDO - 1)); (*n)--; }
  snap_save(d, &stack[(*n)++]);
}

/* Call before every change. Consecutive typed characters share one undo step; anything else gets its own. */
static void begin_edit(Desk *d, int is_typing) {
  Editor *e = ed(d);
  if (!(is_typing && e->typing)) stack_push(d, e->undo, &e->nundo);
  e->typing = is_typing; e->nredo = 0;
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
  ed(d)->cursor = a; ed(d)->anchor = -1;
}

static int delete_selection(Desk *d) {
  int a, b;
  if (!selection(d, &a, &b)) return 0;
  delete_range(d, a, b);
  return 1;
}

/* Insert n characters at the cursor (replacing the selection). Refuses if the block's text would not fit. */
static void insert_raw(Desk *d, const char *s, int n) {
  delete_selection(d);
  char *t = txt(d);
  int len = txt_len(d), c = ed(d)->cursor;
  if (len + n >= BLOCK_SRC_MAX - 1) { desk_say(d, "BLOCK TEXT IS FULL"); return; }
  memmove(t + c + n, t + c, (size_t)(len - c + 1));
  memcpy(t + c, s, (size_t)n);
  ed(d)->cursor = c + n; ed(d)->anchor = -1;
}

/* ---------------------------------------------------------------- completion */

static int prefix_nocase(const char *word, const char *prefix, int plen) {
  for (int i = 0; i < plen; i++) if (!word[i] || toupper((unsigned char)word[i]) != toupper((unsigned char)prefix[i])) return 0;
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
    if (prefix_nocase(NAME_TABLE[i].name, prefix, plen) && (int)strlen(NAME_TABLE[i].name) > plen) out[n++] = NAME_TABLE[i].name;
  return n;
}

static int in_comment(const char *t, int pos) {
  for (int i = line_start(t, pos); i < pos; i++) if (t[i] == '\\') return 1;
  return 0;
}

/* The word being completed: its prefix, where it starts, and how long it is now. Returns 0 if there is no word
   to complete (a selection, the middle of a word, a comment). When Tab is already cycling, it is the original
   prefix and the candidate inserted last. */
static int current_word(Desk *d, char *prefix, int *start, int *cur_len) {
  Editor *e = ed(d);
  if (e->cycle) { snprintf(prefix, 16, "%s", e->cycle_prefix); *start = e->cycle_start; *cur_len = e->cycle_len; return 1; }
  const char *t = txt(d);
  int c = e->cursor, s = c;
  if (e->anchor >= 0 && e->anchor != c) return 0;
  if (t[c] && !isspace((unsigned char)t[c])) return 0;
  while (s > 0 && !isspace((unsigned char)t[s - 1])) s--;
  if (c - s < 1 || c - s > 15 || in_comment(t, s)) return 0;
  memcpy(prefix, t + s, (size_t)(c - s)); prefix[c - s] = '\0';
  *start = s; *cur_len = c - s;
  return 1;
}

/* The candidates the popup is showing, or 0 if it is hidden. Desktop only: the handheld's word cursor always sits after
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
  char prefix[16]; int start, cur_len;
  const char *cand[MAX_CAND];
  current_word(d, prefix, &start, &cur_len);
  build_candidates(prefix, cand);
  begin_edit(d, 0);
  delete_range(d, start, start + cur_len);
  insert_raw(d, cand[idx], (int)strlen(cand[idx]));
  int added = (int)strlen(cand[idx]);
  if (txt(d)[e->cursor] != ' ') { insert_raw(d, " ", 1); added++; }    /* no second space if one follows already */
  snprintf(e->cycle_prefix, sizeof e->cycle_prefix, "%s", prefix);
  e->cycle = 1; e->cycle_idx = idx; e->cycle_start = start; e->cycle_len = added;
}

/* Tab: insert the highlighted candidate (the first, unless Up or Down moved the highlight). Pressing Tab again swaps
   the word for the next one. With nothing to complete, Tab indents. */
static void complete(Desk *d) {
  Editor *e = ed(d);
  char prefix[16]; int start, cur_len;
  const char *cand[MAX_CAND];
  int n = popup_cands(d, prefix, &start, &cur_len, cand);
  if (n == 0) { begin_edit(d, 0); insert_raw(d, "  ", 2); return; }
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
  e->cursor = 0; e->anchor = -1; e->top = 0; e->nundo = e->nredo = 0; e->typing = 0; e->cycle = 0;
}

static void copy_selection(Desk *d, int cut) {
  int a, b;
  if (!selection(d, &a, &b)) return;
  char buf[BLOCK_SRC_MAX];
  snprintf(buf, sizeof buf, "%.*s", b - a, txt(d) + a);
  if (d->clip_set) d->clip_set(buf);
  if (cut) { begin_edit(d, 0); delete_range(d, a, b); }
}

static void paste(Desk *d) {
  char raw[BLOCK_SRC_MAX], clean[BLOCK_SRC_MAX];
  if (!d->clip_get || d->clip_get(raw, sizeof raw) <= 0) return;
  int n = 0;
  for (const char *p = raw; *p && n < BLOCK_SRC_MAX - 3; p++) {         /* keep printable ASCII and newlines; a tab becomes two spaces */
    if (*p == '\t') { clean[n++] = ' '; clean[n++] = ' '; }
    else if (*p == '\n' || (*p >= 32 && *p < 127)) clean[n++] = *p;
  }
  if (!n) return;
  begin_edit(d, 0);
  if (!desk_buttons(d)) { insert_raw(d, clean, n); return; }                 /* the desktop pastes exactly what is on the clipboard */
  /* The handheld edits a list of words, so keep the pasted text apart from its neighbours (as inserting a word from the palette
     does), and leave the cursor right after its last word (a stop of the word cursor, below). A selection of words made
     with the word cursor starts with a space, so blanks at either end of the clipboard are dropped first. */
  Editor *e = ed(d);
  char *s = clean;
  while (n > 0 && (*s == ' ' || *s == '\n')) { s++; n--; }
  while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\n')) n--;
  if (!n) return;
  delete_selection(d);
  const char *t = txt(d);
  int c = e->cursor;
  if (c > 0 && t[c - 1] != ' ' && t[c - 1] != '\n') insert_raw(d, " ", 1);   /* 1) not glued to the word before */
  insert_raw(d, s, n);                                                       /* 2) the text itself */
  c = e->cursor;
  if (!blank_ch(txt(d)[c])) { insert_raw(d, " ", 1); e->cursor = c; }        /* 3) nor to the word after */
  e->want_col = e->cursor - line_start(txt(d), e->cursor);
}

/* Ctrl+/: put "\ " at the start of the line's text, or take it off if it is there. */
static void toggle_comment(Desk *d) {
  Editor *e = ed(d);
  const char *t = txt(d);
  int ls = line_start(t, e->cursor), p = ls, c = e->cursor;     /* c: where the cursor was, to put it back after the edit */
  while (t[p] == ' ') p++;
  begin_edit(d, 0);
  e->anchor = -1;                       /* acts on the cursor's line only: drop any selection, or insert_raw would replace it */
  if (t[p] == '\\') {
    int n = t[p + 1] == ' ' ? 2 : 1;
    delete_range(d, p, p + n);          /* (this moves the cursor to p) */
    e->cursor = c > p ? imax(p, c - n) : c;
  } else {
    int len = txt_len(d);
    e->cursor = p; insert_raw(d, "\\ ", 2);
    int added = txt_len(d) - len;       /* 2, or 0 if the block was full and insert_raw refused */
    e->cursor = c >= p ? c + added : c;
  }
}

/* ---------------------------------------------------------------- keys */

static void move_to(Desk *d, int pos, int mods, int keep_col) {
  Editor *e = ed(d);
  if (mods & MOD_SHIFT) { if (e->anchor < 0) e->anchor = e->cursor; } else e->anchor = -1;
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
    if (cs > ls) target = cs - width + want;                           /* the chunk above, in the same line */
    else if (ls == 0) target = 0;                                      /* already on the first row */
    else {                                                             /* the last chunk of the previous line */
      int pe = ls - 1, pcs = chunk_start(t, pe, width);
      target = pcs + imin(want, pe - pcs);
    }
  } else {
    if (cs + width <= le) target = cs + width + imin(want, le - (cs + width));   /* the chunk below, in the same line */
    else if (!t[le]) target = le;                                       /* already on the last row */
    else { int nls = le + 1, nle = line_end(t, nls); target = nls + imin(want, nle - nls); }
  }
  move_to(d, target, mods, 1);
}

/* ---------------------------------------------------------------- the handheld's word cursor

   The handheld has no keyboard: a program is a list of words picked from the palette. So its cursor never stands inside
   a word. It stops only at a "stop": just after a word, or at the start of a line. The word just before the cursor is
   drawn lit; it is the one B deletes and the help line explains, and a new word goes in after it. Two things this rules
   out: deleting half a number (the cursor on the 6 of 456), and six presses to cross CUTOFF. */
static int is_stop(const char *t, int c) { return c == 0 || t[c - 1] == '\n' || (!blank_ch(t[c - 1]) && blank_ch(t[c])); }

/* Left / Right: to the next stop that way (across line ends too). */
static void word_move(Desk *d, int dir, int mods) {
  const char *t = txt(d);
  int len = txt_len(d), x = ed(d)->cursor;
  do x += dir; while (x > 0 && x < len && !is_stop(t, x));
  x = imax(0, imin(x, len));
  move_to(d, x, mods, 1);
  ed(d)->want_col = x - line_start(t, x);           /* the column Up and Down aim for */
}

/* Up / Down: to the stop in the line above or below nearest the column last chosen with Left / Right. Lines are logical
   lines, not wrapped screen rows. Down on the last line opens an empty line below it (to go on writing there), once. */
static void word_vertical(Desk *d, int dir, int mods) {
  Editor *e = ed(d);
  const char *t = txt(d);
  int c = e->cursor, ls = line_start(t, c), le = line_end(t, c), nls, nle;
  if (dir < 0) {
    if (ls == 0) { move_to(d, 0, mods, 1); return; }                  /* the first line: go to its start */
    nle = ls - 1; nls = line_start(t, nle);
  } else {
    if (!t[le]) {                                                     /* the last line */
      if (!(mods & MOD_SHIFT) && le > ls) { begin_edit(d, 0); e->cursor = le; e->anchor = -1; insert_raw(d, "\n", 1); e->want_col = 0; e->typing = 0; }
      else move_to(d, le, mods, 1);
      return;
    }
    nls = le + 1; nle = line_end(t, nls);
  }
  int best = nls;
  for (int x = nls; x <= nle; x++)
    if (is_stop(t, x) && abs(x - nls - e->want_col) < abs(best - nls - e->want_col)) best = x;
  move_to(d, best, mods, 1);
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
  if (delete_selection(d)) return;                                    /* 1) */
  const char *t = txt(d);
  int b = e->cursor;
  if (b > 0 && !blank_ch(t[b - 1])) while (!blank_ch(t[b])) b++;      /* 2) */
  int a = b;
  while (a > 0 && t[a - 1] == ' ') a--;
  if (a > 0 && t[a - 1] == '\n') {                                    /* 3) only blanks between the line start and the cursor */
    delete_range(d, a - 1, b);
    if (a - 1 > 0 && !blank_ch(txt(d)[a - 2]) && !blank_ch(txt(d)[a - 1])) { insert_raw(d, " ", 1); e->cursor = a - 1; }
  } else {                                                            /* 4) */
    while (a > 0 && !blank_ch(t[a - 1])) a--;
    while (a > 0 && t[a - 1] == ' ') a--;
    delete_range(d, a, b);
    if (a == 0 || txt(d)[a - 1] == '\n') while (txt(d)[a] == ' ') delete_range(d, a, a + 1);
  }
  e->want_col = e->cursor - line_start(txt(d), e->cursor);
}

void desk_editor_snap(Desk *d) {
  Editor *e = ed(d);
  const char *t = txt(d);
  int c = e->cursor;
  if (c > 0 && !blank_ch(t[c - 1])) while (!is_stop(t, c)) c++;   /* inside a word: to its end */
  else while (!is_stop(t, c)) c--;                                /* among spaces: back to the word before */
  e->cursor = c; e->anchor = -1;
}

static void newline(Desk *d) {
  const char *t = txt(d);
  if (desk_buttons(d)) {
    /* The handheld has no typing, so a line break is made by standing on the gap between two words (D-pad) and choosing New line.
       The gap IS the break: the spaces around the cursor go, so the next line does not start with a stray space. */
    begin_edit(d, 0);
    delete_selection(d);
    int c = ed(d)->cursor;
    while (c > 0 && txt(d)[c - 1] == ' ') { delete_range(d, c - 1, c); c--; }
    while (txt(d)[c] == ' ') delete_range(d, c, c + 1);
    insert_raw(d, "\n", 1);
    ed(d)->want_col = 0;
    return;
  }
  int ls = line_start(t, ed(d)->cursor), ind = 0;
  while (t[ls + ind] == ' ' && ls + ind < ed(d)->cursor) ind++;        /* keep the previous line's indentation */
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
  char pfx[16]; int pstart, plen;
  const char *pcand[MAX_CAND];
  int popup = 0;
  if (!(mods & (MOD_CTRL | MOD_ALT)) && (key == KEY_UP || key == KEY_DOWN || key == KEY_ENTER))
    popup = popup_cands(d, pfx, &pstart, &plen, pcand);
  if (popup && key == KEY_ENTER && !e->cycle && !e->picked) popup = 0;   /* Enter means a newline until you have chosen a word */
  if (key != KEY_ESC) e->popup_off = 0;                    /* Esc hides the popup until the next key */
  if (!popup && !(key == KEY_TAB && !(mods & (MOD_CTRL | MOD_ALT)))) { e->cycle = 0; e->pick = 0; e->picked = 0; }
  if (popup) {
    if (key == KEY_ENTER) {                               /* 1) Enter takes the highlighted word; if Tab or Up/Down has put it there already, it just stays */
      if (!e->cycle) insert_candidate(d, e->pick % popup);
      e->cycle = 0; e->pick = 0; e->picked = 0;
    } else {                                              /* 2) Up and Down move the highlight; once a word is in the text, they swap it */
      int step = key == KEY_DOWN ? 1 : popup - 1;
      if (e->cycle) insert_candidate(d, (e->cycle_idx + step) % popup);
      else { e->pick = (e->pick + step) % popup; e->picked = 1; }
    }
    e->want_col = e->cursor - chunk_start(txt(d), e->cursor, imax(e->width, 8));
    return;
  }

  if (mods & (MOD_CTRL | MOD_ALT)) {                         /* chords */
    const char *t = txt(d);
    switch (key) {
      case 'a': move_to(d, line_start(t, e->cursor), mods, 0); break;
      case 'e': move_to(d, line_end(t, e->cursor), mods, 0); break;
      case 'z': if (mods & MOD_SHIFT) redo(d); else undo(d); break;
      case 'y': redo(d); break;
      case 'c': copy_selection(d, 0); break;
      case 'x': copy_selection(d, 1); break;
      case 'v': paste(d); break;
      case 'k': {                                            /* delete to the end of the line (or the line break itself) */
        int le = line_end(t, e->cursor);
        begin_edit(d, 0);
        delete_range(d, e->cursor, t[le] && le == e->cursor ? le + 1 : le);
        break;
      }
      case '/': toggle_comment(d); break;
      case KEY_BACKSPACE: delete_word(d); break;            /* the whole word before the cursor */
      case KEY_ENTER: apply_block(d); break;
      case 'r':                                               /* apply, then run once: one key to hear what you typed */
        apply_block(d);
        if (d->synth->vm.blocks[e->blk].c.ok) { vm_run_block(&d->synth->vm, e->blk); desk_say(d, "APPLIED AND RAN"); }
        break;                                                /* a compile error: apply_block has shown it, and nothing runs */
      case ',': switch_block(d, -1); break;
      case '.': switch_block(d, 1); break;
      case '1': case '2': case '3': case '4':
        d->synth->mem[REG_BP0 + e->blk] ^= (int16_t)(1 << (key - '1'));
        break;
      default: break;
    }
    return;
  }

  int c = e->cursor, len = txt_len(d);
  switch (key) {
    case KEY_LEFT:  if (desk_buttons(d)) word_move(d, -1, mods); else move_to(d, c > 0 ? c - 1 : 0, mods, 0); break;
    case KEY_RIGHT: if (desk_buttons(d)) word_move(d, 1, mods); else move_to(d, c < len ? c + 1 : len, mods, 0); break;
    case KEY_UP:    if (desk_buttons(d)) word_vertical(d, -1, mods); else move_vertical(d, -1, mods); break;
    case KEY_DOWN:  if (desk_buttons(d)) word_vertical(d, 1, mods); else move_vertical(d, 1, mods); break;
    case KEY_ENTER: newline(d); break;
    case KEY_BACKSPACE:
      begin_edit(d, 0);
      if (!delete_selection(d) && c > 0) delete_range(d, c - 1, c);
      e->want_col = e->cursor - chunk_start(txt(d), e->cursor, imax(e->width, 8));
      break;
    case KEY_DELETE:
      begin_edit(d, 0);
      if (!delete_selection(d) && c < len) delete_range(d, c, c + 1);
      break;
    case KEY_TAB: complete(d); e->want_col = e->cursor - chunk_start(txt(d), e->cursor, imax(e->width, 8)); break;
    case KEY_ESC: e->anchor = -1; e->popup_off = 1; break;
    default: break;
  }
}

void tab_editor_text(Desk *d, int ch) {
  Editor *e = ed(d);
  if (ch == '[' || ch == ']') { switch_block(d, ch == ']' ? 1 : -1); return; }   /* the same keys that change a sub-page in every tab; so a bracket cannot be typed here */
  e->last_key_ms = d->now_ms; e->cycle = 0; e->pick = 0; e->picked = 0; e->popup_off = 0;
  char c = (char)ch;
  begin_edit(d, 1);
  insert_raw(d, &c, 1);
  e->want_col = e->cursor - chunk_start(txt(d), e->cursor, imax(e->width, 8));
}

/* ---------------------------------------------------------------- drawing */

/* Colour for every character of one line: operations amber, registers cyan, notes green, comments dim. */
static void colour_line(const char *t, int ls, int le, unsigned char *out, int max) {
  int i = ls;
  while (i < le) {
    int k = i - ls;
    if (t[i] == ' ') { if (k < max) out[k] = COL_FG; i++; continue; }
    int j = i;
    if (t[i] == '\\') {                                       /* a comment runs to the end of the line */
      for (; j < le; j++) if (j - ls < max) out[j - ls] = COL_DIM;
      return;
    }
    char tok[32]; int n = 0;
    for (; j < le && t[j] != ' '; j++) if (n < 31) tok[n++] = t[j];
    tok[n] = '\0';
    int kind = regview_token_kind(tok);
    int col = kind == TOK_OP ? COL_AMB : kind == TOK_REG ? COL_CYN : kind == TOK_NOTE ? COL_GRN : COL_FG;
    for (; i < j; i++) if (i - ls < max) out[i - ls] = (unsigned char)col;
  }
}

/* The word the cursor is in (or just after), copied into out. Returns 0 if the cursor is on a space, or in a comment
   (a backslash earlier on the same line starts one). */
static int word_under_cursor(const char *t, int c, char *out, int cap) {
  int ls = line_start(t, c);
  for (int i = ls; i < c; i++) if (t[i] == '\\') return 0;
  int a = c, b = c;
  while (a > ls && !isspace((unsigned char)t[a - 1])) a--;
  while (t[b] && !isspace((unsigned char)t[b])) b++;
  if (a == b || b - a >= cap) return 0;
  memcpy(out, t + a, (size_t)(b - a)); out[b - a] = '\0';
  return 1;
}

/* A register's value now, for the help line: "CUTOFF = 342Hz", "P3 = 5 in B2". The private registers P0..P15 are read
   from the block being edited (each block has its own); a parameter is shown in its units, as CTRL shows it; anything
   else as a plain number. Returns 0 for a register that cannot be read (GATE, CASTEP and the other write-only ones). */
static int reg_value(Desk *d, int a, char *out, size_t n) {
  if (a >= REG_P0 && a <= REG_P15) { snprintf(out, n, "%d in B%X", d->synth->priv[d->ed.blk][a - REG_P0], d->ed.blk); return 1; }
  if (a == REG_CTR) { snprintf(out, n, "%d in B%X", d->synth->vm.blocks[d->ed.blk].runs, d->ed.blk); return 1; }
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

/* A line about the word under the cursor, for the status line, in three parts: `name` (a register's), `val` (its value
   now, "" if it has none) and `text` (the rest). An operation gives its stack picture as the text ("SCALE ( index scale
   -- pitch )", from core/words.c); a register its name, value and one-line help (from tables.c), so a counter kept in P0
   can be watched by standing on it. Drawn every frame, so the value is live. Returns 0 if the word is neither. */
static int word_help(Desk *d, const char *t, int c, char *name, char *val, char *text, int cap) {
  char w[32];
  name[0] = val[0] = text[0] = '\0';
  if (!word_under_cursor(t, c, w, sizeof w)) return 0;
  for (int i = 0; i < WORD_COUNT; i++)
    if (!strcasecmp(w, WORD_TABLE[i].name)) { snprintf(text, (size_t)cap, "%s %s", WORD_TABLE[i].name, WORD_TABLE[i].stack); return 1; }
  for (int i = 0; i < NAME_COUNT; i++)
    if (!strcasecmp(w, NAME_TABLE[i].name)) {
      snprintf(name, (size_t)cap, "%s", NAME_TABLE[i].name);
      if (!reg_value(d, NAME_TABLE[i].addr, val, (size_t)cap)) val[0] = '\0';
      snprintf(text, (size_t)cap, "%s", regview_help(NAME_TABLE[i].name));
      return 1;
    }
  return 0;
}

void tab_editor_draw(Desk *d, View *v) {
  Editor *e = ed(d);
  const char *t = txt(d);
  int vis_rows = v->rows - HEADER_ROWS - 2, vis_cols = v->cols;
  if (vis_rows < 1 || vis_cols < 8) return;
  const Block *blk = &d->synth->vm.blocks[e->blk];
  int len = txt_len(d);
  e->cursor = imin(e->cursor, len);

  /* 1. the grid of 16 blocks, one bordered cell each. The block being edited is filled amber; a square in the top
        right corner means it has changes you have not applied, one in the bottom right that a pulser runs it. */
  {
    int sc = d->scale, pitch = (v->cols / NUM_BLOCKS >= 3 ? 3 : 2) * v->cw;
    int bh = v->rh + 4 * sc, by = v->y + (HEADER_ROWS * v->rh - bh) / 2, bw = pitch - 2 * sc, mark = 2 * sc;
    for (int b = 0; b < NUM_BLOCKS; b++) {
      const Block *bb = &d->synth->vm.blocks[b];
      int sel = b == e->blk, dirty = strcmp(e->text[b], bb->src) != 0, x = v->x + b * pitch;
      /* a block that just ran flashes magenta and fades back over a quarter of a second */
      double age = d->now_ms - e->flash_at[b], flash = e->flash_at[b] > 0 && age < FLASH_MS ? 1.0 - age / FLASH_MS : 0.0;
      gfx_fill(&d->cv, x, by, bw, bh, gfx_mix(gfx_colour(sel ? COL_AMBD : COL_PNL), gfx_colour(COL_MAG), flash * 0.7));
      gfx_frame(&d->cv, x, by, bw, bh, gfx_mix(gfx_colour(sel ? COL_AMB : bb->halted ? COL_RED : COL_LINE), gfx_colour(COL_MAG), flash));
      char label[2] = { "0123456789ABCDEF"[b], '\0' };
      int tc = sel ? COL_AMB : bb->halted ? COL_RED : bb->c.count ? COL_FG : COL_DIM;
      gfx_text(&d->cv, x + (bw - GFX_CELL_W * sc) / 2, by + (bh - 8 * sc) / 2, label, sc, gfx_colour(tc));
      if (dirty) gfx_fill(&d->cv, x + bw - mark - sc - 1, by + sc + 1, mark, mark, gfx_colour(COL_AMB));
      if (d->synth->mem[REG_BP0 + b]) gfx_fill(&d->cv, x + bw - mark - sc - 1, by + bh - mark - sc - 1, mark, mark, gfx_colour(COL_CYN));
    }
  }

  /* 2. where the cursor is on screen. Lines wrap every `vis_cols` characters (see chunk_start). */
  e->width = vis_cols;
  int cur_row = 0;                                            /* screen rows above the cursor */
  for (int ls = 0; ls <= e->cursor; ) {
    int le = line_end(t, ls);
    if (e->cursor <= le) { cur_row += (e->cursor - ls) / vis_cols; break; }
    cur_row += (le - ls) / vis_cols + 1;
    ls = le + 1;
  }
  int cur_col = (e->cursor - line_start(t, e->cursor)) % vis_cols;
  if (cur_row < e->top) e->top = cur_row;
  if (cur_row >= e->top + vis_rows) e->top = cur_row - vis_rows + 1;

  /* 3. the text, one screen row (chunk) at a time. First find the word to flag, if any: the token that will not compile, or
        (when the text is as applied) the one that halted the block. */
  Compiled tmp;
  vm_compile(&tmp, t, BLOCK_SLOTS);                           /* a trial compile: nothing changes until the user applies */
  int dirty = strcmp(t, blk->src) != 0;
  int bad_s = -1, bad_e = -1;
  if (!tmp.ok) bad_s = tmp.err_pos;
  else if (blk->halted && !dirty && blk->fault_slot >= 0 && blk->fault_slot < blk->c.count) bad_s = blk->c.pos[blk->fault_slot];
  if (bad_s >= 0) { bad_e = bad_s; while (t[bad_e] && !isspace((unsigned char)t[bad_e]) && t[bad_e] != '\\') bad_e++; }
  int sa = 0, sb = 0, has_sel = selection(d, &sa, &sb);
  /* the handheld lights the word just before the cursor (see the word cursor): [lit_s, lit_e) */
  int lit_e = desk_buttons(d) && e->cursor > 0 && !blank_ch(t[e->cursor - 1]) ? e->cursor : -1, lit_s = lit_e;
  while (lit_s > 0 && !blank_ch(t[lit_s - 1])) lit_s--;
  /* while Tab or Up/Down is cycling through the popup, the word it put in the text is still a choice, not settled text:
     draw it the way the popup draws its highlighted row (dark amber, amber letters) until Enter or another key settles it */
  int pick_s = -1, pick_e = -1;
  if (v->focused && e->cycle) {
    char pp[16]; int ps, pl; const char *pc[MAX_CAND];
    if (popup_cands(d, pp, &ps, &pl, pc) > 0) {
      pick_s = e->cycle_start; pick_e = pick_s + e->cycle_len;
      if (pick_e > pick_s && t[pick_e - 1] == ' ') pick_e--;       /* the space Tab added after the word is not part of it */
    }
  }
  int row = 0, ls = 0;
  for (;;) {
    int le = line_end(t, ls);
    unsigned char colours[BLOCK_SRC_MAX];
    memset(colours, COL_FG, sizeof colours);
    colour_line(t, ls, le, colours, BLOCK_SRC_MAX);
    for (int cs = ls; ; cs += vis_cols, row++) {
      int sr = row - e->top;
      if (sr >= 0 && sr < vis_rows)
        for (int x = 0; x < vis_cols && cs + x < le; x++) {
          int ci = cs + x;
          if (has_sel && ci >= sa && ci < sb) view_fill(v, x, HEADER_ROWS + sr, 1, 1, COL_SEL);
          /* the flagged word: red block, dark letters. In mono, red and amber (the cursor) come out the same shade, so there
             it is red letters instead, which gfx_text underlines in mono: a block would look just like the cursor. */
          int bad = ci >= bad_s && ci < bad_e && !gfx_mono;
          int bad_mono = ci >= bad_s && ci < bad_e && gfx_mono;
          if (bad) view_fill(v, x, HEADER_ROWS + sr, 1, 1, COL_RED);
          int lit = ci >= lit_s && ci < lit_e && v->focused;
          if (lit) view_fill(v, x, HEADER_ROWS + sr, 1, 1, COL_AMB);
          int picking = ci >= pick_s && ci < pick_e;           /* the word Tab just put in, still open to change */
          if (picking) view_fill(v, x, HEADER_ROWS + sr, 1, 1, COL_AMBD);
          char ch[2] = { t[ci], '\0' };
          view_text(v, x, HEADER_ROWS + sr, ch, bad || lit ? COL_BG : picking ? COL_AMB : bad_mono ? COL_RED : colours[ci - ls]);
        }
      if (cs + vis_cols > le) { row++; break; }               /* that was the line's last chunk */
    }
    if (!t[le] || row >= e->top + vis_rows) break;
    ls = le + 1;
  }

  /* 4. the cursor: a block that blinks. It stays solid for half a second after each key so you never lose it while
        typing. In an unfocused tile it is an outline. On the handheld the lit word (step 3) is the cursor; with no word
        before it (the start of a line) it is a thin bar. */
  int cx = cur_col, cy = cur_row - e->top;
  e->cur_y = cy >= 0 && cy < vis_rows ? v->y + (HEADER_ROWS + cy) * v->rh : -1;
  if (cy >= 0 && cy < vis_rows && (d->now_ms - e->last_key_ms < 500 || ((long)(d->now_ms / 500)) % 2 == 0)) {
    int x = v->x + cx * v->cw, y = v->y + (HEADER_ROWS + cy) * v->rh;
    if (desk_buttons(d) && v->focused) { if (lit_e < 0) gfx_fill(&d->cv, x, y, imax(1, v->cw / 4), v->rh, gfx_colour(COL_AMB)); }
    else if (v->focused) {
      gfx_fill(&d->cv, x, y, v->cw, v->rh, gfx_colour(COL_AMB));
      if (t[e->cursor] && t[e->cursor] != '\n') {             /* draw the character under the block in the background colour */
        char ch[2] = { t[e->cursor], '\0' };
        view_text(v, cx, HEADER_ROWS + cy, ch, COL_BG);
      }
    } else gfx_frame(&d->cv, x, y, v->cw, v->rh, gfx_colour(COL_DIM));
  }

  /* 5. the completion popup, under the word being typed (above it if there is no room below) */
  char prefix[16]; int wstart, wlen;
  const char *cand[MAX_CAND];
  int n = v->focused ? popup_cands(d, prefix, &wstart, &wlen, cand) : 0;
  {
    if (n > 0) {
      int shown = imin(n, POPUP_ROWS), next = e->cycle ? e->cycle_idx : e->pick % n;   /* highlight the word now in the editor, or the one Tab or Enter will insert */
      int first = next >= shown ? next - shown + 1 : 0, width = 0;
      for (int i = 0; i < n; i++) width = imax(width, (int)strlen(cand[i]));
      width += 2;
      int px = cx - wlen, py = cy + 1;
      if (py + shown > vis_rows) py = cy - shown;
      if (px + width > vis_cols) px = vis_cols - width;
      if (px < 0) px = 0;
      if (py >= 0) {
        view_fill(v, px, HEADER_ROWS + py, width, shown, COL_PNL);
        gfx_frame(&d->cv, v->x + px * v->cw - 1, v->y + (HEADER_ROWS + py) * v->rh - 1, width * v->cw + 2, shown * v->rh + 2, gfx_colour(COL_AMB));
        for (int i = 0; i < shown; i++) {
          int ci = first + i;
          if (ci == next) view_fill(v, px, HEADER_ROWS + py + i, width, 1, COL_AMBD);
          view_text(v, px + 1, HEADER_ROWS + py + i, cand[ci], ci == next ? COL_AMB : COL_FG);
        }
      }
    }
  }

  /* 6. status: size and state on one line, the problem (or a reminder) on the next */
  char line[128], hname[128], hval[128];
  snprintf(line, sizeof line, "B%X  %d/%d", e->blk, tmp.ok ? tmp.count : blk->c.count, BLOCK_SLOTS);   /* the block's tab above carries the changed marker; the colour here repeats it */
  gfx_fill(&d->cv, v->x, v->y + (v->rows - 2) * v->rh - 3, v->w, 1, gfx_colour(COL_LINE));
  view_text(v, 0, v->rows - 2, line, dirty ? COL_AMB : COL_DIM);
  /* the pulsers that run this block: one box at the right split into four sections numbered 0 to 3, each lit magenta when that
     pulser fires the block (Ctrl+1 to 4 toggle). Each section is a text cell plus 2 pixels (at scale 1) of air either side of the
     digit, and the box is the whole text row high, so the digits do not touch the border or the dividers. */
  {
    int s = d->scale, sw = v->cw + 4 * s, bx = v->x + (v->cols * v->cw) - NUM_PULSERS * sw, by = v->y + (v->rows - 2) * v->rh, bh = v->rh;
    for (int p = 0; p < NUM_PULSERS; p++) {
      int runs = (d->synth->mem[REG_BP0 + e->blk] >> p) & 1, sx = bx + p * sw;
      char lab[2] = { (char)('0' + p), '\0' };
      gfx_fill(&d->cv, sx, by, sw, bh, gfx_colour(runs ? COL_MAG : COL_PNL));
      gfx_text(&d->cv, sx + (sw - GFX_CELL_W * s + s) / 2, by + (bh - 7 * s) / 2, lab, s, gfx_colour(runs ? COL_BG : COL_DIM));   /* centred; the digits are 7 pixels tall */
      if (p > 0) gfx_fill(&d->cv, sx, by, 1, bh, gfx_colour(COL_LINE));                                                          /* the dividers */
    }
    gfx_frame(&d->cv, bx, by, NUM_PULSERS * sw, bh, gfx_colour(COL_LINE));
  }
  /* the second line, most important first: a halt, a compile error, a fault that did not stop the block, then help */
  char why[80];
  vm_fault_text(blk, why, sizeof why);                       /* e.g. "! needs 2, stack had 1" */
  if (blk->halted) {
    snprintf(line, sizeof line, "HALTED: %s", why[0] ? why : vm_fault_name(blk->fault));
    if ((int)strlen(line) + 19 <= v->cols) strcat(line, " (apply to restart)");   /* only where it fits (not on the handheld) */
    view_text(v, 0, v->rows - 1, line, COL_RED);
  }
  else if (!tmp.ok) { snprintf(line, sizeof line, "ERR %.100s", tmp.err); view_text(v, 0, v->rows - 1, line, COL_RED); }
  else if (why[0] && !dirty) view_text(v, 0, v->rows - 1, why, COL_AMB);   /* it ran on, but something went wrong (until re-applied) */
  else if (word_help(d, t, e->cursor, hname, hval, line, sizeof line)) {   /* what the word under the cursor does (and a register's value) */
    /* 1) a register's name and value stay put on the left: "P0 = 5:", the name cyan like register names, the value magenta
          like everything that moves */
    int col = 0, row = v->rows - 1;
    if (hname[0]) {
      view_text(v, col, row, hname, COL_CYN); col += (int)strlen(hname);
      if (hval[0]) { view_text(v, col, row, " =", COL_CYN); col += 3; view_text(v, col, row, hval, COL_MAG); col += (int)strlen(hval); }
      view_text(v, col, row, ":", COL_CYN); col += 2;
    }
    /* 2) the rest in the room left. Too long for it (the handheld's line is about 50 characters): it scrolls by itself, a
          wrapped line at a time (view_lines_scroll), from the top again whenever the cursor moves to another word. */
    int key = e->blk * BLOCK_SRC_MAX + e->cursor;
    if (key != e->help_key) { e->help_key = key; e->help_since = d->now_ms; }
    static char lines[8][64]; int cols[8];
    int n = wrap_text(line, imin(v->cols - col, 63), lines, 8);
    for (int i = 0; i < n; i++) cols[i] = COL_HELP;
    view_lines_scroll(v, col, row, 1, lines, cols, n, e->help_since);
  }
  else view_text(v, 0, v->rows - 1, desk_buttons(d) ? (dirty ? "X applies this block" : "Menu: apply and run") : dirty ? "Ctrl+Enter applies, Ctrl+R applies and runs" : "Ctrl+R runs it once", COL_DIM);
}
