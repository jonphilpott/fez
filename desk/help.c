/* The F1 help screen: a full-window page that lists the keys for someone who has never used the app. It draws over the tiles
   (the synth keeps running underneath) and swallows every key except the ones that close or scroll it, so a stray press
   cannot change a patch while the page is open.

   The text lives in two plain tables, one per column. A line with no key is a heading. Descriptions are kept short (about 31
   characters) so a column is 48 characters wide. In a window too narrow for two columns, both tables are shown one after the
   other and Up/Down scroll the page. */
#include "desk.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

typedef struct {
  const char *key, *text;
} HelpLine;

/* ---- the left column: getting around and making sound ---- */
static const HelpLine LEFT[] = {
    {NULL,              "MOVING AROUND"                   },
    {"Ctrl+Arrows",     "jump to the tile that way"       },
    {"Ctrl+[  Ctrl+]",  "previous / next tab"             },
    {"[  ]",            "previous / next page in a tab"   },
    {"Ctrl+Tab",        "next window layout (there are 5)"},
    {"Up / Down",       "pick a row; its help shows below"},
    {"Left / Right",    "change it: tap fine, hold fast"  },
    {"Shift+L / R",     "change it in big steps"          },
    {"0-9, Enter",      "type a value in the units shown" },
    {"Esc",             "cancel what you are typing"      },
    {"Ctrl+=  Ctrl+-",  "text bigger / smaller"           },
    {"Ctrl+F",          "full screen on / off"            },
    {"Ctrl+M",          "cycle the screen's ink (saved)"  },
    {"Ctrl+Q",          "quit (asks first)"               },
    {"F1",              "this help (F1 or Esc closes it)" },
    {"F2",              "setup: audio, MIDI, OSC, pots,"  },
    {"",                "and the speed test"              },
    {"F5",              "go to the editor tab"            },
    {"F6",              "go to the ctrl tab"              },
    {"F7",              "go to the devices tab"           },
    {"F8",              "go to the matrix tab"            },
    {"F9",              "go to the keys tab"              },
    {"Alt",             "works like Ctrl, everywhere"     },
#ifdef __APPLE__
    {"Cmd",             "works like Ctrl (not Cmd+Tab)"   },
#endif
    {"",                ""                                },
    {NULL,              "MAKING SOUND"                    },
    {"Ctrl+G",          "play one note (fire the gate)"   },
    {"Ctrl+P",          "pulsers on / off"                },
    {"Ctrl+7 8 9 0",    "fire pulser P0 P1 P2 P3"         },
    {"Shift+Esc",       "mute / unmute (a quick fade)"    },
    {"CTRL tab",        "top row LEVEL: master volume"    },
    {"KEYS tab",        "the keyboard plays notes"        },
    {"  low row",       "Z S X D C V G B H N J M"         },
    {"  high row",      "Q 2 W 3 E R 5 T 6 Y 7 U"         },
    {"",                "I 9 O 0 P"                       },
    {"  K L ; '",       "pads: trigger their blocks"      },
    {"  Shift+K L ; '", "assign a pad's blocks"           },
    {"  Space",         "let go of every key"             },
    {"PLAY tab",        "sliders for the pots MP0-MP15"   },
    {"  1 to 8",        "raise a slider (hold: faster)"   },
    {"  Q to I",        "lower the slider over it"        },
    {"  double tap",    "all the way up / down"           },
    {"  Space",         "swap MP0-7 and MP8-15"           },
    {"  A to K",        "trigger blocks 0 to 7"           },
    {"  Z to ,",        "trigger blocks 8 to 15"          },
    {"  Shift+them",    "what triggers that block"        },
    {"",                ""                                },
    {NULL,              "TRIGGER POP-UP"                  },
    {"DEVICES, CTRL",   "Enter on a set of blocks"        },
    {"Arrows",          "move"                            },
    {"Space  Enter",    "tick / untick a block or source" },
    {"Esc",             "close it"                        },
    {"",                ""                                },
    {NULL,              "BUFFER TAB"                      },
    {"Space  S",        "start / stop the picked voice"   },
    {"R  F",            "record a one-shot / freeze"      },
    {"C",               "empty the tape"                  },
    {"",                ""                                },
    {NULL,              "SEQ TAB"                         },
    {"Up / Down",       "a step, then LENGTH SENDS CLOCK" },
    {"Left / Right",    "its note (Shift: next note)"     },
    {"",                "LENGTH; SENDS: pitch or gate"    },
    {"A to G",          "type a note: c#3, bb2, g"        },
    {"Space",           "on/off; SENDS; CLOCK restarts"   },
    {"Enter",           "clock the sequencer once"        },
    {"R",               "restart (next clock: step 1)"    },
    {"P  T",            "clock sends pitch / gate"        },
    {"+  -",            "steps in the loop (1 to 8)"      },
    {"",                ""                                },
    {NULL,              "PULSERS TAB"                     },
    {"Up / Down",       "pick a line"                     },
    {"Left / Right",    "along it; Tab: every cell"       },
    {"Space  Enter",    "toggle the cell"                 },
    {"Enter on rate",   "adjust it with Left/Right"       },
    {"0-9, Enter",      "type a rate in BPM"              },
    {"+  -   F",        "rate up / down;  fire it now"    },
    {"",                ""                                },
    {NULL,              "FX TAB"                          },
    {"[  ]  Tab",       "DELAY / SPRING / LEVEL page"     },
    {"Space  Enter",    "freeze tape / spring or Fezverb" },
    {"",                ""                                },
};

/* ---- the right column: files, recording, the editor ---- */
static const HelpLine RIGHT[] = {
    {NULL,             "PATCHES AND RECORDING"           },
    {"PATCHES tab",    "Enter loads the picked patch"    },
    {"Left / Right",   "FILES / EXAMPLES"                },
    {"letters",        "type to filter the list"         },
    {"Ctrl+S",         "save under a name (any tab)"     },
    {"Ctrl+N",         "new blank patch (asks first)"    },
    {"Ctrl+D",         "delete the picked patch (asks)"  },
    {"Ctrl+T",         "start / stop recording to WAV"   },
    {"patch files",    "~/FEZ/patches"                   },
    {"recordings",     "~/FEZ/recordings"                },
    {"",               ""                                },
    {NULL,             "THE EDITOR"                      },
    {"Ctrl+Enter",     "apply the code"                  },
    {"Ctrl+R",         "apply this block and run it once"},
    {"Tab",            "complete the word; Tab again"    },
    {"",               "tries the next, lit in the text" },
    {"Up Down Enter",  "popup: pick a word, insert it"   },
    {"F3",             "palette: find words, registers"  },
    {"[  ]",           "previous / next block"           },
    {"Ctrl+A  Ctrl+E", "start / end of the line"         },
    {"Ctrl+K",         "delete to the end of the line"   },
    {"Ctrl+Backspace", "delete the word before it"       },
    {"Ctrl+/",         "comment / uncomment the line"    },
    {"Ctrl+B",         "what triggers this block"        },
    {"Ctrl+Z  Ctrl+Y", "undo / redo"                     },
    {"Ctrl+C X V",     "copy / cut / paste"              },
    {"",               "brackets page, they are not text"},
    {"",               ""                                },
    {NULL,             "THE STATUS BAR"                  },
    {"CPU",            "audio load; the tick is the"     },
    {"",               "worst of the last 3 seconds"     },
    {"CLIP",           "output reached full scale"       },
    {"MUTED  REC",     "shown there while on"            },
    {"tab keys",       "the keys of the tab in front;"   },
    {"",               "the patch name gives way to them"},
};

#define COUNT(a)  ((int)(sizeof(a) / sizeof((a)[0])))
#define COL_WIDTH 48 /* characters in one column: 2 x 48 + 2 fits the 1024-wide window at the default text size */
#define KEY_WIDTH 15 /* characters before the description: the longest key ("Ctrl+Backspace") and a space */

/* The two tables are one list: LEFT, then RIGHT. The wide page cuts it into two columns of about the same length at a group
   heading (a group is never split), the heading that leaves the longer column shortest. */
static int help_total(void) { return COUNT(LEFT) + COUNT(RIGHT); }
static const HelpLine *help_line(int i) { return i < COUNT(LEFT) ? &LEFT[i] : &RIGHT[i - COUNT(LEFT)]; }
static int help_split(void) {
  int total = help_total(), best = total, best_longest = total;
  for (int i = 1; i < total; i++) {
    if (help_line(i)->key) continue; /* only at a heading */
    int longest = i > total - i ? i : total - i;
    if (longest < best_longest) {
      best_longest = longest;
      best = i;
    }
  }
  return best;
}

/* One line at column `col` of page p, in the row at y (lh high): a heading is a group heading with its dotted rule across
   the column; any other line is its key in the ink, then the description, dimmer. */
static void draw_line(UiPage *p, const HelpLine *l, int col, int colw, int y, int lh) {
  int x = p->x + col * p->cw;
  if (!l->key) {
    UiPage h = *p;
    h.x = x;
    h.w = colw * p->cw - p->cw;
    h.y = y;
    h.pitch = lh;
    ui_group(&h, l->text, NULL);
    return;
  }
  char text[96]; /* cut to the column, so it never runs into the next one */
  snprintf(text, sizeof text, "%.*s", colw - KEY_WIDTH - 1, l->text);
  ui_glyphs(p, x, y, lh, l->key, UI_T_PLAIN);
  ui_glyphs(p, x + KEY_WIDTH * p->cw, y, lh, text, UI_T_DIM);
}

void desk_help_draw(Desk *d) {
  Canvas *cv = &d->cv;
  int s = d->scale, status = desk_status_height(d);
  UiPage p;
  gfx_unclip(cv);
  gfx_fill(cv, 0, 0, cv->w, cv->h - status, gfx_colour(COL_BG)); /* cover the tiles, leave the status bar */
  ui_begin(&p, d, 8 * s, 4 * s, cv->w - 16 * s, cv->h - status - 8 * s);
  UiRect whole = {0, 0, cv->w, cv->h - status};
  ui_box(&p, whole);
  gfx_clip(cv, 0, 0, cv->w, cv->h - status);

  ui_group(&p, "FEZ HELP", "version " FEZ_VERSION);
  int lh = p.ch + s, cols = (p.w + p.cw) / p.cw, top_y = p.y + 2 * s; /* a line's height; characters across */
  int avail = (p.bottom - top_y) / lh;                                /* lines under the title */
  int total = help_total();
  int colw =
      (cols - 2) / 2 > 64 ? 64 : (cols - 2) / 2; /* two columns share the width; more room means longer descriptions */
  if (cols < 2 * COL_WIDTH + 2) colw = COL_WIDTH;
  if (cols >= 2 * COL_WIDTH + 2) { /* wide: two columns side by side, scrolled together */
    int split = help_split(), n1 = split, n2 = total - split, longest = n1 > n2 ? n1 : n2;
    int max_top = longest > avail ? longest - avail : 0; /* 0 when both columns fit, as on a tall window */
    if (d->help_top > max_top) d->help_top = max_top;
    for (int r = 0; r < avail; r++) {
      int i = d->help_top + r;
      if (i < n1) draw_line(&p, help_line(i), 0, colw, top_y + r * lh, lh);
      if (i < n2) draw_line(&p, help_line(split + i), colw + 2, colw, top_y + r * lh, lh);
    }
    if (max_top > 0) ui_scrollbar(&p, p.x + p.w + p.cw, top_y, avail * lh, d->help_top, avail, longest);
  } else { /* narrow: one long page, scrolled with Up/Down */
    int max_top = total > avail ? total - avail : 0;
    if (d->help_top > max_top) d->help_top = max_top;
    for (int r = 0; r < avail && d->help_top + r < total; r++)
      draw_line(&p, help_line(d->help_top + r), 0, cols - 1, top_y + r * lh, lh);
    if (max_top > 0) ui_scrollbar(&p, p.x + p.w + p.cw, top_y, avail * lh, d->help_top, avail, total);
  }
  gfx_unclip(cv);
}

/* Returns 1 if the page took the key. While it is open it takes all of them. */
int desk_help_key(Desk *d, int key) {
  if (key == KEY_F1 || key == KEY_ESC) {
    d->help = 0;
    return 1;
  }
  if (key == KEY_UP && d->help_top > 0) d->help_top--;
  else if (key == KEY_DOWN) d->help_top++; /* the draw routine clamps it at the end */
  return 1;
}
