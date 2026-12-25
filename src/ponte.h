// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// ponte.h: common types of ponte-v3, a translator of x86-64-v3 instructions for processors that have AVX but not AVX2.
#pragma once
#include "decode.h"
#include <stddef.h>

typedef union {
    uint8_t b[32]; int8_t sb[32]; uint16_t w[16]; int16_t sw[16]; uint32_t d[8]; int32_t sd[8];
    uint64_t q[4]; int64_t sq[4]; float f[8]; double lf[4];
} __attribute__((aligned(32))) Ymm;

// Full program state on the slow path. gate.S knows the order of these fields.
typedef struct {
    uint64_t g[16];   // rax rcx rdx rbx rsp rbp rsi rdi r8..r15
    uint64_t flags;
    uint64_t rip;     // original address of the instruction
    uint32_t mxcsr, reserved_[3 + 4];
    Ymm y[16];
} State;

enum { F_CF = 1, F_PF = 4, F_AF = 16, F_ZF = 64, F_SF = 128, F_OF = 2048, F_ARIT = 0x8d5 };

// true if this is one of the instructions Ivy Bridge lacks and ponte knows how to execute
bool is_v3(const Insn *i);
// executes the instruction on the state exactly as Intel's manual describes it; false if it does not know how
bool emulate(State *e, const Insn *i);
