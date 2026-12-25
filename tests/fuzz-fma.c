// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// fuzz-fma.c: millions of double-precision FMAs through the instruction (translated by ponte) against glibc's exact fma(); shows the operands that differ
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint64_t s = 0x9e3779b97f4a7c15ull;
static uint64_t r(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
static const uint64_t e[] = {0, 1ull << 63, 0x3ff0000000000000, 0x7fefffffffffffff, 1, 0x000fffffffffffff, 0x0010000000000000, 0x3ca0000000000000, 0x4340000000000001, 0x3ff0000000000001};
static double draw(int m) {
    uint64_t v; double d;
    switch (m) {
    case 0: v = r(); break;                                                              // any bit pattern
    case 1: v = (r() & 0x800fffffffffffffull) | (1023 - 30 + r() % 60) << 52; break;     // neighbouring exponents
    case 2: v = (r() & 0x8000000000000000ull) | (1023 - 60 + r() % 120) << 52 | (r() & r() & r() & 0xfffffffffffffull) >> (r() % 52); break;  // sparse mantissas: ties
    case 3: v = e[r() % 10] ^ (r() & 1ull << 63); break;
    default: v = (r() & 0x8000000000000000ull) | (1023 + r() % 5) << 52 | (r() % 8) << 49 | r() % 4; break;
    }
    memcpy(&d, &v, 8); return d;
}
int main(int c, char **v) {
    long n = c > 1 ? atol(v[1]) : 1000000, bad_count = 0; if (c > 2) s ^= strtoull(v[2], 0, 0) * 0x1234567ull;
    for (long k = 0; k < n; k++) {
        int m = k % 5; double a = draw(m), b = draw(r() & 1 ? m : 1), y = draw(r() & 3 ? m : 0), x = y;
        if (!(r() & 3)) { x = y = -(a * b); if (r() & 1) { uint64_t u; memcpy(&u, &y, 8); u += r() % 5 - 2; memcpy(&y, &u, 8); x = y; } }   // almost total cancellation
        __asm__ volatile("vfmadd231sd %2,%1,%0" : "+x"(x) : "x"(a), "x"(b));
        double q = fma(a, b, y);
        if (memcmp(&q, &x, 8) && !(q != q && x != x)) { if (++bad_count <= 8) printf("fma(%a, %a, %a) = %a, ponte gave %a\n", a, b, y, q, x); }
    }
    printf("%s %ld draws, %ld differences\n", bad_count ? "FAIL" : "OK", n, bad_count); return bad_count != 0;
}
