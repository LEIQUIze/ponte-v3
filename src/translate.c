// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// translate.c: see translate.h. Each missing instruction becomes the shortest sequence that preserves registers, flags and memory.
#include "translate.h"
#include <string.h>

// ---------------------------------------------------------------- emitter
enum { REG, MEM, TARGET, FS };
typedef struct { uint8_t k, r, seg, a32, base, ind, esc; int32_t disp; const uint8_t *target; } Op;

static void e1(Cod *c, unsigned v) { if (c->p < c->end_) *c->p++ = v; else c->bad = true; }
static void e4(Cod *c, uint32_t v) { for (int k = 0; k < 4; k++) e1(c, v >> 8 * k & 255); }
static void e8(Cod *c, uint64_t v) { e4(c, v); e4(c, v >> 32); }
static Op R(int r) { return (Op){.k = REG, .r = r}; }
static Op F(int32_t off) { return (Op){.k = FS, .disp = off}; }
static Op A_(const uint8_t *a) { return (Op){.k = TARGET, .target = a}; }

static void rel32(Cod *c, const uint8_t *target, int after) {
    int64_t d = target - (c->p + 4 + after);
    if (d != (int32_t)d) c->bad = true;
    e4(c, (uint32_t)d);
}

static void body(Cod *c, int reg, const Op *o, int imm_size) {
    int g = (reg & 7) << 3;
    if (o->k == REG) { e1(c, 0xc0 | g | (o->r & 7)); return; }
    if (o->k == FS) { e1(c, g | 4); e1(c, 0x25); e4(c, o->disp); return; }
    if (o->k == TARGET) { e1(c, g | 5); rel32(c, o->target, imm_size); return; }
    if (o->base == 0xff) { e1(c, g | 4); e1(c, o->esc << 6 | ((o->ind == 0xff ? 4 : o->ind & 7) << 3) | 5); e4(c, o->disp); return; }
    int mod = o->disp == 0 && (o->base & 7) != 5 ? 0 : o->disp == (int8_t)o->disp ? 1 : 2;
    if (o->ind != 0xff || (o->base & 7) == 4) {
        e1(c, mod << 6 | g | 4); e1(c, o->esc << 6 | ((o->ind == 0xff ? 4 : o->ind & 7) << 3) | (o->base & 7));
    } else e1(c, mod << 6 | g | (o->base & 7));
    if (mod == 1) e1(c, o->disp); else if (mod == 2) e4(c, o->disp);
}

static void prefix(Cod *c, const Op *o) {
    if (o->k == FS) e1(c, 0x64);
    if (o->k == MEM || o->k == TARGET) { if (o->seg) e1(c, o->seg); if (o->a32) e1(c, 0x67); }
}
static int bx(const Op *o) { return o->k == MEM && o->ind != 0xff ? o->ind >> 3 : 0; }
static int bb(const Op *o) { return o->k == REG ? o->r >> 3 : o->k == MEM && o->base != 0xff ? o->base >> 3 : 0; }

static void vexf(Cod *c, bool tres, int L, int pp, int opmap, int W, int op, int reg, int v, Op o, int imm) {
    prefix(c, &o);
    int Rb = reg >> 3, X = bx(&o), B = bb(&o);
    if (opmap == 1 && !W && !X && !B && !tres) { e1(c, 0xc5); e1(c, (Rb ? 0 : 0x80) | (~v & 15) << 3 | L << 2 | pp); }
    else { e1(c, 0xc4); e1(c, (Rb ? 0 : 0x80) | (X ? 0 : 0x40) | (B ? 0 : 0x20) | opmap); e1(c, W << 7 | (~v & 15) << 3 | L << 2 | pp); }
    e1(c, op); body(c, reg, &o, imm >= 0); if (imm >= 0) e1(c, imm);
}
#define V(L, pp, opmap, W, op, reg, v, o, imm) vexf(c, false, L, pp, opmap, W, op, reg, v, o, imm)

// whole legacy instruction, 32/64 bits
static void leg(Cod *c, int W, int opmap, int op, int reg, Op o) {
    prefix(c, &o);
    int rex = W << 3 | (reg >> 3) << 2 | bx(&o) << 1 | bb(&o);
    if (rex) e1(c, 0x40 | rex);
    if (opmap) e1(c, 0x0f);
    e1(c, op); body(c, reg, &o, 0);
}
static void mov(Cod *c, int W, int d, Op o) { if (o.k == REG && o.r == d && W) return; leg(c, W, 0, 0x8b, d, o); }
static void save_gpr(Cod *c, Op m, int r) { leg(c, 1, 0, 0x89, r, m); }
static void grp(Cod *c, int W, int op, int ext, int r) { leg(c, W, 0, op, ext, R(r)); }           // F7 /2 not, /3 neg, D3 /n shift cl
static void grpi(Cod *c, int W, int op, int ext, int r, int imm) { leg(c, W, 0, op, ext, R(r)); e1(c, imm); }  // C1 /n imm8, 83 /n imm8
static void lea1(Cod *c, int W, int d, int s) { leg(c, W, 0, 0x8d, d, (Op){.k = MEM, .base = s, .ind = 0xff, .disp = -1}); }
static void jmp(Cod *c, const uint8_t *target) { e1(c, 0xe9); rel32(c, target, 0); }

static Op rm_of(const Insn *i, const uint8_t *g) {
    if (i->mod == 3) return R(i->rm);
    if (i->riprel) return (Op){.k = TARGET, .seg = i->seg, .a32 = i->a32, .target = g + i->len + i->disp};
    return (Op){.k = MEM, .seg = i->seg, .a32 = i->a32, .base = i->base, .ind = i->index_, .esc = i->scale_, .disp = i->disp};
}
static Op more(Op o, int d) { if (o.k == TARGET) o.target += d; else o.disp += d; return o; }

// ---------------------------------------------------------------- analysis
static unsigned cond_flags(int cc) {
    static const uint16_t t[8] = {F_OF, F_CF, F_ZF, F_CF | F_ZF, F_SF, F_PF, F_SF | F_OF, F_ZF | F_SF | F_OF};
    return t[cc >> 1 & 7];
}

// effect on the flags: reads = bits read, kill = bits rewritten (or undefined). false = cannot tell
static bool flag_effect(const Insn *i, unsigned *le, unsigned *mata) {
    *le = *mata = 0;
    int op = i->op, r = i->reg & 7;
    if (i->enc == ENC_VEX) {
        if (i->opmap == 2 && ((op >= 0xf2 && op <= 0xf3) || (op == 0xf5 && i->pp == PP_NONE) || (op == 0xf7 && i->pp == PP_NONE) || op == 0x17 || op == 0x0e || op == 0x0f)) *mata = F_ARIT;
        if (i->opmap == 1 && (op == 0x2e || op == 0x2f)) *mata = F_ARIT;
        if (i->opmap == 3 && op >= 0x60 && op <= 0x63) *mata = F_ARIT;
        return true;
    }
    if (i->enc != ENC_LEG) return i->enc == ENC_EVEX;
    if (i->opmap == 0) {
        if (op < 0x40 || op == 0x80 || op == 0x81 || op == 0x83) {
            int f = op < 0x40 ? op >> 3 : r;
            if (f == 2 || f == 3) *le = F_CF;
            *mata = F_ARIT; return true;
        }
        if (op == 0x84 || op == 0x85 || op == 0xa8 || op == 0xa9 || op == 0x69 || op == 0x6b) { *mata = F_ARIT; return true; }
        if (op == 0xfe || op == 0xff) { if (r < 2) *mata = F_ARIT & ~F_CF; return r < 2 || r == 6; }
        if (op == 0xf6 || op == 0xf7) { if (r != 2) *mata = F_ARIT; return true; }
        if (op == 0xc0 || op == 0xc1 || op == 0xd0 || op == 0xd1) {
            int n = op >= 0xd0 ? 1 : i->imm & (i->W ? 63 : 31);
            if (r == 2 || r == 3) *le = F_CF;
            if (n) *mata = r < 4 ? F_CF | F_OF : F_ARIT;
            return true;
        }
        if (op == 0xd2 || op == 0xd3) { if (r == 2 || r == 3) *le = F_CF; return true; }  // the count may be zero: nothing is guaranteed
        if (op == 0x9c) { *le = F_ARIT; return true; }
        if (op == 0x9e) { *mata = F_ARIT & ~F_OF; return true; }
        if (op == 0x9f) { *le = F_ARIT & ~F_OF; return true; }
        if (op == 0xf5) { *le = F_CF; return true; }
        if (op == 0xf8 || op == 0xf9) { *mata = F_CF; return true; }
        if (op == 0xda || op == 0xdb) { if (i->mod == 3 && i->reg % 8 < 4) *le = F_CF | F_ZF | F_PF; return true; }
        return (op >= 0x50 && op <= 0x5f) || op == 0x63 || op == 0x68 || op == 0x6a || (op >= 0x86 && op <= 0x99) || (op >= 0xa0 && op <= 0xa5) ||
               (op >= 0xb0 && op <= 0xbf) || op == 0xc6 || op == 0xc7 || op == 0xc9 || (op >= 0xd8 && op <= 0xdf) || op == 0xaa || op == 0xab;
    }
    if (i->opmap == 1) {
        if ((op >= 0x40 && op <= 0x4f) || (op >= 0x90 && op <= 0x9f)) { *le = cond_flags(op); return true; }
        if (op == 0xa3 || op == 0xab || op == 0xb3 || op == 0xbb || op == 0xba) { *mata = F_CF; return true; }
        if (op == 0xa4 || op == 0xac) { if (i->imm & (i->W ? 63 : 31)) *mata = F_ARIT; return true; }
        if (op == 0xa5 || op == 0xad) return true;
        if (op == 0xaf || op == 0xb0 || op == 0xb1 || op == 0xc0 || op == 0xc1 || op == 0xbc || op == 0xbd || op == 0xb8 || op == 0x2e || op == 0x2f) { *mata = F_ARIT; return true; }
        return !(op < 0x0d) && !(op >= 0x30 && op <= 0x37) && !(op >= 0x20 && op <= 0x23) && op != 0xa2 && op != 0xc7 && op != 0x78 && op != 0x79;
    }
    if (i->opmap == 2) { if (op == 0x17) *mata = F_ARIT; if (op == 0xf6) { *le = F_CF | F_OF; } return true; }
    if (op >= 0x60 && op <= 0x63) *mata = F_ARIT;
    return true;
}

unsigned live_flags(ReadCode le, const uint8_t *pc, int budget) {
    unsigned live = 0, remaining = F_ARIT;
    while (budget-- > 0 && remaining) {
        uint8_t b[16]; Insn i;
        int n = le(pc, b, 15);
        if (!decode(b, n, &i)) return live | remaining;
        const uint8_t *next_ = pc + i.len;
        if (i.enc == ENC_LEG && i.opmap == 0) {
            if (i.op == 0xe8 || i.op == 0xc3 || i.op == 0xc2) return live;  // the ABI does not pass flags across calls or returns
            if (i.op == 0xff && ((i.reg & 7) == 2)) return live;
            if (i.op == 0xe9 || i.op == 0xeb) { pc = next_ + i.imm; continue; }
            if ((i.op & 0xf0) == 0x70) {
                live |= cond_flags(i.op) & remaining;
                live |= live_flags(le, next_ + i.imm, budget / 2) & remaining;
                budget -= budget / 2; pc = next_; continue;
            }
        }
        if (i.enc == ENC_LEG && i.opmap == 1 && (i.op & 0xf0) == 0x80) {
            live |= cond_flags(i.op) & remaining;
            live |= live_flags(le, next_ + i.imm, budget / 2) & remaining;
            budget -= budget / 2; pc = next_; continue;
        }
        unsigned l, m;
        if (!flag_effect(&i, &l, &m)) return live | remaining;
        live |= l & remaining; remaining &= ~m; pc = next_;
    }
    return live | remaining;
}

// vector registers the instruction may touch (more is fine, fewer is not)
static unsigned uses_xmm(const Insn *i) {
    if (i->enc == ENC_LEG && i->opmap == 0) return 0;
    unsigned m = 0;
    if (i->has_modrm) { m |= 1u << i->reg; if (i->mod == 3) m |= 1u << i->rm; }
    if (i->enc == ENC_VEX) {
        m |= 1u << i->vvvv;
        if (i->opmap == 3 && i->op >= 0x48 && i->op <= 0x7f) m |= 1u << (i->imm >> 4 & 15);
        if (i->opmap == 2 && i->op >= 0x90 && i->op <= 0x93 && i->index_ != 0xff) m |= 1u << i->index_;
        if (i->opmap == 3 && i->op >= 0x60 && i->op <= 0x63) m |= 1;
    } else if (i->opmap >= 2) m |= 1;
    return m;
}

enum { C_COPY, C_V3, C_JCC, C_JMP, C_STOP };
static int klass(const Insn *i) {
    if (is_v3(i)) return C_V3;
    if (i->enc == ENC_VEX) return i->opmap == 1 && i->op == 0x77 ? C_STOP : i->opmap == 1 && i->op == 0xae ? C_STOP : C_COPY;
    if (i->enc != ENC_LEG) return C_STOP;
    int op = i->op;
    if (i->opmap == 0) {
        if ((op & 0xf0) == 0x70) return C_JCC;
        if (op == 0xe9 || op == 0xeb) return C_JMP;
        if (op == 0xff) return (i->reg & 7) < 2 || (i->reg & 7) == 6 ? C_COPY : C_STOP;
        if (op == 0x8e || op == 0x9a || op == 0x9b || op == 0x9d || (op >= 0xc2 && op <= 0xc3) || (op >= 0xc8 && op <= 0xcf) || op == 0xd7 || (op >= 0xe0 && op <= 0xef) ||
            op == 0xf1 || op == 0xf4 || (op >= 0xfa && op <= 0xfb) || (op >= 0x6c && op <= 0x6f)) return C_STOP;
        return C_COPY;
    }
    if (i->opmap == 1) {
        if ((op & 0xf0) == 0x80) return C_JCC;
        if (op < 0x0d || (op >= 0x20 && op <= 0x23) || (op >= 0x30 && op <= 0x37) || op == 0xa2 || op == 0xae || op == 0xc7 || op == 0xff || op == 0xb9 || op == 0x78 || op == 0x79 || op == 0xa1 || op == 0xa9 || op == 0xaa) return C_STOP;
    }
    return C_COPY;
}

static void copy_(Cod *c, const uint8_t *b, const Insn *i, const uint8_t *g) {
    uint8_t *first_ = c->p;
    if (c->p + i->len > c->end_) { c->bad = true; return; }
    memcpy(c->p, b, i->len); c->p += i->len;
    if (i->riprel) {
        int64_t d = (g + i->len + i->disp) - c->p;
        if (d != (int32_t)d) { c->bad = true; return; }
        int32_t v = d; memcpy(first_ + i->disp_off, &v, 4);
    }
}

// ---------------------------------------------------------------- instructions with an exact twin in AVX1
// returns true and the new fields: same semantics, only the domain changes (integer -> floating point)
static bool avx1_pair(const Insn *i, int *pp, int *opmap, int *op) {
    bool mem = i->mod != 3;
    *pp = i->pp; *opmap = i->opmap;
    if (i->opmap == 1 && i->pp == PP_66 && i->L) {
        switch (i->op) {
        case 0xdb: *pp = 0; *op = 0x54; return true;
        case 0xdf: *pp = 0; *op = 0x55; return true;
        case 0xeb: *pp = 0; *op = 0x56; return true;
        case 0xef: *pp = 0; *op = 0x57; return true;
        case 0x62: *pp = 0; *op = 0x14; return true;
        case 0x6a: *pp = 0; *op = 0x15; return true;
        case 0x6c: *op = 0x14; return true;
        case 0x6d: *op = 0x15; return true;
        }
        return false;
    }
    if (i->opmap == 3) {
        switch (i->op) {
        case 0x02: *op = 0x0c; return true;
        case 0x46: *op = 0x06; return true;
        case 0x38: *op = 0x18; return true;
        case 0x39: *op = 0x19; return true;
        }
        return false;
    }
    if (i->opmap == 2 && mem) {
        switch (i->op) {
        case 0x5a: *op = 0x1a; return true;
        case 0x58: *op = 0x18; return true;
        case 0x59: if (i->L) { *op = 0x19; return true; } *pp = PP_F2; *opmap = 1; *op = 0x12; return true;  // vmovddup xmm, m64
        case 0x2a: *pp = 0; *opmap = 1; *op = 0x28; return true;                                            // vmovaps ymm, m256
        case 0x8c: *op = i->W ? 0x2d : 0x2c; return true;
        case 0x8e: *op = i->W ? 0x2f : 0x2e; return true;
        }
    }
    return false;
}

int twin(const Insn *i, const uint8_t *o, uint8_t *s) {
    int pp, opmap, op;
    if (i->enc != ENC_VEX || !is_v3(i)) return 0;
    memcpy(s, o, i->len);
    int v = i->op_off - 1;  // last byte of the VEX prefix: W vvvv L pp
    if (avx1_pair(i, &pp, &opmap, &op)) {
        bool c5 = o[i->op_off - 2] == 0xc5;
        if (opmap != i->opmap) { if (c5) return 0; s[v - 1] = (s[v - 1] & 0xe0) | opmap; }
        s[v] = (s[v] & 0xfc) | pp; s[i->op_off] = op;
        if (i->opmap == 2 && (i->op == 0x8c || i->op == 0x8e)) s[v] &= 0x7f;  // vmaskmov uses W0
        return i->len;
    }
    if (i->opmap == 1 && i->op == 0x70 && i->pp == PP_66 && i->mod == 3) {  // vpshufd ymm, ymm -> vshufps with the same source twice
        s[v] = (s[v] & 0x84) | (~i->rm & 15) << 3; s[i->op_off] = 0xc6;
        return i->len;
    }
    return 0;
}

// ---------------------------------------------------------------- how many borrowed vector registers each one asks for (-1 = slow path)
static int wants_exec(const Context *cx, const Insn *i) {
    int a, b, d, op = i->op; bool mem = i->mod != 3;
    if (i->enc == ENC_LEG) return 0;
    if (avx1_pair(i, &a, &b, &d)) return 0;
    if (i->opmap == 1) {
        if (op == 0x70 && i->pp == PP_66) return 0;
        if (op == 0xd7) return 2;
        if (op >= 0x70 && op <= 0x73) return 1;
        if ((op >= 0xd1 && op <= 0xd3) || op == 0xe1 || op == 0xe2 || (op >= 0xf1 && op <= 0xf3)) return 1;
        return mem ? 1 : 2;
    }
    if (i->opmap == 2) {
        if (op >= 0xf2 && op <= 0xf7) return 0;
        if (op >= 0x96) {
            if (cx->fast_fma) return 1;
            bool esc = (op & 15) >= 8 && (op & 1);
            if (i->W) return esc ? 8 : mem ? 6 : 5;
            return !esc && i->L ? 5 : 4;
        }
        if (op >= 0x90) return 0;
        if (op == 0x18 || op == 0x19 || op == 0x58 || op == 0x59 || op == 0x78 || op == 0x79) return 0;
        if (op >= 0x1c && op <= 0x1e) return 1;
        if ((op >= 0x20 && op <= 0x25) || (op >= 0x30 && op <= 0x35)) return 1;
        if (op == 0x16 || op == 0x36) return 3;
        if (op >= 0x45 && op <= 0x47) return i->W ? (i->L ? 5 : 2) : (i->L ? 6 : 4);
        return mem ? 1 : 2;
    }
    if (op == 0x00 || op == 0x01) return mem ? 3 : 2;
    if (op == 0x4c) return 3;
    if (op == 0xf0) return 0;
    return mem ? 1 : 2;  // vpblendw, vpalignr, vmpsadbw
}

// ---------------------------------------------------------------- translation of one instruction
typedef struct { const Context *cx; Cod *c; const uint8_t *t_x; int n_x; Mark *m; const uint8_t *g; const Insn *i; const uint8_t *begin; } Ctx;  // begin: where the code of this instruction starts
#define HI(dst, src) V(1, 1, 3, 0, 0x19, src, 0, R(dst), 1)              /* vextractf128 dst, src, 1 */
#define JOIN(d, lo, hi) V(1, 1, 3, 0, 0x18, d, lo, R(hi), 1)            /* vinsertf128 d, lo, hi, 1 */
#define AR(field) F(x->cx->area_off + (int32_t)offsetof(Area, field))
#define K(o) A_(x->cx->consts + (o))

static void slow(Ctx *x) {  // calls emulate() with the whole state saved; see gate.S
    Cod *c = x->c;
    uint64_t step = x->cx->save(x->g, x->i, x->n_x, x->t_x);
    if (!step) { c->bad = true; return; }
    e1(c, 0x48); e1(c, 0x8d); e1(c, 0x64); e1(c, 0x24); e1(c, 0x80);        // lea rsp, [rsp-128]
    e1(c, 0x50);                                                            // push rax
    e1(c, 0x48); e1(c, 0xb8); e8(c, step);                                 // movabs rax, step
    e1(c, 0xff); e1(c, 0x15); rel32(c, x->cx->consts + K_GATE, 0);         // call [gate]
    e1(c, 0x58);                                                            // pop rax
    e1(c, 0x48); e1(c, 0x8d); e1(c, 0xa4); e1(c, 0x24); e4(c, 128);         // lea rsp, [rsp+128]
}

static void save_flags(Ctx *x);
static void restore_flags(Ctx *x);

static bool vector(Ctx *x) {
    Cod *c = x->c; const Insn *i = x->i; const uint8_t *T = x->t_x;
    int op = i->op, d = i->reg, a = i->vvvv, pp, opmap, nop; bool mem = i->mod != 3;
    Op b = rm_of(i, x->g); int im = i->imm_size ? (uint8_t)i->imm : -1;
    if (avx1_pair(i, &pp, &opmap, &nop)) { V(i->L, pp, opmap, 0, nop, d, a, b, im); return true; }
    if (i->opmap == 1) {
        if (op == 0x70 && i->pp == PP_66) { V(1, 1, 3, 0, 0x04, d, 0, b, im); return true; }  // vpermilps
        if (op == 0x70) {
            if (mem) V(0, i->pp, 1, 0, op, T[0], 0, more(b, 16), im); else { HI(T[0], b.r); V(0, i->pp, 1, 0, op, T[0], 0, R(T[0]), im); }
            V(0, i->pp, 1, 0, op, d, 0, b, im); JOIN(d, d, T[0]); return true;
        }
        if (op >= 0x71 && op <= 0x73) {  // destination in vvvv, group in reg
            int gr = i->reg & 7;
            HI(T[0], b.r); V(0, 1, 1, 0, op, gr, T[0], R(T[0]), im); V(0, 1, 1, 0, op, gr, a, b, im); JOIN(a, a, T[0]); return true;
        }
        if ((op >= 0xd1 && op <= 0xd3) || op == 0xe1 || op == 0xe2 || (op >= 0xf1 && op <= 0xf3)) {
            HI(T[0], a); V(0, 1, 1, 0, op, T[0], T[0], b, -1); V(0, 1, 1, 0, op, d, a, b, -1); JOIN(d, d, T[0]); return true;
        }
        if (op == 0xd7) {  // vpmovmskb r32, ymm: joins the two halves without touching the flags
            HI(T[0], b.r);
            V(0, 1, 1, 0, 0xd7, d, 0, b, -1); V(0, 1, 1, 0, 0x6e, T[1], 0, R(d), -1);              // vmovd T1, low half
            V(0, 1, 1, 0, 0xd7, d, 0, R(T[0]), -1); V(0, 1, 1, 0, 0xc4, T[1], T[1], R(d), 1);      // vpinsrw T1, high half, 1
            V(0, 1, 1, 0, 0x7e, T[1], 0, R(d), -1);                                                // vmovd d, T1
            return true;
        }
        HI(T[0], a);
        if (mem) V(0, 1, 1, 0, op, T[0], T[0], more(b, 16), -1); else { HI(T[1], b.r); V(0, 1, 1, 0, op, T[0], T[0], R(T[1]), -1); }
        V(0, 1, 1, 0, op, d, a, b, -1); JOIN(d, d, T[0]); return true;
    }
    if (i->opmap == 2) {
        switch (op) {
        case 0x18: case 0x58: V(0, 1, 1, 0, 0x70, d, 0, b, 0); if (i->L) JOIN(d, d, d); return true;            // vpshufd d, b, 0
        case 0x19: case 0x59: V(0, 1, 1, 0, 0x6c, d, b.r, b, -1); if (i->L) JOIN(d, d, d); return true;         // vpunpcklqdq
        case 0x78:
            if (mem) { V(0, 1, 3, 0, 0x20, d, d, b, 0); V(0, 1, 2, 0, 0x00, d, d, K(K_ZERO), -1); }              // vpinsrb; vpshufb
            else V(0, 1, 2, 0, 0x00, d, b.r, K(K_ZERO), -1);
            if (i->L) JOIN(d, d, d);
            return true;
        case 0x79:
            if (mem) { V(0, 1, 1, 0, 0xc4, d, d, b, 0); V(0, PP_F2, 1, 0, 0x70, d, 0, R(d), 0); }                // vpinsrw; vpshuflw
            else V(0, PP_F2, 1, 0, 0x70, d, 0, b, 0);
            V(0, 1, 1, 0, 0x6c, d, d, R(d), -1);
            if (i->L) JOIN(d, d, d);
            return true;
        case 0x1c: case 0x1d: case 0x1e:
            if (mem) V(0, 1, 2, 0, op, T[0], 0, more(b, 16), -1); else { HI(T[0], b.r); V(0, 1, 2, 0, op, T[0], 0, R(T[0]), -1); }
            V(0, 1, 2, 0, op, d, 0, b, -1); JOIN(d, d, T[0]); return true;
        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: {
            int f = op & 15, middle = f == 1 || f == 4 ? 4 : f == 2 ? 2 : 8;
            if (mem) V(0, 1, 2, 0, op, T[0], 0, more(b, middle), -1);
            else {
                if (middle == 8) V(0, 1, 1, 0, 0x70, T[0], 0, b, 0xee); else if (middle == 4) V(0, 1, 1, 0, 0x70, T[0], 0, b, 0x55);
                else V(0, 1, 1, 0, 0x72, 2, T[0], b, 16);           // vpsrld T, b, 16
                V(0, 1, 2, 0, op, T[0], 0, R(T[0]), -1);
            }
            V(0, 1, 2, 0, op, d, 0, b, -1); JOIN(d, d, T[0]); return true;
        }
        case 0x16: case 0x36:  // d[k] = b[a[k] & 7]
            if (mem) { V(1, 1, 2, 0, 0x1a, T[0], 0, b, -1); V(1, 1, 2, 0, 0x1a, T[1], 0, more(b, 16), -1); }
            else { V(1, 1, 3, 0, 0x06, T[0], b.r, b, 0x00); V(1, 1, 3, 0, 0x06, T[1], b.r, b, 0x11); }
            V(1, 1, 2, 0, 0x0c, T[0], T[0], R(a), -1);              // vpermilps T0, T0, a
            V(1, 1, 2, 0, 0x0c, T[1], T[1], R(a), -1);
            V(1, 0, 1, 0, 0x54, T[2], a, K(K_FOUR), -1);          // bit 2 of the index
            V(1, 0, 1, 0, 0x5b, T[2], 0, R(T[2]), -1);              // vcvtdq2ps: 0 or 4.0 (never subnormal)
            V(1, 0, 1, 0, 0xc2, T[2], T[2], K(K_ZERO), 4);          // vcmpneqps
            V(1, 1, 3, 0, 0x4a, d, T[0], R(T[1]), T[2] << 4);       // vblendvps
            return true;
        case 0x45: case 0x46: case 0x47: {
            int s = op == 0x45 ? (i->W ? 0xd3 : 0xd2) : op == 0x46 ? 0xe2 : i->W ? 0xf3 : 0xf2;
            int cr = b.r, base = 0;  // register holding the counts
            if (mem) { cr = T[base++]; V(i->L, PP_F3, 1, 0, 0x6f, cr, 0, b, -1); }
            const uint8_t *Q = T + base;
            if (i->W) {
                if (i->L) {  // Q: ah ch r1 r0
                    HI(Q[0], a); HI(Q[1], cr);
                    V(0, 1, 1, 0, s, Q[2], Q[0], R(Q[1]), -1); V(0, 1, 1, 0, 0x6d, Q[1], Q[1], R(Q[1]), -1); V(0, 1, 1, 0, s, Q[0], Q[0], R(Q[1]), -1);
                    V(0, 1, 3, 0, 0x0e, Q[2], Q[2], R(Q[0]), 0xf0);
                }
                V(0, 1, 1, 0, 0x6d, Q[0], cr, R(cr), -1); V(0, 1, 1, 0, s, Q[0], a, R(Q[0]), -1); V(0, 1, 1, 0, s, d, a, R(cr), -1);
                V(0, 1, 3, 0, 0x0e, d, d, R(Q[0]), 0xf0);
                if (i->L) JOIN(d, d, Q[2]);
                return true;
            }
            for (int h = i->L; h >= 0; h--) {  // high half first: Q[3] keeps its result
                int A = a, C = cr, Rr = d;
                if (h) { HI(Q[3], a); HI(Q[4], cr); A = Q[3]; C = Q[4]; Rr = Q[3]; }
                V(0, 1, 2, 0, 0x35, Q[0], 0, R(C), -1); V(0, 1, 1, 0, s, Q[1], A, R(Q[0]), -1);
                V(0, 1, 1, 0, 0x73, 3, Q[0], R(Q[0]), 8); V(0, 1, 1, 0, s, Q[0], A, R(Q[0]), -1); V(0, 1, 3, 0, 0x0e, Q[1], Q[1], R(Q[0]), 0x0c);
                V(0, 1, 1, 0, 0x70, Q[0], 0, R(C), 0xee); V(0, 1, 2, 0, 0x35, Q[0], 0, R(Q[0]), -1); V(0, 1, 1, 0, s, Q[2], A, R(Q[0]), -1);
                V(0, 1, 1, 0, 0x73, 3, Q[0], R(Q[0]), 8); V(0, 1, 1, 0, s, Q[0], A, R(Q[0]), -1); V(0, 1, 3, 0, 0x0e, Q[2], Q[2], R(Q[0]), 0xc0);
                V(0, 1, 3, 0, 0x0e, Rr, Q[1], R(Q[2]), 0xf0);
            }
            if (i->L) JOIN(d, d, Q[3]);
            return true;
        }
        }
        // the others: same operation on each half
        HI(T[0], a);
        if (mem) V(0, 1, 2, 0, op, T[0], T[0], more(b, 16), -1); else { HI(T[1], b.r); V(0, 1, 2, 0, op, T[0], T[0], R(T[1]), -1); }
        V(0, 1, 2, 0, op, d, a, b, -1); JOIN(d, d, T[0]); return true;
    }
    if (op == 0x00 || op == 0x01) {
        int s0 = im & 3, s1 = im >> 2 & 3, s2 = im >> 4 & 3, s3 = im >> 6 & 3, br = b.r;
        if (mem) { br = T[2]; V(1, 0, 1, 0, 0x10, br, 0, b, -1); }
        int px = (s0 >> 1) | (s2 >> 1) << 4, py = (s1 >> 1) | (s3 >> 1) << 4, X = br, Y = br;
        if (px != 0x10) { X = T[0]; V(1, 1, 3, 0, 0x06, X, br, R(br), px); }
        if (py == px) Y = X; else if (py != 0x10) { Y = T[1]; V(1, 1, 3, 0, 0x06, Y, br, R(br), py); }
        V(1, 1, 1, 0, 0xc6, d, X, R(Y), (s0 & 1) | (s1 & 1) << 1 | (s2 & 1) << 2 | (s3 & 1) << 3);  // vshufpd
        return true;
    }
    if (op == 0x4c) {
        int mk = im >> 4 & 15;
        HI(T[0], a); HI(T[2], mk);
        if (mem) V(0, 1, 3, 0, op, T[0], T[0], more(b, 16), T[2] << 4); else { HI(T[1], b.r); V(0, 1, 3, 0, op, T[0], T[0], R(T[1]), T[2] << 4); }
        V(0, 1, 3, 0, op, d, a, b, im); JOIN(d, d, T[0]); return true;
    }
    if (op == 0x0e || op == 0x0f || op == 0x42) {
        int imh = op == 0x42 ? im >> 3 : im;
        HI(T[0], a);
        if (mem) V(0, 1, 3, 0, op, T[0], T[0], more(b, 16), imh); else { HI(T[1], b.r); V(0, 1, 3, 0, op, T[0], T[0], R(T[1]), imh); }
        V(0, 1, 3, 0, op, d, a, b, im); JOIN(d, d, T[0]); return true;
    }
    return false;
}

// Double-precision sum P + X with "round to odd" (Boldo and Melquiond): the result can become single precision without
// double rounding, in any MXCSR mode. Comes out in P; X, S and t are scratch.
static void sum_round_odd(Ctx *x, int L, int P, int X, int S, int t, bool dbl) {
    Cod *c = x->c;
    V(L, 1, 1, 0, 0x58, S, P, R(X), -1);         // S = P + X
    V(L, 1, 1, 0, 0x5c, t, S, R(P), -1);         // t = S - P
    V(L, 1, 1, 0, 0x5c, X, X, R(t), -1);         // X - t
    V(L, 1, 1, 0, 0x5c, t, S, R(t), -1);         // S - t
    V(L, 1, 1, 0, 0x5c, P, P, R(t), -1);         // P - (S - t)
    V(L, 1, 1, 0, 0x58, P, P, R(X), -1);         // P = error of the sum
    // an error with the opposite sign of S means S went past the exact value. In double the product could sink to zero: use only the sign
    if (dbl) { V(L, 1, 1, 0, 0x54, X, S, K(K_SIGN64), -1); V(L, 1, 1, 0, 0x57, X, X, R(P), -1); } else V(L, 1, 1, 0, 0x59, X, P, R(S), -1);
    V(L, 1, 1, 0, 0xc2, X, X, K(K_ZERO), 0x11);  // X = -1 (integer) in those lanes
    V(L, 1, 1, 0, 0xc2, P, P, K(K_ZERO), 0x0c);  // was there a remainder? (false for NaN)
    V(L, 1, 1, 0, 0x54, P, P, K(K_ONE64), -1);
    if (L) { HI(t, S); V(0, 1, 1, 0, 0xd4, S, S, R(X), -1); HI(X, X); V(0, 1, 1, 0, 0xd4, t, t, R(X), -1); JOIN(S, S, t); }
    else V(0, 1, 1, 0, 0xd4, S, S, R(X), -1);    // S goes one step back towards zero
    V(L, 1, 1, 0, 0x56, P, S, R(P), -1);         // and the remainder bit is glued on
}

// Diverts to the emulator when the condition holds (cc = jcc code) and writes the result to the destination otherwise.
static void finish_fma(Ctx *x, int cc, bool fl, int L, bool sd, int d, int res, uint8_t *before) {
    Cod *c = x->c;
    e1(c, 0x0f); e1(c, 0x80 | cc); uint8_t *detour = c->p; e4(c, 0);
    if (fl) restore_flags(x);
    if (sd) V(0, PP_F2, 1, 0, 0x10, d, d, R(res), -1); else V(L, 0, 1, 0, 0x28, d, 0, R(res), -1);
    e1(c, 0xe9); uint8_t *end_ = c->p; e4(c, 0);
    if (!c->bad) { int32_t v = c->p - (detour + 4); memcpy(detour, &v, 4); if (before) { v = c->p - (before + 4); memcpy(before, &v, 4); } }
    if (fl) restore_flags(x);
    slow(x);
    if (!c->bad) { int32_t v = c->p - (end_ + 4); memcpy(end_, &v, 4); }
}

// Exact double precision without FMA (Boldo and Melquiond, "Emulation of FMA and correctly rounded sums", 2008): Dekker product in two
// parts, two exact sums, the tail rounded to odd and a single final sum. Valid with the default rounding mode and away from the
// ends of the range; outside that (rare) the emulator does it.
static bool fma_double(Ctx *x, Op m1, Op m2, Op ad, bool negate, int k_ad, bool esc, int L, bool fl) {
    Cod *c = x->c; const uint8_t *T = x->t_x; int d = x->i->reg;
    int32_t b0 = x->cx->area_off + (int32_t)offsetof(Area, buf);
    Op bl = F(b0), mp = F(b0 + 32), mu = F(b0 + 64), my = F(b0 + 96);
    if (fl) save_flags(x);
    prefix(c, &(Op){.k = FS}); e1(c, 0x0f); e1(c, 0xae); e1(c, 0x1c); e1(c, 0x25); e4(c, x->cx->area_off + (int32_t)offsetof(Area, leftover));          // stmxcsr
    prefix(c, &(Op){.k = FS}); e1(c, 0xf7); e1(c, 0x04); e1(c, 0x25); e4(c, x->cx->area_off + (int32_t)offsetof(Area, leftover)); e4(c, 0xe040);          // rounding, FTZ or DAZ?
    e1(c, 0x0f); e1(c, 0x85); uint8_t *before = c->p; e4(c, 0);
#define P2(op, dst, a, o) V(L, 1, 1, 0, op, dst, a, o, -1)
    enum { MUL = 0x59, ADD = 0x58, SUB = 0x5c };
    int A, B, Y;
#define ENTER(dst, o, t) do { if ((o).k == REG && !esc) dst = (o).r; else { dst = t; if (!esc) V(L, 1, 1, 0, 0x10, dst, 0, o, -1); else V(0, PP_F3, 1, 0, 0x7e, dst, 0, o, -1); } } while (0)
    // scalar: vmovq clears the high lane; T5..T7 hold copies. Vector: only the memory operand needs a copy
    ENTER(A, m1, T[5]); ENTER(B, m2, T[esc ? 6 : 5]); ENTER(Y, ad, T[esc ? 7 : 5]);
    V(L, 1, 1, 0, 0x28, T[3], 0, R(Y), -1); if (k_ad) P2(0x57, T[3], T[3], K(k_ad)); V(L, 1, 1, 0, 0x29, T[3], 0, my, -1);
    P2(MUL, T[0], A, K(K_SPLIT)); P2(SUB, T[1], T[0], R(A)); P2(SUB, T[0], T[0], R(T[1])); P2(SUB, T[1], A, R(T[0]));      // a = T0 + T1
    P2(MUL, T[2], B, K(K_SPLIT)); P2(SUB, T[3], T[2], R(B)); P2(SUB, T[2], T[2], R(T[3])); P2(SUB, T[3], B, R(T[2]));      // b = T2 + T3
    P2(MUL, T[4], A, R(B)); V(L, 1, 1, 0, 0x29, T[3], 0, bl, -1);
    P2(MUL, T[3], T[1], R(T[3])); P2(MUL, T[1], T[1], R(T[2])); P2(MUL, T[2], T[0], R(T[2])); P2(MUL, T[0], T[0], bl);
    P2(SUB, T[2], T[2], R(T[4])); P2(ADD, T[2], T[2], R(T[0])); P2(ADD, T[2], T[2], R(T[1])); P2(ADD, T[2], T[2], R(T[3]));  // a*b = T4 + T2, exact
    if (negate) { P2(0x57, T[4], T[4], K(K_SIGN64)); P2(0x57, T[2], T[2], K(K_SIGN64)); }
    V(L, 1, 1, 0, 0x29, T[4], 0, mp, -1); V(L, 1, 1, 0, 0x29, T[2], 0, mu, -1); V(L, 1, 1, 0, 0x28, T[3], 0, my, -1);
    P2(ADD, T[0], T[3], R(T[2])); P2(SUB, T[1], T[0], R(T[3])); P2(SUB, T[2], T[2], R(T[1])); P2(SUB, T[1], T[0], R(T[1]));
    P2(SUB, T[3], T[3], R(T[1])); P2(ADD, T[3], T[3], R(T[2]));                                                              // y + tail = T0 + T3
    P2(ADD, T[1], T[4], R(T[0])); P2(SUB, T[2], T[1], R(T[4])); P2(SUB, T[0], T[0], R(T[2])); P2(SUB, T[2], T[1], R(T[2]));
    P2(SUB, T[4], T[4], R(T[2])); P2(ADD, T[4], T[4], R(T[0]));                                                              // p + T0 = T1 + T4
    sum_round_odd(x, L, T[3], T[4], T[0], T[2], true);
    P2(ADD, T[1], T[1], R(T[3]));
    // product already exact (zero tail, zero factors included): a single sum, which also gets the sign of zero right
    V(L, 1, 1, 0, 0x28, T[4], 0, mp, -1); P2(ADD, T[0], T[4], my);
    V(L, 1, 1, 0, 0x28, T[2], 0, mu, -1); V(L, 1, 1, 0, 0xc2, T[2], T[2], K(K_ZERO), 0); V(L, 1, 3, 0, 0x4b, T[1], T[1], R(T[0]), T[2] << 4);
    // outside the safe range: |p| < 2^-900 with no zero factor (the tail would be lost), or an infinite or NaN result
    P2(0x54, T[4], T[4], K(K_ABS64)); V(L, 1, 1, 0, 0xc2, T[4], T[4], K(K_TINY), 1);
    V(L, 1, 1, 0, 0xc2, T[2], A, K(K_ZERO), 4); P2(0x54, T[2], T[2], R(T[4])); V(L, 1, 1, 0, 0xc2, T[4], B, K(K_ZERO), 4); P2(0x54, T[2], T[2], R(T[4]));
    P2(0x54, T[0], T[1], K(K_ABS64)); V(L, 1, 1, 0, 0xc2, T[0], T[0], K(K_INF64), 5); P2(0x56, T[2], T[2], R(T[0]));
    V(L, 1, 2, 0, 0x17, T[2], 0, R(T[2]), -1);                                                                               // vptest
    finish_fma(x, 5, fl, L, esc, d, T[1], before);
    return true;
}

static bool fma_inline(Ctx *x) {
    Cod *c = x->c; const Insn *i = x->i; const uint8_t *T = x->t_x;
    int t = i->op & 15, ord = i->op >> 4, d = i->reg, a = i->vvvv, W = i->W;
    bool esc = t >= 8 && (t & 1); int L = esc ? 0 : i->L;
    Op b = rm_of(i, x->g);
    bool negate = t >= 12, sub = t == 10 || t == 11 || t >= 14;
    if (x->cx->fast_fma) {  // two roundings: the user gave up exactness
        int pe = esc ? (W ? PP_F2 : PP_F3) : W ? PP_66 : PP_NONE;
        if (t == 7) return false;
        if (ord == 9) V(L, pe, 1, 0, 0x59, T[0], d, b, -1); else if (ord == 10) V(L, pe, 1, 0, 0x59, T[0], a, R(d), -1); else V(L, pe, 1, 0, 0x59, T[0], a, b, -1);
        Op ad = ord == 9 ? R(a) : ord == 10 ? b : R(d);
        if (t == 6) { V(L, W ? PP_66 : PP_F2, 1, 0, 0xd0, d, T[0], ad, -1); return true; }  // vaddsub adds in the odd lanes
        if (negate) V(L, 0, 1, 0, 0x57, T[0], T[0], K(W ? K_SIGN64 : K_SIGN32), -1);
        if (esc) { V(0, pe, 1, 0, sub ? 0x5c : 0x58, T[0], T[0], ad, -1); V(0, pe, 1, 0, 0x10, d, d, R(T[0]), -1); }
        else V(L, pe, 1, 0, sub ? 0x5c : 0x58, d, T[0], ad, -1);
        return true;
    }
    // single precision: the product of two floats fits exactly in a double. A NaN result (rare) is recomputed by the emulator, which
    // knows the operand priority; this way the common path pays nothing for it.
    Op m1 = ord == 9 ? R(d) : R(a), m2 = ord == 9 ? b : ord == 10 ? R(d) : b, ad = ord == 9 ? R(a) : ord == 10 ? b : R(d);
    int P = T[0], X = T[1], S = T[2], t1 = T[3];
    bool fl = live_flags(x->cx->le, x->g + i->len, 40) != 0;
    if (W) return fma_double(x, m1, m2, ad, negate, t == 6 ? K_EVEN64 : t == 7 ? K_ODD64 : sub ? K_SIGN64 : 0, esc, L, fl);
    if (esc) {
        V(0, PP_F3, 1, 0, 0x5a, P, P, m1, -1); V(0, PP_F3, 1, 0, 0x7e, P, 0, R(P), -1);     // vcvtss2sd; vmovq clears the high lane
        V(0, PP_F3, 1, 0, 0x5a, X, X, m2, -1); V(0, PP_F2, 1, 0, 0x59, P, P, R(X), -1);
        V(0, PP_F3, 1, 0, 0x5a, X, X, ad, -1); V(0, PP_F3, 1, 0, 0x7e, X, 0, R(X), -1);
        if (negate) V(0, 1, 1, 0, 0x57, P, P, K(K_SIGN64), -1);
        if (sub) V(0, 1, 1, 0, 0x57, X, X, K(K_SIGN64), -1);
        sum_round_odd(x, 0, P, X, S, t1, false);
        V(0, PP_F2, 1, 0, 0x5a, P, d, R(P), -1);                                            // vcvtsd2ss P, d, P
    } else {
        int ks = t == 6 ? K_EVEN64 : t == 7 ? K_ODD64 : K_SIGN64;
        for (int h = L; h >= 0; h--) {  // high half first; the destination changes only at the end
#define DBL(dst, o) do { if ((o).k == REG) { if (h) { HI(dst, (o).r); V(1, 0, 1, 0, 0x5a, dst, 0, R(dst), -1); } else V(1, 0, 1, 0, 0x5a, dst, 0, o, -1); } \
                           else V(1, 0, 1, 0, 0x5a, dst, 0, more(o, 16 * h), -1); } while (0)
            DBL(P, m1); DBL(X, m2); V(1, 1, 1, 0, 0x59, P, P, R(X), -1); DBL(X, ad);
            if (negate) V(1, 1, 1, 0, 0x57, P, P, K(K_SIGN64), -1);
            if (sub || t < 8) V(1, 1, 1, 0, 0x57, X, X, K(ks), -1);
            sum_round_odd(x, 1, P, X, S, t1, false);
            V(1, 1, 1, 0, 0x5a, h ? T[4] : P, 0, R(P), -1);                                 // vcvtpd2ps
        }
        if (L) JOIN(P, P, T[4]);
    }
    if (fl) save_flags(x);
    if (esc) V(0, 0, 1, 0, 0x2e, P, 0, R(P), -1);                                           // vucomiss: PF = NaN
    else { V(L, 0, 1, 0, 0xc2, X, P, R(P), 3); V(L, 1, 2, 0, 0x17, X, 0, R(X), -1); }       // vcmpunordps; vptest: ZF = no NaN
    finish_fma(x, esc ? 10 : 5, fl, L, false, d, P, NULL);
    return true;
}

static int choose_gpr(unsigned in_use, int n, int *out) {
    static const uint8_t order_[] = {11, 10, 9, 8, 6, 7, 3, 14, 15, 13, 12, 0, 1, 2, 5};
    int k = 0;
    for (unsigned j = 0; j < sizeof order_ && k < n; j++) if (!(in_use >> order_[j] & 1)) out[k++] = order_[j];
    return k;
}

static void save_flags(Ctx *x) { Cod *c = x->c; save_gpr(c, AR(g[5]), 0); e1(c, 0x9f); e1(c, 0x0f); e1(c, 0x90); e1(c, 0xc0); save_gpr(c, AR(fl), 0); mov(c, 1, 0, AR(g[5])); if (!x->m->fl_on) x->m->fl_on = c->p - x->begin; }
static void restore_flags(Ctx *x) { Cod *c = x->c; x->m->fl_off = c->p - x->begin; save_gpr(c, AR(g[5]), 0); mov(c, 1, 0, AR(fl)); e1(c, 0x04); e1(c, 0x7f); e1(c, 0x9e); mov(c, 1, 0, AR(g[5])); }

// BMI1, BMI2, LZCNT, TZCNT and MOVBE. false = slow path
static bool integer(Ctx *x) {
    Cod *c = x->c; const Insn *i = x->i;
    int W = i->W, d = i->reg, v = i->vvvv, op = i->op, bits = W ? 64 : 32; bool mem = i->has_modrm && i->mod != 3;
    Op s = rm_of(i, x->g);
    unsigned us = 1u << 4 | 1u << d; if (!mem) us |= 1u << i->rm; if (i->base != 0xff) us |= 1u << i->base; if (i->index_ != 0xff) us |= 1u << i->index_;
    if (i->enc == ENC_VEX) us |= 1u << v;
    unsigned live = live_flags(x->cx->le, x->g + i->len, 40);
    int t[2] = {0};
#define TEMP(k, r) do { x->m->gpr[k] = (r); Op _o = F(x->cx->area_off + (int32_t)offsetof(Area, g) + 8 * (k)); save_gpr(c, _o, r); } while (0)
#define GIVE_BACK(k, r) mov(c, 1, r, F(x->cx->area_off + (int32_t)offsetof(Area, g) + 8 * (k)))
    if (i->enc == ENC_LEG && i->opmap == 2) {  // movbe
        if (i->p66 && !W) return false;
        if (op == 0xf0) { mov(c, W, d, s); e1(c, 0x40 | W << 3 | d >> 3); e1(c, 0x0f); e1(c, 0xc8 | (d & 7)); return true; }
        choose_gpr(us, 1, t); TEMP(0, t[0]); mov(c, W, t[0], R(d)); e1(c, 0x40 | W << 3 | t[0] >> 3); e1(c, 0x0f); e1(c, 0xc8 | (t[0] & 7));
        leg(c, W, 0, 0x89, t[0], s); GIVE_BACK(0, t[0]); return true;
    }
    if (i->enc == ENC_LEG) {  // lzcnt, tzcnt
        if (i->p66 && !W) return false;
        // a free destination serves as the result; the constant for the zero case goes in a borrowed register
        choose_gpr(us, 2, t); int r = t[0], z = t[1];
        TEMP(0, r); TEMP(1, z);
        bool lz = op == 0xbd;
        e1(c, 0x40 | z >> 3); e1(c, 0xb8 | (z & 7)); e4(c, lz ? 2 * bits - 1 : bits);     // mov z, value for the zero case
        leg(c, W, 1, op, r, s);                                                           // bsr/bsf
        leg(c, 0, 1, 0x44, r, R(z));                                                      // cmovz
        if (lz) grpi(c, 0, 0x83, 6, r, bits - 1); else if (live & F_ZF) leg(c, 0, 0, 0x85, r, R(r));
        if (live & F_CF) { leg(c, 0, 1, 0xba, 4, R(r)); e1(c, W ? 6 : 5); }              // bt r, 6|5: only the zero case has that bit
        mov(c, 0, d, R(r));
        if (z != d) GIVE_BACK(1, z);
        if (r != d) GIVE_BACK(0, r);
        return true;
    }
    if (i->opmap == 3) {  // rorx
        int n = i->imm & (bits - 1);
        mov(c, W, d, s);
        if (!n) return true;
        if (live & (F_CF | F_OF)) { save_flags(x); grpi(c, W, 0xc1, 1, d, n); restore_flags(x); } else grpi(c, W, 0xc1, 1, d, n);
        return true;
    }
    if (op == 0xf7 && i->pp != PP_NONE) {  // shlx sarx shrx
        int ext = i->pp == PP_66 ? 4 : i->pp == PP_F2 ? 5 : 7, w = d;
        bool saved_cx = v != 1, lent = d == 1 || d == v;
        us |= 2;
        if (lent) { choose_gpr(us, 1, t); w = t[0]; TEMP(0, w); }
        if (saved_cx) TEMP(1, 1);
        mov(c, W, w, s);
        if (saved_cx) mov(c, 0, 1, R(v));
        if (live) save_flags(x);
        grp(c, W, 0xd3, ext, w);
        if (live) restore_flags(x);
        if (saved_cx) GIVE_BACK(1, 1);
        if (lent) { mov(c, W, d, R(w)); GIVE_BACK(0, w); }
        return true;
    }
    if (op == 0xf6) {  // mulx: hi = reg, lo = vvvv, multiplicand in rdx
        TEMP(0, 0); TEMP(1, 2);
        mov(c, W, 0, s);
        if (live) { save_gpr(c, AR(g[6]), 0); e1(c, 0x9f); e1(c, 0x0f); e1(c, 0x90); e1(c, 0xc0); save_gpr(c, AR(fl), 0); mov(c, 1, 0, AR(g[6])); }
        grp(c, W, 0xf7, 4, 2);
        save_gpr(c, AR(g[2]), 0); save_gpr(c, AR(g[3]), 2);
        if (live) { mov(c, 1, 0, AR(fl)); e1(c, 0x04); e1(c, 0x7f); e1(c, 0x9e); }
        GIVE_BACK(0, 0); GIVE_BACK(1, 2);
        mov(c, W, v, AR(g[2])); mov(c, W, d, AR(g[3]));
        return true;
    }
    if (op == 0xf2) {  // andn d = ~v & s. not leaves the flags alone; and leaves exactly those andn defines
        int w = d; bool lent = mem || (!mem && d == i->rm);
        if (lent) { choose_gpr(us, 1, t); w = t[0]; TEMP(0, w); }
        if (mem) { mov(c, W, w, s); if (d != v) mov(c, 1, d, R(v)); grp(c, W, 0xf7, 2, d); leg(c, W, 0, 0x23, d, R(w)); GIVE_BACK(0, w); return true; }
        mov(c, W, w, R(v));
        grp(c, W, 0xf7, 2, w); leg(c, W, 0, 0x23, w, s);
        if (lent) { mov(c, W, d, R(w)); GIVE_BACK(0, w); }
        return true;
    }
    if (op == 0xf3) {  // blsr blsmsk blsi: destination in vvvv
        int g = i->reg & 7; d = v;
        us = 1u << 4 | 1u << d; if (!mem) us |= 1u << i->rm; if (i->base != 0xff) us |= 1u << i->base; if (i->index_ != 0xff) us |= 1u << i->index_;
        choose_gpr(us, 1, t); int w = t[0], source;
        TEMP(0, w);
        bool cf = live & F_CF;
        if (mem) { mov(c, W, d, s); source = d; } else source = i->rm;
        if (g == 3) { mov(c, W, w, R(source)); grp(c, W, 0xf7, 3, w); } else lea1(c, W, w, source);
        // CF is set with a jump and stc, never with bt: bt leaves SF and OF undefined, and here they must be those of the result
        if (cf && g != 3) {  // blsr, blsmsk: CF = (source == 0)
            leg(c, W, 0, 0x85, source, R(source)); e1(c, 0x75); uint8_t *a = c->p; e1(c, 0);                                 // test source, source; jnz a
            leg(c, W, 0, g == 2 ? 0x33 : 0x23, w, R(source)); e1(c, 0xf9); e1(c, 0xeb); uint8_t *b = c->p; e1(c, 0);         // operation; stc; jmp b
            if (!c->bad) *a = c->p - a - 1;
            leg(c, W, 0, g == 2 ? 0x33 : 0x23, w, R(source)); if (!c->bad) *b = c->p - b - 1;                                // a: operation; b:
        } else {
            leg(c, W, 0, g == 2 ? 0x33 : 0x23, w, R(source));
            if (cf) { e1(c, 0x74); e1(c, 1); e1(c, 0xf9); }                                                                  // blsi: CF = (result != 0): jz +1; stc
        }
        mov(c, W, d, R(w)); if (w != d) GIVE_BACK(0, w);
        return true;
    }
    if (op == 0xf5 && i->pp == PP_NONE) {  // bzhi d = s & ((1 << v[7:0]) - 1)
        us |= 2; choose_gpr(us, 1, t); int w = t[0];
        TEMP(0, w); TEMP(1, 1);
        // w = operand, before touching rcx
        mov(c, W, w, s);
        save_gpr(c, AR(g[2]), w);
        e1(c, 0x40 | v >> 3); e1(c, 0x0f); e1(c, 0xb6); e1(c, 0xc8 | (v & 7));               // movzx ecx, v8
        e1(c, 0x40 | W << 3 | w >> 3); e1(c, 0xc7); e1(c, 0xc0 | (w & 7)); e4(c, ~0u);        // mov w, -1
        grp(c, W, 0xd3, 4, w); grp(c, W, 0xf7, 2, w);                                         // w = ~(-1 << cl)
        leg(c, W, 0, 0x23, w, AR(g[2]));
        grpi(c, 0, 0x83, 7, 1, bits);                                                         // cmp ecx, bits
        leg(c, W, 1, 0x43, w, AR(g[2]));                                                      // cmovae w, operand
        if (live & F_CF) { e1(c, 0x0f); e1(c, 0x93); e1(c, 0xc1); }                          // setae cl
        if (live) leg(c, W, 0, 0x85, w, R(w));
        if (live & F_CF) { e1(c, 0xe3); e1(c, 1); e1(c, 0xf9); }                             // jrcxz +1; stc (bt would leave SF and OF undefined)
        GIVE_BACK(1, 1); mov(c, W, d, R(w)); if (w != d) GIVE_BACK(0, w);
        return true;
    }
    return false;  // pdep, pext, bextr
}

static bool gather_inline(Ctx *x) {
    Cod *c = x->c; const Insn *i = x->i;
    bool idx64 = i->op & 1; int n = i->W ? 8 : 4, cont = (i->L ? 32 : 16) / (idx64 || i->W ? 8 : 4), useful = cont * n;
    unsigned us = 1u << 4; if (i->base != 0xff) us |= 1u << i->base;
    int t[1]; choose_gpr(us, 1, t); int r = t[0];
    bool fl = live_flags(x->cx->le, x->g + i->len, 40) != 0;
    int32_t b0 = x->cx->area_off + (int32_t)offsetof(Area, buf);
    TEMP(0, r);
    if (fl) save_flags(x);
    V(1, 0, 1, 0, 0x11, i->index_, 0, F(b0), -1); V(1, 0, 1, 0, 0x11, i->vvvv, 0, F(b0 + 32), -1); V(1, 0, 1, 0, 0x11, i->reg, 0, F(b0 + 64), -1);
    for (int k = 0; k < cont; k++) {
        prefix(c, &(Op){.k = FS}); e1(c, 0xf6); e1(c, 0x04); e1(c, 0x25); e4(c, b0 + 32 + k * n + n - 1); e1(c, 0x80);  // test byte [mask], 0x80
        e1(c, 0x74); uint8_t *skip_ = c->p; e1(c, 0);
        if (idx64) mov(c, 1, r, F(b0 + 8 * k)); else leg(c, 1, 0, 0x63, r, F(b0 + 4 * k));  // movsxd
        Op m = {.k = MEM, .seg = i->seg, .a32 = i->a32, .base = i->base, .ind = r, .esc = i->scale_, .disp = i->disp};
        leg(c, i->W, 0, 0x8b, r, m); leg(c, i->W, 0, 0x89, r, F(b0 + 64 + k * n));
        if (!c->bad) *skip_ = c->p - skip_ - 1;
    }
    if (useful == 32) V(1, 0, 1, 0, 0x10, i->reg, 0, F(b0 + 64), -1);
    else if (useful == 16) V(0, 0, 1, 0, 0x10, i->reg, 0, F(b0 + 64), -1);
    else V(0, PP_F3, 1, 0, 0x7e, i->reg, 0, F(b0 + 64), -1);  // vmovq: 64 useful bits, zero elsewhere
    V(0, 0, 1, 0, 0x57, i->vvvv, i->vvvv, R(i->vvvv), -1);
    if (fl) restore_flags(x);
    GIVE_BACK(0, r);
    return true;
}

static void one(Ctx *x) {
    const Insn *i = x->i; Cod *c = x->c; uint8_t *first_ = c->p;
    bool ok;
    if (x->cx->slow_only) ok = false;
    else if (i->enc == ENC_LEG || (i->opmap == 2 && i->op >= 0xf2 && i->op <= 0xf7) || (i->opmap == 3 && i->op == 0xf0)) ok = integer(x);
    else if (i->opmap == 2 && i->op >= 0x90 && i->op <= 0x93) ok = gather_inline(x);
    else if (i->opmap == 2 && i->op >= 0x96) ok = fma_inline(x);
    else ok = wants_exec(x->cx, i) >= 0 && vector(x);
    if (!ok) { c->p = first_; memset(x->m->gpr, 0xff, 4); slow(x); }
}

// ---------------------------------------------------------------- trace
typedef struct { Insn i; uint8_t b[16]; int32_t off; uint8_t cl; int16_t internal_; } Item;  // internal: index of the target inside the trace

static int find(const Item *it, int n, int32_t off) { for (int k = 0; k < n; k++) if (it[k].off == off) return k; return -1; }

static int request_trace(const Context *cx, const Item *it, int n, unsigned *free_regs) {
    int k = 0; unsigned u = 0;
    for (int j = 0; j < n; j++) {
        u |= uses_xmm(&it[j].i);
        if (it[j].cl == C_V3) { int p = wants_exec(cx, &it[j].i); if (p > k) k = p; }
    }
    *free_regs = ~u & 0xffff;
    return k;
}

bool translate(const Context *cx, const uint8_t *guest, Cod *c, Trace *t, Mark *marks) {
    static Item it[MAX_INS];  // one trace at a time: the caller holds the lock
    int n = 0, last_ = -1, back = -1, jumps = 0; int32_t off = 0; bool finish = false;
    while (n < cx->limit && off < 2000) {
        Item *p = &it[n]; int q = cx->le(guest + off, p->b, 15);
        if (!decode(p->b, q, &p->i)) break;
        p->off = off; p->internal_ = -1; p->cl = klass(&p->i);
        if (p->cl == C_STOP || ((p->cl == C_JCC || p->cl == C_JMP) && ++jumps > MAX_EXITS)) break;
        if (p->cl == C_COPY && p->i.enc == ENC_LEG && p->i.opmap == 1 && (p->i.op == 0xbc || p->i.op == 0xbd) && p->i.pF3) break;
        off += p->i.len; n++;
        if (p->cl == C_V3) last_ = n - 1;
        if (p->cl == C_JCC || p->cl == C_JMP) {
            int32_t target = off + p->i.imm;
            if (target >= 0 && target < off) p->internal_ = find(it, n, target);
            if (p->internal_ >= 0) { back = n - 1; finish = true; break; }
            if (p->cl == C_JCC && target < 0 && target > -1024) { back = n - 1; break; }
            if (p->cl == C_JMP) { if (target < 0 && target > -1024) back = n - 1; break; }
        }
    }
    if (last_ < 0) return false;
    int cut = last_ + 1, extra = 0; int32_t head = 0;
    if (back >= last_ && finish) cut = back + 1;
    else if (back >= last_) {
        // loop whose head comes before guest: also translate [head, guest) and close the circle in here
        head = it[back].off + it[back].i.len + it[back].i.imm;
        int32_t o = head; int m = back + 1;
        while (o < 0 && m < MAX_INS) {
            Item *p = &it[m]; int q = cx->le(guest + o, p->b, 15);
            if (!decode(p->b, q, &p->i)) break;
            p->off = o; p->internal_ = -1; p->cl = klass(&p->i);
            if (p->cl == C_STOP || p->cl == C_JMP || (p->cl == C_JCC && ++jumps > MAX_EXITS)) break;
            o += p->i.len; m++;
        }
        if (o == 0 && m < MAX_INS) { it[back].internal_ = back + 1; cut = back + 1; extra = m - cut; }
    }
    unsigned free_regs; int k = request_trace(cx, it, cut + extra, &free_regs);
    if (extra && __builtin_popcount(free_regs) < k) { extra = 0; it[back].internal_ = -1; cut = last_ + 1; k = request_trace(cx, it, cut, &free_regs); }
    while (cut > 1 && __builtin_popcount(free_regs) < k) {
        do cut--; while (cut > 1 && it[cut - 1].cl != C_V3);
        k = request_trace(cx, it, cut, &free_regs);
    }
    // an internal target left out by the cut becomes an ordinary exit
    for (int j = 0; j < cut + extra; j++) if (it[j].internal_ >= cut + extra) it[j].internal_ = -1;
    memset(t, 0, sizeof *t);
    t->guest = guest; t->host = c->p; t->m = marks; t->n_x = k;
    for (int r = 15, j = 0; r >= 0 && j < k; r--) if (free_regs >> r & 1) t->x[j++] = r;
    Ctx x = {.cx = cx, .c = c, .t_x = t->x, .n_x = k};
#define SAVE() for (int j = 0; j < k; j++) V(1, 0, 1, 0, 0x11, t->x[j], 0, F(cx->area_off + (int32_t)offsetof(Area, x) + 32 * j), -1)
#define BACK() for (int j = 0; j < k; j++) V(1, 0, 1, 0, 0x10, t->x[j], 0, F(cx->area_off + (int32_t)offsetof(Area, x) + 32 * j), -1)
    SAVE();
    struct { uint8_t *where; const uint8_t *target; } out[MAX_EXITS]; int ns = 0;
    uint8_t *host[MAX_INS]; struct { uint8_t *where; int target; } jump[MAX_EXITS]; int nj = 0;
    int total = cut + extra;
    for (int j = 0; j < total; j++) {
        Item *p = &it[j]; const uint8_t *g = guest + p->off;
        if (extra && j == cut) {  // leaves the first range: the fall-through of the backward jump
            BACK(); jmp(c, guest + it[cut - 1].off + it[cut - 1].i.len);
        }
        host[j] = c->p;
        marks[j] = (Mark){.host = c->p - t->host, .guest = p->off, .gpr = {0xff, 0xff, 0xff, 0xff}};
        x.m = &marks[j]; x.g = g; x.i = &p->i; x.begin = c->p;
        if (p->cl == C_COPY) copy_(c, p->b, &p->i, g);
        else if (p->cl == C_V3) one(&x);
        else {
            const uint8_t *target = g + p->i.len + p->i.imm;
            if (nj >= MAX_EXITS || ns >= MAX_EXITS) return false;
            if (p->cl == C_JCC) { e1(c, 0x0f); e1(c, 0x80 | (p->i.op & 15)); } else e1(c, 0xe9);
            if (p->internal_ >= 0) { jump[nj].where = c->p; jump[nj++].target = p->internal_; } else { out[ns].where = c->p; out[ns++].target = target; }
            e4(c, 0);
        }
        if (c->bad) return false;
    }
    marks[total] = (Mark){.host = c->p - t->host, .guest = 0};
    if (extra) jmp(c, host[0]);                       // closes the loop: the range of the head ends at guest
    else if (it[cut - 1].cl != C_JMP) { BACK(); jmp(c, guest + it[cut - 1].off + it[cut - 1].i.len); }
    for (int j = 0; j < ns; j++) {
        if (c->bad) return false;
        int32_t d = c->p - (out[j].where + 4); memcpy(out[j].where, &d, 4);
        BACK(); jmp(c, out[j].target);
    }
    for (int j = 0; j < nj; j++) { int32_t d = host[jump[j].target] - (jump[j].where + 4); memcpy(jump[j].where, &d, 4); }
    int cov = it[cut - 1].off + it[cut - 1].i.len; t->covers = cov > 255 ? 255 : cov;
    t->n = total; t->host_end = c->p; t->delta_h = head; t->loop_ = nj > 0;
    return !c->bad;
}

void build_consts(uint8_t *k, const void *gate) {
    memset(k, 0, K_SIZE);
    for (int j = 0; j < 8; j++) { uint32_t v = 4, s = 1u << 31; memcpy(k + K_FOUR + 4 * j, &v, 4); memcpy(k + K_SIGN32 + 4 * j, &s, 4); }
    memcpy(k + K_GATE, &gate, 8);
    for (int j = 0; j < 4; j++) {
        uint64_t um = 1, s = 1ull << 63;
        memcpy(k + K_ONE64 + 8 * j, &um, 8); memcpy(k + K_SIGN64 + 8 * j, &s, 8);
        memcpy(k + (j & 1 ? K_ODD64 : K_EVEN64) + 8 * j, &s, 8);
        double split = 134217729.0, tiny = 0x1p-900, inf = __builtin_inf(); uint64_t module_ = ~0ull >> 1;
        memcpy(k + K_SPLIT + 8 * j, &split, 8); memcpy(k + K_TINY + 8 * j, &tiny, 8); memcpy(k + K_INF64 + 8 * j, &inf, 8); memcpy(k + K_ABS64 + 8 * j, &module_, 8);
    }
}
