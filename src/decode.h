// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// decode.h: ponte-v3's x86-64 decoder. Gives the length of any 64-bit instruction and the fields the translator uses.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { ENC_LEG = 0, ENC_VEX = 1, ENC_EVEX = 2, ENC_XOP = 3 };
enum { PP_NONE = 0, PP_66 = 1, PP_F3 = 2, PP_F2 = 3 };

typedef struct {
    uint8_t len;             // total length; 0 = invalid
    uint8_t enc;             // ENC_*
    uint8_t opmap;            // 0 = one byte, 1 = 0F, 2 = 0F38, 3 = 0F3A
    uint8_t op;              // opcode
    uint8_t pp;              // mandatory prefix (VEX) or the strongest legacy one (F3/F2 beat 66)
    uint8_t W, L, vvvv;      // W also comes from REX in legacy instructions
    uint8_t p66, pF2, pF3, lock, a32;
    uint8_t seg;             // 0, 0x64 (fs) or 0x65 (gs)
    uint8_t has_modrm, mod, reg, rm;  // reg and rm already have REX/VEX applied (rm only when mod == 3)
    uint8_t has_sib, base, index_, scale_;  // 0xff = absent; with VSIB the index is an xmm
    uint8_t riprel;
    int32_t disp;
    uint8_t disp_size, disp_off;  // position of the displacement inside the instruction
    uint8_t imm_size, imm_off;
    int64_t imm;
    uint8_t op_off, modrm_off, rex;
} Insn;

// Decodes the instruction at p (at most max bytes). Returns its length, or 0 if it is invalid or does not fit.
int decode(const uint8_t *p, int max, Insn *i);
