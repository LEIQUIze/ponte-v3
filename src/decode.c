// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// decode.c: table of attributes per opcode (modrm? immediate?) and parsing of the REX, VEX and EVEX prefixes.
#include "decode.h"
#include <string.h>

// attributes: M = modrm, 1 = imm8, 2 = imm16, Z = imm16/32 depending on 66, V = imm16/32/64, 3 = enter, O = moffs, R = rel32
// X = invalid in 64 bits, P = prefix/escape (handled earlier), . = no operands, T = group F6/F7
static uint8_t tab1[256], tab2[256];  // bit0 modrm; bits 1-3 immediate class; 0x80 invalid
enum { I0 = 0, I8 = 1, I16 = 2, IZ = 3, IV = 4, IENT = 5, IMOFF = 6, IREL32 = 7 };
#define A(m, i) ((m) | (i) << 1)
#define INV 0x80
static bool ready;

static void lane(uint8_t *t, int a, int b, uint8_t v) { for (int k = a; k <= b; k++) t[k] = v; }

static void build(void) {

    // one-byte map
    for (int l = 0; l < 0x40; l += 8) {
        lane(tab1, l, l + 3, A(1, I0));
        tab1[l + 4] = A(0, I8); tab1[l + 5] = A(0, IZ); tab1[l + 6] = tab1[l + 7] = INV;
    }
    lane(tab1, 0x40, 0x4f, INV);
    lane(tab1, 0x50, 0x5f, 0);
    lane(tab1, 0x60, 0x62, INV);
    tab1[0x63] = A(1, I0);
    tab1[0x68] = A(0, IZ); tab1[0x69] = A(1, IZ); tab1[0x6a] = A(0, I8); tab1[0x6b] = A(1, I8);
    lane(tab1, 0x6c, 0x6f, 0);
    lane(tab1, 0x70, 0x7f, A(0, I8));
    tab1[0x80] = A(1, I8); tab1[0x81] = A(1, IZ); tab1[0x82] = INV; tab1[0x83] = A(1, I8);
    lane(tab1, 0x84, 0x8f, A(1, I0));
    lane(tab1, 0x90, 0x9f, 0); tab1[0x9a] = INV;
    lane(tab1, 0xa0, 0xa3, A(0, IMOFF));
    lane(tab1, 0xa4, 0xa7, 0); tab1[0xa8] = A(0, I8); tab1[0xa9] = A(0, IZ); lane(tab1, 0xaa, 0xaf, 0);
    lane(tab1, 0xb0, 0xb7, A(0, I8)); lane(tab1, 0xb8, 0xbf, A(0, IV));
    tab1[0xc0] = tab1[0xc1] = A(1, I8); tab1[0xc2] = A(0, I16); tab1[0xc3] = 0;
    tab1[0xc4] = tab1[0xc5] = INV; tab1[0xc6] = A(1, I8); tab1[0xc7] = A(1, IZ);
    tab1[0xc8] = A(0, IENT); tab1[0xc9] = 0; tab1[0xca] = A(0, I16); tab1[0xcb] = tab1[0xcc] = 0;
    tab1[0xcd] = A(0, I8); tab1[0xce] = INV; tab1[0xcf] = 0;
    lane(tab1, 0xd0, 0xd3, A(1, I0)); lane(tab1, 0xd4, 0xd6, INV); tab1[0xd7] = 0; lane(tab1, 0xd8, 0xdf, A(1, I0));
    lane(tab1, 0xe0, 0xe7, A(0, I8)); tab1[0xe8] = tab1[0xe9] = A(0, IREL32); tab1[0xea] = INV; tab1[0xeb] = A(0, I8);
    lane(tab1, 0xec, 0xef, 0);
    tab1[0xf1] = tab1[0xf4] = tab1[0xf5] = 0;
    tab1[0xf6] = tab1[0xf7] = A(1, I0);  // immediate only in /0 and /1, handled below
    lane(tab1, 0xf8, 0xfd, 0); tab1[0xfe] = tab1[0xff] = A(1, I0);
    // 0F map
    lane(tab2, 0x00, 0xff, A(1, I0));
    tab2[0x04] = INV; lane(tab2, 0x05, 0x09, 0); tab2[0x0a] = tab2[0x0c] = INV; tab2[0x0b] = 0; tab2[0x0e] = 0;
    tab2[0x0f] = A(1, I8);
    lane(tab2, 0x24, 0x27, INV); lane(tab2, 0x30, 0x37, 0); tab2[0x36] = INV;
    lane(tab2, 0x38, 0x3f, INV);
    lane(tab2, 0x70, 0x73, A(1, I8)); tab2[0x77] = 0;
    lane(tab2, 0x80, 0x8f, A(0, IREL32));
    tab2[0xa0] = tab2[0xa1] = tab2[0xa2] = 0; tab2[0xa4] = A(1, I8); tab2[0xa6] = tab2[0xa7] = INV;
    tab2[0xa8] = tab2[0xa9] = tab2[0xaa] = 0; tab2[0xac] = A(1, I8); tab2[0xba] = A(1, I8);
    tab2[0xc2] = A(1, I8); lane(tab2, 0xc4, 0xc6, A(1, I8)); lane(tab2, 0xc8, 0xcf, 0);
    ready = true;
}

int decode(const uint8_t *p, int max, Insn *i) {
    if (!ready) build();
    memset(i, 0, sizeof *i);
    i->base = i->index_ = 0xff;
    if (max > 15) max = 15;
    int n = 0, R = 0, X = 0, B = 0;
#define HAS(k) do { if (n + (k) > max) return 0; } while (0)
    for (;; n++) {  // legacy prefixes
        HAS(1);
        uint8_t b = p[n];
        if (b == 0x66) i->p66 = 1;
        else if (b == 0xf2) { i->pF2 = 1; i->pp = PP_F2; }
        else if (b == 0xf3) { i->pF3 = 1; i->pp = PP_F3; }
        else if (b == 0xf0) i->lock = 1;
        else if (b == 0x67) i->a32 = 1;
        else if (b == 0x64 || b == 0x65) i->seg = b;
        else if (b == 0x2e || b == 0x36 || b == 0x3e || b == 0x26) ;
        else break;
    }
    if (!i->pp && i->p66) i->pp = PP_66;
    uint8_t attr;
    uint8_t b = p[n];
    if ((b & 0xf0) == 0x40) {  // REX: only valid right before the opcode
        i->rex = b; i->W = b >> 3 & 1; R = b >> 2 & 1; X = b >> 1 & 1; B = b & 1;
        n++; HAS(1); b = p[n];
        if ((b & 0xf0) == 0x40) return 0;
    }
    bool vex = false;
    if (!i->rex && (b == 0xc5 || b == 0xc4)) {
        vex = true; i->enc = ENC_VEX;
        HAS(3);
        uint8_t v;
        if (b == 0xc5) { v = p[n + 1]; R = !(v >> 7); i->opmap = 1; i->W = 0; n += 2; }
        else {
            HAS(4);
            uint8_t v1 = p[n + 1]; v = p[n + 2];
            R = !(v1 >> 7); X = !(v1 >> 6 & 1); B = !(v1 >> 5 & 1); i->opmap = v1 & 31; i->W = v >> 7; n += 3;
        }
        i->vvvv = ~(v >> 3) & 15; i->L = v >> 2 & 1; i->pp = v & 3;
        if (i->opmap < 1 || i->opmap > 3) return 0;
        // in VEX, pp uses the same numbering as here: 0 none, 1 = 66, 2 = F3, 3 = F2
    } else if (!i->rex && b == 0x62) {
        HAS(6);
        vex = true; i->enc = ENC_EVEX;
        uint8_t p0 = p[n + 1], p1 = p[n + 2], p2 = p[n + 3];
        if (!(p1 & 4) || (p0 & 8)) return 0;
        R = !(p0 >> 7); X = !(p0 >> 6 & 1); B = !(p0 >> 5 & 1); i->opmap = p0 & 7;
        i->W = p1 >> 7; i->vvvv = ~(p1 >> 3) & 15; i->pp = p1 & 3; i->L = p2 >> 5 & 3; n += 4;
        if (i->opmap < 1 || i->opmap == 4 || i->opmap == 7) return 0;
    }
    else if (!i->rex && b == 0x8f && n + 2 < max && (p[n + 1] & 31) >= 8) {  // AMD's XOP: only the length matters
        HAS(4);
        vex = true; i->enc = ENC_XOP;
        uint8_t v1 = p[n + 1], v = p[n + 2];
        R = !(v1 >> 7); X = !(v1 >> 6 & 1); B = !(v1 >> 5 & 1); i->opmap = v1 & 31; i->W = v >> 7;
        i->vvvv = ~(v >> 3) & 15; i->L = v >> 2 & 1; i->pp = v & 3; n += 3;
        if (i->opmap > 10) return 0;
    }
    HAS(1);
    if (vex) {
        i->op_off = n; i->op = p[n++];
        if (i->enc == ENC_XOP) attr = A(1, i->opmap == 8 ? I8 : i->opmap == 10 ? IREL32 : I0);
        else if (i->opmap == 1) attr = i->op == 0x77 ? A(0, I0) : A(1, (tab2[i->op] >> 1 & 7) == I8 ? I8 : I0);
        else if (i->opmap == 3) attr = A(1, I8);
        else attr = A(1, I0);
    } else if (b == 0x0f) {
        n++; HAS(1); b = p[n];
        if (b == 0x38 || b == 0x3a) {
            n++; HAS(1); i->opmap = b == 0x38 ? 2 : 3; i->op_off = n; i->op = p[n++];
            attr = b == 0x38 ? A(1, I0) : A(1, I8);
        } else { i->opmap = 1; i->op_off = n; i->op = b; n++; attr = tab2[b]; }
    } else { i->opmap = 0; i->op_off = n; i->op = b; n++; attr = tab1[b]; }
    if (attr & INV) return 0;
    int imm = attr >> 1 & 7;
    if (attr & 1) {
        HAS(1);
        i->has_modrm = 1; i->modrm_off = n;
        uint8_t m = p[n++];
        i->mod = m >> 6; i->reg = (m >> 3 & 7) | R << 3;
        int rm = m & 7;
        if (i->mod == 3) i->rm = rm | B << 3;
        else {
            if (rm == 4) {
                HAS(1);
                uint8_t s = p[n++];
                i->has_sib = 1; i->scale_ = s >> 6;
                int ix = (s >> 3 & 7) | X << 3;
                bool vsib = i->enc == ENC_VEX && i->opmap == 2 && i->op >= 0x90 && i->op <= 0x93;
                i->index_ = ix == 4 && !vsib && i->enc != ENC_EVEX ? 0xff : ix;
                if ((s & 7) == 5 && i->mod == 0) i->disp_size = 4;
                else i->base = (s & 7) | B << 3;
            } else if (rm == 5 && i->mod == 0) { i->riprel = 1; i->disp_size = 4; }
            else i->base = rm | B << 3;
            if (i->mod == 1) i->disp_size = 1;
            if (i->mod == 2) i->disp_size = 4;
            if (i->disp_size) {
                HAS(i->disp_size); i->disp_off = n;
                if (i->disp_size == 1) i->disp = (int8_t)p[n]; else memcpy(&i->disp, p + n, 4);
                n += i->disp_size;
            }
        }
        if (!vex && i->opmap == 0 && (i->op == 0xf6 || i->op == 0xf7) && (m >> 3 & 7) < 2) imm = i->op == 0xf6 ? I8 : IZ;
        if (!vex && i->opmap == 0 && i->op == 0x8f && (m >> 3 & 7)) return 0;
        if (!vex && i->opmap == 1 && i->op == 0x78 && (i->p66 || i->pF2)) imm = I16;  // SSE4a extrq/insertq
    } else if (!vex && i->opmap == 0 && (i->op & 0xf0) == 0xb0) i->reg = (i->op & 7) | B << 3;
    else if (!vex && ((i->opmap == 0 && (i->op & 0xf0) == 0x50) || (i->opmap == 0 && i->op >= 0x90 && i->op <= 0x97) ||
                      (i->opmap == 1 && i->op >= 0xc8 && i->op <= 0xcf))) i->reg = (i->op & 7) | B << 3;
    int t = 0;
    switch (imm) {
    case I8: t = 1; break;
    case I16: t = 2; break;
    case IZ: t = i->p66 && !i->W ? 2 : 4; break;
    case IV: t = i->W ? 8 : i->p66 ? 2 : 4; break;
    case IENT: t = 3; break;
    case IMOFF: t = i->a32 ? 4 : 8; break;
    case IREL32: t = 4; break;
    }
    if (t) {
        HAS(t); i->imm_off = n; i->imm_size = t;
        if (t == 1) i->imm = (int8_t)p[n];
        else if (t == 2) i->imm = (int16_t)(p[n] | p[n + 1] << 8);
        else if (t == 4) { int32_t v; memcpy(&v, p + n, 4); i->imm = v; }
        else if (t == 8) memcpy(&i->imm, p + n, 8);
        n += t;
    }
    i->len = n;
    return n;
}
