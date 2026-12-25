// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-manual.c [ROUNDS]: the integer instructions of x86-64-v3 (BMI1, BMI2, LZCNT, MOVBE) against their definitions in Intel's manual, written here in plain C:
// result and every defined flag, in 32 and 64 bits (and 16, where there is such a form), with the flags set and clear beforehand. It needs no other implementation to compare with, which matters:
// QEMU 8.2 gives BLSI the opposite carry flag. Under ponte it tests ponte; under QEMU, or on a processor that has the instructions, it tests those.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
enum { CF = 1, ZF = 0x40, SF = 0x80, OF = 0x800, PF = 4, AF = 16, ALL = CF | PF | AF | ZF | SF | OF };
static uint64_t s = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
static uint64_t value(void) { switch (rnd() % 10) { case 0: return 0; case 1: return 1; case 2: return ~0ull; case 3: case 4: return 1ull << rnd() % 64; case 5: return rnd() & 0xffffffff; case 6: return 1ull << 31; case 7: return rnd() >> rnd() % 64; default: return rnd(); } }
static int bits; static uint64_t mask;  // 16, 32 or 64, and the bits that count
static uint64_t cut(uint64_t x) { return x & mask; }
static uint64_t signs(uint64_t r) { return (r ? 0 : ZF) | (r >> (bits - 1) & 1 ? SF : 0); }
static int loop_bits(uint64_t x, int top) { int n = 0; while (n < bits && !(x >> (top ? bits - 1 - n : n) & 1)) { n++; __asm__ volatile("" : "+r"(n)); } return n; }
typedef struct { uint64_t r, r2, flags, defined; } Out;  // flags outside "defined" have to stay as they were, unless the manual leaves them undefined (free_)
typedef struct { const char *name; void (*run)(uint64_t a, uint64_t b, uint64_t before, Out *o); void (*model)(uint64_t a, uint64_t b, Out *o); uint64_t free_; int wide; } Test;
#define RUN(n, text) static void run_##n(uint64_t a, uint64_t b, uint64_t before, Out *o) { uint64_t r = 0, r2 = 0, f; \
    __asm__ volatile("push %5\n\tpopfq\n\t" text "\n\tpushfq\n\tpop %2" : "+&r"(r), "+&r"(r2), "=&r"(f) : "r"(a), "c"(b), "r"(before) : "cc", "rdx"); o->r = r; o->r2 = r2; o->flags = f & ALL; }
#define BOTH(n, q, l) RUN(n##_64, q) RUN(n##_32, l)
BOTH(andn, "andn %4, %3, %0", "andn %k4, %k3, %k0") BOTH(blsr, "blsr %3, %0", "blsr %k3, %k0") BOTH(blsmsk, "blsmsk %3, %0", "blsmsk %k3, %k0") BOTH(blsi, "blsi %3, %0", "blsi %k3, %k0")
BOTH(bzhi, "bzhi %4, %3, %0", "bzhi %k4, %k3, %k0") BOTH(bextr, "bextr %4, %3, %0", "bextr %k4, %k3, %k0") BOTH(lzcnt, "lzcnt %3, %0", "lzcnt %k3, %k0") BOTH(tzcnt, "tzcnt %3, %0", "tzcnt %k3, %k0")
BOTH(shlx, "shlx %4, %3, %0", "shlx %k4, %k3, %k0") BOTH(shrx, "shrx %4, %3, %0", "shrx %k4, %k3, %k0") BOTH(sarx, "sarx %4, %3, %0", "sarx %k4, %k3, %k0") BOTH(rorx, "rorx $13, %3, %0", "rorx $13, %k3, %k0")
BOTH(pdep, "pdep %4, %3, %0", "pdep %k4, %k3, %k0") BOTH(pext, "pext %4, %3, %0", "pext %k4, %k3, %k0") BOTH(mulx, "mov %3, %%rdx\n\tmulx %4, %1, %0", "mov %k3, %%edx\n\tmulx %k4, %k1, %k0")
BOTH(movbe, "push %3\n\tmovbe (%%rsp), %0\n\tlea 8(%%rsp), %%rsp", "push %3\n\tmovbe (%%rsp), %k0\n\tlea 8(%%rsp), %%rsp")
#define MODEL(n, ...) static void model_##n(uint64_t a, uint64_t b, Out *o) { (void)b; uint64_t r = 0, r2 = 0, f = 0, d = 0; a = cut(a); { __VA_ARGS__ } o->r = r; o->r2 = r2; o->flags = f; o->defined = d; }
#define LOGIC d = CF | ZF | SF | OF
MODEL(andn, r = cut(~a & b); f = signs(r); LOGIC;) MODEL(blsr, r = cut(a & (a - 1)); f = signs(r) | (a ? 0 : CF); LOGIC;)
MODEL(blsmsk, r = cut(a ^ (a - 1)); f = (signs(r) & SF) | (a ? 0 : CF); LOGIC;) MODEL(blsi, r = cut(a & -a); f = signs(r) | (a ? CF : 0); LOGIC;)
MODEL(bzhi, int n = b & 255; r = n < bits ? a & ((1ull << n) - 1) : a; f = signs(r) | (n < bits ? 0 : CF); LOGIC;)
MODEL(bextr, int i = b & 255, n = b >> 8 & 255; r = i < bits ? a >> i : 0; if (n < bits) r &= (1ull << n) - 1; f = r ? 0 : ZF; d = CF | ZF | OF;)
MODEL(lzcnt, r = loop_bits(a, 1); f = (a ? 0 : CF) | (r ? 0 : ZF); d = CF | ZF;) MODEL(tzcnt, r = loop_bits(a, 0); f = (a ? 0 : CF) | (r ? 0 : ZF); d = CF | ZF;)
MODEL(shlx, r = cut(a << (b & (bits - 1)));) MODEL(shrx, r = a >> (b & (bits - 1));) MODEL(sarx, int n = b & (bits - 1); r = a >> n; if (a >> (bits - 1) & 1 && n) r = cut(r | ~0ull << (bits - n));) MODEL(rorx, r = cut(a >> 13 | a << (bits - 13));)
MODEL(pdep, int k = 0; for (int i = 0; i < bits; i++) if (b >> i & 1) r |= (a >> k++ & 1) << i;) MODEL(pext, int k = 0; for (int i = 0; i < bits; i++) if (b >> i & 1) r |= (a >> i & 1) << k++;)
MODEL(mulx, unsigned __int128 p = (unsigned __int128)a * cut(b); r = cut(p >> bits); r2 = cut(p);) MODEL(movbe, for (int i = 0; i < bits; i += 8) r |= (a >> i & 255) << (bits - 8 - i);)
RUN(lzcnt_16, "lzcnt %w3, %w0") RUN(tzcnt_16, "tzcnt %w3, %w0") RUN(movbe_16, "push %3\n\tmovbe (%%rsp), %w0\n\tlea 8(%%rsp), %%rsp")
BOTH(rorx0, "rorx $0, %3, %0", "rorx $0, %k3, %k0") BOTH(rorx7, "rorx $7, %3, %0", "rorx $7, %k3, %k0")
MODEL(rorx0, r = a;) MODEL(rorx7, r = cut(a >> 7 | a << (bits - 7));)
#define T16(n, f) {#n " 16", run_##n##_16, model_##n, f, 16}
#define T(n, f) {#n " 64", run_##n##_64, model_##n, f, 64}, {#n " 32", run_##n##_32, model_##n, f, 32}
static const Test tests[] = {T(andn, AF | PF), T(blsr, AF | PF), T(blsmsk, AF | PF), T(blsi, AF | PF), T(bzhi, AF | PF), T(bextr, AF | PF | SF), T(lzcnt, AF | PF | SF | OF), T(tzcnt, AF | PF | SF | OF),
                             T(shlx, 0), T(shrx, 0), T(sarx, 0), T(rorx, 0), T(pdep, 0), T(pext, 0), T(mulx, 0), T(movbe, 0),
                             T(rorx0, 0), T(rorx7, 0), T16(lzcnt, AF | PF | SF | OF), T16(tzcnt, AF | PF | SF | OF), T16(movbe, 0)};
int main(int c, char **v) {
    int rounds = c > 1 ? atoi(v[1]) : 20000, wrong = 0; setvbuf(stdout, NULL, _IOLBF, 0);
    for (unsigned k = 0; k < sizeof tests / sizeof *tests; k++) {
        const Test *t = &tests[k]; int w = 0; bits = t->wide; mask = bits == 64 ? ~0ull : (1ull << bits) - 1;
        for (int i = 0; i < rounds; i++) {
            uint64_t a = value(), b = rnd() % 3 ? value() : rnd() % 80 | (rnd() % 80) << 8, before = 0x202 | (i & 1 ? ALL : 0); Out got, want; t->run(a, b, before, &got); t->model(a, b, &want);
            uint64_t kept = ALL & ~want.defined & ~t->free_; want.flags = (want.flags & want.defined) | (before & kept);
            if (got.r != want.r || got.r2 != want.r2 || (got.flags & (want.defined | kept)) != want.flags) {
                if (!w++) printf("%s(%llx, %llx): got %llx %llx flags %03llx, the manual says %llx %llx flags %03llx\n", t->name, (long long)a, (long long)b, (long long)got.r, (long long)got.r2, (long long)(got.flags & (want.defined | kept)), (long long)want.r, (long long)want.r2, (long long)want.flags);
            }
        }
        if (w) { printf("WRONG %s: %d of %d\n", t->name, w, rounds); wrong++; }
    }
    printf("%s against Intel's manual: %zu integer forms, %d draws each, %d wrong\n", wrong ? "FAIL" : "OK", sizeof tests / sizeof *tests, rounds, wrong); return wrong != 0;
}
