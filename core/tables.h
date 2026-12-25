/* Data tables (defined in tables.c). These structs are the only shape the data has; the rest of the core reads them through these types. */
#ifndef FEZ_TABLES_H
#define FEZ_TABLES_H

#define PRATE_MIN         10  /* pulser rates, pulses per minute: the slowest (slower events: a block that acts by chance) */
#define PRATE_MAX         600 /* ... and the fastest, ten a second */
#define PATCH_MAX_PRESETS 64  /* register presets one patch may set (the generator would fail to compile if exceeded) */
#define PATCH_MAX_ROUTES  16  /* same as the matrix size */

typedef struct {
  const char *name;
  int addr;
  int def;
  double tau;
} ParamDef; /* tau: smoothing time in seconds */
typedef struct {
  const char *name;
  int addr;
} NameDef;
typedef struct {
  const char *name;
  const char *text;
} HelpDef;
typedef struct {
  int addr;
  int value;
} Preset;
typedef struct {
  int on;
  int rate;
  int block;
} PulserDef; /* rate: pulses per minute; block: one block it triggers, 0..15 (more go in a PBLK preset), 16 = it clocks the sequencer, 17 = it starts a grain, or -1 = nothing (an unused pulser) */
typedef struct {
  int src;
  int dst;
  int w;
} RouteDef; /* a live route: src is a row of SRC_TABLE */
typedef struct {
  const char *src;
  int dst;
  int w;
} RouteSpec; /* a route in an example patch: the source by NAME, so moving a source cannot change it */
typedef struct {
  int rule;
  int row;
  int tap;
  int blocks;
} CaDef; /* blocks: the set a birth triggers (CABLK), bit n = block n */
typedef struct {
  int rate;
  int rho;
  int blocks;
} LzDef; /* blocks: the set a zero crossing triggers (LZBLK) */

typedef struct {
  const char *name;
  const char *desc;
  const char *listen;                /* what to listen for */
  Preset presets[PATCH_MAX_PRESETS]; /* the list ends at the first unused entry (address 0, which no preset uses) */
  const char *blocks[16];            /* source text of each block ("" = empty) */
  PulserDef pulsers[4];
  int nroutes;
  RouteSpec routes[PATCH_MAX_ROUTES];
  int nsetup;
  int setup[8]; /* blocks to run once at load */
  CaDef ca;
  LzDef lz;
  int level; /* master volume, 0..32767 */
} PatchDef;

extern const ParamDef PARAM_TABLE[];
extern const int PARAM_COUNT;
extern const NameDef NAME_TABLE[];
extern const int NAME_COUNT;
/* What each register may hold, one row per run of registers that share a rule. This is the only place a register's limits,
   and whether code may read or write it, are written: fez_write clamps to it, and the screens draw and step by it. */
enum { REG_RO = 1, REG_WO = 2, REG_SIGNED = 4 }; /* flags, OR-ed together */
typedef struct {
  int first, last; /* the addresses the row covers, both included */
  int lo, hi;      /* a write is clamped to lo..hi */
  int flags;       /* REG_RO: code cannot write it. REG_WO: writing does something, and there is no value to show.
                      REG_SIGNED: the screens show it as a signed number */
} RegLimits;
extern const RegLimits REG_LIMITS[];
extern const int REG_LIMITS_COUNT;
extern const HelpDef HELP_TABLE[];
extern const int HELP_COUNT;
typedef struct {
  const char *name;
  int addr;
  const char *group, *help;
} SrcDef;
extern const SrcDef SRC_TABLE[];
extern const int SRC_COUNT; /* matrix sources by number (0 is "", none): name and register address */
extern const PatchDef PATCH_TABLE[];
extern const int PATCH_COUNT;
/* The trigger sources: each keeps the set of blocks it triggers in one register (bit n = block n). The screens list
   them in this order (the editor's "triggered by" pop-up, the manual); fez_block_sources returns bits in this order.
   row: which line of a pop-up it goes on (the pulsers, the devices, the pads). */
typedef struct {
  const char *name;
  int addr;
  const char *what;
  int row;
} TrigSourceDef;
extern const TrigSourceDef TRIG_SOURCE_TABLE[];
extern const int TRIG_SOURCE_COUNT;

extern const int HZ_TAB[257];
extern const int HZ_K;
extern const int JUST88[13];
extern const unsigned char FONT5[95][8]; /* 5x8 font, ASCII 32..126; row bits, bit 4 = leftmost pixel */

#endif
