/* The FEZ token VM: compiler and interpreter. See vm.h for the big picture. */
#include "vm.h"
#include "tables.h"
#include "fez.h"
#include "words.h" /* the stack pictures, for "needs 2" in vm_fault_text */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const OP_NAMES[OP_COUNT] = {
    "DUP",    "DROP", "SWAP",  "OVER", "ROT", "+",   "-",    "*",    "F*",    "/",    "*/",    "NEG",    "ABS", "MIN",
    "MAX",    "MOD",  "AND",   "OR",   "XOR", "NOT", "SHL",  "SHR",  "ROL",   "ROR",  "=",     "<",      ">",   "U<",
    "@",      "!",    "L",     "JMP",  "JZ",  "JNZ", "SKIP", "EXIT", "YIELD", "TRIG", "ROUTE", "RND",    "ST",  "HZ",
    "COLOUR", "?",    "SCALE", "P",    "INC", "DEC", "BSET", "BCLR", "BFLP",  "DJNZ", "STEP",  "EUCLID", "LERP", "ARP"};

/* ---------------------------------------------------------------- small integer helpers */

/* Clamp to the 16-bit signed range. Registers and the stack saturate instead of wrapping. */
static int sat(int r) { return r > 32767 ? 32767 : r < -32768 ? -32768 : r; }

/* Modulo with the result in 0..n-1 for positive n (C's % keeps the sign of the dividend). */
static int floor_mod(int a, int n) { return a - fez_floor_div(a, n) * n; }

/* Arithmetic shift right by 15, written as a division so it does not depend on how the compiler shifts
   negative numbers. This is F*: a fraction multiply (32768 is 1.0) keeps 15 fraction bits. */
static int shr15(int x) { return fez_floor_div(x, 32768); }

/* ---------------------------------------------------------------- the ARP word */

/* Which of `len` notes (0 to len-1) is played at position `count` of an arpeggio. words.c lists the shapes. Each one is
   worked out from the count alone, so there is nothing to store and any count may be asked for. */
static int arp(int count, int len, int shape) {
  if (len <= 1) return 0;
  switch (shape) {
    case 0: return floor_mod(count, len);           /* up */
    case 1: return len - 1 - floor_mod(count, len); /* down */
    case 2:                                         /* up and down, each end played once */
    case 3: {                                       /* pedal: 0 between each of the others */
      int p = floor_mod(count, 2 * len - 2);
      if (shape == 2) return p < len ? p : 2 * len - 2 - p;
      return p % 2 ? (p + 1) / 2 : 0;
    }
    case 4: { /* converge: lowest, highest, next lowest, next highest */
      int p = floor_mod(count, len);
      return p % 2 ? len - 1 - p / 2 : p / 2;
    }
    case 5: { /* leapfrog: pairs "k, k+2", with k going up one each pair */
      int p = floor_mod(count, 2 * len);
      return (p / 2 + (p % 2 ? 2 : 0)) % len;
    }
    case 6: { /* threes: runs of three, each starting one higher than the last */
      int p = floor_mod(count, 3 * len);
      return (p / 3 + p % 3) % len;
    }
    case 7: { /* ruler: how many times 2 divides count+1, like the marks on a ruler */
      int p = floor_mod(count, 32768) + 1, halvings = 0;
      for (; p % 2 == 0 && halvings < len - 1; p /= 2) halvings++;
      return halvings;
    }
    case 8: { /* growing: 0, then 0 1, then 0 1 2, up to the whole length */
      int p = floor_mod(count, len * (len + 1) / 2);
      /* k phrases of lengths 1..k take k(k+1)/2 steps. Solving that for k says how many are already finished. */
      int k = (int)((sqrt(8.0 * p + 1.0) - 1.0) / 2.0);
      return p - k * (k + 1) / 2;
    }
    default: return 0;
  }
}

/* ---------------------------------------------------------------- the HZ word */

/* HZ converts tenths of a hertz to an 8.8-semitone pitch, with integer maths only, so every platform agrees.
   Idea: pitch = A4 + 12 * log2(f / 440 Hz), in 8.8 semitones. log2 of an integer = position of its top bit
   (the whole part) + log2 of the remaining mantissa 1.xxx (the fraction, from a 257-entry table with linear
   interpolation). Everything is in Q16 fixed point (65536 = 1.0). */
int hz_to_pitch(int t) {
  if (t < 1) return 0;
  int e = 0; /* 1) top bit position: floor(log2(t)) */
  while ((t >> (e + 1)) > 0) e++;
  int m = e >= 16 ? t >> (e - 16) : t << (16 - e); /* 2) mantissa scaled to 65536..131071 */
  int i = (m - 65536) >> 8, f = (m - 65536) & 255; /* 3) table index and interpolation fraction */
  int lg = e * 65536 + HZ_TAB[i] + (((HZ_TAB[i + 1] - HZ_TAB[i]) * f) >> 8);
  /* 4) pitch = 69*256 + 3072 * (lg - log2(4400)); the product needs 64 bits, and we round to nearest */
  long long x = 3072LL * (lg - HZ_K) + 32768;
  long long q = x / 65536;
  if (x % 65536 != 0 && x < 0) q--; /* floor, not truncate */
  long long p = 17664 + q;
  return p < 0 ? 0 : p > 32767 ? 32767 : (int)p;
}

/* ---------------------------------------------------------------- compiler */

/* Value of a run of digits in the given base, or -1 if the token has other characters. Big values are held at
   1,000,000 so a long digit string cannot overflow; anything above 32767 is rejected as out of range anyway. */
static long digits(const char *p, int base) {
  long n = 0;
  if (*p == '\0') return -1;
  for (; *p; p++) {
    int d;
    if (*p >= '0' && *p <= '9') d = *p - '0';
    else if (base == 16 && toupper((unsigned char)*p) >= 'A' && toupper((unsigned char)*p) <= 'F')
      d = toupper((unsigned char)*p) - 'A' + 10;
    else return -1;
    if (d >= base) return -1;
    n = n * base + d;
    if (n > 1000000) n = 1000000;
  }
  return n;
}

static void put_lit(Slot *s, int v) {
  s->is_op = 0;
  s->value = (int16_t)v;
}
static void put_op(Slot *s, int op) {
  s->is_op = 1;
  s->value = (int16_t)op;
}

/* A note name: a letter A to G, then an optional # (sharp) or lower-case b (flat), then the octave, which may be negative
   (C4 = middle C = 15360; C-1 is the lowest). If the octave is left off, default_octave is used, or the text is not a
   note when default_octave is NOTE_NEEDS_OCTAVE. Returns 1 with the pitch (MIDI note x 256), 0 if the text is not a note
   name, or -1 if it is one but outside MIDI notes 0 to 127. The one note reader: the compiler, the editor's colours and
   the sequencer's typed notes all use it, so they always agree. */
int vm_parse_note(const char *t, int default_octave, int *pitch) {
  static const int PITCH_CLASS[7] = {9, 11, 0, 2, 4, 5, 7}; /* A B C D E F G, in semitones above C */
  int c = toupper((unsigned char)t[0]);
  if (c < 'A' || c > 'G') return 0;
  int pc = PITCH_CLASS[c - 'A'], i = 1;
  if (t[i] == '#') {
    pc++;
    i++;
  } else if (t[i] == 'b') {
    pc--;
    i++;
  }
  int octave = default_octave;
  if (t[i]) {
    int neg = t[i] == '-', digits = 0, v = 0;
    if (neg) i++;
    for (; isdigit((unsigned char)t[i]) && digits < 2; i++, digits++) v = v * 10 + (t[i] - '0');
    if (!digits || t[i]) return 0;
    octave = neg ? -v : v;
  } else if (default_octave == NOTE_NEEDS_OCTAVE) return 0;
  int midi = (octave + 1) * 12 + pc;
  if (midi < 0 || midi > 127) return -1;
  *pitch = midi * 256;
  return 1;
}

/* Turn one token into one slot. Returns 1, or -1 with a message in err.
   The checks run in this order: operations, a minus sign (an error), decimal, hex, fraction, note name,
   register name. Each token gives exactly one slot. */
static int parse_token(const char *t, Slot *out, char *err, size_t errsz) {
  char u[64]; /* upper-case copy for case-insensitive matching */
  size_t len = strlen(t);
  if (len >= sizeof u) {
    snprintf(err, errsz, "unknown token: %.60s", t);
    return -1;
  }
  for (size_t k = 0; k <= len; k++) u[k] = (char)toupper((unsigned char)t[k]);

  /* 1) operations */
  for (int op = 0; op < OP_COUNT; op++)
    if (strcmp(u, OP_NAMES[op]) == 0) {
      put_op(&out[0], op);
      return 1;
    }

  /* 2) a minus sign is not part of a number. A "-5" that quietly became two slots (5, then NEG) would hide one of them from
     anyone counting slots or using SKIP, so every token is exactly one number or one operation and the sign is a word of its
     own: write 5 NEG. (A bare "-" is the subtract word and was matched above.) */
  if (t[0] == '-' && (digits(t + 1, 10) >= 0 || (t[1] == '.' && digits(t + 2, 10) >= 0))) {
    snprintf(err, errsz, "no negative numbers: write %.50s NEG", t + 1);
    return -1;
  }
  /* 3) decimal integer. Literals are 15 bit (0 to 32767). */
  {
    long n = digits(t, 10);
    if (n >= 0) {
      if (n > 32767) {
        snprintf(err, errsz, "literal out of range: %.60s", t);
        return -1;
      }
      put_lit(&out[0], (int)n);
      return 1;
    }
  }
  /* 4) hex: 0x followed by hex digits (case-insensitive) */
  if (t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
    long n = digits(t + 2, 16);
    if (n >= 0) {
      if (n > 32767) {
        snprintf(err, errsz, "literal out of range: %.60s", t);
        return -1;
      }
      put_lit(&out[0], (int)n);
      return 1;
    }
  }
  /* 5) fraction of full scale: .5 is 16384 (value * 32768, clamped to 0..32767) */
  if (t[0] == '.' && digits(t + 1, 10) >= 0) {
    double r = floor(strtod(t, NULL) * 32768.0 + 0.5); /* round half up, like fez_round */
    put_lit(&out[0], r < 0 ? 0 : r > 32767 ? 32767 : (int)r);
    return 1;
  }
  /* 6) note name (C4 = 15360), see vm_parse_note */
  {
    int pitch, r = vm_parse_note(t, NOTE_NEEDS_OCTAVE, &pitch);
    if (r < 0) {
      snprintf(err, errsz, "note out of range: %.60s", t);
      return -1;
    }
    if (r > 0) {
      put_lit(&out[0], pitch);
      return 1;
    }
  }
  /* 7) register or other name from the name table */
  for (int k = 0; k < NAME_COUNT; k++)
    if (strcmp(u, NAME_TABLE[k].name) == 0) {
      put_lit(&out[0], NAME_TABLE[k].addr);
      return 1;
    }

  snprintf(err, errsz, "unknown token: %.60s", t);
  return -1;
}

/* Compile source text. Everything from a backslash to the end of the line is a comment. On error, c->ok is 0
   and c->err says why. A program longer than max_slots (BLOCK_SLOTS for a block) is an error. */
void vm_compile(Compiled *c, const char *src, int max_slots) {
  memset(c, 0, sizeof *c);
  c->err_pos = -1;
  for (int i = 0; i < 16; i++) c->labels[i] = -1;
  char err[128] = "";
  int line = 1, total = 0; /* total counts every slot, even past the array */
  int over_pos = -1;       /* where the token that took the program past max_slots starts */
  const char *p = src;
  while (*p && !err[0]) {
    if (*p == '\n') {
      line++;
      p++;
      continue;
    }
    if (*p == '\\') {
      while (*p && *p != '\n') p++;
      continue;
    } /* comment */
    if (isspace((unsigned char)*p)) {
      p++;
      continue;
    }
    int tstart = (int)(p - src); /* where this token starts, kept for error highlighting */
    char tok[128];
    size_t n = 0; /* collect one token */
    while (*p && !isspace((unsigned char)*p) && *p != '\\') {
      if (n < sizeof tok - 1) tok[n++] = *p;
      p++;
    }
    tok[n] = '\0';
    Slot slot;
    char msg[96];
    if (parse_token(tok, &slot, msg, sizeof msg) < 0) {
      snprintf(err, sizeof err, "line %d: %s", line, msg);
      c->err_pos = tstart;
      break;
    }
    if (total < BLOCK_SLOTS) {
      c->slots[total] = slot;
      c->pos[total] = (uint16_t)tstart;
    }
    if (total == max_slots && over_pos < 0) over_pos = tstart;
    total++;
  }
  c->count = total;
  if (!err[0] && total <= BLOCK_SLOTS) {
    for (int i = 0; i < total; i++) { /* find labels: "n L" marks the slot after the L */
      if (!c->slots[i].is_op || c->slots[i].value != OP_LABEL) continue;
      if (i == 0 || c->slots[i - 1].is_op) {
        snprintf(err, sizeof err, "L needs a number before it");
        c->err_pos = c->pos[i];
        break;
      }
      int n = c->slots[i - 1].value;
      if (n > 15) {
        snprintf(err, sizeof err, "label must be 0 to 15");
        c->err_pos = c->pos[i - 1];
        break;
      }
      if (c->labels[n] >= 0) {
        snprintf(err, sizeof err, "duplicate label %d", n);
        c->err_pos = c->pos[i - 1];
        break;
      }
      c->labels[n] = (int16_t)(i + 1);
    }
  }
  if (!err[0] && total > max_slots) {
    snprintf(err, sizeof err, "too long: %d of %d slots", total, max_slots);
    c->err_pos = over_pos;
  }
  snprintf(c->err, sizeof c->err, "%.*s", (int)sizeof c->err - 1,
           err); /* err is the bigger buffer: cut on purpose (%.*s tells gcc so) */
  c->ok = err[0] == '\0';
}

/* ---------------------------------------------------------------- interpreter */

enum { EXEC_END = 0, EXEC_EXIT = 1, EXEC_YIELD = 2, EXEC_HALT = -1 };

/* Stop the run, recording why. Used inside exec() only. */
#define HALT(bit)                                                                                                           \
  do {                                                                                                                      \
    *vm->fault |= (bit);                                                                                                    \
    NOTE_FAULT(1);                                                                                                          \
    NOTE_WHY(1, bit);                                                                                                       \
    return EXEC_HALT;                                                                                                       \
  } while (0)
/* Remember what went wrong (see FaultWhy in vm.h): the operation, the stack depth when it started, and the value it was given.
   Uses `op`, `sp0` and `a` from exec(). */
#define NOTE_WHY(force, fbit)                                                                                               \
  do {                                                                                                                      \
    if (vm->cur && ((force) || vm->cur->why.bit == 0)) {                                                                    \
      FaultWhy w_ = {(fbit), op, sp0, a};                                                                                   \
      vm->cur->why = w_;                                                                                                    \
    }                                                                                                                       \
  } while (0)
/* Remember which slot caused a fault, for an editor to highlight. `force` is for a halt, which replaces an earlier note
   left by a fault that did not stop the block. Uses `here` from exec(). */
#define NOTE_FAULT(force)                                                                                                   \
  do {                                                                                                                      \
    if (vm->cur && (force || vm->cur->fault_slot < 0)) vm->cur->fault_slot = here;                                          \
  } while (0)
/* Pop into a variable, or halt on underflow. */
#define POP(var)                                                                                                            \
  do {                                                                                                                      \
    if (vm->sp == 0) HALT(FAULT_UNDER);                                                                                     \
    (var) = vm->stack[--vm->sp];                                                                                            \
  } while (0)
/* Push a value, or halt on overflow. */
#define PUSH(val)                                                                                                           \
  do {                                                                                                                      \
    if (vm->sp >= STACK_DEPTH) HALT(FAULT_OVER);                                                                            \
    vm->stack[vm->sp++] = (val);                                                                                            \
  } while (0)

/* Read or write a register for an operation that must stop when it fails (INC, STEP, DJNZ, BSET ...). Each returns 1 if it
   worked. The faults go into a fresh `bad` first and only then into vm->fault, because vm->fault remembers the faults of
   every earlier run: comparing it before and after would miss a fault the block has had before. */
static int read_ok(Vm *vm, int addr, int block, int *value) {
  unsigned bad = 0;
  *value = vm->host.read(vm->host.ctx, addr, block, &bad);
  *vm->fault |= bad;
  return bad == 0;
}
static int write_ok(Vm *vm, int addr, int value, int block) {
  unsigned bad = 0;
  vm->host.write(vm->host.ctx, addr, value, block, &bad);
  *vm->fault |= bad;
  return bad == 0;
}

/* Run one compiled program from slot `ip`. Returns EXEC_END, EXEC_EXIT, EXEC_YIELD or EXEC_HALT. */
static int exec(Vm *vm, const Compiled *c, int ip, int b) {
  while (ip < c->count) {
    int here = ip;             /* the slot being run, for NOTE_FAULT */
    unsigned f0 = *vm->fault;  /* to tell whether this instruction added a fault */
    int op = -1, sp0 = vm->sp; /* for NOTE_WHY: the operation (-1: a number) and the stack depth before it */
    int a = 0, x, d;           /* a = top of stack, x = next, d = third */
    if (++vm->steps > STEP_CAP) HALT(FAULT_CAP);
    Slot s = c->slots[ip++];
    if (!s.is_op) {
      PUSH(s.value);
      continue;
    }
    op = s.value;
    switch (s.value) {
    case OP_DUP:
      POP(a);
      PUSH(a);
      PUSH(a);
      break;
    case OP_DROP: POP(a); break;
    case OP_SWAP:
      POP(a);
      POP(x);
      PUSH(a);
      PUSH(x);
      break;
    case OP_OVER:
      POP(a);
      POP(x);
      PUSH(x);
      PUSH(a);
      PUSH(x);
      break;
    case OP_SELECT:
      POP(a);
      POP(x);
      POP(d);
      PUSH(a == 0 ? d : x);
      break; /* ( d x flag -- d if 0, else x ) */
    case OP_ROT:
      POP(a);
      POP(x);
      POP(d);
      PUSH(x);
      PUSH(a);
      PUSH(d);
      break;
    case OP_ADD:
      POP(a);
      POP(x);
      PUSH(sat(x + a));
      break;
    case OP_SUB:
      POP(a);
      POP(x);
      PUSH(sat(x - a));
      break;
    case OP_MUL:
      POP(a);
      POP(x);
      PUSH(sat(x * a));
      break; /* whole numbers, sticking at the ends like + and - */
    case OP_FMUL:
      POP(a);
      POP(x);
      PUSH(sat(shr15(x * a)));
      break;      /* fractions: 32768 is 1.0 (what the sound wants) */
    case OP_LERP: /* ( start end fraction -- value ) */
      POP(a);
      POP(x);
      POP(d);
      /* Keep the full distance (up to 65535) until after scaling. Even 65535 * 32767 fits in an int. */
      PUSH(a <= 0 ? d : a == 32767 ? x : d + shr15((x - d) * a));
      break;
    case OP_DIV:
      POP(a);
      POP(x);
      if (a == 0) {
        *vm->fault |= FAULT_DIV0;
        PUSH(0);
      } else PUSH(sat(x / a));
      break;
    case OP_MULDIV:
      POP(d);
      POP(a);
      POP(x);
      if (d == 0) {
        *vm->fault |= FAULT_DIV0;
        PUSH(0);
      } else PUSH(sat((x * a) / d));
      break;
    case OP_MOD:
      POP(a);
      POP(x);
      if (a == 0) {
        *vm->fault |= FAULT_DIV0;
        PUSH(0);
      } else PUSH(a > 0 ? floor_mod(x, a) : x % a);
      break;
    case OP_NEG:
      POP(a);
      PUSH(sat(-a));
      break;
    case OP_ABS:
      POP(a);
      PUSH(sat(a < 0 ? -a : a));
      break;
    case OP_MIN:
      POP(a);
      POP(x);
      PUSH(a < x ? a : x);
      break;
    case OP_MAX:
      POP(a);
      POP(x);
      PUSH(a > x ? a : x);
      break;
    case OP_AND:
      POP(a);
      POP(x);
      PUSH(fez_i16(x & a));
      break;
    case OP_OR:
      POP(a);
      POP(x);
      PUSH(fez_i16(x | a));
      break;
    case OP_XOR:
      POP(a);
      POP(x);
      PUSH(fez_i16(x ^ a));
      break;
    case OP_NOT:
      POP(a);
      PUSH(fez_i16(~a));
      break;
    case OP_SHL:
      POP(a);
      POP(x);
      PUSH(sat(x * (1 << (a & 15))));
      break;
    case OP_SHR:
      POP(a);
      POP(x);
      PUSH(fez_i16((x & 0xffff) >> (a & 15)));
      break; /* logical shift on 16 bits */
    /* Rotate: the bits that fall off one end come back in at the other. Done on the unsigned 16 bits; n is taken mod 16,
         and n = 0 is handled apart because shifting a 16-bit value by 16 would be wrong. */
    case OP_ROL: {
      POP(a);
      POP(x);
      unsigned u = (unsigned)x & 0xffff, n = (unsigned)a & 15;
      PUSH(fez_i16(n ? (u << n) | (u >> (16 - n)) : u));
      break;
    }
    case OP_ROR: {
      POP(a);
      POP(x);
      unsigned u = (unsigned)x & 0xffff, n = (unsigned)a & 15;
      PUSH(fez_i16(n ? (u >> n) | (u << (16 - n)) : u));
      break;
    }
    case OP_EQ:
      POP(a);
      POP(x);
      PUSH(x == a);
      break;
    case OP_LT:
      POP(a);
      POP(x);
      PUSH(x < a);
      break;
    case OP_GT:
      POP(a);
      POP(x);
      PUSH(x > a);
      break;
    case OP_ULT:
      POP(a);
      POP(x);
      PUSH((x & 0xffff) < (a & 0xffff));
      break;
    case OP_FETCH:
      POP(a);
      PUSH(vm->host.read(vm->host.ctx, a, b, vm->fault));
      break;
    case OP_STORE:
      POP(a);
      POP(x);
      vm->host.write(vm->host.ctx, a, x, b, vm->fault);
      break;
    case OP_LABEL: POP(a); break; /* a label marker only consumes its number */
    case OP_JMP:
      POP(a);
      if (a < 0 || a > 15 || c->labels[a] < 0) HALT(FAULT_LABEL);
      ip = c->labels[a];
      break;
    case OP_JZ:
      POP(a);
      POP(x);
      if (x == 0) {
        if (a < 0 || a > 15 || c->labels[a] < 0) HALT(FAULT_LABEL);
        ip = c->labels[a];
      }
      break;
    case OP_JNZ:
      POP(a);
      POP(x);
      if (x != 0) {
        if (a < 0 || a > 15 || c->labels[a] < 0) HALT(FAULT_LABEL);
        ip = c->labels[a];
      }
      break;
    case OP_SKIP:
      POP(a);
      if (a == 0) ip++;
      break;
    case OP_EXIT: return EXEC_EXIT;
    case OP_YIELD: vm->yield_ip = ip; return EXEC_YIELD;
    case OP_TRIG:
      POP(a);
      if (a >= 0 && a < 4) vm->pending |= 1u << a;
      else *vm->fault |= FAULT_ADDR;
      break;
    case OP_ROUTE:
      POP(a);
      POP(x);
      POP(d);
      vm->host.route(vm->host.ctx, d, x, a, vm->fault);
      break;
    case OP_ST:
      POP(a);
      PUSH(sat(a * 256));
      break;
    case OP_HZ:
      POP(a);
      PUSH(hz_to_pitch(a));
      break;
    case OP_COLOUR: { /* ( index colour -- pitch above the root, 8.8 semitones ) */
      POP(a);
      POP(x);
      PUSH(sat(fez_colour_degree(floor_mod(a, 16), x)));
      break;
    }
    case OP_P: /* ( percent -- flag ): 1 that many times in a hundred. Exactly "100 RND percent <": one random number */
      POP(a);
      PUSH((int)floor(vm->host.rnd(vm->host.ctx) * 100) < a);
      break;
    case OP_SCALE: { /* ( index scale -- pitch above the root, 8.8 semitones ) */
      POP(a);
      POP(x);
      PUSH(sat(fez_scale_degree(a, x))); /* any scale number: fez_scale_degree wraps it */
      break;
    }
    case OP_INC:   /* ( addr -- ): the same as "addr @ 1 + addr !", one word */
    case OP_DEC: { /* ( addr -- ): the same as "addr @ 1 - addr !" */
      POP(a);
      if (read_ok(vm, a, b, &x)) write_ok(vm, a, sat(x + (op == OP_INC ? 1 : -1)), b); /* no write if the read failed */
      break;
    }
    case OP_STEP: { /* ( addr length -- index ) */
      POP(x);
      POP(a);
      if (x <= 0) {
        PUSH(0);
        break;
      }
      int index;
      if (!read_ok(vm, a, b, &index)) {
        PUSH(0);
        break;
      }
      index = floor_mod(index, x); /* the length may have changed since the last run */
      write_ok(vm, a, index + 1 == x ? 0 : index + 1, b);
      PUSH(index);
      break;
    }
    case OP_EUCLID: /* ( index hits length -- flag ) */
      POP(a);
      POP(x);
      POP(d);
      /* Advance by hits each step around a ring of size length. A wrap lands in the first
           hits positions. Counting step zero as a wrap puts the first hit on the downbeat. */
      PUSH(a > 0 && x > 0 && (x >= a || floor_mod(d * x, a) < x));
      break;
    case OP_ARP: /* ( count length shape -- step ) */
      POP(a);
      POP(x);
      POP(d);
      PUSH(arp(d, x, a));
      break;
    case OP_DJNZ: { /* ( addr n -- ): DEC the register, then jump to label n while it is above 0 */
      POP(a);
      POP(d);                                     /* a = the label, d = the register's address */
      if (!read_ok(vm, d, b, &x)) break;          /* a failed read: no write and no jump */
      if (!write_ok(vm, d, sat(x - 1), b)) break; /* a register that cannot be written never counts down: no jump */
      if (read_ok(vm, d, b, &x) && x > 0) {       /* read it back: the register's own limits may have changed it */
        if (a < 0 || a > 15 || c->labels[a] < 0) HALT(FAULT_LABEL);
        ip = c->labels[a];
      }
      break;
    }
    case OP_BSET: /* ( n addr -- ): set, clear or flip bit n of a register */
    case OP_BCLR:
    case OP_BFLP: {
      POP(a);
      POP(d);
      unsigned bit = 1u << (d & 15);                                    /* only the low four bits of n count, as in SHL */
      if (!read_ok(vm, a, b, &x)) break;                                /* no write if the read failed */
      unsigned u = (unsigned)x & 0xffff;                                /* work on the 16 bits as they are, with no sign */
      u = op == OP_BSET ? u | bit : op == OP_BCLR ? u & ~bit : u ^ bit; /* ~bit is every bit except ours */
      write_ok(vm, a, fez_i16(u), b);                                   /* back to signed, so bit 15 survives */
      break;
    }
    case OP_RND:
      POP(a);
      PUSH(a > 0 ? (int)floor(vm->host.rnd(vm->host.ctx) * a) : 0);
      break;
    default: break;
    }
    if (*vm->fault != f0) { /* a fault that did not stop the block (divide by zero, bad address) */
      unsigned added = *vm->fault & ~f0;
      NOTE_FAULT(0);
      NOTE_WHY(0, added & (~added + 1)); /* the lowest new bit: x & -x, written for unsigned */
    }
  }
  return EXEC_END;
}

void vm_init(Vm *vm, VmHost host) {
  memset(vm, 0, sizeof *vm);
  vm->host = host;
  for (int i = 0; i < NUM_BLOCKS; i++) vm_set_block(vm, i, "");
}

void vm_set_block(Vm *vm, int b, const char *src) {
  Block *blk = &vm->blocks[b];
  strncpy(blk->src, src, BLOCK_SRC_MAX - 1);
  blk->src[BLOCK_SRC_MAX - 1] = '\0';
  vm_compile(&blk->c, blk->src, BLOCK_SLOTS); /* compile what was kept, so the code that runs is the code a save writes */
  blk->halted = 0;
  blk->resume = -1;
  blk->fault = 0;
  blk->fault_slot = -1;
  blk->peak = 0;
  blk->runs = 0; /* new code counts from 0 */
  memset(&blk->why, 0, sizeof blk->why);
}

const char *vm_fault_name(unsigned fault) {
  static const struct {
    unsigned bit;
    const char *name;
  } names[] = {
      {FAULT_UNDER, "stack underflow"},
      {FAULT_OVER,  "stack overflow" },
      {FAULT_DIV0,  "divide by zero" },
      {FAULT_ADDR,  "bad address"    },
      {FAULT_LABEL, "bad label"      },
      {FAULT_CAP,   "step cap"       }
  };
  for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
    if (fault & names[i].bit) return names[i].name;
  return "";
}

/* Run block b once. A halted or empty block does nothing. After YIELD the next run continues where it stopped. */
void vm_run_block(Vm *vm, int b) {
  Block *blk = &vm->blocks[b];
  if (blk->halted || !blk->c.ok || blk->c.count == 0) return;
  vm->fault = &blk->fault;
  vm->cur = blk;
  vm->steps = 0;
  vm->sp = 0;
  int ip = 0;
  if (blk->resume >= 0) {
    ip = blk->resume;
    blk->resume = -1;
  }
  int r = exec(vm, &blk->c, ip, b);
  if (r == EXEC_YIELD) blk->resume = vm->yield_ip;
  else if (r == EXEC_HALT) {
    blk->halted = 1;
    blk->resume = -1;
  }
  blk->steps = vm->steps;
  if (vm->steps > blk->peak) blk->peak = vm->steps;
  /* CTR: count this run, rolling over from 32767 to 0, so "CTR @ 4 MOD" never sticks. The & keeps the low 15 bits.
     ponytail: 32768 divides only by powers of two, so a divide by 3 skips a beat once every 32768 runs (an hour at 600 a minute) */
  blk->runs = (blk->runs + 1) & 32767;
}

/* How many values an operation takes, read from its stack picture in words.c: the items between "(" and "--".
   "( a b -- c )" takes 2. One definition, so the message can never disagree with the manual. */
static int takes(int op) {
  const char *p = strchr(WORD_TABLE[op].stack, '('), *end = strstr(WORD_TABLE[op].stack, "--");
  int n = 0;
  if (!p || !end) return 0;
  for (p++; p < end; p++)
    if (!isspace((unsigned char)*p) && (p[-1] == '(' || isspace((unsigned char)p[-1]))) n++;
  return n;
}

/* A register's name, or its number if it has none. */
static void reg_text(int addr, char *out, int cap) {
  const char *name = fez_reg_name(addr);
  if (name) snprintf(out, (size_t)cap, "%s", name);
  else snprintf(out, (size_t)cap, "%d", addr);
}

/* One short line on why the block faulted, made to fit the handheld's status line (about 50 characters). It says the one
   fact that points at the mistake: what the operation needed and what it had, or the address it was given. */
void vm_fault_text(const Block *blk, char *out, int cap) {
  const FaultWhy *w = &blk->why;
  char reg[24], body[80];
  const char *name = w->op >= 0 ? OP_NAMES[w->op] : "a number";
  out[0] = '\0';
  if (!w->bit) return;
  reg_text(w->arg, reg, sizeof reg);
  switch (w->bit) {
  case FAULT_UNDER:
    snprintf(body, sizeof body, "%s needs %d, stack had %d", name, w->op >= 0 ? takes(w->op) : 0, w->had);
    break;
  case FAULT_OVER: snprintf(body, sizeof body, "%s: stack full (%d deep)", name, STACK_DEPTH); break;
  case FAULT_DIV0: snprintf(body, sizeof body, "%s by zero (gave 0)", name); break;
  case FAULT_LABEL: snprintf(body, sizeof body, "%s to label %d: no such label", name, w->arg); break;
  case FAULT_CAP: snprintf(body, sizeof body, "over %d steps: a loop that never ends?", STEP_CAP); break;
  case FAULT_ADDR:
    if (w->op == OP_FETCH) snprintf(body, sizeof body, "@ from %s: cannot be read", reg);
    else if (w->op == OP_STORE) snprintf(body, sizeof body, "! to %s: cannot be written", reg);
    else if (w->op == OP_TRIG) snprintf(body, sizeof body, "TRIG %d: pulsers are 0 to 3", w->arg);
    else if (w->op == OP_ROUTE) snprintf(body, sizeof body, "ROUTE: bad source or destination, or matrix full");
    else snprintf(body, sizeof body, "%s: bad address", name);
    break;
  default: snprintf(body, sizeof body, "%s", vm_fault_name(w->bit)); break;
  }
  snprintf(out, (size_t)cap, "%s", body);
}
