// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// translate.h: generates equivalent code (AVX1, SSE4.2, plain integer) for sequences that contain x86-64-v3 instructions.
#pragma once
#include "ponte.h"

// Per-thread scratch space, always in static TLS: generated code reaches it as fs:constant offset.
typedef struct {
    Ymm x[8];          // vector registers borrowed by the trace
    Ymm buf[4];        // scratch for single instructions (gather, FMA)
    uint64_t g[8];     // general registers borrowed by the instruction
    uint64_t fl, leftover;
    State *st_;       // != NULL while the C routine executes an instruction
    uint64_t rest_[5];
} Area;

enum { MAX_INS = 160, MAX_EXITS = 48 };
typedef struct { uint32_t host; int16_t guest; uint8_t gpr[4]; uint16_t fl_on, fl_off; } Mark;  // gpr[j]: register saved in Area.g[j] (0xff = none);
                                                                                              // between fl_on and fl_off (from host) the flags are in Area.fl

typedef struct {
    const uint8_t *guest;      // original address of the first instruction
    uint8_t *host, *host_end;  // generated code
    int16_t delta_h;           // second range (loop head before guest): offset relative to guest
    uint8_t n_x, x[8];         // ymm registers kept in Area.x[k] from the start to the end of the trace
    uint8_t covers;             // bytes of original code that the translation covers contiguously from guest on (at most 255)
    uint16_t n;
    bool loop_;                 // the whole loop runs inside the translation
    long samples;             // profile
    Mark *m;
} Trace;

typedef struct { uint8_t *p, *end_; bool bad; } Cod;

// reads the original code (undoing the patches already applied); returns how many bytes it could read
typedef int (*ReadCode)(const uint8_t *end, uint8_t *dst, int n);

typedef struct {
    ReadCode le;
    int32_t area_off;          // fs:area_off = the thread's Area
    const uint8_t *consts;     // table of constants within 2 GB of the generated code
    uint64_t (*save)(const uint8_t *guest, const Insn *i, int n_x, const uint8_t *x);  // permanent copy of the instruction for the slow path
    int limit;                 // most instructions in a trace
    bool slow_only;             // testing: translate nothing, run every instruction through the C emulator
    bool fast_fma;           // multiply and add with two roundings (inexact; only when the user asks for it)
} Context;

enum { K_ZERO = 0, K_FOUR = 32, K_GATE = 64, K_ONE64 = 96, K_SIGN32 = 128, K_SIGN64 = 160, K_EVEN64 = 192, K_ODD64 = 224,
       K_SPLIT = 256, K_TINY = 288, K_INF64 = 320, K_ABS64 = 352, K_SIZE = 384 };
void build_consts(uint8_t *k, const void *gate);

// Translates from guest on. Writes to c; fills t (t->m points to marks, with room for MAX_INS). false = could not.
bool translate(const Context *cx, const uint8_t *guest, Cod *c, Trace *t, Mark *marks);
// if an AVX1 instruction of the same length has the same effect, writes it to out and returns the length; otherwise 0
int twin(const Insn *i, const uint8_t *orig, uint8_t *out);
// flag bits that may be read before being overwritten, from pc on
unsigned live_flags(ReadCode le, const uint8_t *pc, int budget);
