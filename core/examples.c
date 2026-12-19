/* The example patches (EXAMPLES on the Patches screen): each one's name, description, what to listen for, block code,
   register settings, matrix routes and pulsers, laid out as PatchDef in tables.h. Plain source you edit by hand.
   Registers are named (REG_CUTOFF), never numbered, and route sources by their SRC_TABLE name ("ENV"), so moving a register
   or renumbering the sources cannot break a patch; a test checks every name. Keep the manual's chapter on the examples
   (docs/chapters/11_examples.html) in step when one changes. */
#include "tables.h"
#include "reg_names.h"

const PatchDef PATCH_TABLE[] = {
    {"Tide Pools",
     "Pings of grain over a slowly turning tape. Pulser 0 ticks 290 times a minute: each tick fires a random set of grain "
     "voices (GTRIG) and steps the cellular automaton. Whenever a cell is born, the automaton triggers block 1, which plays "
     "a note from colour 10 (minor pentatonic), the step count masked by S0 to pick the degree, over a root held in S1. The "
     "Lorenz attractor triggers block 2 at each zero crossing: it records over the tape again and chooses a new mask, so "
     "the melody changes shape. Pulser 3 flips the root between C3 and F3 every 3 s. The buffer records the voice after the "
     "gate and feeds itself back; Fezverb and a long delay finish it.",                                                     "Fast, glassy pings that settle into short pentatonic phrases, with the pattern turning over every few seconds.",
     {{REG_PITCH, 14085},   {REG_CUTOFF, 24288}, {REG_ATK, 9541},     {REG_REL, 25256},    {REG_LFORATE, 6258},
      {REG_MIXCX, 12288},   {REG_NZTONE, 20480}, {REG_MIXBF, 20480},  {REG_MDPITCH, 9216}, {REG_MDWAVE, 28672},
      {REG_MDCUT, 20992},   {REG_DLYTIME, 9007}, {REG_DLYFB, 20672},  {REG_DLYMIX, 12288}, {REG_DLYLP, 20973},
      {REG_DLYWOB, 20992},  {REG_DLYNZ, 8192},   {REG_SPRMIX, 8064},  {REG_SPRDEC, 24192}, {REG_SPRWID, 16384},
      {REG_SPRTYPE, 32767}, {REG_S0, 7},         {REG_S1, 12288},     {REG_BWFB, 16384},   {REG_BUFMS, 8000},
      {REG_GPOS0, 2080},    {REG_GPOS1, 10368},  {REG_GPOS2, 20480},  {REG_GPOS3, 16753},  {REG_GRATE0, 21504},
      {REG_GRATE1, 12288},  {REG_GRATE2, 20224}, {REG_GRATE3, 18944}, {REG_GLEN0, 50},     {REG_GLEN1, 50},
      {REG_GLEN2, 50},      {REG_GLEN3, 50},     {REG_GLVL0, 4288},   {REG_GLVL1, 28672},  {REG_GLVL2, 20480},
      {REG_GLVL3, 24256},   {REG_GFLG0, 1},      {REG_GFLG1, 3},      {REG_GFLG2, 1},      {REG_GFLG3, 2}},
     {"\\ every tick (pulser 0, 290 a minute): fire a random set of grain voices, and step the cellular automaton\n255 RND "
      "GTRIG !\n1 CASTEP !",
      "\\ a cell is born (the automaton triggers this block): a note from colour 10 above C3 or F3, then one grain jumps to "
      "a new place\nCTR @ S0 @ AND 10 COLOUR S1 @ + PITCH !\n1 GATE !\nBWLEN @ RND GPOS3 !",
      "\\ the attractor crosses zero (it triggers this block): record over the tape, and pick a new random mask for the "
      "notes\n1 BWTRIG !\n16 RND S0 !",
      "\\ every 3 s (pulser 3): the root of the notes is C3 or F3, an even chance\nC3 F3 50 P ? S1 !", "", "", "", "", "",
      "", "", "", "", "", "", ""},
     {{1, 290, 0}, {0, 120, 1}, {0, 120, 2}, {1, 20, 3}},
     2,                                                        {{"LZX", REG_NZTONE, 8224}, {"LFO", REG_MDLVL, 16223}},
     0,                                                                                                                     {0},
     {30, 11601, 0, 0x0002},
     {0, 15291, 0x0004},
     14912                 },
    {"Crosscurrent",
     "Three melody notes against two low D pulses every six seconds. A slow sine opens the top filter as it closes the bass "
     "filter.",                                                                                                             "Count three high notes and two low swells. They meet on the downbeat, each time on a different melody note.",
     {{REG_MDPITCH, 9728},  {REG_MDLVL, 1500},   {REG_MDCUT, 9000},   {REG_LFORATE, 3500}, {REG_REL, 23200},
      {REG_DLYTIME, 3686},  {REG_DLYFB, 19200},  {REG_DLYMIX, 12500}, {REG_DLYLP, 18000},  {REG_DLYWOB, 5000},
      {REG_SPRTYPE, 32767}, {REG_SPRMIX, 16500}, {REG_SPRDEC, 27000}, {REG_SQLEN, 7},      {REG_SQ0, 12800},
      {REG_SQ1, 14592},     {REG_SQ2, 16384},    {REG_SQ3, 15104},    {REG_SQ4, 13568},    {REG_SQ5, 14592},
      {REG_SQ6, 15872},     {REG_SQ7, 14080},    {REG_ATK, 13500}},
     {"\\ Map the slow sine to 0..32767. Trade brightness between voices.\nLFO @ 2 / 16384 + S0 !\n8500 20300 S0 @ LERP "
      "CUTOFF !\n15000 6500 S0 @ LERP MDCUT !\n\\ One six-second bar. Bass on 0 and 30, melody on 0, 20 and 40.\nP0 60 STEP "
      "S1 !\nS1 @ 2 60 EUCLID 1 JZ\n13500 MDLVL !\n1 L\n\\ Let each bass pulse fade back into the drone.\nMDLVL @ 1200 .10 "
      "LERP MDLVL !\nS1 @ 3 60 EUCLID 2 JZ\n\\ Read pitches directly from the sequencer table (SQ0..SQ6).\nP1 7 STEP SQ0 + "
      "@ PITCH !\n1 GATE !\n2 L",
      "", "", "", "", "", "", "", "", "", "", "", "", "", "", ""},
     {{1, 600, 0}, {0, 120, -1}, {0, 120, -1}, {0, 120, -1}},
     0,                                                        {{"", 0, 0}},
     0,                                                                                                                     {0},
     {30, 10836, 0, 0},
     {8000, 15300, 0},
     17000                 },
    {"Acid Line",
     "An eight-step line with accents. An accent bit mask is shifted by the step number, and the bit sets both cutoff and "
     "release without any branch. Pulser 1 mutates one step of the pattern now and then.",                                  "Squelchy bass, accents on steps 1, 4 and 7.",
     {{REG_DLYLP, 24000},
      {REG_FOLD, 18000},
      {REG_CUTOFF, 12000},
      {REG_ATK, 202},
      {REG_REL, 6000},
      {REG_FMAMT, 0},
      {REG_DLYTIME, 345},
      {REG_DLYFB, 12000},
      {REG_DLYMIX, 5000},
      {REG_SPRMIX, 0}},
     {"\\ step counter in P0; the pattern is in S8..S15 (semitones)\nP0 @ DUP 1 + 8 MOD P0 !\nDUP S8 + @ ST C2 + PITCH "
      "!\n\\ accent mask 0x92: shift it right by the step, keep bit 0\n0x92 SWAP SHR 1 AND\nDUP 14 SHL 12000 + CUTOFF !\n13 "
      "SHL 6000 + REL !\n1 GATE !",
      "\\ mutate: random semitone 0..11 into a random step\n12 RND 8 RND S8 + !", "", "", "", "", "", "", "",
      "\\ setup: the pattern in semitones above C2\n0 S8 !  0 S9 !  12 S10 !  0 S11 !  3 S12 !  7 S13 !  0 S14 !  10 S15 !",
      "", "", "", "", "", ""},
     {{1, 450, 0}, {1, 20, 1}, {0, 120, -1}, {0, 120, -1}},
     2,                                                        {{"ENV", REG_CUTOFF, 20000}, {"ENV", REG_FOLD, 12000}},
     1,                                                                                                                     {9},
     {30, 10836, 0, 0},
     {8000, 15300, 0},
     16384                 },
    {"Rule 30 Rain",
     "The cellular automaton plays the instrument. Pulser 0 steps it; whenever its tap cell is born, the device triggers "
     "block 1, which reads the row as a pitch and sets FM depth from the cell count. If the row dies, block 0 reseeds it.", "Irregular droplets in colour 13, brighter when the automaton is crowded. The envelope also opens the noise input of "
     "the mixer, so each drop starts with a little splash.",                                                                                                                  {{REG_DLYLP, 24000},
      {REG_FOLD, 8000},
      {REG_CUTOFF, 22000},
      {REG_ATK, 67},
      {REG_REL, 5000},
      {REG_MDPITCH, 12296},
      {REG_FMAMT, 4000},
      {REG_DLYTIME, 450},
      {REG_DLYFB, 14000},
      {REG_DLYMIX, 8000},
      {REG_SPRMIX, 20000},
      {REG_SPRDEC, 20000}},
     {"\\ clock: reseed if the row died, then one generation\nCACOUNT @ 1 JNZ  0x0100 CAROW !  1 L\n1 CASTEP !",
      "\\ born cell: pitch from the row (colour 13), FM depth from the cell count\nCAROW @ 7 AND 13 COLOUR C3 + PITCH "
      "!\nCACOUNT @ 10 SHL FMAMT !\n1 GATE !",
      "", "", "", "", "", "", "", "\\ setup: a birth at tap cell 3 triggers block 1\n3 CATAP !  2 CABLK !  30 CARULE !", "",
      "", "", "", "", ""},
     {{1, 240, 0}, {0, 120, 1}, {0, 120, -1}, {0, 120, -1}},
     4,   {{"ENV", REG_CUTOFF, 8000}, {"CADENS", REG_CUTOFF, 12000}, {"CADENS", REG_FOLD, 6000}, {"ENV", REG_MIXNZ, 9000}},
     1, {9},
     {30, 256, 3, 0x0002},
     {8000, 15300, 0},
     16384      },
    {"Dub Stab",
     "A minor seventh stab on a 16-step rhythm mask, pushed into a long feedback delay with the spring behind it. The delay "
     "time wobbles with the LFO. Pulser 1 moves the root every few bars through A, F, G and E.",                                                                                                       "Offbeat stabs smearing into echoes; turn DLYFB up for self-oscillation.",
     {{REG_DLYLP, 24000},
      {REG_PITCH, 15360},
      {REG_FOLD, 5000},
      {REG_CUTOFF, 9000},
      {REG_ATK, 135},
      {REG_REL, 7000},
      {REG_LFORATE, 13244},
      {REG_DLYTIME, 991},
      {REG_DLYFB, 22000},
      {REG_DLYMIX, 17000},
      {REG_SPRMIX, 15000},
      {REG_SPRDEC, 24000}},
     {"\\ 16-step rhythm: bit set in the mask means play\nP1 @ DUP 1 + 16 MOD P1 !\n0x2D25 SWAP SHR 1 AND  1 JZ\n  P0 @ DUP "
      "1 + 4 MOD P0 !\n  S4 + @ ST S3 @ + PITCH !\n  1 GATE !\n1 L",
      "\\ next root from S12..S15 into the base pitch S3\nP0 @ DUP 1 + 4 MOD P0 !\nS12 + @ S3 !", "", "", "", "", "", "", "",
      "\\ setup: root A2, chord Am7 intervals in S4..S7, roots in S12..S15\nA2 S3 !\n0 S4 !  3 S5 !  7 S6 !  10 S7 !\nA2 "
      "S12 !  F2 S13 !  G2 S14 !  E2 S15 !",
      "", "", "", "", "", ""},
     {{1, 240, 0}, {1, 15, 1}, {0, 120, -1}, {0, 120, -1}},
     2,    {{"ENV", REG_CUTOFF, 18000}, {"LFO", REG_DLYTIME, 52}},
     1,                                                          {9},
     {30, 10836, 0, 0},
     {8000, 15300, 0},
     16384      },
    {"Lorenz Walk",
     "The Lorenz attractor plays itself. Every time X crosses zero it triggers block 0, which reads Z as a note index in "
     "colour 10 and plays it. X and Y are also routed to the filter and the folder, so the timbre wanders along the same "
     "orbit, and the envelope opens a little noise on each hit.",                                                                                                      "A never-repeating melody that stays in one scale, with slow brightness drift.",
     {{REG_DLYLP, 24000},
      {REG_FOLD, 7000},
      {REG_CUTOFF, 15000},
      {REG_ATK, 135},
      {REG_REL, 12000},
      {REG_MDPITCH, 3321},
      {REG_FMAMT, 2500},
      {REG_MIXNZ, 0},
      {REG_NZTONE, 12000},
      {REG_DLYTIME, 869},
      {REG_DLYFB, 16000},
      {REG_DLYMIX, 9000},
      {REG_SPRMIX, 12000},
      {REG_SPRDEC, 20000}},
     {"\\ one note per zero crossing of LZX: Z picks a colour-10 note\nLZZ @ 5000 /  10 COLOUR C4 +  PITCH !\n1 GATE !", "",
      "", "", "", "", "", "", "", "", "", "", "", "", "", ""},
     {{0, 120, -1}, {0, 120, -1}, {0, 120, -1}, {0, 120, -1}},
     4, {{"LZX", REG_CUTOFF, 9000}, {"LZY", REG_FOLD, 6000}, {"ENV", REG_CUTOFF, 8000}, {"ENV", REG_MIXNZ, 5000}},
     0,          {0},
     {30, 10836, 0, 0},
     {11500, 15300, 0x0001},
     16384},
    {"Four Pulsers",
     "Four pulsers at unrelated rates, one block each: a low thump, a bright tick with random FM, a three-note bass, and a "
     "random walk on CV0, smoothed by slew generator 0, that opens the fold and filter. The voice is monophonic, so "
     "overlapping hits steal each other.",                                                                                                       "A slowly shifting polyrhythm that never quite repeats.",
     {{REG_DLYLP, 24000},
      {REG_FOLD, 9000},
      {REG_CUTOFF, 14000},
      {REG_ATK, 101},
      {REG_REL, 6000},
      {REG_MDPITCH, 16783},
      {REG_FMAMT, 0},
      {REG_DLYTIME, 585},
      {REG_DLYFB, 13000},
      {REG_DLYMIX, 7000},
      {REG_SPRMIX, 6000},
      {REG_SPRDEC, 16000},
      {REG_SLT0, 22000},
      {REG_SLT1, 0},
      {REG_SLT2, 0},
      {REG_SLT3, 0}},
     {"\\ thump: low note, short release\nC1 PITCH !  2500 REL !  8000 CUTOFF !  1 GATE !",
      "\\ tick: high note, random FM depth\nC7 PITCH !  800 REL !  30000 CUTOFF !\n20000 RND FMAMT !  1 GATE !",
      "\\ bass: three notes from S8..S10\nP0 @ DUP 1 + 3 MOD P0 !\nS8 + @ ST S3 @ + PITCH !\n0 FMAMT !  12000 REL !  16000 "
      "CUTOFF !  1 GATE !",
      "\\ random walk on CV0; slew 0 (SLT0) smooths it, SLO0 is routed to FOLD and CUTOFF\nP0 @ 4000 RND 2000 - +\n0 MAX "
      "30000 MIN DUP P0 !\nCV0 !",
      "", "", "", "", "", "\\ setup: root C2 and the bass notes\nC2 S3 !\n0 S8 !  7 S9 !  5 S10 !", "", "", "", "", "", ""},
     {{1, 360, 0}, {1, 270, 1}, {1, 215, 2}, {1, 155, 3}},
     3,     {{"SLO0", REG_FOLD, 14000}, {"SLO0", REG_CUTOFF, 8000}, {"ENV", REG_CUTOFF, 12000}},
     1,                            {9},
     {30, 10836, 0, 0},
     {8000, 15300, 0},
     16384      },
    {"Step Melody",
     "The step sequencer playing an A minor pentatonic line with no code in the loop: pulser 0 clocks it (its SEQ cell on "
     "the Pulsers tab) and each step sets PITCH and fires the gate. Step 4 is switched off, so it is skipped. A slow second "
     "pulser runs block 0, which flips one random step on or off and never lets them all go dark. The current step also "
     "nudges the filter through the SQ matrix source.",                                                                                                         "An eight-step line that keeps losing and regaining notes.",
     {{REG_DLYLP, 24000},  {REG_FOLD, 7000},     {REG_CUTOFF, 17000}, {REG_ATK, 101},     {REG_REL, 8000},
      {REG_CXWAVE, 28000}, {REG_CXBLEND, 10000}, {REG_FMAMT, 0},      {REG_DLYTIME, 762}, {REG_DLYFB, 15000},
      {REG_DLYMIX, 9000},  {REG_SPRMIX, 8000},   {REG_SPRDEC, 18000}, {REG_SLT0, 0},      {REG_SLT1, 0},
      {REG_SLT2, 0},       {REG_SLT3, 0},        {REG_SQ0, 14592},    {REG_SQ1, 15360},   {REG_SQ2, 16384},
      {REG_SQ3, 17152},    {REG_SQ4, 17664},     {REG_SQ5, 17152},    {REG_SQ6, 16384},   {REG_SQ7, 15360},
      {REG_SQEN, 247},     {REG_SQLEN, 8},       {REG_SQDRV, 3}},
     {"\\ flip one random step on or off, never leave every step off\nSQEN @ 1 8 RND SHL XOR\n255 OVER 0 = ?\nSQEN !", "",
      "", "", "", "", "", "", "", "", "", "", "", "", "", ""},
     {{1, 300, 16}, {1, 20, 0}, {0, 120, -1}, {0, 120, -1}},
     2,   {{"ENV", REG_CUTOFF, 12000}, {"SQ", REG_CUTOFF, 4000}},
     0,                                                           {0},
     {30, 10836, 0, 0},
     {8000, 15300, 0},
     16384      },
    {"Tape Echo",
     "Two read voices sit behind the write head as an always-running delay, one at 375 ms and one at 562 ms, with a little "
     "feedback. The LFO wobbles voice 0's position through the matrix, so every echo drifts in pitch like tape. The buffer "
     "records the voice after the VCA, and its output goes to the effects bus, so the echoes keep sounding after the note "
     "ends.",                                                                                                       "Pentatonic plucks followed by two wobbling echoes that smear into each other.",
     {{REG_FOLD, 5000},
      {REG_CUTOFF, 22000},
      {REG_ATK, 202},
      {REG_REL, 5000},
      {REG_FMAMT, 0},
      {REG_LFORATE, 14032},
      {REG_DLYMIX, 0},
      {REG_SPRMIX, 0},
      {REG_MIXBF, 24000},
      {REG_BWFB, 17000},
      {REG_GPOS0, 6144},
      {REG_GLVL0, 26000},
      {REG_BWSRC, 0},
      {REG_BUFMS, 2000},
      {REG_GPOS1, 9216},
      {REG_GLVL1, 16000},
      {REG_GFLG0, 1},
      {REG_GFLG1, 1}},
     {"\\ pluck: random degree of colour 10 over C3\n10 RND 10 COLOUR C3 + PITCH !\n1 GATE !", "", "", "", "", "", "", "",
      "", "", "", "", "", "", "", ""},
     {{1, 70, 0}, {0, 120, -1}, {0, 120, -1}, {0, 120, -1}},
     2,   {{"ENV", REG_FOLD, 8000}, {"LFO", REG_GPOS0, 200}},
     0,                                                               {0},
     {30, 10836, 0, 0},
     {8000, 15300, 0},
     16384      },
    {"Grain Cloud",
     "Eight read voices cut long Hann-windowed grains out of the live buffer. Pulser 1 is aimed at GRN, so each of its "
     "ticks starts the next grain, round robin, about nine a second; each grain lasts 0.3 to 0.55 s, so four or five "
     "overlap at any moment. Pulser 2 runs block 1, which keeps throwing a random voice to a new place behind the write "
     "head and a new pitch from colour 10. The notes themselves come from pulser 0.",                                                                                                     "Slow, soft notes smear into a continuous shimmering cloud of overlapping grains at related pitches.",
     {{REG_FOLD, 4000},   {REG_CUTOFF, 20000}, {REG_ATK, 13495},   {REG_REL, 27000},    {REG_FMAMT, 0},
      {REG_DLYMIX, 0},    {REG_SPRMIX, 0},     {REG_MIXBF, 30000}, {REG_GRATE0, 15360}, {REG_GLVL0, 22000},
      {REG_BWFB, 0},      {REG_BWSRC, 0},      {REG_BUFMS, 3000},  {REG_GPOS1, 4000},   {REG_GPOS2, 9000},
      {REG_GPOS3, 14000}, {REG_GPOS4, 19000},  {REG_GPOS5, 24000}, {REG_GPOS6, 7000},   {REG_GPOS7, 21000},
      {REG_GLEN0, 320},   {REG_GLEN1, 400},    {REG_GLEN2, 360},   {REG_GLEN3, 480},    {REG_GLEN4, 300},
      {REG_GLEN5, 440},   {REG_GLEN6, 540},    {REG_GLEN7, 380},   {REG_GLVL0, 22000},  {REG_GLVL1, 22000},
      {REG_GLVL2, 22000}, {REG_GLVL3, 22000},  {REG_GLVL4, 22000}, {REG_GLVL5, 22000},  {REG_GLVL6, 22000},
      {REG_GLVL7, 22000}, {REG_GFLG0, 1},      {REG_GFLG1, 1},     {REG_GFLG2, 1},      {REG_GFLG3, 1},
      {REG_GFLG4, 1},     {REG_GFLG5, 1},      {REG_GFLG6, 1},     {REG_GFLG7, 1},      {REG_GWIN, 32767}},
     {"\\ note: random degree of colour 10 over C3\n10 RND 10 COLOUR C3 + PITCH !\n1 GATE !",
      "\\ throw one random voice to a new spot 0.2 to 2.7 s behind the head (the buffer is 3 s), at a new rate from colour "
      "10\n28000 RND 2000 +  8 RND GPOS0 + !\n10 RND 10 COLOUR C3 +  8 RND GRATE0 + !",
      "", "", "", "", "", "", "", "", "", "", "", "", "", ""},
     {{1, 45, 0}, {1, 540, 17}, {1, 600, 1}, {0, 120, -1}},
     1,    {{"ENV", REG_FOLD, 6000}},
     0,                                                                                       {0},
     {30, 10836, 0, 0},
     {8000, 15300, 0},
     16384      },
    {"Ambient Loops",
     "A slow, Eno-style tape-loop piece. The voice is a soft sine with a long attack and release. Three pulsers at "
     "unrelated rates (every 6, 4.6 and 5.5 s) each call a block that plays a note only some of the time, from the bright "
     "major pentatonic (colour 13) over A flat: low, middle and high. The buffer is 8 s long and records the voice; four "
     "continuous read voices sit 2.9, 4.3, 6.1 and 7.7 s behind the write head and feed back into it, so every note comes "
     "back as four echoes that never line up with each other and slowly thin out. A very quiet bed of noise from the "
     "modulation voice moves under it, and a long spring tail finishes it. Nothing here repeats exactly.",                                                                                                         "Soft notes that keep returning at odd intervals, layering into a slowly shifting wash.",
     {{REG_DLYLP, 24000},  {REG_FOLD, 1500},     {REG_CUTOFF, 12000}, {REG_ATK, 21592},   {REG_REL, 32000},
      {REG_FMAMT, 0},      {REG_LFORATE, 10091}, {REG_CXBLEND, 0},    {REG_MIXCX, 12000}, {REG_MIXBF, 20000},
      {REG_BWFB, 15000},   {REG_DLYTIME, 869},   {REG_DLYFB, 8000},   {REG_DLYMIX, 3000}, {REG_SPRMIX, 12000},
      {REG_SPRDEC, 24000}, {REG_MDNZ, 32767},    {REG_MDCUT, 9000},   {REG_MDLVL, 4500},  {REG_GLVL0, 11000},
      {REG_BWSRC, 0},      {REG_BUFMS, 8000},    {REG_GPOS0, 11877},  {REG_GPOS1, 17611}, {REG_GPOS2, 24984},
      {REG_GPOS3, 31535},  {REG_GLVL1, 11000},   {REG_GLVL2, 11000},  {REG_GLVL3, 11000}, {REG_GFLG0, 1},
      {REG_GFLG1, 1},      {REG_GFLG2, 1},       {REG_GFLG3, 1},      {REG_SLT0, 0},      {REG_SLT1, 0},
      {REG_SLT2, 0},       {REG_SLT3, 0}},
     {"\\ low note, one time in two: bright pentatonic (colour 13) over A flat, first octave\n2 RND 0 =  1 JZ\n  5 RND 13 "
      "COLOUR  Ab2 +  PITCH !\n  1 GATE !\n1 L",
      "\\ middle note, one time in three: second octave\n3 RND 0 =  1 JZ\n  5 RND 5 +  13 COLOUR  Ab2 +  PITCH !\n  1 GATE "
      "!\n1 L",
      "\\ high note, one time in three: third octave\n3 RND 0 =  1 JZ\n  5 RND 10 +  13 COLOUR  Ab2 +  PITCH !\n  1 GATE "
      "!\n1 L",
      "", "", "", "", "", "", "", "", "", "", "", "", ""},
     {{1, 10, 0}, {1, 13, 1}, {1, 11, 2}, {0, 120, -1}},
     2,       {{"ENV", REG_CUTOFF, 7000}, {"LFO", REG_MDCUT, 8000}},
     0,                                                        {0},
     {30, 10836, 0, 0},
     {8000, 15300, 0},
     16384      },
    {"Deep Loop",
     "Frippertronics at ambient speed. The voice is a soft sine with a long attack and release, played rarely, by two "
     "pulsers (every 6 and 4.6 s) whose blocks act one time in three and one time in four, from the bright major pentatonic "
     "over A flat. The tape delay is set to 7.3 s with 89 percent feedback and a dark, slightly wobbling loop, so each "
     "phrase comes round for minutes, getting duller and hazier. DLYIN holds the loop input low, so new notes lay gently "
     "over the old instead of drowning them. The 30 s buffer records the voice, and four read voices sit 9, 14, 21 and 27 s "
     "behind the write head, returning old phrases into the delay at unrelated distances. A third pulser (every 5.5 s) acts "
     "one time in four and nudges DLYIN to a new level each time, so the loop slowly breathes between thin and thick. Try "
     "Space on the DELAY page to freeze the loop and play over it.",                                                                                                        "Soft notes that return minutes later, dimmer and softer, layering into a drifting wash that swells and thins.",
     {{REG_FOLD, 1500},    {REG_CUTOFF, 12000}, {REG_ATK, 21592},    {REG_REL, 32000},   {REG_FMAMT, 0},
      {REG_LFORATE, 9303}, {REG_CXBLEND, 0},    {REG_MIXCX, 12000},  {REG_MIXMD, 0},     {REG_MIXNZ, 0},
      {REG_MIXBF, 16000},  {REG_BWFB, 12000},   {REG_MDLVL, 0},      {REG_GLVL0, 9000},  {REG_DLYTIME, 19929},
      {REG_DLYFB, 29000},  {REG_DLYLP, 18000},  {REG_DLYWOB, 3000},  {REG_DLYNZ, 2500},  {REG_DLYMIX, 17000},
      {REG_DLYIN, 22000},  {REG_SPRMIX, 9000},  {REG_SPRDEC, 24000}, {REG_BWSRC, 0},     {REG_BUFMS, 30000},
      {REG_GPOS0, 9830},   {REG_GPOS1, 15291},  {REG_GPOS2, 22937},  {REG_GPOS3, 29490}, {REG_GLVL1, 8000},
      {REG_GLVL2, 7000},   {REG_GLVL3, 6000},   {REG_GFLG0, 1},      {REG_GFLG1, 1},     {REG_GFLG2, 1},
      {REG_GFLG3, 1},      {REG_SLT0, 0},       {REG_SLT1, 0},       {REG_SLT2, 0},      {REG_SLT3, 0}},
     {"\\ low note, one time in three: bright pentatonic (colour 13) over A flat, first octave\n3 RND 0 =  1 JZ\n  5 RND 13 "
      "COLOUR  Ab2 +  PITCH !\n  1 GATE !\n1 L",
      "\\ higher note, one time in four: second octave\n4 RND 0 =  1 JZ\n  5 RND 5 +  13 COLOUR  Ab2 +  PITCH !\n  1 GATE "
      "!\n1 L",
      "\\ let the loop breathe, one time in four: a new input level for the delay, between 6000 and 22000\n4 RND 0 =  1 "
      "JZ\n  16000 RND 6000 +  DLYIN !\n1 L",
      "", "", "", "", "", "", "", "", "", "", "", "", ""},
     {{1, 10, 0}, {1, 13, 1}, {1, 11, 2}, {0, 120, -1}},
     1,       {{"ENV", REG_CUTOFF, 6000}},
     0,                                                                                  {0},
     {30, 10836, 0, 0},
     {8000, 15300, 0},
     24000      },
    {"Grainkrell",
     "A dark, slowly moving texture. The buffer records the raw mixer, before the gate (BWSRC 3): a saw-like complex wave "
     "and noise that never stop, so the 5.6 s tape always holds a drone. Three continuous voices loop it backwards at three "
     "pitches (as recorded, a fifth down, an octave down) and five looping grains of 250 to 350 ms sit at points along it; "
     "pulser 3 records over the tape again every 6 s. The Lorenz attractor runs slowly and triggers blocks 0 and 1 each "
     "time X crosses zero: a soft note from colour 10 (minor pentatonic) over D3, its blend set by the attractor, and every "
     "grain jumps to a new place. Under it all the mod voice holds a C2 saw through the ladder filter, and a 10 s delay at "
     "93 percent feedback smears the lot. The KEYS tab is set up to join in: swell mode, colour 10 from D3.",                                                                                                               "A drone first; the first note arrives only when the attractor first crosses zero, about half a minute in, and later "
     "ones at chaotic times, each one shifting the grain cloud. On the KEYS tab, hold white keys to swell notes in the same "
     "colour.",                                                                                                                                 {{REG_FOLD, 12000},   {REG_ATK, 20000},    {REG_REL, 24000},     {REG_CXWAVE, 30000},  {REG_CXBLEND, 18},
      {REG_MIXCX, 17920},  {REG_MIXNZ, 18944},  {REG_NZTONE, 13311},  {REG_MIXBF, 2559},    {REG_MDPITCH, 9216},
      {REG_MDWAVE, 30000}, {REG_MDCUT, 8000},   {REG_MDLVL, 16000},   {REG_DLYTIME, 28124}, {REG_DLYFB, 30384},
      {REG_DLYMIX, 24576}, {REG_DLYLP, 19904},  {REG_DLYWOB, 8704},   {REG_DLYNZ, 3072},    {REG_DLYIN, 13311},
      {REG_SPRMIX, 15360}, {REG_SPRWID, 26624}, {REG_SPRTONE, 28672}, {REG_BUFMS, 5600},    {REG_GPOS0, 5407},
      {REG_GPOS1, 9101},   {REG_GPOS2, 9480},   {REG_GPOS3, 2411},    {REG_GPOS4, 1024},    {REG_GPOS5, 5349},
      {REG_GPOS6, 9526},   {REG_GPOS7, 6389},   {REG_GRATE1, 14080},  {REG_GRATE2, 12288},  {REG_GLEN3, 300},
      {REG_GLEN4, 250},    {REG_GLEN5, 350},    {REG_GLEN6, 300},     {REG_GLEN7, 250},     {REG_GLVL0, 13312},
      {REG_GLVL1, 14848},  {REG_GLVL2, 22016},  {REG_GLVL3, 6144},    {REG_GLVL4, 8192},    {REG_GLVL5, 5632},
      {REG_GLVL6, 3072},   {REG_GLVL7, 4608},   {REG_GFLG0, 10},      {REG_GFLG1, 10},      {REG_GFLG2, 10},
      {REG_GFLG3, 8},      {REG_GFLG4, 8},      {REG_GFLG5, 8},       {REG_GFLG6, 8},       {REG_GFLG7, 8},
      {REG_GWIN, 11392},   {REG_KBMODE, 1},     {REG_KBTYPE, 1},      {REG_KBCOL, 10},      {REG_KBROOT, 12800},
      {REG_BWSRC, 3},      {REG_PBLK1, 0x0002}},
     {"\\ a note at each zero crossing of the Lorenz X (LZBLK triggers this block and block 1): colour 10, minor "
      "pentatonic, over D3\nLZX @ CXBLEND !     \\ the attractor sets the timbre\n8 RND 10 COLOUR D3 + PITCH !\n1 GATE !",
      "\\ at the same moment, every grain jumps to a new place in the first 1.7 s of the tape\n10000 RND GPOS0 !\n10000 RND "
      "GPOS1 !\n10000 RND GPOS2 !\n10000 RND GPOS3 !\n10000 RND GPOS4 !\n10000 RND GPOS5 !\n10000 RND GPOS6 !\n10000 RND "
      "GPOS7 !",
      "\\ every 6 s (pulser 3): record over the tape again, from the head\n1 BWTRIG !",
      "\\ setup, run once at load: start the five looping grains (voices 3 to 7)\n248 GTRIG !", "", "", "", "", "", "", "",
      "", "", "", "", ""},
     {{0, 60, -1},
      {0, 120, -1},
      {0, 120, -1},
      {1, 10,
       2}},                                                              /* the attractor triggers blocks 0 and 1 (LZBLK below); the pulsers' blocks are unused but for pulser 3's */
     0,                                     {{0}},
     1,                                                                                                          {3},
     {30, 36653, 0, 0},
     {3904, 15291, 0x0003},
     29696     },
    {"Random Tone",
     "A new random voice every two seconds. Pulser 1 (60 a minute) triggers block 0, which writes a random value into each "
     "of eight voice registers, one after another, by looping over a counter in S0 and reading the register list from the "
     "FOLD address up, then randomises DRIVE too. Pulser 0 (120 a minute) runs block 1: it plays a random degree of colour "
     "12 over C3, opens the gate, and re-sets the echo, the Fezverb, a low drone on the mod voice and a random mod cutoff.", "Every note has a different timbre, some bright, some dull, some fat with drive, over a low drone and a smeared echo.",
     {{REG_PITCH, 13563},   {REG_CUTOFF, 7952},   {REG_ATK, 23346},    {REG_REL, 23874},     {REG_LFORATE, 29675},
      {REG_LFOWAVE, 16991}, {REG_FMAMT, 6257},    {REG_CXWAVE, 26007}, {REG_CXBLEND, 11851}, {REG_CV1, 32767},
      {REG_DRIVE, 27667},   {REG_MDPITCH, 9216},  {REG_MDWAVE, 30000}, {REG_MDCUT, 12694},   {REG_MDLVL, 18000},
      {REG_DLYTIME, 2048},  {REG_DLYFB, 16384},   {REG_DLYMIX, 16384}, {REG_DLYLP, 32767},   {REG_SPRMIX, 16384},
      {REG_SPRDEC, 32767},  {REG_SPRTYPE, 32767}, {REG_S1, 102},       {REG_S2, 32767},      {REG_S4, 32767},
      {REG_S9, 32767},      {REG_PBLK1, 0x0001},  {REG_PBLK0, 0x0002}},
     {"\\ loop to write random values to all the voice parameters.\n8 S0 !\n1 L\nS0 @ DUP 2 JZ\nFOLD + \n32767 RND SWAP "
      "!\nS0 DEC 1 JMP\n2 L\n\\ tweak the mix drive too\n32767 RND DRIVE !\nDROP",
      "10 RND 12 COLOUR C3 + PITCH !\n1 GATE !\n\\ setup delays.\n32767 SPRTYPE !\n16384 DUP DUP DUP SPRMIX ! DLYMIX ! "
      "DLYFB ! 3 SHR DLYTIME !\n\\ drone voice\nC2 MDPITCH !\n18000 MDLVL !\n30000 MDWAVE !\n2000 12000 RND + MDCUT !",
      "", "", "", "", "", "", "", "", "", "", "", "", "", ""},
     {{1, 120, 1}, {1, 60, 0}, {0, 120, -1}, {0, 120, -1}},
     0, {{0}},
     0,                                                                                                                     {0},
     {30, 10836, 0, 0},
     {8000, 15291, 0},
     16384     },
};
const int PATCH_COUNT =
    (int)(sizeof PATCH_TABLE / sizeof PATCH_TABLE[0]); /* counted by the compiler, so a new patch cannot leave it stale */
