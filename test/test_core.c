/* Test runner: builds to ./test_core (make test). Each test_* function lives in its own file. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tables.h"
#include "reg_names.h"
#include "fez.h"
#include "vm.h"
#include "words.h"
#include "scales.h"
#include "regview.h"
#include "test.h"

int test_fails = 0;

void test_tables(void) {
  CHECK(PARAM_COUNT > 30, "param table has entries");
  CHECK(PATCH_COUNT == 14, "fourteen example patches");
  CHECK(strcmp(PATCH_TABLE[0].name, "Tide Pools") == 0, "first patch is Tide Pools");
  for (int i = 0; i < HELP_COUNT; i++)
    CHECK(strlen(HELP_TABLE[i].text) <= 49, "help line fits the Brick screen (49 characters)");
  for (int i = 0; i < NAME_COUNT; i++) /* the editor's help line and the manual show it for every register name */
    if (!regview_help(NAME_TABLE[i].name)[0]) {
      printf("  no help for %s\n", NAME_TABLE[i].name);
      CHECK(0, "every register name has a help line");
    }
  int found = 0;
  for (int i = 0; i < PARAM_COUNT; i++)
    if (strcmp(PARAM_TABLE[i].name, "MDRES") == 0 && PARAM_TABLE[i].addr == REG_MDRES) found = 1;
  CHECK(found, "the table and the generated REG_MDRES agree on where MDRES lives");
  CHECK(SRC_COUNT == NUM_SOURCES, "the matrix source table and NUM_SOURCES agree");
  /* the register map: no two parameters share an address, the complex oscillator's wave and blend sit in the voice run
     (between PITCH and GATE), and numbered families are contiguous */
  for (int i = 0; i < PARAM_COUNT; i++)
    for (int j = i + 1; j < PARAM_COUNT; j++)
      CHECK(PARAM_TABLE[i].addr != PARAM_TABLE[j].addr, "two parameters share an address");
  CHECK(REG_CXWAVE > REG_PITCH && REG_CXBLEND < REG_GATE && REG_GATE < REG_CV0,
        "CXWAVE and CXBLEND belong to the voice run");
  CHECK(REG_LPG == REG_GATE + 1 && REG_GLIDE == REG_LPG + 1 && REG_CV0 == REG_GLIDE + 1,
        "LPG and GLIDE sit in the voice run, between GATE and CV0");
  CHECK(REG_CV3 == REG_CV0 + 3 && REG_MP15 == REG_MP0 + 15, "numbered families are contiguous");
  CHECK(!strcmp(SRC_TABLE[9].name, "MP0") && !strcmp(SRC_TABLE[24].name, "MP15") && !strcmp(SRC_TABLE[25].name, "CADENS") &&
            !strcmp(SRC_TABLE[35].name, "KB"),
        "the sixteen pots are matrix sources 9..24, in one run");
  CHECK(HZ_TAB[0] == 0 && HZ_TAB[256] == 65536, "hz table runs from log2(1) to log2(2) in Q16");
  /* the word table describes every operation, in the same order as the compiler's list, with every field filled in */
  /* the CTRL list's read-only and write-only marks agree with what the register file really does */
  {
    static FezSynth t;
    static RegEntry list[NUM_REGS];
    int n = regview_list(list, NUM_REGS), ok = 1;
    for (int i = 0; i < n; i++) {
      unsigned f = 0;
      fez_init(&t, 1);
      if (list[i].ro && list[i].addr != REG_LEVEL) {
        fez_write(&t, list[i].addr, 1, 0, &f);
        if (!f) {
          ok = 0;
          printf("  %s is marked read-only but can be written\n", list[i].name);
        }
      } /* LEVEL: knob-owned, writes are ignored quietly */
      f = 0;
      if (!list[i].wo) {
        fez_read(&t, list[i].addr, 0, &f);
        if (f) {
          ok = 0;
          printf("  %s cannot be read but is not marked write-only\n", list[i].name);
        }
      }
    }
    CHECK(ok, "read-only and write-only marks match the register file");
  }
  {
    int ok = 1; /* every example route names a real source */
    for (int p = 0; p < PATCH_COUNT; p++)
      for (int i = 0; i < PATCH_TABLE[p].nroutes; i++)
        if (fez_source_index(PATCH_TABLE[p].routes[i].src) < 1) {
          ok = 0;
          printf("  %s: unknown source %s\n", PATCH_TABLE[p].name, PATCH_TABLE[p].routes[i].src);
        }
    CHECK(ok, "every example patch route names a real matrix source");
  }
  /* REG_LIMITS: in address order with no overlap, a row for every named register and for nothing else, and a write goes no
     further than the row says */
  {
    static FezSynth t;
    int ordered = 1, named = 1, held = 1;
    for (int i = 0; i < REG_LIMITS_COUNT; i++) {
      const RegLimits *r = &REG_LIMITS[i];
      if (r->first > r->last || r->lo > r->hi || (i && r->first <= REG_LIMITS[i - 1].last)) ordered = 0;
      for (int a = r->first; a <= r->last; a++)
        if (!fez_reg_name(a)) {
          named = 0;
          printf("  REG_LIMITS covers address %d, which has no name\n", a);
        }
    }
    for (int i = 0; i < NAME_COUNT; i++) {
      int a = NAME_TABLE[i].addr;
      const RegLimits *r = fez_reg_limits(a);
      if (!r) {
        named = 0;
        printf("  %s has no row in REG_LIMITS\n", NAME_TABLE[i].name);
        continue;
      }
      if (r->flags & (REG_RO | REG_WO)) continue;
      fez_init(&t, 1);
      fez_reg_write(&t, a, -32768);
      int low = fez_reg_read(&t, a);
      fez_reg_write(&t, a, 32767);
      if (low != r->lo || fez_reg_read(&t, a) != r->hi) {
        held = 0;
        printf("  %s is not held to its limits\n", NAME_TABLE[i].name);
      }
    }
    CHECK(ordered, "REG_LIMITS is in address order, with sensible limits");
    CHECK(named, "REG_LIMITS and NAME_TABLE cover the same registers");
    CHECK(held, "a write is clamped to the register's limits");
  }
  CHECK(PARAM_COUNT <= PARAM_MAX, "every parameter has a smoothing slot in the audio side (PARAM_MAX in audio.h)");
  CHECK(WORD_COUNT == OP_COUNT, "the word table has one entry per operation");
  for (int i = 0; i < WORD_COUNT && i < OP_COUNT; i++) {
    CHECK(strcmp(WORD_TABLE[i].name, OP_NAMES[i]) == 0, "the word table runs in the same order as OP_NAMES");
    CHECK(WORD_TABLE[i].stack[0] == '(' && WORD_TABLE[i].text[0] != '\0',
          "every word has a stack picture and a description");
    if (strlen(WORD_TABLE[i].text) > WORD_TEXT_MAX)
      printf("  %s: %d characters\n", WORD_TABLE[i].name, (int)strlen(WORD_TABLE[i].text));
    CHECK(strlen(WORD_TABLE[i].text) <= WORD_TEXT_MAX,
          "every word's description is short enough for a status line (WORD_TEXT_MAX)");
  }
}

/* Typing a value in the units shown (regview_parse_param): format then parse gives back a raw value that reads the same, a few typed
   strings per unit, and the matrix weight helpers (pitch routes in semitones, steps that scale with the weight). */
static void test_regview(void) {
  static FezSynth s;
  fez_init(&s, 1);
  char a[48], b[48];
  int raw, checked = 0;
  for (int i = 0; i < PARAM_COUNT + 40; i++) {
    int addr = i < PARAM_COUNT        ? PARAM_TABLE[i].addr
               : i < PARAM_COUNT + 8  ? REG_GPOS0 + (i - PARAM_COUNT)
               : i < PARAM_COUNT + 16 ? REG_GRATE0 + (i - PARAM_COUNT - 8)
               : i < PARAM_COUNT + 24 ? REG_GLEN0 + (i - PARAM_COUNT - 16)
               : i < PARAM_COUNT + 32 ? REG_GLVL0 + (i - PARAM_COUNT - 24)
                                      : REG_SLT0 + (i - PARAM_COUNT - 32) % 4;
    if (addr == REG_GATE || !regview_has_units(&s, addr)) continue;
    for (int v = 1; v < 32767; v += 613) {
      if (regview_fmt_device(a, sizeof a, &s, addr, v)) {
      } else regview_fmt_param(a, sizeof a, addr, v);
      /* a bare number is in the unit the row shows now, so put the register where it is shown, as typing would find it */
      s.mem[addr] = (int16_t)v;
      int ok = regview_parse_param(&s, addr, a, &raw);
      if (ok) {
        if (regview_fmt_device(b, sizeof b, &s, addr, raw)) {
        } else regview_fmt_param(b, sizeof b, addr, raw);
      }
      /* the same reading, or (where the display keeps few digits, "0.1Hz" then "0.10Hz", or "1.0k" then "1000Hz") one that settles:
         reading the result back gives the result */
      int again = 0;
      if (ok && strcmp(a, b)) regview_parse_param(&s, addr, b, &again);
      if (!ok || (strcmp(a, b) && again != raw)) {
        printf("  %d: '%s' parsed %d, shows '%s'\n", addr, a, ok, ok ? b : "");
        CHECK(0, "format then parse reads back the same");
      }
      checked++;
    }
  }
  CHECK(checked > 400, "the round trip covered every register with units");
  s.mem[REG_REL] = 9000;
  CHECK(regview_parse_param(&s, REG_FOLD, "50", &raw) && raw == 16384, "50 on a percent row is half the range");
  CHECK(regview_parse_param(&s, REG_FOLD, "12.5%", &raw) && raw == 4096, "decimals and a % suffix");
  CHECK(regview_parse_param(&s, REG_REL, "1.5s", &raw) && fabs(rel_sec(raw) - 1.5) < 0.01, "1.5s on a time");
  CHECK(regview_parse_param(&s, REG_REL, "200ms", &raw) && fabs(rel_sec(raw) - 0.2) < 0.005, "200ms on a time");
  s.mem[REG_REL] = 3000;
  CHECK(regview_parse_param(&s, REG_REL, "200", &raw) && fabs(rel_sec(raw) - 0.2) < 0.005,
        "a bare number is ms while the row reads in ms");
  s.mem[REG_REL] = 30000;
  CHECK(regview_parse_param(&s, REG_REL, "2", &raw) && fabs(rel_sec(raw) - 2) < 0.02,
        "a bare number is seconds while the row reads in seconds");
  CHECK(regview_parse_param(&s, REG_CUTOFF, "2k", &raw) && fabs(cut_hz(raw) - 2000) < 20, "2k on a frequency");
  CHECK(regview_parse_param(&s, REG_CUTOFF, "440Hz", &raw) && fabs(cut_hz(raw) - 440) < 5, "440Hz on a frequency");
  CHECK(regview_parse_param(&s, REG_PITCH, "c#3", &raw) && raw == 49 * 256, "a note name on PITCH");
  CHECK(regview_parse_param(&s, REG_PITCH, "A4+12", &raw) && raw == 69 * 256 + 31, "a note with cents");
  CHECK(!regview_parse_param(&s, REG_PITCH, "banana", &raw), "nonsense is refused");
  CHECK(!regview_has_units(&s, REG_CV0) && !regview_has_units(&s, REG_LFOWAVE), "a plain register or a switch is typed raw");
  CHECK(regview_parse_setting(&s, REG_LZRATE, "1", &raw) && fabs(lz_units_per_sec(raw) - 1.0) < 0.05,
        "a Lorenz speed in units per second");
  CHECK(regview_parse_setting(&s, REG_QROOT, "d3", &raw) && raw == 50 * 256, "a root note on a device page");
  CHECK(regview_parse_setting(&s, REG_TMCHANCE, "0", &raw) && raw == 0 &&
            regview_parse_setting(&s, REG_TMCHANCE, "100", &raw) && raw == 16384,
        "0% random is a locked loop, 100% the coin toss");
  CHECK(regview_parse_param(&s, REG_GLIDE, "off", &raw) && raw == 0 && regview_parse_param(&s, REG_GLIDE, "0", &raw) && raw == 0,
        "off, or a typed 0, turns GLIDE off");
  CHECK(regview_parse_param(&s, REG_GLIDE, "200ms", &raw) && fabs(slew_sec(raw) - 0.2) < 0.005, "200ms on GLIDE");
  CHECK(regview_parse_param(&s, REG_GLIDE, "1ms", &raw) && raw > 0, "the shortest glide is not off");
  /* matrix weights */
  CHECK(regview_is_pitch(REG_PITCH) && regview_is_pitch(REG_MDPITCH) && !regview_is_pitch(REG_CUTOFF),
        "the pitch destinations");
  for (int pitch = 0; pitch <= 32767; pitch++) {
    char note[20];
    regview_fmt_note(note, sizeof note, pitch);
    CHECK(regview_parse_param(&s, REG_PITCH, note, &raw) && abs(raw - pitch) <= 1,
          "every pitch survives display to the nearest cent");
  }
  CHECK(regview_parse_weight(REG_PITCH, "10000000", &raw) && raw == 32767,
        "large positive weight saturates before conversion");
  CHECK(regview_parse_param(&s, REG_PITCH, "-1e99", &raw) && raw == 0, "large negative pitch saturates");
  CHECK(!regview_parse_weight(REG_PITCH, "nan", &raw) && !regview_parse_param(&s, REG_FOLD, "inf", &raw),
        "non-finite entries rejected");
  CHECK(regview_parse_weight(REG_PITCH, "0.25", &raw) && raw == 64, "0.25 semitones on a pitch route is raw 64");
  CHECK(regview_parse_weight(REG_PITCH, "0.25st", &raw) && raw == 64, "the st suffix is optional");
  CHECK(regview_parse_weight(REG_CUTOFF, "50", &raw) && raw == 16384, "50 on another route is 50%");
  CHECK(regview_parse_weight(REG_CUTOFF, "-12.5", &raw) && raw == -4096, "negative weights with decimals");
  regview_fmt_weight(a, sizeof a, REG_PITCH, 64);
  CHECK(!strcmp(a, "+0.25st"), "a pitch weight reads in semitones");
  regview_fmt_weight(a, sizeof a, REG_PITCH, -3072);
  CHECK(!strcmp(a, "-12st"), "a negative whole-semitone weight");
  regview_fmt_weight(a, sizeof a, REG_CUTOFF, 131);
  CHECK(!strcmp(a, "0.4%"), "a small percent has a decimal");
  regview_fmt_weight(a, sizeof a, REG_CUTOFF, 16384);
  CHECK(!strcmp(a, "50%"), "a large percent has none");
  int w = 0, presses = 0; /* stepping up from zero reaches a gentle vibrato in a few presses */
  while (w < 50 && presses < 100) {
    w = regview_step_weight(w, 1, STEP_TAP);
    presses++;
  }
  CHECK(presses <= 16, "the step sequence from 0 reaches raw 50 in a few presses");
  w = 0;
  presses = 0;
  while (w < 50 && presses < 100) {
    w = regview_step_weight(w, 1, STEP_COARSE);
    presses++;
  }
  CHECK(presses <= 4, "coarse steps reach raw 50 faster");
  w = 12; /* down through zero to the other side, and a big weight steps big */
  for (int k = 0; k < 6; k++) w = regview_step_weight(w, -1, STEP_TAP);
  CHECK(w < 0, "stepping through zero reaches the other sign");
  CHECK(regview_step_weight(0, 1, STEP_TAP) > 0 && regview_step_weight(0, -1, STEP_TAP) < 0, "zero steps either way");
  CHECK(regview_step_weight(32000, -1, STEP_TAP) == 32000 - 2048, "a big weight steps by at most 2048");
}

int main(void) {
  test_tables();
  test_regview();
  test_vm();
  test_patchfile();
  test_audio();
  test_pad();
  test_setup();
  test_play();
  test_touch();
  if (test_fails) {
    printf("%d test(s) failed\n", test_fails);
    return 1;
  }
  printf("all tests ok\n");
  return 0;
}
