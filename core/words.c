/* The words of the FEZ language, described. See words.h. Written from vm.c (the interpreter is the authority: if a line here
   disagrees with it, the line is wrong).

   Things true of every word, said once here and in the manual rather than on every line:
   - Numbers are 16 bit and signed, -32768 to 32767. Results that go past that stick at the end (they saturate; they do not wrap),
     except where a line says otherwise (AND, OR, XOR, NOT and SHR work on the 16 bits as they are).
   - The stack holds 16 numbers. Taking from an empty stack or pushing onto a full one stops the block (a fault).
   - A stack picture shows the top of the stack on the right: ( a b -- c ) means b was on top, and c is left in place of both. */
#include "words.h"
#include "vm.h"

const WordDef WORD_TABLE[] = {
    /* ---- the stack ---- */
    {"DUP",    "( a -- a a )",                  "Copy the top number."                                                                     },
    {"DROP",   "( a -- )",                      "Throw the top number away."                                                               },
    {"SWAP",   "( a b -- b a )",                "Swap the top two numbers."                                                                },
    {"OVER",   "( a b -- a b a )",              "Copy the second number to the top."                                                       },
    {"ROT",    "( a b c -- b c a )",            "Bring the third number to the top."                                                       },

    /* ---- arithmetic ---- */
    {"+",      "( a b -- a+b )",
     "Add. A sum past 32767 stays at 32767, and one below -32768 stays there: numbers stick at the ends, they do not wrap."                },
    {"-",      "( a b -- a-b )",                "Subtract the top from the one below. Sticks at the ends of the range like +."             },
    {"*",      "( a b -- a*b )",
     "Multiply whole numbers: 6 7 * leaves 42. Sticks at the ends of the range like + and -. To scale by a fraction use "
     "F*."                                                                                                                                 },
    {"F*",     "( a b -- a*b )",
     "Multiply as fractions, 32768 being 1.0: .5 .5 F* leaves .25 (8192). Scales a register by a fraction."                                },
    {"/",      "( a b -- a/b )",                "Divide whole numbers, rounding towards zero. Dividing by zero leaves 0 and flags a fault."},
    {"*/",     "( a b c -- a*b/c )",
     "a times b, divided by c, with the full product kept in between so nothing sticks: 100 3 4 */ leaves 75."                             },
    {"NEG",    "( a -- -a )",                   "Change the sign. -32768 has no positive twin, so it becomes 32767."                       },
    {"ABS",    "( a -- |a| )",                  "Drop the sign: the distance from zero. -32768 becomes 32767."                             },
    {"MIN",    "( a b -- smaller )",            "The smaller of the two."                                                                  },
    {"MAX",    "( a b -- larger )",             "The larger of the two."                                                                   },
    {"MOD",    "( a b -- a mod b )",
     "The remainder after dividing by b: for a positive b, 0 to b-1, even if a is negative. For counting round a loop."                    },

    /* ---- bits ---- */
    {"AND",    "( a b -- a&b )",                "Keep the bits set in both numbers. Use it to mask or test a bit."                         },
    {"OR",     "( a b -- a|b )",                "Set every bit that is set in either."                                                     },
    {"XOR",    "( a b -- a^b )",                "Set the bits that differ. XOR with a bit twice puts it back: a toggle."                   },
    {"NOT",    "( a -- ~a )",                   "Flip every one of the 16 bits."                                                           },
    {"SHL",    "( a n -- a<<n )",
     "Shift the bits left n places (low 4 bits of n): doubles it n times, sticking at the end of the range."                               },
    {"SHR",    "( a n -- a>>n )",
     "Shift the 16 bits right n places (low 4 bits of n), filling with zeros: a negative becomes a large positive."                        },
    {"ROL",    "( a n -- rotated )",
     "Rotate the 16 bits left n places (low 4 bits of n): bits off the top come back at the bottom, as round a ring."                      },
    {"ROR",    "( a n -- rotated )",
     "Rotate the 16 bits right n places: the bits that fall off the bottom come back in at the top. The mirror of ROL."                    },

    /* ---- comparing: each leaves 1 for true and 0 for false ---- */
    {"=",      "( a b -- flag )",               "1 if equal."                                                                              },
    {"<",      "( a b -- flag )",               "1 if a is less than b."                                                                   },
    {">",      "( a b -- flag )",               "1 if a is greater than b."                                                                },
    {"U<",     "( a b -- flag )",
     "1 if a is less than b when both are read as unsigned 16-bit numbers (0 to 65535). For bit patterns."                                 },

    /* ---- registers ---- */
    {"@",      "( addr -- value )",             "Read a register. A register's name is just its address, so CUTOFF @ reads the cutoff."    },
    {"!",      "( value addr -- )",
     "Write a register: 12000 CUTOFF ! sets the cutoff, kept to its limits. Read-only or bad addresses flag a fault."                      },

    /* ---- flow ---- */
    {"L",      "( n -- )",
     "Mark a place in the block as label n (0 to 15). Write the number and then L: 3 L. A jump to 3 lands just after it."                  },
    {"JMP",    "( n -- )",                      "Jump to label n."                                                                         },
    {"JZ",     "( flag n -- )",                 "Jump to label n if the flag is 0."                                                        },
    {"JNZ",    "( flag n -- )",                 "Jump to label n if the flag is not 0."                                                    },
    {"SKIP",   "( flag -- )",
     "If the flag is 0, skip the next token (one word, number or name). To skip more, jump to a label with JZ."                            },
    {"EXIT",   "( -- )",                        "Stop now. The block (or the word being run) ends here, with no fault."                    },
    {"YIELD",  "( -- )",
     "Stop here; the next time the block runs, it carries on from here, not the top. Not allowed inside a word."                           },
    {"TRIG",   "( n -- )",                      "Fire pulser n (0 to 3): the blocks that pulser is wired to run at the next tick."         },
    {"ROUTE",  "( src dst w -- )",
     "Wire a modulation source to a register with a weight, as a MATRIX line. A pair already wired just changes weight."                   },

    /* ---- numbers and pitch ---- */
    {"RND",    "( n -- r )",                    "A random whole number from 0 up to n-1. Gives 0 if n is not above 0."                     },
    {"ST",     "( n -- pitch )",
     "Semitones to a pitch distance (n times 256). 7 ST is a fifth up; add it to a pitch to transpose."                                    },
    {"HZ",     "( t -- pitch )",                "A frequency in tenths of a hertz to a pitch: 4400 HZ is A4."                              },
    {"COLOUR", "( index col -- pitch )",
     "A note of a just-tuned five-note scale: index steps up it (5 an octave), col 0 to 15 picks the flavour. Add the "
     "root."                                                                                                                               },
    {"?",      "( a b flag -- a or b )",        "Pick one: leaves b if the flag is not 0, and a if it is 0."                               },
    {"SCALE",  "( index scale -- pitch )",
     "The index-th note of scale number scale (as QSCALE: 0 to 6 the modes, 16 chromatic, 19 blues). Add the root."                        },
    {"P",      "( percent -- flag )",           "Chance: 1 that many times in a hundred, else 0. 50 P is a coin toss, 100 P always."       },
    {"INC",    "( addr -- )",
     "Add 1 to a register: P0 INC is P0 @ 1 + P0 !. Sticks at 32767; to count runs, read CTR instead."                                     },
    {"DEC",    "( addr -- )",
     "Take 1 from a register: P0 DEC is P0 @ 1 - P0 !. Stops at the register's own limit (CUTOFF at 0)."                                   },
    {"BSET",   "( n addr -- )",                 "Set bit n (0 to 15) of a register to 1, leaving the rest: 2 SQEN BSET turns step 2 on."   },
    {"BCLR",   "( n addr -- )",
     "Clear bit n of a register to 0 and leave the other bits alone: 2 SQEN BCLR turns step 2 off."                                        },
    {"BFLP",   "( n addr -- )",
     "Flip bit n of a register, 0 to 1 or 1 to 0: 3 PBLK0 BFLP makes pulser 0 trigger block 3, or stops it."                               },
    {"DJNZ",   "( addr n -- )",
     "Take 1 from a register; jump to label n if it is still above 0. 5 S0 ! 1 L ... S0 1 DJNZ loops 5 times."                             },
    {"STEP",   "( addr length -- index )",
     "P0 8 STEP leaves the step (0 to 7) and moves P0 on, wrapping at the length. A length of 0 or less leaves 0."                         },
    {"EUCLID", "( index hits length -- flag )",
     "Is step index a hit when hits are spread evenly over length steps? 3 hits in 8 gives x..x..x. (Euclidean)."                          },
    {"LERP",   "( a b fraction -- value )",
     "Blend from a to b, rounding down. 4000 24000 .5 LERP leaves 14000. A fraction of 0 or less gives a, and 32767 gives "
     "b."                                                                                                                                  },
    {"ARP",    "( count length shape -- step )",
     "Arpeggio step. 0 up 1 down 2 up-down 3 pedal 4 converge 5 leapfrog 6 threes 7 ruler 8 growing."                                 },
};

const int WORD_COUNT = (int)(sizeof WORD_TABLE / sizeof WORD_TABLE[0]);
