/* The data tables: parameters (name, address, default, smoothing), register names, help lines, matrix sources, the HZ
   table and the pixel font. The example patches are in examples.c. Plain source you edit by hand. To add a register: give it the next free
   address in its group in reg_names.h, then add its name to NAME_TABLE (and PARAM_TABLE, HELP_TABLE if it needs them). */
#include "tables.h"
#include "reg_names.h"

const ParamDef PARAM_TABLE[] = {
    {"PITCH",   REG_PITCH,      15360, 0.002},
    {"FOLD",    REG_FOLD,       0,     0.01 }, /* 0 (no fold) since patch file version 4; 12000 before */
    {"CUTOFF",  REG_CUTOFF,     12000, 0.002},
    {"ATK",     REG_ATK,        1349,  0    },
    {"REL",     REG_REL,        9000,  0    },
    {"LFORATE", REG_LFORATE,    26802, 0    },
    {"LFOWAVE", REG_LFOWAVE,    0,     0    }, /* a switch of four shapes (0 is the sine): no smoothing */
    {"FMAMT",   REG_FMAMT,      0,     0.01 },
    {"CXWAVE",  REG_CXWAVE,     0,     0.01 },
    {"CXBLEND", REG_CXBLEND,    0,     0.01 },
    {"GATE",    REG_GATE,       0,     0    },
    {"LPG",     REG_LPG,        0,     0    }, /* no plain smoothing: it has its own small vactrol (audio.c, LPG_RISE) */
    {"GLIDE",   REG_GLIDE,      0,     0    }, /* 0: no glide. A time, read by the control side (synth.c, advance_glide) */
    {"MIXCX",   REG_MIXCX,      32767, 0.01 },
    {"MIXMD",   REG_MIXMD,      0,     0.01 },
    {"MIXNZ",   REG_MIXNZ,      0,     0.01 },
    {"DRIVE",   REG_DRIVE,      0,     0.01 }, /* 0: a clean mix, as before this register existed */
    {"NZTONE",  REG_NZTONE,     32767, 0.02 },
    {"LEVEL",   REG_LEVEL,      16384, 0.01 },
    {"MDPITCH", REG_MDPITCH,    15360, 0.002}, /* as PITCH: C4, and the same glide */
    {"MDWAVE",  REG_MDWAVE,     0,     0.01 },
    {"MDCUT",   REG_MDCUT,      32767, 0.002},
    {"MDLVL",   REG_MDLVL,      0,     0.01 },
    {"MDNZ",    REG_MDNZ,       0,     0.01 },
    {"MDRES",   REG_MDRES,      0,     0.02 },
    {"MDTRACK", REG_MDTRACK,    0,     0    }, /* a switch (16384 and up is on): no smoothing */
    {"MDLPG",   REG_MDLPG,      0,     0    }, /* as LPG: its own small vactrol does the smoothing */
    {"MDATK",   REG_MDATK,      1349,  0    }, /* as ATK and REL */
    {"MDREL",   REG_MDREL,      9000,  0    },
    {"DLYTIME", REG_DLYTIME,    814,   0.05 },
    {"DLYFB",   REG_DLYFB,      0,     0.02 },
    {"DLYMIX",  REG_DLYMIX,     0,     0.02 }, /* dry: a blank patch has no echo (9000 until 26 Nov 2026) */
    {"DLYLP",   REG_DLYLP,      29165, 0.02 },
    {"DLYWOB",  REG_DLYWOB,     0,     0.02 },
    {"DLYNZ",   REG_DLYNZ,      0,     0.02 },
    {"DLYFRZ",  REG_DLYFRZ,     0,     0    },
    {"SPRMIX",  REG_SPRMIX,     0,     0.02 }, /* dry, like DLYMIX (8000 until 26 Nov 2026) */
    {"SPRDEC",  REG_SPRDEC,     16000, 0.02 },
    {"SPRWID",  REG_SPRWID,     0,     0.01 },
    {"SPRTONE", REG_SPRTONE,    16384, 0.02 }, /* 0 is the old, metallic spring; a blank patch starts halfway */
    {"SPRTYPE", REG_SPRTYPE,    0,
     0                                      }, /* a switch (16384 and up is Fezverb): no smoothing; 0 is the spring, so old patches keep it */
    {"DLYIN",   REG_DLYIN,      32767, 0.02 },
    {"MIXBF",   REG_MIXBF,      0,     0.02 },
    {"MIXBP",   REG_MIXBP,      0,     0.02 },
    {"BWFB",    REG_BWFB,       0,     0.02 },
    {"BWKP",    REG_BWKP,       0,     0.02 },
    {"GPOS0",   REG_GPOS0,      0,     0.02 },
    {"GRATE0",  REG_GRATE0,     15360, 0.02 },
    {"GLVL0",   REG_GLVL0,      0,     0.02 },
    /* buffer voices 1 to 7, like voice 0 (until 27 Nov 2026 only voice 0 could be modulated) */
    {"GPOS1",   REG_GPOS0 + 1,  0,     0.02 },
    {"GRATE1",  REG_GRATE0 + 1, 15360, 0.02 },
    {"GLVL1",   REG_GLVL0 + 1,  0,     0.02 },
    {"GPOS2",   REG_GPOS0 + 2,  0,     0.02 },
    {"GRATE2",  REG_GRATE0 + 2, 15360, 0.02 },
    {"GLVL2",   REG_GLVL0 + 2,  0,     0.02 },
    {"GPOS3",   REG_GPOS0 + 3,  0,     0.02 },
    {"GRATE3",  REG_GRATE0 + 3, 15360, 0.02 },
    {"GLVL3",   REG_GLVL0 + 3,  0,     0.02 },
    {"GPOS4",   REG_GPOS0 + 4,  0,     0.02 },
    {"GRATE4",  REG_GRATE0 + 4, 15360, 0.02 },
    {"GLVL4",   REG_GLVL0 + 4,  0,     0.02 },
    {"GPOS5",   REG_GPOS0 + 5,  0,     0.02 },
    {"GRATE5",  REG_GRATE0 + 5, 15360, 0.02 },
    {"GLVL5",   REG_GLVL0 + 5,  0,     0.02 },
    {"GPOS6",   REG_GPOS0 + 6,  0,     0.02 },
    {"GRATE6",  REG_GRATE0 + 6, 15360, 0.02 },
    {"GLVL6",   REG_GLVL0 + 6,  0,     0.02 },
    {"GPOS7",   REG_GPOS0 + 7,  0,     0.02 },
    {"GRATE7",  REG_GRATE0 + 7, 15360, 0.02 },
    {"GLVL7",   REG_GLVL0 + 7,  0,     0.02 },
    /* device speeds: read once a tick, so no smoothing. The pulser rates are pulses per minute (PRATE_MIN to PRATE_MAX), not
     0..32767: fez_compute_eff scales their modulation to that range (added 27 Nov 2026, with LZRATE) */
    {"LZRATE",  REG_LZRATE,     8000,  0    },
    {"PRATE0",  REG_PRATE0,     120,   0    },
    {"PRATE1",  REG_PRATE1,     120,   0    },
    {"PRATE2",  REG_PRATE2,     120,   0    },
    {"PRATE3",  REG_PRATE3,     120,   0    },
};
const int PARAM_COUNT =
    (int)(sizeof PARAM_TABLE /
          sizeof PARAM_TABLE[0]); /* counted by the compiler, so adding a row cannot leave the count stale */

const NameDef NAME_TABLE[] = {
    {"LFO",      REG_LFO     },
    {"ENV",      REG_ENV     },
    {"NOISE",    REG_NOISE   },
    {"AMP",      REG_AMP     },
    {"PITCH",    REG_PITCH   },
    {"FOLD",     REG_FOLD    },
    {"CUTOFF",   REG_CUTOFF  },
    {"ATK",      REG_ATK     },
    {"REL",      REG_REL     },
    {"LFORATE",  REG_LFORATE },
    {"LFOWAVE",  REG_LFOWAVE },
    {"FMAMT",    REG_FMAMT   },
    {"LEVEL",    REG_LEVEL   },
    {"GATE",     REG_GATE    },
    {"LPG",      REG_LPG     },
    {"GLIDE",    REG_GLIDE   },
    {"MIXCX",    REG_MIXCX   },
    {"MIXMD",    REG_MIXMD   },
    {"MIXNZ",    REG_MIXNZ   },
    {"DRIVE",    REG_DRIVE   },
    {"NZTONE",   REG_NZTONE  },
    {"CXWAVE",   REG_CXWAVE  },
    {"CXBLEND",  REG_CXBLEND },
    {"MDPITCH",  REG_MDPITCH },
    {"MDWAVE",   REG_MDWAVE  },
    {"MDCUT",    REG_MDCUT   },
    {"MDLVL",    REG_MDLVL   },
    {"MDNZ",     REG_MDNZ    },
    {"MDRES",    REG_MDRES   },
    {"MDTRACK",  REG_MDTRACK },
    {"MDGATE",   REG_MDGATE  },
    {"MDLPG",    REG_MDLPG   },
    {"MDATK",    REG_MDATK   },
    {"MDREL",    REG_MDREL   },
    {"DLYTIME",  REG_DLYTIME },
    {"DLYFB",    REG_DLYFB   },
    {"DLYMIX",   REG_DLYMIX  },
    {"DLYLP",    REG_DLYLP   },
    {"DLYWOB",   REG_DLYWOB  },
    {"DLYNZ",    REG_DLYNZ   },
    {"DLYFRZ",   REG_DLYFRZ  },
    {"SPRMIX",   REG_SPRMIX  },
    {"SPRDEC",   REG_SPRDEC  },
    {"SPRWID",   REG_SPRWID  },
    {"SPRTONE",  REG_SPRTONE },
    {"SPRTYPE",  REG_SPRTYPE },
    {"DLYIN",    REG_DLYIN   },
    {"MIXBF",    REG_MIXBF   },
    {"MIXBP",    REG_MIXBP   },
    {"BWFB",     REG_BWFB    },
    {"BWKP",     REG_BWKP    },
    {"GPOS0",    REG_GPOS0   },
    {"GRATE0",   REG_GRATE0  },
    {"GLVL0",    REG_GLVL0   },
    {"CARULE",   REG_CARULE  },
    {"CAROW",    REG_CAROW   },
    {"CASTEP",   REG_CASTEP  },
    {"CACOUNT",  REG_CACOUNT },
    {"CADENS",   REG_CADENS  },
    {"CATAP",    REG_CATAP   },
    {"CABIT",    REG_CABIT   },
    {"CABLK",    REG_CABLK   },
    {"LZRATE",   REG_LZRATE  },
    {"LZRHO",    REG_LZRHO   },
    {"LZX",      REG_LZX     },
    {"LZY",      REG_LZY     },
    {"LZZ",      REG_LZZ     },
    {"LZBLK",    REG_LZBLK   },
    {"LZSEED",   REG_LZSEED  },
    {"SQSTEP",   REG_SQSTEP  },
    {"SQCLK",    REG_SQCLK   },
    {"SQEN",     REG_SQEN    },
    {"SQLEN",    REG_SQLEN   },
    {"SQDRV",    REG_SQDRV   },
    {"SQOUT",    REG_SQOUT   },
    {"SQPUL",    REG_SQPUL   },
    {"SQ0",      REG_SQ0     },
    {"SQ1",      REG_SQ1     },
    {"SQ2",      REG_SQ2     },
    {"SQ3",      REG_SQ3     },
    {"SQ4",      REG_SQ4     },
    {"SQ5",      REG_SQ5     },
    {"SQ6",      REG_SQ6     },
    {"SQ7",      REG_SQ7     },
    {"BWMODE",   REG_BWMODE  },
    {"BWSRC",    REG_BWSRC   },
    {"BWLEN",    REG_BWLEN   },
    {"BWTRIG",   REG_BWTRIG  },
    {"BUFMS",    REG_BUFMS   },
    {"BWPOS",    REG_BWPOS   },
    {"BWSTAT",   REG_BWSTAT  },
    {"BIN",      REG_BIN     },
    {"GTRIG",    REG_GTRIG   },
    {"GSTOP",    REG_GSTOP   },
    {"GWIN",     REG_GWIN    },
    {"GRPUL",    REG_GRPUL   },
    {"GLEN0",    REG_GLEN0   },
    {"GFLG0",    REG_GFLG0   },
    {"GPOS1",    REG_GPOS1   },
    {"GRATE1",   REG_GRATE1  },
    {"GLEN1",    REG_GLEN1   },
    {"GLVL1",    REG_GLVL1   },
    {"GFLG1",    REG_GFLG1   },
    {"GPOS2",    REG_GPOS2   },
    {"GRATE2",   REG_GRATE2  },
    {"GLEN2",    REG_GLEN2   },
    {"GLVL2",    REG_GLVL2   },
    {"GFLG2",    REG_GFLG2   },
    {"GPOS3",    REG_GPOS3   },
    {"GRATE3",   REG_GRATE3  },
    {"GLEN3",    REG_GLEN3   },
    {"GLVL3",    REG_GLVL3   },
    {"GFLG3",    REG_GFLG3   },
    {"GPOS4",    REG_GPOS4   },
    {"GRATE4",   REG_GRATE4  },
    {"GLEN4",    REG_GLEN4   },
    {"GLVL4",    REG_GLVL4   },
    {"GFLG4",    REG_GFLG4   },
    {"GPOS5",    REG_GPOS5   },
    {"GRATE5",   REG_GRATE5  },
    {"GLEN5",    REG_GLEN5   },
    {"GLVL5",    REG_GLVL5   },
    {"GFLG5",    REG_GFLG5   },
    {"GPOS6",    REG_GPOS6   },
    {"GRATE6",   REG_GRATE6  },
    {"GLEN6",    REG_GLEN6   },
    {"GLVL6",    REG_GLVL6   },
    {"GFLG6",    REG_GFLG6   },
    {"GPOS7",    REG_GPOS7   },
    {"GRATE7",   REG_GRATE7  },
    {"GLEN7",    REG_GLEN7   },
    {"GLVL7",    REG_GLVL7   },
    {"GFLG7",    REG_GFLG7   },
    {"RUN",      REG_RUN     },
    {"QON",      REG_QON     },
    {"QSCALE",   REG_QSCALE  },
    {"QROOT",    REG_QROOT   },
    {"TMPUL",    REG_TMPUL   },
    {"TMCHANCE", REG_TMCHANCE},
    {"TMLEN",    REG_TMLEN   },
    {"TMSTEP",   REG_TMSTEP  },
    {"TMBITS",   REG_TMBITS  },
    {"TMOUT",    REG_TMOUT   },
    {"KBMODE",   REG_KBMODE  },
    {"KBSWELL",  REG_KBSWELL },
    {"KBTYPE",   REG_KBTYPE  },
    {"KBCOL",    REG_KBCOL   },
    {"KBROOT",   REG_KBROOT  },
    {"KBNOTE",   REG_KBNOTE  },
    {"KBGATE",   REG_KBGATE  },
    {"KBOCT",    REG_KBOCT   },
    {"KBBLK",    REG_KBBLK   },
    {"STKTYPE",  REG_STKTYPE },
    {"STKSCALE", REG_STKSCALE},
    {"STKROOT",  REG_STKROOT },
    {"STKMODE",  REG_STKMODE },
    {"STKSWELL", REG_STKSWELL},
    {"PRATE0",   REG_PRATE0  },
    {"PRATE1",   REG_PRATE1  },
    {"PRATE2",   REG_PRATE2  },
    {"PRATE3",   REG_PRATE3  },
    {"PBLK0",    REG_PBLK0   },
    {"PBLK1",    REG_PBLK1   },
    {"PBLK2",    REG_PBLK2   },
    {"PBLK3",    REG_PBLK3   },
    {"PADBLK0",  REG_PADBLK0 },
    {"PADBLK1",  REG_PADBLK1 },
    {"PADBLK2",  REG_PADBLK2 },
    {"PADBLK3",  REG_PADBLK3 },
    {"CV0",      REG_CV0     },
    {"MP0",      REG_MP0     },
    {"SLT0",     REG_SLT0    },
    {"SLO0",     REG_SLO0    },
    {"CV1",      REG_CV1     },
    {"MP1",      REG_MP1     },
    {"SLT1",     REG_SLT1    },
    {"SLO1",     REG_SLO1    },
    {"CV2",      REG_CV2     },
    {"MP2",      REG_MP2     },
    {"SLT2",     REG_SLT2    },
    {"SLO2",     REG_SLO2    },
    {"CV3",      REG_CV3     },
    {"MP3",      REG_MP3     },
    {"SLT3",     REG_SLT3    },
    {"SLO3",     REG_SLO3    },
    {"MP4",      REG_MP4     },
    {"MP5",      REG_MP5     },
    {"MP6",      REG_MP6     },
    {"MP7",      REG_MP7     },
    {"MP8",      REG_MP8     },
    {"MP9",      REG_MP9     },
    {"MP10",     REG_MP10    },
    {"MP11",     REG_MP11    },
    {"MP12",     REG_MP12    },
    {"MP13",     REG_MP13    },
    {"MP14",     REG_MP14    },
    {"MP15",     REG_MP15    },
    {"OSC0",     REG_OSC0    },
    {"OSC1",     REG_OSC1    },
    {"OSC2",     REG_OSC2    },
    {"OSC3",     REG_OSC3    },
    {"OSC4",     REG_OSC4    },
    {"OSC5",     REG_OSC5    },
    {"OSC6",     REG_OSC6    },
    {"OSC7",     REG_OSC7    },
    {"OSC8",     REG_OSC8    },
    {"OSC9",     REG_OSC9    },
    {"OSC10",    REG_OSC10   },
    {"OSC11",    REG_OSC11   },
    {"OSC12",    REG_OSC12   },
    {"OSC13",    REG_OSC13   },
    {"OSC14",    REG_OSC14   },
    {"OSC15",    REG_OSC15   },
    {"P0",       REG_P0      },
    {"S0",       REG_S0      },
    {"P1",       REG_P1      },
    {"S1",       REG_S1      },
    {"P2",       REG_P2      },
    {"S2",       REG_S2      },
    {"P3",       REG_P3      },
    {"S3",       REG_S3      },
    {"P4",       REG_P4      },
    {"S4",       REG_S4      },
    {"P5",       REG_P5      },
    {"S5",       REG_S5      },
    {"P6",       REG_P6      },
    {"S6",       REG_S6      },
    {"P7",       REG_P7      },
    {"S7",       REG_S7      },
    {"P8",       REG_P8      },
    {"S8",       REG_S8      },
    {"P9",       REG_P9      },
    {"S9",       REG_S9      },
    {"P10",      REG_P10     },
    {"S10",      REG_S10     },
    {"P11",      REG_P11     },
    {"S11",      REG_S11     },
    {"P12",      REG_P12     },
    {"S12",      REG_S12     },
    {"P13",      REG_P13     },
    {"S13",      REG_S13     },
    {"P14",      REG_P14     },
    {"S14",      REG_S14     },
    {"P15",      REG_P15     },
    {"S15",      REG_S15     },
    {"CTR",      REG_CTR     },
};
const int NAME_COUNT = (int)(sizeof NAME_TABLE / sizeof NAME_TABLE[0]);

/* Every register's limits (see RegLimits in tables.h), in address order (tested). A register with no row does not exist. */
const RegLimits REG_LIMITS[] = {
    {REG_LFO,      REG_LFO,      -32767,    32767,     REG_RO | REG_SIGNED},
    {REG_ENV,      REG_ENV,      0,         32767,     REG_RO             },
    {REG_NOISE,    REG_NOISE,    -32768,    32767,     REG_RO | REG_SIGNED},
    {REG_AMP,      REG_AMP,      0,         32767,     REG_RO             },
    {REG_PITCH,    REG_CXBLEND,  0,         32767,     0                  }, /* the voice */
    {REG_GATE,     REG_GATE,     -32768,    32767,     REG_WO             }, /* anything but 0 fires the envelope */
    {REG_LPG,      REG_GLIDE,    0,         32767,     0                  },
    {REG_CV0,      REG_CV3,      -32768,    32767,     REG_SIGNED         },
    {REG_MIXCX,    REG_NZTONE,   0,         32767,     0                  },
    {REG_LEVEL,    REG_LEVEL,    0,         32767,     REG_RO             }, /* the master volume: a person sets it, never code */
    {REG_MIXBF,    REG_MDTRACK,  0,         32767,     0                  }, /* mixer, mod voice */
    {REG_MDGATE,   REG_MDGATE,   -32768,    32767,     REG_WO             }, /* as GATE */
    {REG_MDLPG,    REG_SLT3,     0,         32767,     0                  }, /* mod gate, delay, spring, slew times */
    {REG_SLO0,     REG_SLO3,     -32768,    32767,     REG_RO             },
    {REG_P0,       REG_P15,      -32768,    32767,     REG_SIGNED         }, /* each block has its own sixteen */
    {REG_CTR,      REG_CTR,      0,         32767,     REG_RO             },
    {REG_S0,       REG_S15,      -32768,    32767,     REG_SIGNED         },
    {REG_CARULE,   REG_CARULE,   0,         255,       0                  },
    {REG_CAROW,    REG_CAROW,    -32768,    32767,     0                  }, /* sixteen cells, one a bit */
    {REG_CASTEP,   REG_CASTEP,   0,         16,        REG_WO             }, /* how many generations to run */
    {REG_CACOUNT,  REG_CADENS,   0,         32767,     REG_RO             },
    {REG_CATAP,    REG_CATAP,    0,         15,        0                  },
    {REG_CABIT,    REG_CABIT,    0,         1,         REG_RO             },
    {REG_CABLK,    REG_CABLK,    -32768,    32767,     REG_SIGNED         }, /* a set of blocks, one a bit */
    {REG_LZRATE,   REG_LZRHO,    0,         32767,     0                  },
    {REG_LZX,      REG_LZZ,      -32768,    32767,     REG_RO             },
    {REG_LZBLK,    REG_LZBLK,    -32768,    32767,     REG_SIGNED         }, /* a set of blocks */
    {REG_LZSEED,   REG_LZSEED,   -32768,    32767,     REG_WO             },
    {REG_SQSTEP,   REG_SQSTEP,   0,         7,         0                  },
    {REG_SQCLK,    REG_SQCLK,    -32768,    32767,     REG_WO             },
    {REG_SQEN,     REG_SQEN,     0,         255,       0                  }, /* a bit per step */
    {REG_SQLEN,    REG_SQLEN,    1,         8,         0                  },
    {REG_SQDRV,    REG_SQDRV,    0,         3,         0                  }, /* 1 pitch, 2 gate, 3 both */
    {REG_SQOUT,    REG_SQOUT,    0,         32767,     REG_RO             },
    {REG_SQPUL,    REG_SQPUL,    0,         15,        0                  }, /* a bit per pulser */
    {REG_SQ0,      REG_SQ7,      0,         32767,     0                  },
    {REG_BWMODE,   REG_BWMODE,   0,         2,         0                  }, /* frozen, running, one-shot */
    {REG_BWFB,     REG_BWFB,     0,         32767,     0                  },
    {REG_BWSRC,    REG_BWSRC,    0,         3,         0                  },
    {REG_BWLEN,    REG_BWLEN,    1,         32767,     0                  },
    {REG_BWTRIG,   REG_BWTRIG,   -32768,    32767,     REG_WO             },
    {REG_BUFMS,    REG_BUFMS,    50,        30000,     0                  }, /* milliseconds (at most BUF_MAX_SECONDS) */
    {REG_BWPOS,    REG_BWSTAT,   0,         32767,     REG_RO             },
    {REG_BIN,      REG_GPOS7,    0,         32767,     0                  }, /* BIN, BWKP, and the grain voices' positions */
    {REG_GRATE0,   REG_GRATE7,   0,         32767,     0                  },
    {REG_GLEN0,    REG_GLEN7,    0,         32767,     0                  },
    {REG_GLVL0,    REG_GLVL7,    0,         32767,     0                  },
    {REG_GFLG0,    REG_GFLG7,    0,         15,        0                  }, /* REL, REV, TRK, LOOP: a bit each */
    {REG_GTRIG,    REG_GSTOP,    -32768,    32767,     REG_WO             }, /* a bit per grain voice */
    {REG_GWIN,     REG_GWIN,     0,         32767,     0                  },
    {REG_GRPUL,    REG_GRPUL,    0,         15,        0                  }, /* a bit per pulser */
    {REG_PRATE0,   REG_PRATE3,   PRATE_MIN, PRATE_MAX, 0                  }, /* pulses per minute (rarer events: act by chance) */
    {REG_PBLK0,    REG_PADBLK3,  -32768,    32767,     REG_SIGNED         }, /* sets of blocks */
    {REG_RUN,      REG_RUN,      -32768,    32767,     REG_WO             }, /* a block's number; fez_write refuses any other */
    {REG_QON,      REG_QON,      0,         1,         0                  },
    {REG_QSCALE,   REG_QSCALE,   0,         255,       0                  }, /* 0xGI, group and scale (see fez.h) */
    {REG_QROOT,    REG_QROOT,    0,         32767,     0                  },
    {REG_TMPUL,    REG_TMPUL,    0,         15,        0                  }, /* a bit per pulser */
    {REG_TMCHANCE, REG_TMCHANCE, 0,         32767,     0                  },
    {REG_TMLEN,    REG_TMLEN,    2,         16,        0                  },
    {REG_TMSTEP,   REG_TMSTEP,   -32768,    32767,     REG_WO             },
    {REG_TMBITS,   REG_TMBITS,   -32768,    32767,     0                  }, /* sixteen bits */
    {REG_TMOUT,    REG_TMOUT,    0,         32767,     REG_RO             },
    {REG_KBMODE,   REG_KBMODE,   0,         2,         0                  }, /* notes, swell, code */
    {REG_KBSWELL,  REG_KBSWELL,  50,        4000,      0                  }, /* milliseconds */
    {REG_KBTYPE,   REG_KBTYPE,   0,         1,         0                  }, /* chromatic or colour */
    {REG_KBCOL,    REG_KBCOL,    0,         15,        0                  }, /* sixteen colours */
    {REG_KBNOTE,   REG_KBGATE,   0,         32767,     REG_RO             },
    {REG_KBOCT,    REG_KBOCT,    0,         8,         0                  },
    {REG_KBBLK,    REG_KBBLK,    -32768,    32767,     REG_SIGNED         }, /* a set of blocks */
    {REG_KBROOT,   REG_KBROOT,   0,         32767,     0                  }, /* a pitch, 8.8 */
    {REG_STKTYPE,  REG_STKTYPE,  0,         1,         0                  }, /* scales or colours */
    {REG_STKSCALE, REG_STKSCALE, 0,         255,       0                  }, /* a scale, 0xGI, or one of 16 colours (both wrap) */
    {REG_STKROOT,  REG_STKROOT,  0,         32767,     0                  }, /* a pitch, 8.8 */
    {REG_STKMODE,  REG_STKMODE,  0,         2,         0                  }, /* play, swell, code */
    {REG_STKSWELL, REG_STKSWELL, 50,        4000,      0                  }, /* milliseconds */
    {REG_MP0,      REG_MP15,     -32767,    32767,     REG_RO             }, /* only the host sets a pot (fez_set_pot) */
    {REG_OSC0,     REG_OSC15,    -32768,    32767,     REG_SIGNED         },
};
const int REG_LIMITS_COUNT = (int)(sizeof REG_LIMITS / sizeof REG_LIMITS[0]);

const HelpDef HELP_TABLE[] = {
    {"PITCH",    "Voice pitch, 256 to a semitone (C4 is 15360)"    },
    {"GLIDE",    "Portamento: PITCH slides, 1 ms to 5 s, 0 is off" },
    {"FOLD",     "Wavefolder depth: more folds, more harmonics"    },
    {"CUTOFF",   "Lowpass gate cutoff, 40 Hz to 14 kHz"            },
    {"ATK",      "Envelope attack, 1 ms to 10 s"                   },
    {"REL",      "Envelope release, 10 ms to 4 s"                  },
    {"LFORATE",  "Slow modulator (LFO) rate"                       },
    {"LFOWAVE",  "LFO wave: sine, tri, square, saw"                },
    {"FMAMT",    "FM depth: mod oscillator into the voice"         },
    {"LEVEL",    "Master volume: set on CTRL, not by blocks"       },
    {"LFO",      "The LFO now, swinging at LFORATE in LFOWAVE"     },
    {"ENV",      "The envelope now: up over ATK, down over REL"    },
    {"NOISE",    "White noise, a new random value every tick"      },
    {"AMP",      "How loud the output is, 0 to full"               },
    {"GATE",     "Write nonzero to fire the envelope"              },
    {"SPRWID",   "Spring width: 0 mono, full a tank per ear"       },
    {"LPG",      "How far the gate stays open, plus the envelope"  },
    {"CV#",      "Signed value for blocks to write, matrix source" },
    {"MIXCX",    "Mixer: complex oscillator level"                 },
    {"MIXMD",    "Mixer: modulation oscillator level"              },
    {"MIXNZ",    "Mixer: white noise level"                        },
    {"DRIVE",    "Mixer overdrive into the gate, 0 is clean"       },
    {"NZTONE",   "Noise tone, a lowpass; open at the top"          },
    {"CXWAVE",   "Complex wave: triangle, square or saw"           },
    {"CXBLEND",  "Complex oscillator blend: sine to chosen wave"   },
    {"MP#",      "Modulation pot, read only, matrix source"        },
    {"OSC#",     "OSC output #: each write sends the value out"    },
    {"MDPITCH",  "Mod oscillator pitch: the mod voice and FM"      },
    {"MDWAVE",   "Mod oscillator wave: sine, tri, square, saw"     },
    {"MDCUT",    "Mod voice filter cutoff with its gate fully open"},
    {"MDLVL",    "Mod voice level, after its gate"                 },
    {"MDGATE",   "Write nonzero to fire the mod voice's gate"      },
    {"MDLPG",    "How far the mod gate stays open: full drones"    },
    {"MDATK",    "Mod gate attack, 1 ms to 10 s"                   },
    {"MDREL",    "Mod gate release, 10 ms to 4 s"                  },
    {"MDNZ",     "Mod voice: oscillator to white noise blend"      },
    {"MDRES",    "Mod voice filter resonance"                      },
    {"MDTRACK",  "On: MDPITCH is an interval above PITCH, C4 same" },
    {"MIXBF",    "Buffer out to the effects bus, never gated"      },
    {"MIXBP",    "Buffer out into the filter and VCA"              },
    {"DLYTIME",  "Delay time, 0 to 12 s, linear"                   },
    {"DLYFB",    "Delay feedback, 0 to 100 percent (no cap)"       },
    {"DLYMIX",   "Delay dry/wet: 0 dry, full all loop"             },
    {"DLYLP",    "Delay feedback lowpass, 300 Hz to 12 kHz"        },
    {"DLYWOB",   "Delay wobble: wow and flutter"                   },
    {"DLYNZ",    "Delay tape hiss in the loop"                     },
    {"DLYFRZ",   "Delay freeze: on at or above half"               },
    {"DLYIN",    "Delay loop input level (0 closes the loop)"      },
    {"SPRMIX",   "Spring reverb wet level"                         },
    {"SPRDEC",   "Spring reverb decay"                             },
    {"SPRTONE",  "Spring: 0 metallic and pingy, full soft wash"    },
    {"SPRTYPE",  "Spring kind: the spring, or Fezverb (a room)"    },
    {"SLT#",     "Slew time for CV#, 1 ms to 5 s, 0 is off"        },
    {"SLO#",     "CV# smoothed by its slew, matrix source"         },
    {"S#",       "Scratch slot shared by every block"              },
    {"P#",       "Private slot: each block has its own"            },
    {"CTR",      "Counter: this block's runs; 32767 rolls to 0"    },
    {"CARULE",   "Automaton rule, 0 to 255"                        },
    {"CAROW",    "The 16 automaton cells as bits"                  },
    {"CASTEP",   "Run this many generations (0 to 16)"             },
    {"CACOUNT",  "Live cells in the row, read only"                },
    {"CADENS",   "Cell density, read only, matrix source"          },
    {"CATAP",    "Which cell to watch, 0 to 15"                    },
    {"CABIT",    "State of the watched cell, read only"            },
    {"CABLK",    "Blocks a birth triggers (bit n is block n)"      },
    {"LZRATE",   "Lorenz speed, log scale"                         },
    {"LZRHO",    "Lorenz rho; about 28 is chaotic"                 },
    {"LZX",      "Lorenz X, read only, matrix source"              },
    {"LZY",      "Lorenz Y, read only, matrix source"              },
    {"LZZ",      "Lorenz Z, read only, matrix source"              },
    {"LZBLK",    "Blocks X crossing zero triggers (bit n, block n)"},
    {"LZSEED",   "Write to restart the orbit from a new point"     },
    {"SQSTEP",   "Sequencer step, 0 to 7"                          },
    {"SQCLK",    "Write nonzero to clock the sequencer"            },
    {"SQEN",     "Step enable mask, bit n for step n"              },
    {"SQLEN",    "Steps in the loop, 1 to 8"                       },
    {"SQDRV",    "Clock action: bit 0 pitch, bit 1 gate"           },
    {"SQOUT",    "Current step value, matrix source"               },
    {"SQ#",      "Step # pitch, 256 to a semitone"                 },
    {"BWMODE",   "What the write head does"                        },
    {"BWFB",     "Buffer feedback, soft clipped"                   },
    {"BWKP",     "Keep: level of the old tape under the head"      },
    {"BWSRC",    "Record: post-gate, raw osc, mod voice, mixer"},
    {"BWLEN",    "One-shot record length, fraction of buffer"      },
    {"BWTRIG",   "Write nonzero to start a one-shot recording"     },
    {"BUFMS",    "Buffer length in ms, 50 to 30000"                },
    {"BWPOS",    "Write head position, read only"                  },
    {"BWSTAT",   "Write head state, read only"                     },
    {"BIN",      "Record level into the buffer"                    },
    {"GPOS#",    "Voice # position: behind the head, or absolute"  },
    {"GRATE#",   "Voice # rate as a pitch; C4 is normal speed"     },
    {"GLEN#",    "Voice # grain length in ms; 0 is continuous"     },
    {"GLVL#",    "Voice # level; 0 keeps it silent"                },
    {"GFLG#",    "Voice # flags: REL, REV, TRK, LOOP"              },
    {"GTRIG",    "Voice mask: start those voices"                  },
    {"GSTOP",    "Voice mask: stop looping grains"                 },
    {"GWIN",     "Grain window: rectangular to Hann"               },
    {"QON",      "Quantiser: snap the voice pitch to a scale"      },
    {"QSCALE",   "Quantiser scale: 0-6 modes, 16-31 other scales"  },
    {"QROOT",    "Quantiser root note, like PITCH (C4 is 15360)"   },
    {"TMPUL",    "Pulsers that step the Turing machine (mask)"     },
    {"TMCHANCE", "Turing: bit flip odds; 16384 random, ends lock"  },
    {"TMLEN",    "Turing: bits in the loop, 2 to 16"               },
    {"TMSTEP",   "Write nonzero to step the Turing machine"        },
    {"TMBITS",   "Turing: the 16 bits; writing sets them"          },
    {"TMOUT",    "Turing output, 0 to 32767, matrix source"        },
    {"KBMODE",   "Keys: 0 notes, 1 swell LPG, 2 PITCH + blocks"    },
    {"KBSWELL",  "Keys swell: ms to open fully, and to close"      },
    {"KBTYPE",   "Keys: 0 chromatic, 1 white keys play KBCOL"      },
    {"KBCOL",    "Keys: colour 0 to 15, for KBTYPE 1"              },
    {"KBROOT",   "Keys colour mode: the root note (C3 = 12288)"    },
    {"KBNOTE",   "Keyboard: the last note played (read only)"      },
    {"KBGATE",   "Keyboard: 1 while a key is held (read only)"     },
    {"KBOCT",    "Keyboard octave, 0 to 8 (the bottom key is C)"   },
    {"KBBLK",    "Blocks a key or stick triggers (bit n, block n)" },
    {"STKTYPE",  "Stick: 0 scales (as SCALE), 1 colours (COLOUR)"  },
    {"STKSCALE", "Stick: scale (as QSCALE), or colour 0 to 15"     },
    {"STKROOT",  "Stick: the note pointing up plays (C4 = 15360)"  },
    {"STKMODE",  "Stick: 0 notes, 1 swell LPG, 2 PITCH + blocks"   },
    {"STKSWELL", "D-pad swell: ms to open fully, and to close"     },
    {"PRATE#",   "Pulser # rate, pulses per minute (10 to 600)"    },
    {"PBLK#",    "Blocks pulser # triggers (bit n is block n)"     },
    {"PADBLK#",  "Blocks pad # triggers (bit n is block n)"        },
    {"SQPUL",    "Pulsers that clock the sequencer (mask)"         },
    {"GRPUL",    "Pulsers that start the next grain (mask)"        },
    {"RUN",      "Write a block number to trigger it"              },
};
const int HELP_COUNT = (int)(sizeof HELP_TABLE / sizeof HELP_TABLE[0]);

/* The trigger sources, in the order the screens list them. Each keeps the set of blocks it triggers in one register,
   bit n for block n (block 15 is the sign bit, so a set holding it reads negative). what: a few words for a pop-up. */
const TrigSourceDef TRIG_SOURCE_TABLE[] = {
    {"P0",   REG_PBLK0,   "pulser 0 fires",     0},
    {"P1",   REG_PBLK1,   "pulser 1 fires",     0},
    {"P2",   REG_PBLK2,   "pulser 2 fires",     0},
    {"P3",   REG_PBLK3,   "pulser 3 fires",     0},
    {"CA",   REG_CABLK,   "a cell is born",     1},
    {"LZ",   REG_LZBLK,   "Lorenz X crosses 0", 1},
    {"KB",   REG_KBBLK,   "a key/stick plays",  1},
    {"PAD0", REG_PADBLK0, "pad 0 is pressed",   2},
    {"PAD1", REG_PADBLK1, "pad 1 is pressed",   2},
    {"PAD2", REG_PADBLK2, "pad 2 is pressed",   2},
    {"PAD3", REG_PADBLK3, "pad 3 is pressed",   2},
};
const int TRIG_SOURCE_COUNT = (int)(sizeof TRIG_SOURCE_TABLE / sizeof TRIG_SOURCE_TABLE[0]);

/* The modulation matrix sources, in number order: a route stores the number (the row here), a patch file stores the name,
   and the ROUTE word names a source by this register address. The one list of sources: the matrix, ROUTE, the patch files
   and the MATRIX tab all read it. Example patches name their sources, so a source can be added anywhere. */
/* The matrix sources, numbered by their row (0 is none). The group is the heading the MATRIX tab's picker lists them under
   (rows of a group stay together), and the help line says what the source gives. Patch files store the name. */
const SrcDef SRC_TABLE[] = {
    {"",       0,          "",                     ""                                                                                     },
    {"LFO",    REG_LFO,    "LFO, ENVELOPE, NOISE",
     "The LFO: swings up and down at LFORATE, in the shape LFOWAVE picks (sine, triangle, square or saw)."                                },
    {"ENV",    REG_ENV,    "LFO, ENVELOPE, NOISE", "The envelope: rises over ATK at each gate, falls over REL. 0 to full."                },
    {"NOISE",  REG_NOISE,  "LFO, ENVELOPE, NOISE",
     "The noise generator (MIXNZ's, before NZTONE): a new random value every tick (5 ms), either sign."                                   },
    {"AMP",    REG_AMP,    "LFO, ENVELOPE, NOISE",
     "How loud the output is, before the master level: rises quickly, falls over 150 ms. 0 to full."                                      },
    {"CV0",    REG_CV0,    "CV",                   "CV0 as a block last wrote it: any signed number, held."                               },
    {"CV1",    REG_CV1,    "CV",                   "CV1 as a block last wrote it: any signed number, held."                               },
    {"CV2",    REG_CV2,    "CV",                   "CV2 as a block last wrote it: any signed number, held."                               },
    {"CV3",    REG_CV3,    "CV",                   "CV3 as a block last wrote it: any signed number, held."                               },
    {"MP0",    REG_MP0,    "POTS",
     "Pot 0: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP1",    REG_MP1,    "POTS",
     "Pot 1: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP2",    REG_MP2,    "POTS",
     "Pot 2: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP3",    REG_MP3,    "POTS",
     "Pot 3: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP4",    REG_MP4,    "POTS",
     "Pot 4: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP5",    REG_MP5,    "POTS",
     "Pot 5: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP6",    REG_MP6,    "POTS",
     "Pot 6: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP7",    REG_MP7,    "POTS",
     "Pot 7: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP8",    REG_MP8,    "POTS",
     "Pot 8: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP9",    REG_MP9,    "POTS",
     "Pot 9: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP10",   REG_MP10,   "POTS",
     "Pot 10: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP11",   REG_MP11,   "POTS",
     "Pot 11: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP12",   REG_MP12,   "POTS",
     "Pot 12: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP13",   REG_MP13,   "POTS",
     "Pot 13: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP14",   REG_MP14,   "POTS",
     "Pot 14: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"MP15",   REG_MP15,   "POTS",
     "Pot 15: a knob, MIDI controller or stick (the handheld's sticks are MP0 to MP3). A stick rests at 0 and goes either "
     "way; a knob is 0 to full."                                                                                                          },
    {"CADENS", REG_CADENS, "CELLULAR",             "How crowded the cellular automaton's row is: more live cells, more."                  },
    {"SLO0",   REG_SLO0,   "SLEW",                 "CV0 smoothed by its slew (time SLT0): steps become glides."                           },
    {"SLO1",   REG_SLO1,   "SLEW",                 "CV1 smoothed by its slew (time SLT1): steps become glides."                           },
    {"SLO2",   REG_SLO2,   "SLEW",                 "CV2 smoothed by its slew (time SLT2): steps become glides."                           },
    {"SLO3",   REG_SLO3,   "SLEW",                 "CV3 smoothed by its slew (time SLT3): steps become glides."                           },
    {"LZX",    REG_LZX,    "LORENZ",               "The Lorenz attractor's X: a chaotic wander that never repeats, speed LZRATE."         },
    {"LZY",    REG_LZY,    "LORENZ",               "The Lorenz attractor's Y: a chaotic wander that never repeats, speed LZRATE."         },
    {"LZZ",    REG_LZZ,    "LORENZ",               "The Lorenz attractor's Z: a chaotic wander that never repeats, speed LZRATE."         },
    {"SQ",     REG_SQOUT,  "SEQUENCER",            "The sequencer's current step, as its note measured from C4."                          },
    {"TM",     REG_TMOUT,  "TURING",               "The Turing machine: a looping random value that slowly changes (TMCHANCE)."           },
    {"KB",     REG_KBNOTE, "KEYBOARD",             "The key held down, as its note measured from C4; 0 when no key is down."              },
    {"SWELL",  REG_LPG,    "KEYBOARD",             "How far the swell is open (LPG): KEYS or STICKS in swell mode, or a block. 0 to full."},
};
const int SRC_COUNT = (int)(sizeof SRC_TABLE / sizeof SRC_TABLE[0]);

const int HZ_TAB[257] = {
    0,     369,   736,   1102,  1466,  1829,  2190,  2551,  2909,  3267,  3623,  3978,  4331,  4683,  5034,  5384,  5732,
    6079,  6425,  6769,  7112,  7454,  7795,  8134,  8473,  8810,  9146,  9480,  9814,  10146, 10477, 10807, 11136, 11464,
    11791, 12116, 12440, 12764, 13086, 13407, 13727, 14046, 14363, 14680, 14996, 15310, 15624, 15937, 16248, 16559, 16868,
    17177, 17484, 17791, 18096, 18401, 18704, 19007, 19308, 19609, 19909, 20207, 20505, 20802, 21098, 21393, 21687, 21980,
    22272, 22564, 22854, 23144, 23433, 23720, 24007, 24293, 24579, 24863, 25146, 25429, 25711, 25992, 26272, 26551, 26830,
    27108, 27384, 27660, 27936, 28210, 28484, 28757, 29029, 29300, 29571, 29840, 30109, 30378, 30645, 30912, 31178, 31443,
    31707, 31971, 32234, 32496, 32758, 33019, 33279, 33538, 33797, 34055, 34312, 34569, 34825, 35080, 35334, 35588, 35841,
    36094, 36346, 36597, 36847, 37097, 37346, 37595, 37842, 38090, 38336, 38582, 38827, 39072, 39316, 39559, 39802, 40044,
    40286, 40527, 40767, 41006, 41246, 41484, 41722, 41959, 42196, 42432, 42667, 42902, 43137, 43370, 43603, 43836, 44068,
    44300, 44530, 44761, 44990, 45220, 45448, 45676, 45904, 46131, 46357, 46583, 46809, 47034, 47258, 47482, 47705, 47928,
    48150, 48372, 48593, 48813, 49034, 49253, 49472, 49691, 49909, 50127, 50344, 50560, 50776, 50992, 51207, 51422, 51636,
    51850, 52063, 52276, 52488, 52700, 52911, 53122, 53332, 53542, 53751, 53960, 54169, 54377, 54584, 54791, 54998, 55204,
    55410, 55615, 55820, 56025, 56229, 56432, 56635, 56838, 57040, 57242, 57443, 57644, 57845, 58045, 58245, 58444, 58643,
    58841, 59039, 59237, 59434, 59631, 59827, 60023, 60219, 60414, 60609, 60803, 60997, 61190, 61384, 61576, 61769, 61961,
    62152, 62343, 62534, 62725, 62915, 63104, 63294, 63483, 63671, 63859, 64047, 64234, 64421, 64608, 64794, 64980, 65166,
    65351, 65536};       /* log2(1 + i/256) in Q16 */
const int HZ_K = 793201; /* log2(4400) in Q16: 4400 tenths of a hertz is A4 */
const int JUST88[13] = {0,    286,  522,  808,  989,  1275, 1511,
                        1797, 2083, 2264, 2605, 2786, 3072}; /* just-intonation intervals, 8.8 semitones */

const unsigned char FONT5[95][8] = {
    {0,  0,  0,  0,  0,  0,  0,  0 }, /*   */
    {0,  4,  4,  4,  4,  0,  4,  0 }, /* ! */
    {0,  10, 10, 10, 0,  0,  0,  0 }, /* " */
    {10, 10, 31, 10, 31, 10, 10, 0 }, /* # */
    {4,  14, 20, 14, 5,  14, 4,  0 }, /* $ */
    {0,  8,  10, 4,  10, 2,  0,  0 }, /* % */
    {8,  20, 20, 8,  20, 20, 10, 0 }, /* & */
    {0,  4,  4,  4,  0,  0,  0,  0 }, /* quote */
    {0,  4,  8,  8,  8,  8,  4,  0 }, /* ( */
    {0,  8,  4,  4,  4,  4,  8,  0 }, /* ) */
    {0,  0,  18, 12, 30, 12, 18, 0 }, /* * */
    {0,  0,  4,  4,  31, 4,  4,  0 }, /* + */
    {0,  0,  0,  0,  0,  6,  4,  8 }, /* , */
    {0,  0,  0,  0,  30, 0,  0,  0 }, /* - */
    {0,  0,  0,  0,  0,  4,  14, 4 }, /* . */
    {0,  2,  2,  4,  8,  16, 16, 0 }, /* / */
    {0,  4,  10, 10, 10, 10, 4,  0 }, /* 0 */
    {0,  4,  12, 4,  4,  4,  14, 0 }, /* 1 */
    {0,  12, 18, 2,  12, 16, 30, 0 }, /* 2 */
    {0,  30, 4,  12, 2,  18, 12, 0 }, /* 3 */
    {0,  4,  12, 20, 30, 4,  4,  0 }, /* 4 */
    {0,  30, 16, 28, 2,  18, 12, 0 }, /* 5 */
    {0,  12, 16, 28, 18, 18, 12, 0 }, /* 6 */
    {0,  30, 2,  4,  4,  8,  8,  0 }, /* 7 */
    {0,  12, 18, 12, 18, 18, 12, 0 }, /* 8 */
    {0,  12, 18, 18, 14, 2,  12, 0 }, /* 9 */
    {0,  0,  12, 12, 0,  12, 12, 0 }, /* : */
    {0,  0,  6,  6,  0,  6,  4,  8 }, /* ; */
    {0,  2,  4,  8,  8,  4,  2,  0 }, /* < */
    {0,  0,  0,  30, 0,  30, 0,  0 }, /* = */
    {0,  8,  4,  2,  2,  4,  8,  0 }, /* > */
    {0,  4,  10, 2,  4,  0,  4,  0 }, /* ? */
    {6,  9,  19, 21, 21, 18, 8,  6 }, /* @ */
    {0,  12, 18, 18, 30, 18, 18, 0 }, /* A */
    {0,  28, 18, 28, 18, 18, 28, 0 }, /* B */
    {0,  12, 18, 16, 16, 18, 12, 0 }, /* C */
    {0,  28, 18, 18, 18, 18, 28, 0 }, /* D */
    {0,  30, 16, 28, 16, 16, 30, 0 }, /* E */
    {0,  30, 16, 28, 16, 16, 16, 0 }, /* F */
    {0,  12, 18, 16, 22, 18, 12, 0 }, /* G */
    {0,  18, 18, 30, 18, 18, 18, 0 }, /* H */
    {0,  14, 4,  4,  4,  4,  14, 0 }, /* I */
    {0,  14, 4,  4,  4,  20, 8,  0 }, /* J */
    {0,  18, 20, 24, 20, 20, 18, 0 }, /* K */
    {0,  16, 16, 16, 16, 16, 30, 0 }, /* L */
    {0,  18, 30, 30, 18, 18, 18, 0 }, /* M */
    {0,  18, 26, 26, 22, 22, 18, 0 }, /* N */
    {0,  12, 18, 18, 18, 18, 12, 0 }, /* O */
    {0,  28, 18, 18, 28, 16, 16, 0 }, /* P */
    {0,  12, 18, 18, 26, 22, 12, 2 }, /* Q */
    {0,  28, 18, 18, 28, 18, 18, 0 }, /* R */
    {0,  12, 18, 8,  4,  18, 12, 0 }, /* S */
    {0,  14, 4,  4,  4,  4,  4,  0 }, /* T */
    {0,  18, 18, 18, 18, 18, 12, 0 }, /* U */
    {0,  18, 18, 18, 18, 12, 12, 0 }, /* V */
    {0,  18, 18, 18, 30, 30, 18, 0 }, /* W */
    {0,  18, 18, 12, 12, 18, 18, 0 }, /* X */
    {0,  17, 17, 10, 4,  4,  4,  0 }, /* Y */
    {0,  30, 2,  4,  8,  16, 30, 0 }, /* Z */
    {0,  14, 8,  8,  8,  8,  14, 0 }, /* [ */
    {0,  16, 16, 8,  4,  2,  2,  0 }, /* backslash */
    {0,  14, 2,  2,  2,  2,  14, 0 }, /* ] */
    {0,  4,  10, 0,  0,  0,  0,  0 }, /* ^ */
    {0,  0,  0,  0,  0,  0,  0,  30}, /* _ */
    {0,  8,  4,  0,  0,  0,  0,  0 }, /* ` */
    {0,  0,  0,  14, 18, 18, 14, 0 }, /* a */
    {0,  16, 16, 28, 18, 18, 28, 0 }, /* b */
    {0,  0,  0,  6,  8,  8,  6,  0 }, /* c */
    {0,  2,  2,  14, 18, 18, 14, 0 }, /* d */
    {0,  0,  0,  12, 22, 24, 12, 0 }, /* e */
    {0,  4,  10, 8,  28, 8,  8,  0 }, /* f */
    {0,  0,  0,  12, 18, 14, 2,  12}, /* g */
    {0,  16, 16, 28, 18, 18, 18, 0 }, /* h */
    {0,  4,  0,  12, 4,  4,  14, 0 }, /* i */
    {0,  2,  0,  2,  2,  2,  10, 4 }, /* j */
    {0,  16, 16, 18, 28, 18, 18, 0 }, /* k */
    {0,  12, 4,  4,  4,  4,  14, 0 }, /* l */
    {0,  0,  0,  26, 21, 21, 21, 0 }, /* m */
    {0,  0,  0,  28, 18, 18, 18, 0 }, /* n */
    {0,  0,  0,  12, 18, 18, 12, 0 }, /* o */
    {0,  0,  0,  28, 18, 28, 16, 16}, /* p */
    {0,  0,  0,  14, 18, 14, 2,  2 }, /* q */
    {0,  0,  0,  20, 26, 16, 16, 0 }, /* r */
    {0,  0,  0,  6,  12, 2,  12, 0 }, /* s */
    {0,  8,  8,  28, 8,  10, 4,  0 }, /* t */
    {0,  0,  0,  18, 18, 18, 14, 0 }, /* u */
    {0,  0,  0,  10, 10, 10, 4,  0 }, /* v */
    {0,  0,  0,  17, 21, 21, 10, 0 }, /* w */
    {0,  0,  0,  18, 12, 12, 18, 0 }, /* x */
    {0,  0,  0,  18, 18, 14, 18, 12}, /* y */
    {0,  0,  0,  30, 4,  8,  30, 0 }, /* z */
    {6,  8,  4,  24, 4,  8,  6,  0 }, /* { */
    {0,  4,  4,  4,  4,  4,  4,  0 }, /* | */
    {24, 4,  8,  6,  8,  4,  24, 0 }, /* } */
    {0,  10, 20, 0,  0,  0,  0,  0 }, /* ~ */
};
