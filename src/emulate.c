// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// emulate.c: C semantics of the AVX2, FMA3, BMI1, BMI2, LZCNT, TZCNT and MOVBE instructions.
// It is the slow path (it handles any operand form) and also the reference for the fast translator.
#include "ponte.h"
#include <math.h>
#include <string.h>

static uint64_t seg_base(uint8_t seg) {
    uint64_t v = 0;
    if (seg == 0x64) __asm__("rdfsbase %0" : "=r"(v));
    else if (seg == 0x65) __asm__("rdgsbase %0" : "=r"(v));
    return v;
}

static uint8_t *address(const State *e, const Insn *i) {
    uint64_t a = (int64_t)i->disp;
    if (i->riprel) a += e->rip + i->len;
    if (i->base != 0xff) a += e->g[i->base];
    if (i->index_ != 0xff) a += e->g[i->index_] << i->scale_;
    if (i->a32) a = (uint32_t)a;
    return (uint8_t *)(a + seg_base(i->seg));
}

// vector r/m operand of n bytes (the rest stays zero)
static Ymm read_rm(const State *e, const Insn *i, int n) {
    Ymm v; memset(&v, 0, sizeof v);
    if (i->mod == 3) memcpy(&v, &e->y[i->rm], n); else memcpy(&v, address(e, i), n);
    return v;
}

static uint64_t read_gpr_rm(const State *e, const Insn *i, int n) {
    uint64_t v = 0;
    if (i->mod == 3) v = e->g[i->rm]; else memcpy(&v, address(e, i), n);
    return n == 8 ? v : n == 4 ? (uint32_t)v : (uint16_t)v;
}

static void store_gpr(State *e, int r, uint64_t v, int n) {
    if (n == 8) e->g[r] = v; else if (n == 4) e->g[r] = (uint32_t)v; else e->g[r] = (e->g[r] & ~0xffffull) | (v & 0xffff);
}

static void store_y(State *e, int r, const Ymm *v, int L) {
    e->y[r] = *v;
    if (!L) e->y[r].q[2] = e->y[r].q[3] = 0;
}

static void put_flags(State *e, uint64_t bitmask, uint64_t v) { e->flags = (e->flags & ~bitmask) | (v & bitmask); }

static int satsb(int v) { return v > 127 ? 127 : v < -128 ? -128 : v; }
static int satsw(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static int satub(int v) { return v > 255 ? 255 : v < 0 ? 0 : v; }
static int satuw(int v) { return v > 65535 ? 65535 : v < 0 ? 0 : v; }

#define ALL(k, n) for (int k = 0; k < (n); k++)
#define LANES(f) for (int f = 0; f < 32; f += 16)  // 128-bit lanes

// FTZ and DAZ from MXCSR: glibc's fma() does its arithmetic internally and does not apply them by itself
static double zero64(double v, uint32_t enable) { uint64_t u; memcpy(&u, &v, 8); if (enable && !(u >> 52 & 0x7ff)) { u &= 1ull << 63; memcpy(&v, &u, 8); } return v; }
static float zero32(float v, uint32_t enable) { uint32_t u; memcpy(&u, &v, 4); if (enable && !(u >> 23 & 0xff)) { u &= 1u << 31; memcpy(&v, &u, 4); } return v; }

// With FTZ, "tiny" is decided after rounding with unbounded exponent: the smallest normal may have come from below. Redo it scaled.
static double min_normal64(double res, double m1, double m2, double ad) {
    if (fabs(res) != 0x1p-1022) return res;
    double g = fabs(m1) < fabs(m2) ? fma(m1 * 0x1p200, m2, ad * 0x1p200) : fma(m1, m2 * 0x1p200, ad * 0x1p200);
    return fabs(g) < 0x1p-822 ? copysign(0.0, res) : res;
}
static float min_normal32(float res, float m1, float m2, float ad) {
    if (fabsf(res) != 0x1p-126f) return res;
    float g = fabsf(m1) < fabsf(m2) ? fmaf(m1 * 0x1p60f, m2, ad * 0x1p60f) : fmaf(m1, m2 * 0x1p60f, ad * 0x1p60f);
    return fabsf(g) < 0x1p-66f ? copysignf(0.0f, res) : res;
}

static bool fma3(State *e, const Insn *i) {
    uint32_t daz = e->mxcsr & 0x40, ftz = (e->mxcsr & 0x8000) && (e->mxcsr & 0x800), clean = e->mxcsr & ~0x8040u;
    int ord = i->op >> 4, t = i->op & 15;  // 9x = 132, Ax = 213, Bx = 231
    if (t < 6) return false;
    bool scalar = t >= 8 && (t & 1);
    int n = i->W ? 8 : 4, bytes = scalar ? n : i->L ? 32 : 16;
    Ymm x1 = e->y[i->reg], x2 = e->y[i->vvvv], x3 = read_rm(e, i, bytes), r = x1;  // the read may fault: nothing is changed before it
    if (daz || ftz) __asm__ volatile("vldmxcsr %0" :: "m"(clean));
    // fmaddsub (6) adds in the odd lanes; fmsubadd (7) adds in the even ones
    bool negate_product = t >= 12, sub = (t >= 10 && t <= 11) || t >= 14;
    ALL(k, bytes / n) {
        bool s = t == 6 ? !(k & 1) : t == 7 ? (k & 1) : sub;
        if (i->W) {
            double a = zero64(x1.lf[k], daz), b = zero64(x2.lf[k], daz), c = zero64(x3.lf[k], daz), m1, m2, ad;
            if (ord == 9) m1 = a, m2 = c, ad = b; else if (ord == 10) m1 = b, m2 = a, ad = c; else m1 = b, m2 = c, ad = a;
            uint64_t u; 
            if (negate_product) { memcpy(&u, &m1, 8); if (m1 == m1) u ^= 1ull << 63; memcpy(&m1, &u, 8); }
            if (s) { memcpy(&u, &ad, 8); if (ad == ad) u ^= 1ull << 63; memcpy(&ad, &u, 8); }
            // Intel's NaN propagation: the first NaN operand in the order x1, x2, x3 of the multiplication, quieted
            double res;
            if (m1 != m1 || m2 != m2 || ad != ad) {
                double p = ord == 9 ? (a != a ? a : c != c ? c : b) : ord == 10 ? (b != b ? b : a != a ? a : c) : (b != b ? b : c != c ? c : a);
                memcpy(&u, &p, 8); u |= 1ull << 51; memcpy(&res, &u, 8);
            } else {
                res = fma(m1, m2, ad);
                if (res != res) { u = 0xfff8000000000000ull; memcpy(&res, &u, 8); }
            }
            r.lf[k] = ftz ? zero64(min_normal64(res, m1, m2, ad), 1) : res;
        } else {
            float a = zero32(x1.f[k], daz), b = zero32(x2.f[k], daz), c = zero32(x3.f[k], daz), m1, m2, ad;
            if (ord == 9) m1 = a, m2 = c, ad = b; else if (ord == 10) m1 = b, m2 = a, ad = c; else m1 = b, m2 = c, ad = a;
            uint32_t u;
            if (negate_product) { memcpy(&u, &m1, 4); if (m1 == m1) u ^= 1u << 31; memcpy(&m1, &u, 4); }
            if (s) { memcpy(&u, &ad, 4); if (ad == ad) u ^= 1u << 31; memcpy(&ad, &u, 4); }
            float res;
            if (m1 != m1 || m2 != m2 || ad != ad) {
                float p = ord == 9 ? (a != a ? a : c != c ? c : b) : ord == 10 ? (b != b ? b : a != a ? a : c) : (b != b ? b : c != c ? c : a);
                memcpy(&u, &p, 4); u |= 1u << 22; memcpy(&res, &u, 4);
            } else {
                res = fmaf(m1, m2, ad);
                if (res != res) { u = 0xffc00000u; memcpy(&res, &u, 4); }
            }
            r.f[k] = ftz ? zero32(min_normal32(res, m1, m2, ad), 1) : res;
        }
    }
    if (daz || ftz) __asm__ volatile("vldmxcsr %0" :: "m"(e->mxcsr));
    store_y(e, i->reg, &r, scalar ? 0 : i->L);
    return true;
}

static bool gather(State *e, const Insn *i) {  // vpgather and vgather
    bool idx64 = i->op & 1; int n = i->W ? 8 : 4, L = i->L;
    int cont = (L ? 32 : 16) / (idx64 || i->W ? 8 : 4);
    Ymm d = e->y[i->reg], m = e->y[i->vvvv], x = e->y[i->index_];
    uint64_t b = (int64_t)i->disp + (i->base != 0xff ? e->g[i->base] : 0);
    uint64_t s = seg_base(i->seg);
    ALL(k, cont) {
        bool active = n == 8 ? m.q[k] >> 63 : m.d[k] >> 31;
        if (!active) continue;
        uint64_t a = b + ((uint64_t)(idx64 ? x.sq[k] : (int64_t)x.sd[k]) << i->scale_);
        if (i->a32) a = (uint32_t)a;
        memcpy(d.b + k * n, (void *)(a + s), n);
    }
    int useful = cont * n;
    memset(d.b + useful, 0, 32 - useful);
    memset(&m, 0, sizeof m);
    e->y[i->reg] = d; e->y[i->vvvv] = m;
    return true;
}

static bool bmi(State *e, const Insn *i) {
    int n = i->W ? 8 : 4, bits = n * 8;
    uint64_t mask_ = n == 8 ? ~0ull : 0xffffffffull;
    if (i->opmap == 3) {  // rorx
        uint64_t v = read_gpr_rm(e, i, n); int c = i->imm & (bits - 1);
        if (c) v = (v >> c | v << (bits - c)) & mask_;
        store_gpr(e, i->reg, v, n); return true;
    }
    uint64_t s = read_gpr_rm(e, i, n), v = e->g[i->vvvv] & mask_, r, f = 0;
    switch (i->op) {
    case 0xf2: r = ~v & s; break;  // andn
    case 0xf3:
        switch (i->reg & 7) {
        case 1: r = s & (s - 1) & mask_; if (!s) f |= F_CF; break;
        case 2: r = (s ^ (s - 1)) & mask_; if (!s) f |= F_CF; break;
        case 3: r = s & -s & mask_; if (s) f |= F_CF; break;
        default: return false;
        }
        if (!r) f |= F_ZF;
        if (r >> (bits - 1)) f |= F_SF;
        if ((i->reg & 7) == 2) f &= ~(uint64_t)F_ZF;
        put_flags(e, F_CF | F_ZF | F_SF | F_OF, f); store_gpr(e, i->vvvv, r, n); return true;
    case 0xf5:
        if (i->pp == PP_NONE) {  // bzhi
            int c = v & 0xff; r = c < bits ? s & ((1ull << c) - 1) : s; if (c > bits - 1) f |= F_CF; break;
        }
        r = 0;
        if (i->pp == PP_F3) { int k = 0; for (uint64_t m = s; m; m &= m - 1, k++) if (v & m & -m) r |= 1ull << k; }  // pext
        else { int k = 0; for (uint64_t m = s; m; m &= m - 1, k++) if (v >> k & 1) r |= m & -m; }  // pdep
        store_gpr(e, i->reg, r, n); return true;
    case 0xf6: {  // mulx
        uint64_t hi, lo;
        if (n == 8) { unsigned __int128 p = (unsigned __int128)e->g[2] * s; lo = p; hi = p >> 64; }
        else { uint64_t p = (uint64_t)(uint32_t)e->g[2] * s; lo = (uint32_t)p; hi = p >> 32; }
        store_gpr(e, i->vvvv, lo, n); store_gpr(e, i->reg, hi, n); return true;
    }
    case 0xf7:
        if (i->pp == PP_NONE) {  // bextr
            int c = v & 0xff, l = v >> 8 & 0xff;
            r = c < bits ? s >> c : 0; if (l < bits) r &= (1ull << l) - 1;
            put_flags(e, F_CF | F_ZF | F_OF, r ? 0 : F_ZF); store_gpr(e, i->reg, r, n); return true;
        }
        v &= bits - 1;
        if (i->pp == PP_66) r = s << v; else if (i->pp == PP_F2) r = s >> v;
        else r = n == 8 ? (uint64_t)((int64_t)s >> v) : (uint32_t)((int32_t)s >> v);
        store_gpr(e, i->reg, r & mask_, n); return true;
    default: return false;
    }
    if (!r) f |= F_ZF;
    if (r >> (bits - 1)) f |= F_SF;
    put_flags(e, F_CF | F_ZF | F_SF | F_OF, f); store_gpr(e, i->reg, r, n);
    return true;
}

static bool legacy(State *e, const Insn *i) {
    if (i->opmap == 2) {  // movbe
        int n = i->W ? 8 : i->p66 ? 2 : 4; uint64_t v = 0;
        if (i->op == 0xf0) {
            memcpy(&v, address(e, i), n);
            v = n == 8 ? __builtin_bswap64(v) : n == 4 ? __builtin_bswap32(v) : __builtin_bswap16(v);
            store_gpr(e, i->reg, v, n);
        } else {
            v = e->g[i->reg];
            v = n == 8 ? __builtin_bswap64(v) : n == 4 ? __builtin_bswap32(v) : __builtin_bswap16(v);
            memcpy(address(e, i), &v, n);
        }
        return true;
    }
    int n = i->W ? 8 : i->p66 ? 2 : 4, bits = n * 8;
    uint64_t s = read_gpr_rm(e, i, n), r;
    if (i->op == 0xbd) r = s ? __builtin_clzll(s) - (64 - bits) : bits; else r = s ? __builtin_ctzll(s) : bits;
    put_flags(e, F_CF | F_ZF, (s ? 0 : F_CF) | (r ? 0 : F_ZF));
    store_gpr(e, i->reg, r, n);
    return true;
}

bool is_v3(const Insn *i) {
    if (!i->len) return false;
    if (i->enc == ENC_LEG) {
        if (i->opmap == 2 && (i->op == 0xf0 || i->op == 0xf1)) return !i->pF2 && !i->pF3 && i->mod != 3;
        return i->opmap == 1 && (i->op == 0xbc || i->op == 0xbd) && i->pF3;
    }
    if (i->enc != ENC_VEX) return false;
    int op = i->op;
    if (i->opmap == 1) {
        if (!i->L) return false;
        if (i->pp == PP_66)
            return (op >= 0x60 && op <= 0x6d) || (op >= 0x70 && op <= 0x76) || (op >= 0xd1 && op <= 0xd5) || (op >= 0xd7 && op <= 0xe5) ||
                   (op >= 0xe8 && op <= 0xef) || (op >= 0xf1 && op <= 0xf6) || (op >= 0xf8 && op <= 0xfe);
        return op == 0x70 && (i->pp == PP_F3 || i->pp == PP_F2);
    }
    if (i->opmap == 2) {
        if (op >= 0xf2 && op <= 0xf7) {
            if (i->L) return false;
            if (op == 0xf2) return i->pp == PP_NONE;
            if (op == 0xf3) return i->pp == PP_NONE && (i->reg & 7) >= 1 && (i->reg & 7) <= 3;
            if (op == 0xf5) return i->pp != PP_66;
            if (op == 0xf6) return i->pp == PP_F2;
            return op == 0xf7;
        }
        if (i->pp != PP_66) return false;
        if (op >= 0x96 && op <= 0xbf) return (op & 15) >= 6 && !((op & 15) >= 8 && (op & 1) && i->L && 0);
        if (op == 0x18) return i->mod == 3 && !i->W;
        if (op == 0x19) return i->mod == 3 && i->L && !i->W;
        if (op >= 0x90 && op <= 0x93) return i->has_sib;
        if (op == 0x8c || op == 0x8e) return i->mod != 3;
        if (op == 0x58 || op == 0x59 || op == 0x78 || op == 0x79) return !i->W;
        if (op == 0x5a) return i->L && i->mod != 3 && !i->W;
        if (op == 0x45 || op == 0x47) return true;
        if (op == 0x46) return !i->W;
        if (!i->L) return false;
        if (op == 0x16 || op == 0x36) return !i->W;
        if (op == 0x2a) return i->mod != 3;
        return op <= 0x0b || (op >= 0x1c && op <= 0x1e) || (op >= 0x20 && op <= 0x25) || op == 0x28 || op == 0x29 || op == 0x2b ||
               (op >= 0x30 && op <= 0x35) || (op >= 0x37 && op <= 0x40);
    }
    if (op == 0xf0) return i->pp == PP_F2 && !i->L;
    if (i->pp != PP_66) return false;
    if (op == 0x02) return !i->W;
    if (!i->L) return false;
    return ((op == 0x00 || op == 0x01) && i->W) || op == 0x0e || op == 0x0f || op == 0x42 || (op == 0x4c && !i->W) ||
           ((op == 0x38 || op == 0x39 || op == 0x46) && !i->W);
}

bool emulate(State *e, const Insn *i) {
    if (!is_v3(i)) return false;
    if (i->enc == ENC_LEG) return legacy(e, i);
    int op = i->op, L = i->L, N = L ? 32 : 16;
    if ((i->opmap == 2 && op >= 0xf2 && op <= 0xf7) || (i->opmap == 3 && op == 0xf0)) return bmi(e, i);
    if (i->opmap == 2 && op >= 0x96 && op <= 0xbf) return fma3(e, i);
    if (i->opmap == 2 && op >= 0x90 && op <= 0x93) return gather(e, i);
    Ymm a = e->y[i->vvvv], b, r; memset(&r, 0, sizeof r);
    uint8_t im = i->imm;
    if (i->opmap == 1) {
        if (op >= 0x71 && op <= 0x73) {  // shifts by immediate: destination in vvvv
            b = e->y[i->rm]; int g = i->reg & 7, n = im;
            if (op == 0x71) ALL(k, 16) r.w[k] = g == 2 ? (n > 15 ? 0 : b.w[k] >> n) : g == 4 ? b.sw[k] >> (n > 15 ? 15 : n) : g == 6 ? (n > 15 ? 0 : b.w[k] << n) : 0;
            else if (op == 0x72) ALL(k, 8) r.d[k] = g == 2 ? (n > 31 ? 0 : b.d[k] >> n) : g == 4 ? (uint32_t)(b.sd[k] >> (n > 31 ? 31 : n)) : g == 6 ? (n > 31 ? 0 : b.d[k] << n) : 0;
            else if (g == 2 || g == 6) ALL(k, 4) r.q[k] = n > 63 ? 0 : g == 2 ? b.q[k] >> n : b.q[k] << n;
            else { if (n > 15) n = 16; LANES(f) ALL(k, 16) { int o = g == 3 ? k + n : k - n; r.b[f + k] = o >= 0 && o < 16 ? b.b[f + o] : 0; } }
            store_y(e, i->vvvv, &r, 1); return true;
        }
        if ((op >= 0xd1 && op <= 0xd3) || op == 0xe1 || op == 0xe2 || (op >= 0xf1 && op <= 0xf3)) {  // count in an xmm/m128
            b = read_rm(e, i, 16); uint64_t n = b.q[0];
            switch (op) {
            case 0xd1: ALL(k, 16) r.w[k] = n > 15 ? 0 : a.w[k] >> n; break;
            case 0xd2: ALL(k, 8) r.d[k] = n > 31 ? 0 : a.d[k] >> n; break;
            case 0xd3: ALL(k, 4) r.q[k] = n > 63 ? 0 : a.q[k] >> n; break;
            case 0xe1: ALL(k, 16) r.sw[k] = a.sw[k] >> (n > 15 ? 15 : n); break;
            case 0xe2: ALL(k, 8) r.sd[k] = a.sd[k] >> (n > 31 ? 31 : n); break;
            case 0xf1: ALL(k, 16) r.w[k] = n > 15 ? 0 : a.w[k] << n; break;
            case 0xf2: ALL(k, 8) r.d[k] = n > 31 ? 0 : a.d[k] << n; break;
            case 0xf3: ALL(k, 4) r.q[k] = n > 63 ? 0 : a.q[k] << n; break;
            }
            store_y(e, i->reg, &r, 1); return true;
        }
        if (op == 0xd7) { b = e->y[i->rm]; uint32_t m = 0; ALL(k, 32) m |= (uint32_t)(b.b[k] >> 7) << k; e->g[i->reg] = m; return true; }
        b = read_rm(e, i, 32);
        switch (op) {
        case 0x60: case 0x68: LANES(f) ALL(k, 8) { int o = f + k + (op == 0x68 ? 8 : 0); r.b[f + 2 * k] = a.b[o]; r.b[f + 2 * k + 1] = b.b[o]; } break;
        case 0x61: case 0x69: for (int f = 0; f < 16; f += 8) ALL(k, 4) { int o = f + k + (op == 0x69 ? 4 : 0); r.w[f + 2 * k] = a.w[o]; r.w[f + 2 * k + 1] = b.w[o]; } break;
        case 0x62: case 0x6a: for (int f = 0; f < 8; f += 4) ALL(k, 2) { int o = f + k + (op == 0x6a ? 2 : 0); r.d[f + 2 * k] = a.d[o]; r.d[f + 2 * k + 1] = b.d[o]; } break;
        case 0x6c: case 0x6d: for (int f = 0; f < 4; f += 2) { int o = f + (op == 0x6d); r.q[f] = a.q[o]; r.q[f + 1] = b.q[o]; } break;
        case 0x63: for (int f = 0; f < 2; f++) ALL(k, 8) { r.sb[f * 16 + k] = satsb(a.sw[f * 8 + k]); r.sb[f * 16 + 8 + k] = satsb(b.sw[f * 8 + k]); } break;
        case 0x67: for (int f = 0; f < 2; f++) ALL(k, 8) { r.b[f * 16 + k] = satub(a.sw[f * 8 + k]); r.b[f * 16 + 8 + k] = satub(b.sw[f * 8 + k]); } break;
        case 0x6b: for (int f = 0; f < 2; f++) ALL(k, 4) { r.sw[f * 8 + k] = satsw(a.sd[f * 4 + k]); r.sw[f * 8 + 4 + k] = satsw(b.sd[f * 4 + k]); } break;
        case 0x64: ALL(k, 32) r.b[k] = a.sb[k] > b.sb[k] ? 0xff : 0; break;
        case 0x65: ALL(k, 16) r.w[k] = a.sw[k] > b.sw[k] ? 0xffff : 0; break;
        case 0x66: ALL(k, 8) r.d[k] = a.sd[k] > b.sd[k] ? ~0u : 0; break;
        case 0x74: ALL(k, 32) r.b[k] = a.b[k] == b.b[k] ? 0xff : 0; break;
        case 0x75: ALL(k, 16) r.w[k] = a.w[k] == b.w[k] ? 0xffff : 0; break;
        case 0x76: ALL(k, 8) r.d[k] = a.d[k] == b.d[k] ? ~0u : 0; break;
        case 0x70:
            for (int f = 0; f < 2; f++) {
                if (i->pp == PP_66) ALL(k, 4) r.d[f * 4 + k] = b.d[f * 4 + (im >> 2 * k & 3)];
                else {
                    int h = i->pp == PP_F3 ? 4 : 0;
                    ALL(k, 8) r.w[f * 8 + k] = b.w[f * 8 + k];
                    ALL(k, 4) r.w[f * 8 + h + k] = b.w[f * 8 + h + (im >> 2 * k & 3)];
                }
            }
            break;
        case 0xd4: ALL(k, 4) r.q[k] = a.q[k] + b.q[k]; break;
        case 0xfb: ALL(k, 4) r.q[k] = a.q[k] - b.q[k]; break;
        case 0xd5: ALL(k, 16) r.w[k] = a.w[k] * b.w[k]; break;
        case 0xe4: ALL(k, 16) r.w[k] = (uint32_t)a.w[k] * b.w[k] >> 16; break;
        case 0xe5: ALL(k, 16) r.w[k] = (uint32_t)((int32_t)a.sw[k] * b.sw[k]) >> 16; break;
        case 0xf4: ALL(k, 4) r.q[k] = (uint64_t)a.d[2 * k] * b.d[2 * k]; break;
        case 0xf5: ALL(k, 8) r.d[k] = (uint32_t)((int32_t)a.sw[2 * k] * b.sw[2 * k]) + (uint32_t)((int32_t)a.sw[2 * k + 1] * b.sw[2 * k + 1]); break;
        case 0xf6: ALL(f, 4) { uint32_t s = 0; ALL(k, 8) { int d = a.b[f * 8 + k] - b.b[f * 8 + k]; s += d < 0 ? -d : d; } r.q[f] = s; } break;
        case 0xd8: ALL(k, 32) r.b[k] = satub(a.b[k] - b.b[k]); break;
        case 0xd9: ALL(k, 16) r.w[k] = satuw(a.w[k] - b.w[k]); break;
        case 0xdc: ALL(k, 32) r.b[k] = satub(a.b[k] + b.b[k]); break;
        case 0xdd: ALL(k, 16) r.w[k] = satuw(a.w[k] + b.w[k]); break;
        case 0xe8: ALL(k, 32) r.sb[k] = satsb(a.sb[k] - b.sb[k]); break;
        case 0xe9: ALL(k, 16) r.sw[k] = satsw(a.sw[k] - b.sw[k]); break;
        case 0xec: ALL(k, 32) r.sb[k] = satsb(a.sb[k] + b.sb[k]); break;
        case 0xed: ALL(k, 16) r.sw[k] = satsw(a.sw[k] + b.sw[k]); break;
        case 0xda: ALL(k, 32) r.b[k] = a.b[k] < b.b[k] ? a.b[k] : b.b[k]; break;
        case 0xde: ALL(k, 32) r.b[k] = a.b[k] > b.b[k] ? a.b[k] : b.b[k]; break;
        case 0xea: ALL(k, 16) r.sw[k] = a.sw[k] < b.sw[k] ? a.sw[k] : b.sw[k]; break;
        case 0xee: ALL(k, 16) r.sw[k] = a.sw[k] > b.sw[k] ? a.sw[k] : b.sw[k]; break;
        case 0xdb: ALL(k, 4) r.q[k] = a.q[k] & b.q[k]; break;
        case 0xdf: ALL(k, 4) r.q[k] = ~a.q[k] & b.q[k]; break;
        case 0xeb: ALL(k, 4) r.q[k] = a.q[k] | b.q[k]; break;
        case 0xef: ALL(k, 4) r.q[k] = a.q[k] ^ b.q[k]; break;
        case 0xe0: ALL(k, 32) r.b[k] = (a.b[k] + b.b[k] + 1) >> 1; break;
        case 0xe3: ALL(k, 16) r.w[k] = (a.w[k] + b.w[k] + 1) >> 1; break;
        case 0xf8: ALL(k, 32) r.b[k] = a.b[k] - b.b[k]; break;
        case 0xf9: ALL(k, 16) r.w[k] = a.w[k] - b.w[k]; break;
        case 0xfa: ALL(k, 8) r.d[k] = a.d[k] - b.d[k]; break;
        case 0xfc: ALL(k, 32) r.b[k] = a.b[k] + b.b[k]; break;
        case 0xfd: ALL(k, 16) r.w[k] = a.w[k] + b.w[k]; break;
        case 0xfe: ALL(k, 8) r.d[k] = a.d[k] + b.d[k]; break;
        default: return false;
        }
        store_y(e, i->reg, &r, 1); return true;
    }
    if (i->opmap == 2) {
        switch (op) {
        case 0x18: case 0x58: b = read_rm(e, i, 4); ALL(k, N / 4) r.d[k] = b.d[0]; store_y(e, i->reg, &r, L); return true;
        case 0x19: case 0x59: b = read_rm(e, i, 8); ALL(k, N / 8) r.q[k] = b.q[0]; store_y(e, i->reg, &r, L); return true;
        case 0x78: b = read_rm(e, i, 1); ALL(k, N) r.b[k] = b.b[0]; store_y(e, i->reg, &r, L); return true;
        case 0x79: b = read_rm(e, i, 2); ALL(k, N / 2) r.w[k] = b.w[0]; store_y(e, i->reg, &r, L); return true;
        case 0x5a: b = read_rm(e, i, 16); ALL(k, 4) r.q[k] = b.q[k & 1]; store_y(e, i->reg, &r, 1); return true;
        case 0x20: case 0x30: b = read_rm(e, i, 16); ALL(k, 16) r.sw[k] = op < 0x30 ? b.sb[k] : b.b[k]; store_y(e, i->reg, &r, 1); return true;
        case 0x21: case 0x31: b = read_rm(e, i, 8); ALL(k, 8) r.sd[k] = op < 0x30 ? b.sb[k] : b.b[k]; store_y(e, i->reg, &r, 1); return true;
        case 0x22: case 0x32: b = read_rm(e, i, 4); ALL(k, 4) r.sq[k] = op < 0x30 ? b.sb[k] : b.b[k]; store_y(e, i->reg, &r, 1); return true;
        case 0x23: case 0x33: b = read_rm(e, i, 16); ALL(k, 8) r.sd[k] = op < 0x30 ? b.sw[k] : b.w[k]; store_y(e, i->reg, &r, 1); return true;
        case 0x24: case 0x34: b = read_rm(e, i, 8); ALL(k, 4) r.sq[k] = op < 0x30 ? b.sw[k] : b.w[k]; store_y(e, i->reg, &r, 1); return true;
        case 0x25: case 0x35: b = read_rm(e, i, 16); ALL(k, 4) r.sq[k] = op < 0x30 ? b.sd[k] : (int64_t)b.d[k]; store_y(e, i->reg, &r, 1); return true;
        case 0x8c: {  // reads only the active elements: the others must not be able to fault
            uint8_t *m = address(e, i);
            if (i->W) { ALL(k, N / 8) if (a.q[k] >> 63) memcpy(&r.q[k], m + 8 * k, 8); }
            else ALL(k, N / 4) if (a.d[k] >> 31) memcpy(&r.d[k], m + 4 * k, 4);
            store_y(e, i->reg, &r, L); return true;
        }
        case 0x8e: {
            uint8_t *m = address(e, i); b = e->y[i->reg];
            if (i->W) { ALL(k, N / 8) if (a.q[k] >> 63) memcpy(m + 8 * k, &b.q[k], 8); }
            else ALL(k, N / 4) if (a.d[k] >> 31) memcpy(m + 4 * k, &b.d[k], 4);
            return true;
        }
        }
        b = read_rm(e, i, N);
        switch (op) {
        case 0x00: LANES(f) ALL(k, 16) r.b[f + k] = b.b[f + k] & 0x80 ? 0 : a.b[f + (b.b[f + k] & 15)]; break;
        case 0x01: case 0x03: case 0x05: case 0x07:
            for (int f = 0; f < 16; f += 8) ALL(k, 4) {
                int x = op < 5 ? a.sw[f + 2 * k] + a.sw[f + 2 * k + 1] : a.sw[f + 2 * k] - a.sw[f + 2 * k + 1];
                int y = op < 5 ? b.sw[f + 2 * k] + b.sw[f + 2 * k + 1] : b.sw[f + 2 * k] - b.sw[f + 2 * k + 1];
                r.w[f + k] = op == 3 || op == 7 ? satsw(x) : x; r.w[f + 4 + k] = op == 3 || op == 7 ? satsw(y) : y;
            }
            break;
        case 0x02: case 0x06:
            for (int f = 0; f < 8; f += 4) ALL(k, 2) {
                r.d[f + k] = op == 2 ? a.d[f + 2 * k] + a.d[f + 2 * k + 1] : a.d[f + 2 * k] - a.d[f + 2 * k + 1];
                r.d[f + 2 + k] = op == 2 ? b.d[f + 2 * k] + b.d[f + 2 * k + 1] : b.d[f + 2 * k] - b.d[f + 2 * k + 1];
            }
            break;
        case 0x04: ALL(k, 16) r.sw[k] = satsw(a.b[2 * k] * b.sb[2 * k] + a.b[2 * k + 1] * b.sb[2 * k + 1]); break;
        case 0x08: ALL(k, 32) r.b[k] = b.sb[k] < 0 ? -a.b[k] : b.sb[k] ? a.b[k] : 0; break;
        case 0x09: ALL(k, 16) r.w[k] = b.sw[k] < 0 ? -a.w[k] : b.sw[k] ? a.w[k] : 0; break;
        case 0x0a: ALL(k, 8) r.d[k] = b.sd[k] < 0 ? -a.d[k] : b.sd[k] ? a.d[k] : 0; break;
        case 0x0b: ALL(k, 16) r.w[k] = (((int32_t)a.sw[k] * b.sw[k] >> 14) + 1) >> 1; break;
        case 0x1c: ALL(k, 32) r.b[k] = b.sb[k] < 0 ? -b.b[k] : b.b[k]; break;
        case 0x1d: ALL(k, 16) r.w[k] = b.sw[k] < 0 ? -b.w[k] : b.w[k]; break;
        case 0x1e: ALL(k, 8) r.d[k] = b.sd[k] < 0 ? -b.d[k] : b.d[k]; break;
        case 0x28: ALL(k, 4) r.sq[k] = (int64_t)a.sd[2 * k] * b.sd[2 * k]; break;
        case 0x29: ALL(k, 4) r.q[k] = a.q[k] == b.q[k] ? ~0ull : 0; break;
        case 0x37: ALL(k, 4) r.q[k] = a.sq[k] > b.sq[k] ? ~0ull : 0; break;
        case 0x2a: r = b; break;
        case 0x2b: for (int f = 0; f < 2; f++) ALL(k, 4) { r.w[f * 8 + k] = satuw(a.sd[f * 4 + k]); r.w[f * 8 + 4 + k] = satuw(b.sd[f * 4 + k]); } break;
        case 0x16: case 0x36: ALL(k, 8) r.d[k] = b.d[a.d[k] & 7]; break;
        case 0x38: ALL(k, 32) r.sb[k] = a.sb[k] < b.sb[k] ? a.sb[k] : b.sb[k]; break;
        case 0x39: ALL(k, 8) r.sd[k] = a.sd[k] < b.sd[k] ? a.sd[k] : b.sd[k]; break;
        case 0x3a: ALL(k, 16) r.w[k] = a.w[k] < b.w[k] ? a.w[k] : b.w[k]; break;
        case 0x3b: ALL(k, 8) r.d[k] = a.d[k] < b.d[k] ? a.d[k] : b.d[k]; break;
        case 0x3c: ALL(k, 32) r.sb[k] = a.sb[k] > b.sb[k] ? a.sb[k] : b.sb[k]; break;
        case 0x3d: ALL(k, 8) r.sd[k] = a.sd[k] > b.sd[k] ? a.sd[k] : b.sd[k]; break;
        case 0x3e: ALL(k, 16) r.w[k] = a.w[k] > b.w[k] ? a.w[k] : b.w[k]; break;
        case 0x3f: ALL(k, 8) r.d[k] = a.d[k] > b.d[k] ? a.d[k] : b.d[k]; break;
        case 0x40: ALL(k, 8) r.d[k] = a.d[k] * b.d[k]; break;
        case 0x45: if (i->W) ALL(k, N / 8) r.q[k] = b.q[k] > 63 ? 0 : a.q[k] >> b.q[k]; else ALL(k, N / 4) r.d[k] = b.d[k] > 31 ? 0 : a.d[k] >> b.d[k]; break;
        case 0x46: ALL(k, N / 4) r.sd[k] = a.sd[k] >> (b.d[k] > 31 ? 31 : b.d[k]); break;
        case 0x47: if (i->W) ALL(k, N / 8) r.q[k] = b.q[k] > 63 ? 0 : a.q[k] << b.q[k]; else ALL(k, N / 4) r.d[k] = b.d[k] > 31 ? 0 : a.d[k] << b.d[k]; break;
        default: return false;
        }
        store_y(e, i->reg, &r, L); return true;
    }
    switch (op) {
    case 0x00: case 0x01: b = read_rm(e, i, 32); ALL(k, 4) r.q[k] = b.q[im >> 2 * k & 3]; break;
    case 0x02: b = read_rm(e, i, N); ALL(k, N / 4) r.d[k] = im >> k & 1 ? b.d[k] : a.d[k]; break;
    case 0x0e: b = read_rm(e, i, 32); ALL(k, 16) r.w[k] = im >> (k & 7) & 1 ? b.w[k] : a.w[k]; break;
    case 0x0f: b = read_rm(e, i, 32); LANES(f) ALL(k, 16) { int o = k + im; r.b[f + k] = o < 16 ? b.b[f + o] : o < 32 ? a.b[f + o - 16] : 0; } break;
    case 0x38: b = read_rm(e, i, 16); r = a; r.q[im & 1 ? 2 : 0] = b.q[0]; r.q[im & 1 ? 3 : 1] = b.q[1]; break;
    case 0x39: {
        Ymm s = e->y[i->reg]; uint64_t *q = &s.q[im & 1 ? 2 : 0];
        if (i->mod == 3) { r.q[0] = q[0]; r.q[1] = q[1]; store_y(e, i->rm, &r, 0); } else memcpy(address(e, i), q, 16);
        return true;
    }
    case 0x42:
        b = read_rm(e, i, 32);
        for (int f = 0; f < 2; f++) {
            int c = im >> (3 * f), ob = (c & 3) * 4, oa = (c >> 2 & 1) * 4;
            ALL(k, 8) { int s = 0; ALL(j, 4) { int d = a.b[f * 16 + oa + k + j] - b.b[f * 16 + ob + j]; s += d < 0 ? -d : d; } r.w[f * 8 + k] = s; }
        }
        break;
    case 0x46:
        b = read_rm(e, i, 32);
        for (int f = 0; f < 2; f++) {
            int c = im >> (4 * f); if (c & 8) continue;
            const Ymm *s = c & 2 ? &b : &a; r.q[2 * f] = s->q[2 * (c & 1)]; r.q[2 * f + 1] = s->q[2 * (c & 1) + 1];
        }
        break;
    case 0x4c: { Ymm m = e->y[im >> 4 & 15]; b = read_rm(e, i, 32); ALL(k, 32) r.b[k] = m.b[k] & 0x80 ? b.b[k] : a.b[k]; break; }
    default: return false;
    }
    store_y(e, i->reg, &r, L);
    return true;
}
