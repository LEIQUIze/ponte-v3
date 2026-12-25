// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// difftest-extra.h: forms that do not fit the templates (count in an xmm, masks, gathers, integers with flags)
#define COUNT(name_, inst) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { \
    draw(&A, 0); draw(&B, 0); draw(&C, 0); uint64_t n = rnd() % 5 ? rnd() % 70 : rnd(); memcpy(&B, &n, 8); memcpy(mem + 7, &B, 32); \
    __asm__ volatile(LOAD inst " %%xmm2,%%ymm1,%%ymm3\n\tvmovaps %%ymm3,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32); \
    __asm__ volatile(LOAD inst " %%xmm2,%%ymm1,%%ymm2\n\tvmovaps %%ymm2,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32); \
    __asm__ volatile(LOAD inst " %4,%%ymm1,%%ymm9\n\tvmovaps %%ymm9,%3" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(*(Y *)(mem + 7)) CLOBBERS); mist(&D, 32); } }
COUNT(c_vpsllw, "vpsllw") COUNT(c_vpslld, "vpslld") COUNT(c_vpsllq, "vpsllq") COUNT(c_vpsrlw, "vpsrlw") COUNT(c_vpsrld, "vpsrld") COUNT(c_vpsrlq, "vpsrlq") COUNT(c_vpsraw, "vpsraw") COUNT(c_vpsrad, "vpsrad")
static void e_vpmovmskb(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { draw(&A, 0); uint64_t r = ~0ull, f;
    __asm__ volatile("vmovaps %2,%%ymm1\n\txor %%ecx,%%ecx\n\tcmp $1,%%ecx\n\tvpmovmskb %%ymm1,%k0\n\tpushfq\n\tpop %1" : "+r"(r), "=r"(f) : "m"(A) : "xmm1", "rcx", "cc"); mist(&r, 8); f &= 0x8d5; mist(&f, 8); } }
static void e_vpblendvb(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { draw(&A, 0); draw(&B, 0); draw(&C, 0); memcpy(mem + 7, &B, 32);
    __asm__ volatile(LOAD "vpblendvb %%ymm3,%%ymm2,%%ymm1,%%ymm8\n\tvmovaps %%ymm8,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32);
    __asm__ volatile(LOAD "vpblendvb %%ymm3,%%ymm2,%%ymm1,%%ymm3\n\tvmovaps %%ymm3,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32);
    __asm__ volatile(LOAD "vpblendvb %%ymm3,%4,%%ymm1,%%ymm1\n\tvmovaps %%ymm1,%3" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(*(Y *)(mem + 7)) CLOBBERS); mist(&D, 32); } }
static void e_vinserti128(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { draw(&A, 0); draw(&B, 0); memcpy(mem + 7, &B, 32);
    __asm__ volatile(LOAD "vinserti128 $1,%%xmm2,%%ymm1,%%ymm8\n\tvmovaps %%ymm8,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32);
    __asm__ volatile(LOAD "vinserti128 $0,%4,%%ymm1,%%ymm8\n\tvmovaps %%ymm8,%3" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(*(Y *)(mem + 7)) CLOBBERS); mist(&D, 32); } }
static void e_vextracti128(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { draw(&A, 0); memset(mem, 0, 64);
    __asm__ volatile(LOAD "vextracti128 $1,%%ymm1,%%xmm8\n\tvmovaps %%ymm8,%3\n\tvextracti128 $0,%%ymm1,%4" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(*(Y *)(mem + 7)) CLOBBERS); mist(&D, 32); mist(mem, 64); } }
#define MASKS(name_, inst, x) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { draw(&A, 0); draw(&B, 0); draw(&C, 0); memcpy(mem + 7, &B, 32); \
    __asm__ volatile(LOAD inst " %4,%%" x "1,%%" x "8\n\tvmovaps %%ymm8,%3" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(*(Y *)(mem + 7)) CLOBBERS); mist(&D, 32); \
    __asm__ volatile(LOAD inst " %%" x "3,%%" x "1,%4" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(*(Y *)(mem + 7)) CLOBBERS); mist(mem, 64); } }
MASKS(e_maskmovd_y, "vpmaskmovd", "ymm") MASKS(e_maskmovd_x, "vpmaskmovd", "xmm") MASKS(e_maskmovq_y, "vpmaskmovq", "ymm") MASKS(e_maskmovq_x, "vpmaskmovq", "xmm")
static uint64_t target[512];
#define GATHER(name_, inst, xi, xd, esc) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < 512; k++) target[k] = rnd(); for (int k = 0; k < ROUNDS; k++) { \
    draw(&A, 0); draw(&C, 0); for (int j = 0; j < 8; j++) { int32_t v = (int)(rnd() % 200) - 100; memcpy(B.b + 4 * j, &v, 4); } \
    if (strstr(inst, "gatherq")) for (int j = 0; j < 4; j++) { int64_t v = (int)(rnd() % 200) - 100; memcpy(B.b + 8 * j, &v, 8); } uint64_t f; \
    __asm__ volatile(LOAD "xor %%ecx,%%ecx\n\tcmp $1,%%ecx\n\t" inst " %%" xd "1,8(%5,%%" xi "2," esc "),%%" xd "3\n\tpushfq\n\tpop %4\n\tvmovaps %%ymm3,%3" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(f), "r"(target + 128) : "rcx", "cc", "xmm0", "xmm1", "xmm2", "xmm3", "xmm8", "xmm9", "memory"); mist(&D, 32); \
    __asm__ volatile("vmovaps %%ymm1,%0" : "=m"(D)); f &= 0x8d5; mist(&f, 8); } }
GATHER(g_dd_y, "vpgatherdd", "ymm", "ymm", "4") GATHER(g_dd_x, "vpgatherdd", "xmm", "xmm", "4") GATHER(g_dq_y, "vpgatherdq", "xmm", "ymm", "8") GATHER(g_dq_x, "vpgatherdq", "xmm", "xmm", "8")
GATHER(g_qd_y, "vpgatherqd", "ymm", "xmm", "4") GATHER(g_qd_x, "vpgatherqd", "xmm", "xmm", "4") GATHER(g_qq_y, "vpgatherqq", "ymm", "ymm", "8") GATHER(g_qq_x, "vpgatherqq", "xmm", "xmm", "8")
GATHER(g_dps, "vgatherdps", "ymm", "ymm", "2") GATHER(g_dpd, "vgatherdpd", "xmm", "ymm", "8") GATHER(g_qps, "vgatherqps", "ymm", "xmm", "4") GATHER(g_qpd, "vgatherqpd", "ymm", "ymm", "8")
static uint64_t interesting(void) { switch (rnd() % 8) { case 0: return 0; case 1: return 1; case 2: return ~0ull; case 3: return 1ull << (rnd() % 64); case 4: return rnd() & 0xffffffff; case 5: return 0x8000000080000000ull; default: return rnd(); } }
// keeps the result(s) and the defined flags; the flags go in both set and clear, to prove that whoever must leave them alone does
#define INT3(name_, t, inst, fl, a1, a2) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS * 2; k++) { uint64_t a = a1, b = a2, r = rnd(), f; uint64_t m = b; \
    __asm__ volatile("push %4\n\tpopfq\n\t" inst " %" t "2,%" t "3,%" t "0\n\tpushfq\n\tpop %1" : "+r"(r), "=&r"(f) : "r"(a), "r"(b), "r"((uint64_t)(k & 1 ? 0x8d7 : 0x202)) : "cc"); f &= fl; mist(&r, 8); mist(&f, 8); \
    r = a; __asm__ volatile("push %3\n\tpopfq\n\t" inst " %" t "0,%" t "2,%" t "0\n\tpushfq\n\tpop %1" : "+r"(r), "=&r"(f) : "r"(b), "r"((uint64_t)(k & 1 ? 0x8d7 : 0x202)) : "cc"); f &= fl; mist(&r, 8); mist(&f, 8); (void)m; } }
#define INT3M(name_, t, suf, inst, fl, a1, a2, swap_) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS * 2; k++) { uint64_t a = a1, b = a2, r = rnd(), f; \
    __asm__ volatile("push %4\n\tpopfq\n\t" inst swap_ "\n\tpushfq\n\tpop %1" : "+r"(r), "=&r"(f) : "m"(a), "c"(b), "r"((uint64_t)(k & 1 ? 0x8d7 : 0x202)) : "cc"); f &= fl; mist(&r, 8); mist(&f, 8); } }
#define ALL_FLAGS 0x8d5
#define ZSCO 0x8c1
#define INTS(n, inst, fl, x, y) INT3(n##_q, "q", inst, fl, x, y) INT3(n##_l, "k", inst, fl, x, y)
INTS(i_andn, "andn", ZSCO, interesting(), interesting())
INTS(i_pdep, "pdep", ALL_FLAGS, interesting(), interesting()) INTS(i_pext, "pext", ALL_FLAGS, interesting(), interesting())
#define VCONT(name_, t, inst, fl) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS * 2; k++) { uint64_t a = interesting(), b = rnd() % 3 ? rnd() % 80 | (rnd() << 8) : rnd(), r = rnd(), f; uint64_t F0 = k & 1 ? 0x8d7 : 0x202; \
    __asm__ volatile("push %4\n\tpopfq\n\t" inst " %" t "3,%" t "2,%" t "0\n\tpushfq\n\tpop %1" : "+r"(r), "=&r"(f) : "r"(a), "r"(b), "r"(F0) : "cc"); f &= fl; mist(&r, 8); mist(&f, 8); \
    __asm__ volatile("push %4\n\tpopfq\n\t" inst " %" t "3,%" t "2,%" t "0\n\tpushfq\n\tpop %1" : "+r"(r), "=&r"(f) : "r"(a), "c"(b), "r"(F0) : "cc"); f &= fl; mist(&r, 8); mist(&f, 8); \
    uint64_t c = b; __asm__ volatile("push %3\n\tpopfq\n\t" inst " %" t "0,%" t "2,%" t "0\n\tpushfq\n\tpop %1" : "+c"(c), "=&r"(f) : "r"(a), "r"(F0) : "cc"); f &= fl; mist(&c, 8); mist(&f, 8); \
    c = a; __asm__ volatile("push %3\n\tpopfq\n\t" inst " %" t "2,%" t "0,%" t "0\n\tpushfq\n\tpop %1" : "+c"(c), "=&r"(f) : "r"(b), "r"(F0) : "cc"); f &= fl; mist(&c, 8); mist(&f, 8); \
    __asm__ volatile("push %4\n\tpopfq\n\t" inst " %" t "3,%2,%" t "0\n\tpushfq\n\tpop %1" : "+r"(r), "=&r"(f) : "m"(a), "r"(b), "r"(F0) : "cc"); f &= fl; mist(&r, 8); mist(&f, 8); } }
VCONT(i_shlx_q, "q", "shlx", ALL_FLAGS) VCONT(i_shlx_l, "k", "shlx", ALL_FLAGS) VCONT(i_shrx_q, "q", "shrx", ALL_FLAGS) VCONT(i_shrx_l, "k", "shrx", ALL_FLAGS) VCONT(i_sarx_q, "q", "sarx", ALL_FLAGS) VCONT(i_sarx_l, "k", "sarx", ALL_FLAGS)
VCONT(i_bzhi_q, "q", "bzhi", ZSCO) VCONT(i_bzhi_l, "k", "bzhi", ZSCO) VCONT(i_bextr_q, "q", "bextr", 0x841) VCONT(i_bextr_l, "k", "bextr", 0x841)
#define UM(name_, t, inst, fl) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS * 2; k++) { uint64_t a = interesting(), r = rnd(), f, F0 = k & 1 ? 0x8d7 : 0x202; \
    __asm__ volatile("push %3\n\tpopfq\n\t" inst " %" t "2,%" t "0\n\tpushfq\n\tpop %1" : "+r"(r), "=&r"(f) : "r"(a), "r"(F0) : "cc"); f &= fl; mist(&r, 8); mist(&f, 8); \
    r = a; __asm__ volatile("push %2\n\tpopfq\n\t" inst " %" t "0,%" t "0\n\tpushfq\n\tpop %1" : "+r"(r), "=&r"(f) : "r"(F0) : "cc"); f &= fl; mist(&r, 8); mist(&f, 8); \
    __asm__ volatile("push %3\n\tpopfq\n\t" inst " %2,%" t "0\n\tpushfq\n\tpop %1" : "+r"(r), "=&r"(f) : "m"(a), "r"(F0) : "cc"); f &= fl; mist(&r, 8); mist(&f, 8); } }
UM(i_blsr_q, "q", "blsr", ZSCO) UM(i_blsr_l, "k", "blsr", ZSCO) UM(i_blsi_q, "q", "blsi", ZSCO) UM(i_blsi_l, "k", "blsi", ZSCO) UM(i_blsmsk_q, "q", "blsmsk", ZSCO) UM(i_blsmsk_l, "k", "blsmsk", ZSCO)
UM(i_lzcnt_q, "q", "lzcnt", 0x41) UM(i_lzcnt_l, "k", "lzcnt", 0x41) UM(i_tzcnt_q, "q", "tzcnt", 0x41) UM(i_tzcnt_l, "k", "tzcnt", 0x41) UM(i_lzcnt_w, "w", "lzcnt", 0x41) UM(i_tzcnt_w, "w", "tzcnt", 0x41)
UM(i_rorx7_q, "q", "rorx $7,", ALL_FLAGS) UM(i_rorx7_l, "k", "rorx $7,", ALL_FLAGS) UM(i_rorx0_l, "k", "rorx $32,", ALL_FLAGS)
#define MULX(name_, t) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS * 2; k++) { uint64_t a = interesting(), d = interesting(), hi = rnd(), lo = rnd(), f, F0 = k & 1 ? 0x8d7 : 0x202; \
    __asm__ volatile("push %5\n\tpopfq\n\tmulx %" t "3,%" t "1,%" t "0\n\tpushfq\n\tpop %2" : "+r"(hi), "+r"(lo), "=&r"(f) : "r"(a), "d"(d), "r"(F0) : "cc"); f &= ALL_FLAGS; mist(&hi, 8); mist(&lo, 8); mist(&f, 8); \
    uint64_t x = a, y = d; __asm__ volatile("push %3\n\tpopfq\n\tmulx %" t "0,%" t "0,%" t "1\n\tpushfq\n\tpop %2" : "+a"(x), "+d"(y), "=&r"(f) : "r"(F0) : "cc"); f &= ALL_FLAGS; mist(&x, 8); mist(&y, 8); mist(&f, 8); \
    __asm__ volatile("mulx %3,%" t "0,%" t "0" : "+r"(hi), "+r"(lo), "=&r"(f) : "m"(a), "d"(d)); mist(&hi, 8); } }
MULX(i_mulx_q, "q") MULX(i_mulx_l, "k")
#define MOVBE(name_, t) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { uint64_t a = rnd(), r = rnd(), m = rnd(); \
    __asm__ volatile("movbe %1,%" t "0" : "+r"(r) : "m"(a)); mist(&r, 8); __asm__ volatile("movbe %" t "1,%0" : "+m"(m) : "r"(a)); mist(&m, 8); } }
MOVBE(i_movbe_q, "q") MOVBE(i_movbe_l, "k") MOVBE(i_movbe_w, "w")
#define X(n) {#n, n},
#define EXTRAS X(c_vpsllw) X(c_vpslld) X(c_vpsllq) X(c_vpsrlw) X(c_vpsrld) X(c_vpsrlq) X(c_vpsraw) X(c_vpsrad) X(e_vpmovmskb) X(e_vpblendvb) X(e_vinserti128) X(e_vextracti128) X(e_maskmovd_y) X(e_maskmovd_x) X(e_maskmovq_y) X(e_maskmovq_x) \
    X(g_dd_y) X(g_dd_x) X(g_dq_y) X(g_dq_x) X(g_qd_y) X(g_qd_x) X(g_qq_y) X(g_qq_x) X(g_dps) X(g_dpd) X(g_qps) X(g_qpd) X(i_andn_q) X(i_andn_l) X(i_pdep_q) X(i_pdep_l) X(i_pext_q) X(i_pext_l) \
    X(i_shlx_q) X(i_shlx_l) X(i_shrx_q) X(i_shrx_l) X(i_sarx_q) X(i_sarx_l) X(i_bzhi_q) X(i_bzhi_l) X(i_bextr_q) X(i_bextr_l) X(i_blsr_q) X(i_blsr_l) X(i_blsi_q) X(i_blsi_l) X(i_blsmsk_q) X(i_blsmsk_l) \
    X(i_lzcnt_q) X(i_lzcnt_l) X(i_lzcnt_w) X(i_tzcnt_q) X(i_tzcnt_l) X(i_tzcnt_w) X(i_rorx7_q) X(i_rorx7_l) X(i_rorx0_l) X(i_mulx_q) X(i_mulx_l) X(i_movbe_q) X(i_movbe_l) X(i_movbe_w)
