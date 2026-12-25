// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-sigaltstack.c: a v3 program with a small signal stack (8 KB plus a guard page), like the ones Rust installs. Without a stack of its own
// for the translator, ponte overflowed that stack and brought the program down. gcc -O2 -march=x86-64-v3 ; ponte-v3 ./test-sigaltstack
#include <immintrin.h>
#include <signal.h>
#include <stdio.h>
#include <sys/mman.h>
__attribute__((noinline)) static long count_(const long *v, int n, unsigned long m) {
    __m256i s = _mm256_setzero_si256(), k = _mm256_set1_epi64x(3); long r[4], t = 0;
    for (int i = 0; i + 4 <= n; i += 4) s = _mm256_add_epi64(s, _mm256_sllv_epi64(_mm256_loadu_si256((const __m256i *)(v + i)), k));
    _mm256_storeu_si256((__m256i *)r, s); for (int i = 0; i < 4; i++) t += r[i];
    return t + (long)_pext_u64(m, 0xff00ff00ff00ff00ul) + (long)_lzcnt_u64(m) + (long)_tzcnt_u64(m);
}
int main(void) {
    char *p = mmap(0, 4096 + 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); mprotect(p, 4096, PROT_NONE);
    stack_t s = {.ss_sp = p + 4096, .ss_size = 8192}; if (sigaltstack(&s, 0)) { perror("sigaltstack"); return 1; }
    long v[1024], right_ = 0; for (int i = 0; i < 1024; i++) { v[i] = i * 7 - 900; right_ += v[i] * 8; }
    volatile unsigned long m = 0x0012340056780a00ul; long r = count_(v, 1024, m);
    unsigned long e = 0; int j = 0; for (int b = 0; b < 64; b++) if (0xff00ff00ff00ff00ul >> b & 1) e |= (m >> b & 1) << j++;
    right_ += (long)e + __builtin_clzl(m) + __builtin_ctzl(m); printf("small signal stack: %s\n", r == right_ ? "right" : "WRONG"); return r != right_;
}
