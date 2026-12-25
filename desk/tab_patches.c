/* The PATCHES tab: load and save patches.

   Two lists, switched with [ and ] (or Left/Right), named by sub-tabs along the top:
     FILES        your own, one text file each in the patch folder (see userpatch.c). The default list. Its first row,
                  "+ NEW BLANK PATCH", starts from nothing (as Ctrl+N does), so the way to a blank patch is on screen.
     EXAMPLES     the patches built into the program (read-only), with a description and what to listen for
   The program starts from a blank patch (no code, pulsers off), not from an example.

   Keys:
     Up/Down        move (Shift: first or last)         Left/Right   switch list
     Enter          load the selected patch             letters      type to narrow the list; Esc clears
                    (asks first if there is code not saved)
     Ctrl+S         save under a name (from any tab)    Ctrl+D or Delete   delete the selected user patch (asks first)
     Ctrl+N         start a blank patch (from any tab; asks before discarding the current one)

   The load and save code lives here because a patch is picked, named and confirmed here. The text format is in the core
   (patchfile.c); disk access is in userpatch.c. */
#include "ui.h"
#include "userpatch.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static char file_buf[PATCH_TEXT_BUF];

/* Keys are handled with the audio locked (main.c), and the audio callback waits for that lock. A file read or write can take
   a long time (an SD card, or the handheld's exFAT card, which has hung for seconds), so each disk call made from a key
   handler lets go of the lock first and takes it back after: the sound plays on meanwhile. Only the synth needs the lock, and
   nothing between the two touches it; file_buf and the Desk belong to the main thread alone. (The folder read while drawing
   needs neither: drawing runs without the lock.) */
static void disk_begin(Desk *d) {
  if (d->audio_unlock) d->audio_unlock();
}
static void disk_end(Desk *d) {
  if (d->audio_lock) d->audio_lock();
}

/* ---------------------------------------------------------------- what is in each list */

static const char *list_name(const Desk *d, int sub, int i) {
  return sub == SUB_EXAMPLES ? PATCH_TABLE[i].name : d->pat.names[i];
}
static int list_size(const Desk *d, int sub) { return sub == SUB_EXAMPLES ? PATCH_COUNT : d->pat.nuser; }

/* FILES starts with a row that is not a file: "+ NEW BLANK PATCH". In the list of visible rows it is NEW_ROW, never a
   real index, so each place that reads a row asks is_new() first: Enter asks to start blank, delete skips it, and the text
   beside the list says what it does. It is shown only while nothing is typed in the filter, which narrows the files. */
#define NEW_ROW (-1)
static int is_new(int row) { return row == NEW_ROW; }

/* The rows that match the filter, as indexes into the full list (or NEW_ROW, first in FILES). Returns how many. */
static int visible_rows(const Desk *d, int *rows, int max) {
  int n = 0, sub = d->pat.sub;
  if (sub == SUB_MINE && !d->pat.flen && max > 0) rows[n++] = NEW_ROW;
  for (int i = 0; i < list_size(d, sub) && n < max; i++)
    if (desk_contains_nocase(list_name(d, sub, i), d->pat.filter)) rows[n++] = i;
  return n;
}

void desk_patches_refresh(Desk *d) {
  d->pat.nuser = userpatch_list(d->pat.dir, d->pat.names, MAX_USER_PATCHES);
  if (d->pat.nuser == MAX_USER_PATCHES) desk_say(d, "TOO MANY PATCHES: SOME ARE NOT LISTED");
  d->pat.shown[0] = '\0'; /* forget the cached header: the file may have changed */
}

/* Read the selected user patch's header (its description and Listen line) into pat.shown_info, if it is not the one already
   there. Called when the selection may have moved (after every key, letter and tap) and when the folder is read again, so
   drawing never touches the disk for it. `locked`: the caller holds the audio lock (the key paths do), which is let go
   for the read, as every disk call here does (disk_begin). */
static void shown_read(Desk *d, int locked) {
  int rows[MAX_USER_PATCHES > 64 ? MAX_USER_PATCHES : 64];
  int n = visible_rows(d, rows, MAX_USER_PATCHES), sel = d->pat.sel[d->pat.sub];
  if (d->pat.sub != SUB_MINE || sel < 0 || sel >= n || is_new(rows[sel])) return;
  const char *name = d->pat.names[rows[sel]];
  if (!strcmp(d->pat.shown, name)) return; /* already read */
  PatchInfo *si = &d->pat.shown_info;
  si->name[0] = si->desc[0] = si->listen[0] = '\0';
  if (locked) disk_begin(d);
  if (userpatch_read(d->pat.dir, name, file_buf, sizeof file_buf) >= 0) patchfile_info(file_buf, si);
  if (locked) disk_end(d);
  snprintf(d->pat.shown, sizeof d->pat.shown, "%s", name);
}

/* ---------------------------------------------------------------- loading and saving */

/* Start from nothing: the state of a new, empty patch. */
void desk_patches_loaded_blank(Desk *d) {
  fez_load_blank(d->synth);
  d->pulsers_on = 1;
  snprintf(d->loaded_name, sizeof d->loaded_name, "untitled");
  d->loaded_user = 0;
  d->pat.info.name[0] = d->pat.info.desc[0] = d->pat.info.listen[0] = '\0';
}

/* Take over the example patch's own text as the "current" description, for the next save. */
void desk_patches_loaded_example(Desk *d, int index) {
  const PatchDef *p = &PATCH_TABLE[index];
  fez_load_patch(d->synth, index);
  d->pulsers_on = 1;
  snprintf(d->loaded_name, sizeof d->loaded_name, "%s", p->name);
  d->loaded_user = 0;
  snprintf(d->pat.info.name, sizeof d->pat.info.name, "%s", p->name);
  snprintf(d->pat.info.desc, sizeof d->pat.info.desc, "%s", p->desc);
  snprintf(d->pat.info.listen, sizeof d->pat.info.listen, "%s", p->listen);
}

/* Load the text already in file_buf as a user patch called `name`. Shared by the list and the command line. */
static void load_text(Desk *d, const char *name) {
  char err[96];
  int bad = patchfile_read(d->synth, file_buf, &d->pat.info, err, sizeof err);
  if (bad < 0) {
    desk_say(d, "NOT A FEZ PATCH FILE");
    return;
  }
  d->pulsers_on = 1;
  snprintf(d->loaded_name, sizeof d->loaded_name, "%s", name);
  d->loaded_user = 1;
  desk_reload_editor(d);
  char m[48];
  if (bad) snprintf(m, sizeof m, "LOADED, %d LINES SKIPPED", bad);
  else snprintf(m, sizeof m, "LOADED %.36s", name);
  desk_say(d, m);
}

static void load_user(Desk *d, const char *name) {
  disk_begin(d);
  int got = userpatch_read(d->pat.dir, name, file_buf, sizeof file_buf);
  disk_end(d);
  if (got < 0) {
    desk_say(d, "CANNOT READ THAT FILE");
    return;
  }
  load_text(d, name);
}

/* A patch file given on the command line: any path. Its name is the file name without the folder and ".fez",
   so a later Ctrl+S offers that name and saves into ~/FEZ/patches/. */
void desk_patches_load_path(Desk *d, const char *path) {
  disk_begin(d);
  int got = userpatch_read_path(path, file_buf, sizeof file_buf);
  disk_end(d);
  if (got < 0) {
    desk_say(d, "CANNOT READ THAT FILE");
    return;
  }
  const char *base = path;
  for (const char *c = path; *c; c++)
    if (*c == '/' || *c == '\\') base = c + 1; /* \ too, for Windows paths */
  char name[PATCH_NAME_MAX];
  snprintf(name, sizeof name, "%s", base);
  size_t n = strlen(name);
  if (n > 4 && !strcmp(name + n - 4, ".fez")) name[n - 4] = '\0';
  load_text(d, name);
}

static void do_save(Desk *d) {
  FezSynth *s = d->synth;
  PatchInfo info = d->pat.info;
  snprintf(info.name, sizeof info.name, "%s", d->pat.name);
  /* With "all pulsers off" in force the synth shows every pulser off: save what the pulsers would be. */
  int was[NUM_PULSERS];
  for (int i = 0; i < NUM_PULSERS; i++) {
    was[i] = s->pulsers[i].on;
    if (!d->pulsers_on) s->pulsers[i].on = d->pul_was[i];
  }
  int n = patchfile_write(s, &info, file_buf, sizeof file_buf);
  for (int i = 0; i < NUM_PULSERS; i++) s->pulsers[i].on = was[i];
  disk_begin(d); /* the text is made (above, from the synth); the disk needs no lock */
  int bad = n < 0 || userpatch_write(d->pat.dir, d->pat.name, file_buf) != 0;
  if (!bad) desk_patches_refresh(d);
  disk_end(d);
  if (bad) {
    desk_say(d, "SAVE FAILED");
    return;
  }

  desk_mark_saved(d);
  d->pat.info = info;
  snprintf(d->loaded_name, sizeof d->loaded_name, "%s", d->pat.name);
  d->loaded_user = 1;
  d->pat.sub = SUB_MINE;
  d->pat.flen = 0;
  d->pat.filter[0] = '\0';
  for (int i = 0; i < d->pat.nuser; i++)
    if (!strcmp(d->pat.names[i], d->pat.name))
      d->pat.sel[SUB_MINE] = i + 1; /* select the saved patch (+ 1: the NEW row is first) */
  char m[136], un[64]; /* m holds the longest message (129) so gcc sees no truncation; desk_say cuts it to fit */
  if (desk_unapplied(d, un, sizeof un)) {
    snprintf(m, sizeof m, "SAVED %.30s. NOT APPLIED, SO NOT SAVED: %s", d->pat.name, un);
    desk_say(d, m);
    d->msg_until = d->now_ms + 6000;
  } else {
    snprintf(m, sizeof m, "SAVED %.38s", d->pat.name);
    desk_say(d, m);
  }
}

void desk_patches_begin_save(Desk *d) {
  if (!d->pat.dir[0]) {
    desk_say(d, "NO SAVE FOLDER");
    return;
  }
  d->pat.mode = PAT_NAMING;
  /* pre-filled with the loaded name: Enter alone re-saves; or retype. Only the characters a file name may hold are kept,
     so a blank patch, "untitled", starts with that name and Enter saves it instead of failing. */
  int k = 0;
  for (const char *c = d->loaded_name; *c && k < (int)sizeof d->pat.name - 1; c++)
    if (userpatch_name_char_ok((unsigned char)*c)) d->pat.name[k++] = *c;
  d->pat.name[k] = '\0';
  d->pat.nlen = k;
}

/* Ctrl+N: nothing is thrown away until the user says yes (Enter), because there is no autosave. The question is drawn by the
   Patches tab, so the caller must show that tab (desk.c and pad.c both do). */
void desk_patches_begin_new(Desk *d) { d->pat.mode = PAT_CONFIRM_NEW; }

/* The question for a file dropped on the window; the caller (desk_open_path) shows the tab. */
void desk_patches_begin_load_path(Desk *d, const char *path) {
  snprintf(d->pat.load_path, sizeof d->pat.load_path, "%s", path);
  d->pat.mode = PAT_CONFIRM_LOAD;
}

/* ---------------------------------------------------------------- drawing */

/* Read the folder again, keeping the same patch selected (a file added before it would otherwise shift the selection). */
static void refresh_keep_selection(Desk *d) {
  int rows[MAX_USER_PATCHES], *sel = &d->pat.sel[SUB_MINE];
  char keep[PATCH_NAME_MAX] = "";
  int n = d->pat.sub == SUB_MINE ? visible_rows(d, rows, MAX_USER_PATCHES) : 0;
  if (*sel >= 0 && *sel < n && !is_new(rows[*sel])) snprintf(keep, sizeof keep, "%s", d->pat.names[rows[*sel]]);
  desk_patches_refresh(d);
  if (d->pat.sub != SUB_MINE) return;
  n = visible_rows(d, rows, MAX_USER_PATCHES);
  for (int i = 0; i < n; i++)
    if (keep[0] && !is_new(rows[i]) && !strcmp(d->pat.names[rows[i]], keep)) *sel = i;
  if (*sel >= n) *sel = n > 0 ? n - 1 : 0;
  shown_read(d, 0); /* called from drawing, which runs without the lock */
}

/* The question or prompt that is open, as one line for an alert; "" when there is none. */
static void question_text(const Desk *d, char *out, size_t n) {
  out[0] = '\0';
  switch (d->pat.mode) {
  case PAT_NAMING: snprintf(out, n, "Name: %s_", d->pat.name); break;
  case PAT_CONFIRM_OVERWRITE: snprintf(out, n, "Overwrite \"%s\"?", d->pat.name); break;
  case PAT_CONFIRM_NEW: snprintf(out, n, "Discard this patch and start blank?"); break;
  case PAT_CONFIRM_LOAD: snprintf(out, n, "Unsaved changes! Load anyway?"); break;
  case PAT_CONFIRM_DELETE: snprintf(out, n, "Delete \"%s\"?", d->pat.name); break;
  default: break;
  }
  if (out[0] && d->pat.mode != PAT_NAMING)
    strncat(out, "  Enter: yes. Esc: no.", n - strlen(out) - 1); /* say how to answer */
}

void tab_patches_draw(Desk *d, View *v) {
  /* The tab was not drawn a moment ago, so it has just come to the front: read the folder again, so patches copied in
     from outside (the Finder, a card reader, another program) show without a restart. Not every frame: it is a disk read. */
  if (d->now_ms - d->pat.drawn_ms > 500) refresh_keep_selection(d);
  d->pat.drawn_ms = d->now_ms;
  static const char *const SUBS[2] = {"FILES", "EXAMPLES"};
  int rows[MAX_USER_PATCHES > 64 ? MAX_USER_PATCHES : 64];
  int sub = d->pat.sub, n = visible_rows(d, rows, MAX_USER_PATCHES);
  int *sel = &d->pat.sel[sub];
  if (*sel >= n) *sel = n ? n - 1 : 0;

  /* 1) the page, its sub-tabs, and a question at the bottom (the handheld's are dialogs, drawn by pad.c) */
  UiPage p;
  ui_begin_view(&p, v);
  ui_sub_tabs(&p, SUBS, 2, sub, &d->pat.tabs);
  char buf[300];
  question_text(d, buf, sizeof buf);
  if (!d->handheld && buf[0]) {
    UiPage q = p;
    int top = p.bottom - ui_alert_h(&p, buf); /* (ui_alert moves q on, so note where it started) */
    q.y = top;
    ui_alert(&q, buf);
    p.bottom = top - p.s;
  }
  /* 2) the list, and the text of the selected patch: side by side on a wide tile, the text under the list on a narrow one.
        The list's rows are as tall as other pages' rows; the last column is the scroll bar. */
  int avail = p.bottom - p.y, wide = p.w >= 60 * p.cw, sbw = ui_scrollbar_w(&p);
  UiRect list, text;
  if (wide) {
    int lw = 26 * p.cw;
    UiRect l = {p.x, p.y, lw, avail}, t = {p.x + lw + sbw + 2 * p.cw, p.y, p.x + p.w - (p.x + lw + sbw + 2 * p.cw), avail};
    list = l;
    text = t;
    ui_rule(&p, p.x + lw + sbw + p.cw, p.y, avail, 1); /* a dotted line between them */
  } else {
    int th = fez_clamp(avail * 2 / 5, 5 * ui_lines_h(&p), avail - 3 * p.pitch);
    UiRect l = {p.x, p.y, p.w - sbw, avail - th - 4 * p.s}, t = {p.x, p.y + avail - th, p.w, th};
    list = l;
    text = t;
    ui_rule(&p, p.x, p.y + avail - th - 3 * p.s, p.w, 0);
  }
  int vis = list.h / p.pitch;
  if (vis < 1) vis = 1;
  if (vis > n) vis = n;
  int top = fez_clamp(*sel - vis / 2, 0, n > vis ? n - vis : 0);
  for (int r = 0; r < vis; r++) {
    int i = rows[top + r];
    char line[PATCH_NAME_MAX + 4];
    if (is_new(i)) snprintf(line, sizeof line, "+ NEW BLANK PATCH");
    else {
      int loaded = d->loaded_user == (sub == SUB_MINE) && !strcmp(list_name(d, sub, i), d->loaded_name);
      snprintf(line, sizeof line, "%s%s", list_name(d, sub, i), loaded ? " *" : "");
    }
    UiRect row = {list.x, list.y + r * p.pitch, list.w, p.pitch};
    ui_item(&p, row, line, top + r == *sel);
  }
  if (n > vis) ui_scrollbar(&p, list.x + list.w, list.y, vis * p.pitch, top, vis, n);
  if (n == 0) {
    UiRect row = {list.x, list.y, list.w, p.pitch};
    ui_text(&p, row,
            sub == SUB_MINE && !d->pat.nuser ? desk_buttons(d) ? "none yet: X saves one" : "none yet: Ctrl+S saves one"
                                             : "no match");
  }
  d->list.tab = TAB_PATCHES;
  d->list.x = list.x;
  d->list.y = list.y;
  d->list.rh = p.pitch;
  d->list.cw = p.cw; /* for a finger (tab_patches_tap) */
  d->list.top = top;
  d->list.rows = vis;
  d->list.bar_w = list.w;

  /* 3) the selected patch's text: its name, the description, a blank line and "Listen: ...", as lines; too many scroll */
  const char *name = "";
  const char *desc = "";
  const char *listen = "";
  if (n) {
    int i = rows[*sel];
    if (is_new(i)) {
      name = "New blank patch";
      desc = desk_buttons(d) ? "Start from nothing: the default sound, no code, pulsers off. A asks first, then clears the "
                               "current patch. X saves your patch."
                             : "Start from nothing: the default sound, no code, pulsers off. Enter asks first, then clears "
                               "the current patch. Ctrl+N does the same from any tab; Ctrl+S saves your patch.";
    } else if (sub == SUB_EXAMPLES) {
      name = PATCH_TABLE[i].name;
      desc = PATCH_TABLE[i].desc;
      listen = PATCH_TABLE[i].listen;
    } else {
      int have = !strcmp(d->pat.shown, d->pat.names[i]); /* read by shown_read when the selection moved */
      name = d->pat.names[i];
      desc = have ? d->pat.shown_info.desc : "";
      listen = have ? d->pat.shown_info.listen : "";
    }
  }
  int width = text.w / p.cw;
  static char lines[84][64];
  int dim[84], nl = 0;
  if (width >= 12 && n) {
    int key = sub * 1000 + rows[*sel];
    if (key != d->pat.text_key) {
      d->pat.text_key = key;
      d->pat.text_since = d->now_ms;
    }
    snprintf(lines[nl], sizeof lines[0], "%.63s", name);
    dim[nl++] = 0;
    int dl = wrap_text(desc, width, lines + nl, 60);
    for (int i = 0; i < dl; i++) dim[nl + i] = 0;
    nl += dl;
    if (listen[0]) {
      snprintf(buf, sizeof buf, "Listen: %s", listen);
      lines[nl][0] = '\0';
      dim[nl++] = 0;
      int ll = wrap_text(buf, width, lines + nl, 80 - nl);
      for (int i = 0; i < ll; i++) dim[nl + i] = 1;
      nl += ll;
    }
    ui_lines(&p, text, lines, dim, nl, d->pat.text_since);
  }
  /* 4) the filter, on the status line */
  static char help[64];
  if (d->pat.flen) {
    snprintf(help, sizeof help, "filter: %s_", d->pat.filter);
    desk_page_help(v, help);
  }
}

/* ---------------------------------------------------------------- keys */

static void set_sub(Desk *d, int sub) {
  d->pat.sub = sub;
  d->pat.flen = 0;
  d->pat.filter[0] = '\0';
  if (sub == SUB_MINE) {
    disk_begin(d);
    desk_patches_refresh(d);
    disk_end(d);
  }
}

/* Load the patch that was picked: the file at pat.load_path if there is one, else the example pat.load_example, or if that is -1 the file called pat.name. A file is kept by
   name, not by row: the folder may be read again while the question is open, and the rows may have moved. */
static void load_picked(Desk *d) {
  int example = d->pat.load_example;
  if (d->pat.load_path[0]) {
    desk_patches_load_path(d, d->pat.load_path);
    return;
  }
  if (example < 0) {
    load_user(d, d->pat.name);
    return;
  }
  desk_patches_loaded_example(d, example);
  desk_reload_editor(d);
  char m[48];
  snprintf(m, sizeof m, "LOADED %.36s", PATCH_TABLE[example].name);
  desk_say(d, m);
}

static void key_inner(Desk *d, int key, int mods) {
  int rows[MAX_USER_PATCHES > 64 ? MAX_USER_PATCHES : 64];
  int sub = d->pat.sub, n = visible_rows(d, rows, MAX_USER_PATCHES);
  int *sel = &d->pat.sel[sub];
  /* The list may have shrunk since the selection was set (a filter typed, a file deleted, the folder read again), and only
     rows[0..n-1] are filled: bring the selection back inside it before any key uses rows[*sel]. */
  if (*sel >= n) *sel = n ? n - 1 : 0;

  /* a question is open: only Enter, Esc and (for a name) Backspace mean anything */
  if (d->pat.mode != PAT_NORMAL) {
    if (key == KEY_ESC) {
      d->pat.mode = PAT_NORMAL;
      return;
    }
    if (key == KEY_BACKSPACE && d->pat.mode == PAT_NAMING && d->pat.nlen > 0) d->pat.name[--d->pat.nlen] = '\0';
    if (key != KEY_ENTER) return;
    if (d->pat.mode == PAT_NAMING) {
      if (!d->pat.nlen) return;
      disk_begin(d);
      int exists = userpatch_exists(d->pat.dir, d->pat.name);
      disk_end(d);
      if (exists && !(d->loaded_user && !strcmp(d->pat.name, d->loaded_name))) {
        d->pat.mode = PAT_CONFIRM_OVERWRITE;
        return;
      }
      d->pat.mode = PAT_NORMAL;
      do_save(d);
    } else if (d->pat.mode == PAT_CONFIRM_OVERWRITE) {
      d->pat.mode = PAT_NORMAL;
      do_save(d);
    } else if (d->pat.mode == PAT_CONFIRM_LOAD) {
      d->pat.mode = PAT_NORMAL;
      load_picked(d);
    } else if (d->pat.mode == PAT_CONFIRM_NEW) {
      d->pat.mode = PAT_NORMAL;
      desk_patches_loaded_blank(d);
      desk_reload_editor(d);
      desk_say(d, "NEW BLANK PATCH");
    } else { /* delete */
      d->pat.mode = PAT_NORMAL;
      /* the file the question named (kept in pat.name when it was asked), not whatever row is selected now: the folder is read
         again while the question is open, so the rows may have moved */
      disk_begin(d);
      int ok = userpatch_delete(d->pat.dir, d->pat.name) == 0;
      if (ok) desk_patches_refresh(d);
      disk_end(d);
      desk_say(d, ok ? "DELETED" : "DELETE FAILED");
    }
    return;
  }

  switch (key) {
  case KEY_UP:
    if (n) *sel = (mods & MOD_SHIFT) ? 0 : (*sel + n - 1) % n;
    break;
  case KEY_DOWN:
    if (n) *sel = (mods & MOD_SHIFT) ? n - 1 : (*sel + 1) % n;
    break;
  case KEY_LEFT:
  case KEY_RIGHT: set_sub(d, !sub); break;
  case KEY_ESC:
    d->pat.flen = 0;
    d->pat.filter[0] = '\0';
    break;
  case KEY_BACKSPACE:
    if (d->pat.flen > 0) d->pat.filter[--d->pat.flen] = '\0';
    break;
  case KEY_ENTER:
    if (!n) break;
    if (is_new(rows[*sel])) {
      desk_patches_begin_new(d);
      break;
    } /* the NEW row: ask, as Ctrl+N does */
    d->pat.load_path[0] = '\0';
    d->pat.load_example = sub == SUB_EXAMPLES ? rows[*sel] : -1;
    if (sub == SUB_MINE) snprintf(d->pat.name, sizeof d->pat.name, "%s", d->pat.names[rows[*sel]]);
    if (desk_unsaved_code(d)) d->pat.mode = PAT_CONFIRM_LOAD; /* a load would lose it: ask first */
    else load_picked(d);
    break;
  case KEY_DELETE:
  case 'd': /* 'd' arrives with Ctrl held: plain letters come through the text path */
    if (key == KEY_DELETE || (mods & MOD_CTRL)) {
      if (sub == SUB_MINE && n && !is_new(rows[*sel])) {
        d->pat.mode = PAT_CONFIRM_DELETE;
        snprintf(d->pat.name, sizeof d->pat.name, "%s", d->pat.names[rows[*sel]]);
      } /* the name is kept for the question */
    }
    break;
  default: break;
  }
}

/* Letters narrow the list; or, while a name is being typed, build the name. */
static void text_inner(Desk *d, int ch) {
  if ((ch == '[' || ch == ']') && d->pat.mode == PAT_NORMAL) {
    set_sub(d, !d->pat.sub);
    return;
  } /* two lists: either bracket switches */
  if (d->pat.mode == PAT_NAMING) {
    if (userpatch_name_char_ok(ch) && d->pat.nlen < PATCH_NAME_MAX - 8) {
      d->pat.name[d->pat.nlen++] = (char)ch;
      d->pat.name[d->pat.nlen] = '\0';
    }
    return;
  }
  if (d->pat.mode != PAT_NORMAL || ch < 32 || ch > 126) return;
  if (d->pat.flen < (int)sizeof d->pat.filter - 1) {
    d->pat.filter[d->pat.flen++] = (char)ch;
    d->pat.filter[d->pat.flen] = '\0';
  }
  d->pat.sel[d->pat.sub] = 0;
}

void tab_patches_key(Desk *d, int key, int mods) {
  key_inner(d, key, mods);
  shown_read(d, 1);
}
void tab_patches_text(Desk *d, int ch) {
  text_inner(d, ch);
  shown_read(d, 1);
}

/* A finger: on FILES or EXAMPLES, that list; on a patch, pick it; on the picked one again, load it, exactly as Enter does
   (asking first if there is code not saved). Nothing while a question is open. */
void tab_patches_tap(Desk *d, int x, int y) {
  if (d->list.tab != TAB_PATCHES || d->pat.mode != PAT_NORMAL) return;
  int tab = ui_sub_tab_at(&d->pat.tabs, x, y);
  if (tab >= 0) {
    if (tab != d->pat.sub) set_sub(d, tab);
    return;
  }
  if (y < d->list.y || x < d->list.x || x >= d->list.x + d->list.bar_w) return;
  int r = (y - d->list.y) / d->list.rh;
  if (r >= d->list.rows) return;
  int *sel = &d->pat.sel[d->pat.sub];
  if (d->list.top + r == *sel) tab_patches_key(d, KEY_ENTER, 0);
  else {
    *sel = d->list.top + r;
    shown_read(d, 1);
  }
}
