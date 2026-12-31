/* Tests for the language itself: what the compiler accepts, and the rule that every token is one slot. */
#include <stdio.h>
#include <string.h>
#include "fez.h"
#include "reg_names.h"
#include "vm.h"
#include "scales.h"
#include "test.h"

static Compiled c;

/* Compile some source; returns 1 if it compiled. The result is left in c. */
static int compiles(const char *src) {
  vm_compile(&c, src, BLOCK_SLOTS);
  return c.ok;
}

/* Run source as block 0 on a fresh synth and read back a scratch register. */
static int run_and_read(const char *src, int reg) {
  static FezSynth s;
  fez_init(&s, 1);
  vm_set_block(&s.vm, 0, src);
  fez_reg_write(&s, REG_RUN, 0);
  fez_tick(&s, 20);
  return fez_reg_read(&s, reg);
}

/* Run source as block 0 once and return the one-line fault message (vm_fault_text). */
static const char *why_of(const char *src) {
  static FezSynth s;
  static char out[80];
  fez_init(&s, 1);
  vm_set_block(&s.vm, 0, src);
  vm_run_block(&s.vm, 0);
  vm_fault_text(&s.vm.blocks[0], out, sizeof out);
  return out;
}

void test_vm(void) {
  /* fault messages: one line that names the mistake */
  CHECK(!strcmp(why_of("5 !"), "! needs 2, stack had 1"), "underflow says what the word needs and what it had");
  CHECK(!strcmp(why_of("5 KBGATE !"), "! to KBGATE: cannot be written"), "a bad write names the register");
  CHECK(!strcmp(why_of("9999 @ DROP"), "@ from 9999: cannot be read"), "a bad read gives the address");
  CHECK(!strcmp(why_of("3 JMP"), "JMP to label 3: no such label"), "a missing label is named");
  CHECK(!strcmp(why_of("5 0 / DROP"), "/ by zero (gave 0)"), "divide by zero is named, and the block runs on");
  CHECK(!strcmp(why_of("1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17"), "a number: stack full (16 deep)"),
        "overflow says the stack is full");
  CHECK(!strcmp(why_of("1 2 +"), ""), "no fault, no message");

  /* a block sets a pulser's rate: 600 per minute is every 100 ms, so in one second of 5 ms ticks pulser 0 fires 10 times */
  CHECK(run_and_read("600 PRATE0 !", REG_PRATE0) == 600 && run_and_read("5 PRATE0 !", REG_PRATE0) == 10,
        "PRATE is written by a block, clamped to 10..600");
  {
    static FezSynth s;
    fez_init(&s, 1);
    vm_set_block(&s.vm, 0, "600 PRATE0 !");
    fez_reg_write(&s, REG_RUN, 0);
    fez_tick(&s, 5); /* sets the rate (RUN triggers block 0 once) */
    vm_set_block(&s.vm, 1, "S1 @ 1 + S1 !");
    s.mem[REG_PBLK0] = 2; /* pulser 0 triggers only block 1, which counts its pulses */
    s.pulsers[0].on = 1;
    s.pulsers[0].acc = 0;
    for (int i = 0; i < 200; i++) fez_tick(&s, 5);
    CHECK(fez_reg_read(&s, REG_S1) == 10, "a pulser follows the rate a block wrote");
  }

  /* a pulse due exactly on a tick is not a tick late: at 450 a minute (every 133.333... ms) pulse n is due at tick
     n x 12000 / 450, rounded up, as there are 12000 ticks of 5 ms in a minute */
  {
    static FezSynth s;
    fez_init(&s, 1);
    fez_load_blank(&s);
    fez_reg_write(&s, REG_PRATE0, 450);
    fez_compute_eff(&s); /* the pulser reads its rate from eff */
    s.pulsers[0].on = 1;
    s.pulsers[0].acc = 0;
    long pulses = 0, off_time = 0;
    for (long tick = 1; tick <= 12000; tick++) {
      fez_tick(&s, 5);
      if (s.pulsers[0].last_fire != s.tick_count) continue;
      pulses++;
      if (tick != (pulses * 12000 + 449) / 450) off_time++;
    }
    CHECK(pulses == 450 && off_time == 0, "at 450 a minute every pulse fires on the tick it is due");
  }

  /* triggers: each source triggers the blocks in its set; a block triggered several times in one tick runs once */
  {
    static FezSynth s;
    fez_init(&s, 1);
    fez_load_blank(&s);
    for (int b = 0; b < NUM_BLOCKS; b++) { /* block b counts its runs in scratch register b */
      char src[32];
      snprintf(src, sizeof src, "S%d @ 1 + S%d !", b, b);
      vm_set_block(&s.vm, b, src);
    }
    fez_reg_write(&s, REG_PBLK0, fez_i16(0x8001)); /* pulser 0: blocks 0 and 15 (15 is the sign bit) */
    CHECK(fez_reg_read(&s, REG_PBLK0) == -32767, "a set holding block 15 reads negative");
    fez_pulse(&s, 0);
    fez_pad(&s, 0);
    fez_reg_write(&s, REG_RUN, 0); /* block 0 three ways at once (pad 0's set is block 0) */
    fez_tick(&s, 5);
    CHECK(fez_reg_read(&s, REG_S0) == 1 && fez_reg_read(&s, REG_S15) == 1,
          "a pulser triggers its whole set, and a block hit three times runs once");
    CHECK(s.block_last_run[0] == s.tick_count && s.block_last_run[1] == 0,
          "the blocks that ran are stamped, for the lights");
    fez_reg_write(&s, REG_CABLK, 2);
    fez_reg_write(&s, REG_CAROW, 0);
    fez_reg_write(&s, REG_CARULE, 255);
    fez_reg_write(&s, REG_CATAP, 0);
    fez_reg_write(&s, REG_CASTEP, 1);
    fez_tick(&s, 5); /* rule 255: every cell is born */
    CHECK(fez_reg_read(&s, REG_S1) == 1, "a birth at the automaton's tap triggers CABLK's blocks");
    fez_reg_write(&s, REG_KBBLK, 4 | 8);
    fez_note_on(&s, 60);
    fez_note_off(&s, 60);
    fez_tick(&s, 5);
    CHECK(fez_reg_read(&s, REG_S2) == 1 && fez_reg_read(&s, REG_S3) == 1, "a key press triggers KBBLK's blocks");
    fez_reg_write(&s, REG_PADBLK2, 1 << 4);
    fez_pad(&s, 2);
    fez_pad(&s, 7);
    fez_tick(&s, 5);
    CHECK(fez_reg_read(&s, REG_S4) == 1, "a pad triggers its set (and a pad that does not exist does nothing)");
    fez_reg_write(&s, REG_LZBLK, 1 << 5);
    s.lz.x = -0.001;
    s.lz.y = 1;
    s.lz.z = 1; /* X about to cross zero upwards */
    fez_tick(&s, 5);
    fez_tick(&s, 5);
    CHECK(fez_reg_read(&s, REG_S5) == 1, "X crossing zero triggers LZBLK's blocks on the next tick");
    unsigned f = 0;
    fez_write(&s, REG_RUN, 16, 0, &f);
    CHECK(f == FAULT_ADDR && s.trig == 0, "RUN refuses a block that does not exist");
    CHECK(fez_block_sources(&s, 0) == (1 | 1 << 7) && fez_block_sources(&s, 15) == 1 && fez_block_sources(&s, 6) == 0,
          "fez_block_sources: block 0 is triggered by P0 and PAD0, block 15 by P0, block 6 by nothing");
    s.mem[REG_SQPUL] = 1;
    s.mem[REG_PBLK0] = 0;
    int step = s.sq_cur;
    fez_pulse(&s, 0);
    fez_tick(&s, 5);
    CHECK(s.sq_cur != step && fez_reg_read(&s, REG_S0) == 1, "a pulser with no blocks still clocks the sequencer");
  }

  /* every destination the matrix accepts really moves (ATK, REL and LFORATE once took routes and ignored them) */
  { /* the mod voice's gate registers are matrix destinations; MDGATE, like GATE, is not */
    static FezSynth s;
    unsigned f = 0;
    fez_init(&s, 1);
    fez_set_route(&s, REG_MP0, REG_MDLPG, 8192, &f);
    fez_set_route(&s, REG_MP0, REG_MDATK, 8192, &f);
    fez_set_route(&s, REG_MP0, REG_MDREL, 8192, &f);
    CHECK(f == 0 && s.nroutes == 3, "routes to MDLPG, MDATK and MDREL");
    fez_set_route(&s, REG_MP0, REG_MDGATE, 8192, &f);
    CHECK((f & FAULT_ADDR) && s.nroutes == 3, "no route to MDGATE");
  }

  {
    static FezSynth s;
    unsigned f = 0;
    fez_init(&s, 1);
    s.nroutes = 0;
    s.mem[REG_PRATE0] = 120;                           /* start clear of the example patch fez_init loads */
    fez_set_pot(&s, 0, 32767);                         /* MP0 full up: the source for these routes */
    fez_set_route(&s, REG_MP0, REG_PRATE0, 16384, &f); /* half weight: half the pulser range on top of 120 */
    fez_set_route(&s, REG_MP0, REG_LFORATE, 4096, &f);
    fez_set_route(&s, REG_MP0, REG_LZRATE, 8192, &f);
    fez_set_route(&s, REG_MP0, REG_GPOS3, 8192, &f);
    fez_set_route(&s, REG_MP0, REG_GLVL7, 8192, &f);
    fez_set_route(&s, REG_MP0, REG_ATK, 8192, &f);
    CHECK(f == 0 && s.nroutes == 6, "the new destinations take routes");
    fez_tick(&s, 5);
    CHECK(s.eff[REG_PRATE0] == fez_round(120 + 16384 * 32767.0 / 32768 * 590 / 32767),
          "PRATE's modulation is scaled to 10..600 per minute");
    CHECK(s.eff[REG_LFORATE] > s.mem[REG_LFORATE] && s.eff[REG_LZRATE] > s.mem[REG_LZRATE],
          "LFORATE and LZRATE are modulated");
    CHECK(s.eff[REG_GPOS3] > 8000 && s.eff[REG_GLVL0 + 7] > 8000, "buffer voices other than 0 are modulated");
    vm_set_block(&s.vm, 0, "100 ATK ! 1 GATE !");
    fez_reg_write(&s, REG_RUN, 0);
    fez_tick(&s, 5);
    CHECK(s.env.atk > atk_sec(100) * 2,
          "the gate takes ATK with its modulation, at once, even when the block just wrote ATK");
    fez_set_route(&s, REG_MP0, REG_PRATE0, 32767, &f);
    fez_tick(&s, 5);
    CHECK(s.eff[REG_PRATE0] == PRATE_MAX, "a pulser rate stops at 600 however much is routed to it");
    fez_remove_route(&s, 1); /* LFORATE's route: the rest move up, in order */
    CHECK(s.nroutes == 5 && s.routes[0].dst == REG_PRATE0 && s.routes[1].dst == REG_LZRATE && s.routes[4].dst == REG_ATK,
          "removing a route keeps the others in order");
    fez_remove_route(&s, 5);
    fez_remove_route(&s, -1);
    CHECK(s.nroutes == 5, "removing a route that is not there does nothing");
    s.nroutes = 0;
    f = 0;
    fez_set_route(&s, REG_LPG, REG_CUTOFF, 16384, &f); /* SWELL (the LPG register) moves the cutoff */
    s.mem[REG_CUTOFF] = 0;
    s.mem[REG_LPG] = 0;
    fez_tick(&s, 5);
    int shut = s.eff[REG_CUTOFF];
    s.mem[REG_LPG] = 32767;
    fez_tick(&s, 5);
    CHECK(f == 0 && fez_source_index("SWELL") > 0 && s.eff[REG_CUTOFF] - shut > 16000,
          "SWELL is a source: an open swell lifts what it is routed to");

    /* Interleave destinations. The positive route alone would clip, but the pair cancels. */
    s.nroutes = 0;
    f = 0;
    s.master_level = 30000;
    fez_set_pot(&s, 0, 32767);
    fez_set_pot(&s, 1, 32767);
    fez_set_route(&s, REG_MP0, REG_LEVEL, 16384, &f);
    fez_set_route(&s, REG_MP1, REG_PRATE0, -4096, &f);
    fez_set_route(&s, REG_MP1, REG_LEVEL, -16384, &f);
    fez_compute_eff(&s);
    CHECK(!f && s.eff[REG_LEVEL] == 30000, "opposite routes cancel before LEVEL clips");
    CHECK(s.eff[REG_PRATE0] == fez_modulated_now(&s, REG_PRATE0), "instant and tick modulation agree");
    CHECK(!fez_matrix_source(&s, -1) && !fez_matrix_source(&s, NUM_SOURCES), "unknown matrix sources read as zero");
    fez_remove_route(&s, 2);
    fez_compute_eff(&s);
    CHECK(s.eff[REG_LEVEL] == 32767, "the next tick forgets the removed route");

    /* NOISE: the white noise generator, sampled once a tick, so a route to CUTOFF lands somewhere new each tick */
    s.nroutes = 0;
    f = 0;
    fez_set_route(&s, REG_NOISE, REG_CUTOFF, 16384, &f); /* half weight: 16384 +- 16384, never clamped */
    s.mem[REG_CUTOFF] = 16384;
    s.mem[REG_LPG] = 0;
    static float out[240]; /* 240 samples: exactly one 5 ms tick at 48 kHz */
    int lo = 32767, hi = 0, same = 0, last = -1;
    for (int i = 0; i < 50; i++) {
      fez_render(&s, out, 240);
      int c = s.eff[REG_CUTOFF];
      if (c < lo) lo = c;
      if (c > hi) hi = c;
      if (c == last) same++;
      last = c;
    }
    CHECK(f == 0 && lo < 10000 && hi > 22000 && same == 0,
          "NOISE is a source: a route throws CUTOFF about, a new value each tick");

    /* AMP: silent at first, rises with a drone, ignores the master level, and falls once the gate shuts */
    fez_init(&s, 1);
    fez_load_blank(&s); /* a fresh synth: nothing left sounding */
    int quiet = fez_reg_read(&s, REG_AMP);
    s.mem[REG_LPG] = 32767;
    s.master_level = 0;
    for (int i = 0; i < 100; i++) fez_render(&s, out, 240);
    int loud = fez_reg_read(&s, REG_AMP);
    s.mem[REG_LPG] = 0;
    for (int i = 0; i < 600; i++) fez_render(&s, out, 240);
    CHECK(quiet == 0 && loud > 1000 && fez_reg_read(&s, REG_AMP) < loud / 10,
          "AMP follows the output, whatever the master level");
  }
  CHECK(!strcmp(why_of("5 0 / DROP 1 !"), "! needs 2, stack had 1"),
        "a halt replaces an earlier fault that did not stop the block");

  /* note names: one reader for the compiler, the editor's colours and the sequencer */
  {
    int p;
    CHECK(vm_parse_note("C4", NOTE_NEEDS_OCTAVE, &p) == 1 && p == 15360, "C4 is 15360");
    CHECK(vm_parse_note("Bb-1", NOTE_NEEDS_OCTAVE, &p) == 1 && p == 10 * 256, "Bb-1 is MIDI note 10");
    CHECK(vm_parse_note("g", NOTE_NEEDS_OCTAVE, &p) == 0 && vm_parse_note("g", 3, &p) == 1 && p == 55 * 256,
          "an octave can be required, or defaulted");
    CHECK(vm_parse_note("CB4", NOTE_NEEDS_OCTAVE, &p) == 0,
          "a capital B after the letter is not a flat (the editor and compiler agree)");
    CHECK(vm_parse_note("G#9", NOTE_NEEDS_OCTAVE, &p) == -1 && !compiles("G#9"), "a note above MIDI 127 is out of range");
    CHECK(compiles("C4 Eb3 F#-1"), "note names compile");
  }
  /* P: the same as "100 RND percent <" (the same random number, so the same answer on the same seed), never at 0, always at 100 */
  {
    int same = 1;
    for (int pc = 0; pc <= 100; pc += 7) {
      char a[40], b[40];
      snprintf(a, sizeof a, "%d P S0 !", pc);
      snprintf(b, sizeof b, "100 RND %d < S0 !", pc);
      same &= run_and_read(a, REG_S0) == run_and_read(b, REG_S0);
    }
    CHECK(same, "P is 100 RND percent <");
    CHECK(run_and_read("0 P S0 !", REG_S0) == 0 && run_and_read("100 P S0 !", REG_S0) == 1, "0 P is never, 100 P always");
  }

  /* SCALE: degree 0 is the root, degrees wrap into the next octave, negatives go below */
  CHECK(run_and_read("2 0 SCALE PITCH !", REG_PITCH) == 1024, "ionian degree 2 is the third, 4 semitones up");
  CHECK(run_and_read("7 0 SCALE PITCH !", REG_PITCH) == 3072, "ionian degree 7 is an octave up");
  CHECK(run_and_read("5 0x11 SCALE PITCH !", REG_PITCH) == 3072, "major pentatonic degree 5 is an octave up");
  CHECK(run_and_read("1 NEG 0 SCALE 15360 + PITCH !", REG_PITCH) == 15104, "ionian degree -1 is the B below C4");
  CHECK(run_and_read("13 0x10 SCALE PITCH !", REG_PITCH) == 3328, "chromatic degree 13 is an octave and a semitone up");
  CHECK(run_and_read("2 5 SCALE PITCH !", REG_PITCH) == 768, "aeolian degree 2 is the minor third");
  CHECK(run_and_read("3 3 SCALE PITCH !", REG_PITCH) == 1536, "lydian degree 3 is the sharp fourth");
  CHECK(run_and_read("3 9 SCALE PITCH !", REG_PITCH) == 1280,
        "scale 0x09 wraps in its group to 0x02 (phrygian): degree 3 is the fourth");
  CHECK(run_and_read("13 0x30 SCALE PITCH !", REG_PITCH) == 3328, "group 3 wraps to group 1: 0x30 is chromatic");
  CHECK(run_and_read("3 1 NEG SCALE PITCH !", REG_PITCH) == 1536,
        "scale -1 is 0x1F (Prometheus): degree 3 is the sharp fourth");
  /* Every scale: the root is in it, and the seven modes are the major scale started on each of its notes */
  for (int g = 0; g < 2; g++)
    for (int i = 0; i < 16; i++) CHECK(fez_scale_mask(g * 16 + i) & 1, "every scale holds its root");
  for (int m = 0; m < 7; m++) {
    int start = fez_scale_degree(0, m) / 256, rot = 0;
    for (int b = 0; b < 12; b++)
      if ((0xAB5 >> ((b + start) % 12)) & 1) rot |= 1 << b;
    CHECK(fez_scale_mask(m) == rot, "a mode is the major scale from one of its notes");
  }
  /* Left and Right on a scale setting walk the list, skipping numbers that only wrap */
  CHECK(fez_scale_step(0x06, 1) == 0x10 && fez_scale_step(0x10, -1) == 0x06, "locrian and chromatic are neighbours");
  CHECK(fez_scale_step(0x00, -1) == 0x00 && fez_scale_step(0x1F, 1) == 0x1F, "the ends hold");
  CHECK(fez_scale_step(0x09, 1) == 0x03, "a wrapping number steps from the scale it plays");
  /* error positions: an editor can flag the word that failed (compile errors, and the slot that halted a running block) */
  {
    const char *src = "1 2 FOO 3";
    CHECK(!compiles(src) && c.err_pos == (int)(strstr(src, "FOO") - src), "a compile error says where the bad token starts");
    src = "\\ a comment\n10 20 +\n5 -7";
    CHECK(!compiles(src) && c.err_pos == (int)(strstr(src, "-7") - src), "the position counts past comments and lines");
    src = "1 2 + 3 4";
    CHECK(compiles(src) && c.pos[0] == 0 && c.pos[2] == 4 && c.pos[4] == 8, "each slot remembers where its token starts");
    static FezSynth s;
    fez_init(&s, 1);
    src = "10 0 / 5 DROP DROP DROP"; /* a divide by zero (carries on), then a real halt */
    vm_set_block(&s.vm, 0, src);
    CHECK(s.vm.blocks[0].fault_slot == -1, "a fresh block has no fault slot");
    vm_run_block(&s.vm, 0);
    CHECK(s.vm.blocks[0].halted && s.vm.blocks[0].c.pos[s.vm.blocks[0].fault_slot] == (int)(strrchr(src, 'D') - src),
          "a halt points at the instruction that halted, not at the earlier divide by zero");
  }
  /* a number has no sign: the sign is the word NEG, so a token is never two slots */
  CHECK(!compiles("1 -5 +"), "a negative literal is refused");
  CHECK(strstr(c.err, "5 NEG") != NULL, "the error says to write 5 NEG");
  CHECK(strstr(c.err, "line 1") != NULL, "the error says which line");
  CHECK(!compiles("-.5"), "a negative fraction is refused");
  CHECK(strstr(c.err, ".5 NEG") != NULL, "the error says to write .5 NEG");
  CHECK(compiles("5 NEG") && c.count == 2, "5 NEG is two tokens and two slots");
  CHECK(compiles("3 2 -") && c.count == 3, "a bare minus is the subtract word");

  /* every kind of token is exactly one slot: a number, hex, a fraction, a note name, a register name, a word */
  CHECK(compiles("1 0x10 .5 C4 PITCH DUP ST") && c.count == 7, "seven tokens of seven kinds make seven slots");
  CHECK(compiles("C-1 G9") && c.count == 2, "a note name with a minus in the octave is still one token");

  /* literals stop at 15 bits, with a message that says so */
  CHECK(compiles("32767") && c.count == 1, "32767 is the largest literal");
  CHECK(!compiles("32768") && strstr(c.err, "out of range") != NULL, "32768 is out of range");

  /* SKIP skips exactly one token */
  CHECK(run_and_read("7 0 SKIP 5 NEG S0 !", REG_S0) == -7, "SKIP with a 0 flag skips the 5 only; NEG then acts on the 7");
  CHECK(run_and_read("7 1 SKIP 5 NEG S0 !", REG_S0) == -5, "SKIP with a 1 flag skips nothing");

  /* two multiplies: * for whole numbers, F* for fractions (32768 is 1.0) */
  CHECK(run_and_read("6 7 * S0 !", REG_S0) == 42, "* multiplies whole numbers");
  CHECK(run_and_read("300 300 * S0 !", REG_S0) == 32767, "* sticks at the top like +");
  CHECK(run_and_read("300 NEG 300 * S0 !", REG_S0) == -32768, "* sticks at the bottom");
  CHECK(run_and_read(".5 .5 F* S0 !", REG_S0) == 8192, "F* multiplies fractions");
  CHECK(run_and_read("20000 .5 F* S0 !", REG_S0) == 10000, "F* scales a number by a half");
  CHECK(run_and_read("6 7 F* S0 !", REG_S0) == 0, "F* of two small whole numbers is 0");
  /* rotate: bits that fall off one end come back at the other, and none are lost */
  CHECK(run_and_read("1 4 ROL S0 !", REG_S0) == 16, "ROL moves a bit left");
  CHECK(run_and_read("0x4000 1 ROL S0 !", REG_S0) == -32768, "ROL moves a bit into the sign position");
  CHECK(run_and_read("1 NEG 1 ROL S0 !", REG_S0) == -1, "ROL of all ones is all ones");
  CHECK(run_and_read("0x4001 1 ROL S0 !", REG_S0) == -32766, "ROL of 0x4001 leaves 0x8002 (-32766)");
  CHECK(run_and_read("1 1 ROR S0 !", REG_S0) == -32768, "ROR wraps the bottom bit round to the top");
  CHECK(run_and_read("1 NEG 1 ROR S0 !", REG_S0) == -1, "ROR of all ones is all ones");
  CHECK(run_and_read("0x1234 0 ROL S0 !", REG_S0) == 0x1234, "ROL by 0 changes nothing");
  CHECK(run_and_read("0x1234 16 ROR S0 !", REG_S0) == 0x1234, "ROL and ROR use the low four bits of n: 16 is 0");
  CHECK(run_and_read("0x1234 5 ROL 5 ROR S0 !", REG_S0) == 0x1234, "ROR undoes ROL");
  CHECK(run_and_read("0x1234 3 ROL S1 ! 0x1234 13 ROR S0 !", REG_S0) == run_and_read("0x1234 3 ROL S0 !", REG_S0),
        "ROL n is ROR 16-n");
  CHECK(!strcmp(why_of("STEP"), "STEP needs 2, stack had 0"), "STEP underflow");
  CHECK(!strcmp(why_of("EUCLID"), "EUCLID needs 3, stack had 0"), "EUCLID underflow");
  CHECK(!strcmp(why_of("LERP"), "LERP needs 3, stack had 0"), "LERP underflow");
  CHECK(!strcmp(why_of("9999 8 STEP DROP"), "STEP: bad address"), "STEP reports a failed read and leaves a result");
  CHECK(run_and_read("7 P0 ! P0 8 STEP P0 @ + S0 !", REG_S0) == 7, "STEP returns 7 and stores 0");
  CHECK(run_and_read("11 P0 ! P0 5 STEP P0 @ + S0 !", REG_S0) == 3, "STEP wraps to a shorter length before advancing");
  CHECK(run_and_read("1 NEG P0 ! P0 8 STEP S0 !", REG_S0) == 7, "STEP wraps a negative index");
  CHECK(run_and_read("9 P0 ! P0 0 STEP P0 @ + S0 !", REG_S0) == 9, "STEP with zero length leaves 0 and holds the counter");
  CHECK(run_and_read("32766 P0 ! P0 32767 STEP DROP P0 @ S0 !", REG_S0) == 0, "STEP wraps at maximum length");

  {
    static FezSynth s;
    fez_init(&s, 1);
    vm_set_block(&s.vm, 0, "P0 8 STEP 3 8 EUCLID S0 !");
    for (int i = 0; i < 16; i++) {
      vm_run_block(&s.vm, 0);
      CHECK(fez_reg_read(&s, REG_S0) == (i % 8 == 0 || i % 8 == 3 || i % 8 == 6), "EUCLID plays 3 in 8 across two cycles");
    }
  }
  CHECK(run_and_read("2 NEG 3 8 EUCLID S0 !", REG_S0) == 1, "EUCLID wraps a negative index");
  CHECK(run_and_read("7 9 8 EUCLID S0 !", REG_S0) == 1, "EUCLID caps hits at the length");
  CHECK(run_and_read("0 0 8 EUCLID 1 3 0 EUCLID + S0 !", REG_S0) == 0, "EUCLID zero hits or length gives silence");
  CHECK(run_and_read("32767 32766 32767 EUCLID S0 !", REG_S0) == 1, "EUCLID wraps a large product");

  CHECK(run_and_read("4000 24000 .5 LERP S0 !", REG_S0) == 14000, "LERP halfway");
  CHECK(run_and_read("32767 32767 NEG 1 - .5 LERP S0 !", REG_S0) == -1, "LERP descending across the full range rounds down");
  CHECK(run_and_read("32767 NEG 1 - 32767 .75 LERP S0 !", REG_S0) == 16383, "LERP keeps the full distance");
  CHECK(run_and_read("10 20 1 NEG LERP S0 !", REG_S0) == 10, "LERP clamps negative fractions");
  CHECK(run_and_read("10 20 32767 LERP S0 !", REG_S0) == 20, "LERP at full scale reaches the end");

  CHECK(!strcmp(why_of("ARP"), "ARP needs 3, stack had 0"), "ARP underflow");
  {
    /* each shape over 5 notes, run for two or more of its cycles: the digits are the notes */
    static const char *const want[] = {
        "01234", "43210", "01234321", "01020304", "04132", "0213243041", "012123234340401",
        "0102010301020104", "001012012301234"};
    for (int shape = 0; shape < 9; shape++) {
      static FezSynth s;
      fez_init(&s, 1);
      char src[32];
      snprintf(src, sizeof src, "CTR @ 5 %d ARP S0 !", shape);
      vm_set_block(&s.vm, 0, src);
      int period = (int)strlen(want[shape]);
      for (int i = 0; i < 3 * period; i++) {
        vm_run_block(&s.vm, 0);
        CHECK(fez_reg_read(&s, REG_S0) == want[shape][i % period] - '0', "ARP plays its shape");
      }
    }
  }
  CHECK(run_and_read("1 NEG 5 0 ARP S0 !", REG_S0) == 4, "ARP wraps a negative count");
  CHECK(run_and_read("7 1 2 ARP 7 0 3 ARP + 7 5 NEG 8 ARP + S0 !", REG_S0) == 0, "ARP of fewer than two notes is 0");
  CHECK(run_and_read("7 5 9 ARP 7 5 1 NEG ARP + S0 !", REG_S0) == 0, "ARP with an unknown shape is 0");
  CHECK(run_and_read("32767 32767 7 ARP S0 !", REG_S0) == 15, "ARP ruler at the largest count");
  CHECK(run_and_read("1 NEG 32767 8 ARP S0 !", REG_S0) == 32766, "ARP growing at the largest length");

  /* DJNZ: ( addr n -- ) takes 1 from the register and jumps to label n while it is still above 0 */
  CHECK(run_and_read("5 S0 ! 0 S1 ! 1 L S1 INC S0 1 DJNZ S1 @ S0 !", REG_S0) == 5,
        "DJNZ: a loop from 5 runs its body 5 times");
  CHECK(run_and_read("0 S0 ! 0 S1 ! 1 L S1 INC S0 1 DJNZ S1 @ S0 !", REG_S0) == 1,
        "DJNZ: a counter at 0 runs the body once and stops (no 32000-pass trap)");
  CHECK(run_and_read("3 NEG S0 ! 0 S1 ! 1 L S1 INC S0 1 DJNZ S1 @ S0 !", REG_S0) == 1,
        "DJNZ: a negative counter runs the body once and stops");
  CHECK(run_and_read("0 CUTOFF ! 0 S1 ! 1 L S1 INC CUTOFF 1 DJNZ S1 @ S0 !", REG_S0) == 1,
        "DJNZ: a register that cannot go below 0 stops there");

  /* the step cap: a loop that never ends stops after STEP_CAP slots with a fault; a long loop under it runs to the end.
     90 passes of 5 slots, plus 12 around them, is 462: over the old cap of 256, under 512. */
  {
    char want[64];
    snprintf(want, sizeof want, "over %d steps: a loop that never ends?", STEP_CAP);
    CHECK(!strcmp(why_of("1 L 1 JMP"), want), "an endless loop stops at the step cap and says so");
  }
  CHECK(run_and_read("90 S0 ! 0 S1 ! 1 L S1 INC S0 1 DJNZ S1 @ S0 !", REG_S0) == 90,
        "a 90-pass loop (462 steps) runs to the end");
  CHECK(run_and_read("1 S0 ! 0 S1 ! 1 L S1 INC S0 2 DJNZ S1 @ S0 !", REG_S0) == 1,
        "DJNZ: no jump at 0, so an unused label is no fault");
  /* BSET, BCLR, BFLP: one bit of a register, the rest untouched, bit 15 included */
  CHECK(run_and_read("5 S0 ! 1 S0 BSET", REG_S0) == 7, "BSET sets one bit");
  CHECK(run_and_read("7 S0 ! 1 S0 BCLR", REG_S0) == 5, "BCLR clears one bit");
  CHECK(run_and_read("5 S0 ! 0 S0 BFLP 3 S0 BFLP", REG_S0) == 12, "BFLP flips a bit both ways");
  CHECK(run_and_read("15 S0 BSET", REG_S0) == -32768, "BSET reaches bit 15");
  CHECK(run_and_read("15 S0 BSET 0 S0 BSET 15 S0 BCLR", REG_S0) == 1, "BCLR of bit 15 keeps the others");

  /* INC and DEC: read, add or take 1, write back; saturating like + and -, and the register's own limits apply */
  CHECK(run_and_read("5 S0 ! S0 INC S0 INC", REG_S0) == 7, "INC adds 1 to a register");
  CHECK(run_and_read("0 S0 ! S0 DEC", REG_S0) == -1, "DEC takes 1, and a scratch register goes below 0");
  CHECK(run_and_read("32767 S0 ! S0 INC", REG_S0) == 32767, "INC sticks at 32767");
  CHECK(run_and_read("0 CUTOFF ! CUTOFF DEC", REG_CUTOFF) == 0, "CUTOFF DEC stops at 0");
  /* CTR: each block's own count of its runs, read only, 0 on the first run, rolling over at 32767 */
  {
    static FezSynth s;
    fez_init(&s, 1);
    vm_set_block(&s.vm, 0, "CTR @ S0 !");
    vm_set_block(&s.vm, 1, "CTR @ S1 !");
    for (int i = 0; i < 3; i++) vm_run_block(&s.vm, 0);
    vm_run_block(&s.vm, 1);
    CHECK(fez_reg_read(&s, REG_S0) == 2 && fez_reg_read(&s, REG_S1) == 0, "CTR counts the running block's own runs from 0");
    s.vm.blocks[0].runs = 32767;
    vm_run_block(&s.vm, 0);
    vm_run_block(&s.vm, 0);
    CHECK(fez_reg_read(&s, REG_S0) == 0, "CTR rolls over from 32767 to 0");
    vm_set_block(&s.vm, 0, "CTR @ S0 !");
    vm_run_block(&s.vm, 0);
    CHECK(fez_reg_read(&s, REG_S0) == 0, "applying a block's code sets CTR back to 0");
    vm_set_block(&s.vm, 2, "5 CTR !");
    vm_run_block(&s.vm, 2);
    CHECK(s.vm.blocks[2].fault != 0, "CTR cannot be written");
  }
  /* sixteen modulation pots: set by the host, read by blocks, usable as matrix sources */
  {
    static FezSynth s;
    fez_init(&s, 1);
    fez_load_blank(&s); /* no routes and plain registers, so the sums below are exact */
    fez_set_pot(&s, 0, 1000);
    fez_set_pot(&s, 15, 32767);
    fez_set_pot(&s, 7, 99999);
    fez_set_pot(&s, 3, -5);
    CHECK(fez_reg_read(&s, REG_MP0) == 1000 && fez_reg_read(&s, REG_MP15) == 32767, "the first and last pot read back");
    CHECK(fez_reg_read(&s, REG_MP7) == 32767 && fez_reg_read(&s, REG_MP3) == -5,
          "a pot is signed and clamped to -32767..32767");
    CHECK(fez_matrix_source(&s, 9) == 1000 && fez_matrix_source(&s, 24) == 32767, "MP0 is source 9 and MP15 is source 24");
    vm_set_block(&s.vm, 0, "MP15 @ S0 ! 5 MP12 !");
    fez_reg_write(&s, REG_RUN, 0);
    fez_tick(&s, 20);
    CHECK(fez_reg_read(&s, REG_S0) == 32767, "a block can read a pot");
    CHECK(s.vm.blocks[0].fault != 0, "a block cannot write a pot");
    vm_set_block(&s.vm, 0, "MP12 CUTOFF 16384 ROUTE MP5 CUTOFF 0 ROUTE");
    fez_reg_write(&s, REG_RUN, 0);
    fez_tick(&s, 20);
    fez_set_pot(&s, 12, 32767);
    fez_tick(&s, 20);
    CHECK(s.eff[REG_CUTOFF] == fez_reg_read(&s, REG_CUTOFF) + 16384, "a route from MP12 adds half its value to the cutoff");
  }

  /* numbers stick at the ends and never wrap (the manual's examples) */
  CHECK(run_and_read("30000 5000 + S0 !", REG_S0) == 32767, "a sum past the top sticks at 32767");
  CHECK(run_and_read("30000 NEG 5000 - S0 !", REG_S0) == -32768, "a difference past the bottom sticks at -32768");
  CHECK(run_and_read("30000 5000 + 5000 - S0 !", REG_S0) == 27767, "the check happens at every step");
  CHECK(run_and_read("30000 5000 - 5000 + S0 !", REG_S0) == 30000, "subtracting first keeps the value");
  CHECK(run_and_read("32767 NEG 1 - NEG S0 !", REG_S0) == 32767, "NEG of -32768 sticks at 32767");
  CHECK(run_and_read("1 NEG 4 SHR S0 !", REG_S0) == 4095, "SHR works on the bits and does not stick");

  /* an operation that writes back what it read refuses a register it cannot read, on every run: the block's fault bits stay
     set after the first run, and comparing them used to let the second run write (SQCLK is write-only: a write clocks) */
  {
    static const char *const SRC[] = {"SQCLK INC",    "SQCLK DEC",    "SQCLK 4 STEP DROP", "0 L SQCLK 0 DJNZ",
                                      "3 SQCLK BSET", "3 SQCLK BCLR", "3 SQCLK BFLP"};
    static FezSynth s;
    for (size_t i = 0; i < sizeof SRC / sizeof SRC[0]; i++) {
      fez_init(&s, 1);
      vm_set_block(&s.vm, 0, SRC[i]);
      CHECK(s.vm.blocks[0].c.ok, SRC[i]);
      for (int run = 0; run < 3; run++) vm_run_block(&s.vm, 0);
      CHECK(s.vm.blocks[0].fault & FAULT_ADDR, "reading a write-only register is a fault");
      CHECK(s.sq_count == 0, "a failed read never leads to a write, however often the block runs");
    }
    /* and DJNZ on a register that reads but cannot be written does not jump, on the second run either */
    fez_init(&s, 1);
    fez_set_pot(&s, 0, 100);
    vm_set_block(&s.vm, 0, "0 L S0 INC MP0 0 DJNZ");
    CHECK(s.vm.blocks[0].c.ok, "the DJNZ test compiles");
    for (int run = 0; run < 3; run++) vm_run_block(&s.vm, 0);
    CHECK(fez_reg_read(&s, REG_S0) == 3, "DJNZ on a read-only register does not jump: one pass each run");
  }
}
