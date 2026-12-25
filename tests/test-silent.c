// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-silent.c LIBRARY_A LIBRARY_B: runs the functions of silent.S and compares with the same calculation done here without LZCNT and TZCNT.
// Then it unloads A and loads B, which lands on the same addresses, and finally runs code from memory that ld.so knows nothing about.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
typedef uint64_t Big(uint64_t v, uint64_t h);
static int bad;
static void say(const char *what, int ok) { printf("%-66s %s\n", what, ok ? "right" : "WRONG"); bad += !ok; }
static uint64_t zeros(uint64_t x, int from_top) { uint64_t n = 0; while (n < 64 && !(x >> (from_top ? 63 - n : n) & 1)) { n++; __asm__ volatile("" : "+r"(n)); } return n; }
static uint64_t expected(uint64_t v, uint64_t h, int n, int salt) {
    for (int k = 0; k < n; k++) {
        uint64_t c = (h + v + (int64_t)k * 0x9e37 + salt) >> (k % 61);
        h += zeros(c, 1); h = h << 7 | h >> 57; h += 0xc8bd0ff3; h ^= zeros(c & 0x7ff0, 0); h += 0xd2bc0f49f3000000;
    }
    return h;
}
static const void *check(const char *file, const char *which) {
    void *l = dlopen(file, RTLD_NOW); if (!l) { printf("%s\n", dlerror()); bad++; return NULL; }
    Big *big = (Big *)dlsym(l, "silent_big"), *bare = (Big *)dlsym(l, "silent_bare"); int n = *(int *)dlsym(l, "silent_n"), salt = *(int *)dlsym(l, "silent_salt"), ok1 = 1, ok2 = 1; char t[128];
    for (uint64_t i = 1; i <= 3; i++) { uint64_t v = i * 0x123456789abcdefull, e = expected(v, i, n, salt); ok1 &= big(v, i) == e; ok2 &= bare(v, i) == e; }
    snprintf(t, sizeof t, "%s: %d LZCNT and TZCNT in one function", which, 2 * n); say(t, ok1);
    snprintf(t, sizeof t, "%s: the same without unwinding information", which); say(t, ok2);
    const void *at = (const void *)big; dlclose(l); return at;
}
int main(int c, char **v) {
    if (c < 3) return 2;
    setvbuf(stdout, NULL, _IOLBF, 0);
    const void *a = check(v[1], "library A"), *b = check(v[2], "library B, after unloading A");
    if (a != b) printf("(B did not land on the addresses of A: that case was not exercised)\n");

    void *l = dlopen(v[1], RTLD_NOW); if (!l) return 1;
    const uint8_t *from = dlsym(l, "silent_late"), *to = dlsym(l, "silent_late_end"); size_t n = to - from;
    uint8_t *m = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); memcpy(m, from, n); mprotect(m, 4096, PROT_READ | PROT_EXEC);
    say("code outside any library, after its first fault", ((Big *)m)(3, 0xf0f0) == (0x30 | 58ull << 32));  // pdep gives 0x30, which has 58 zeros above it
    // the program writes another function at the same place, as a JIT compiler does: ponte must notice
    static const uint8_t pext[] = {0xc4, 0xe2, 0xc2, 0xf5, 0xc6, 0xc3};  // pext %rsi, %rdi, %rax; ret
    mprotect(m, 4096, PROT_READ | PROT_WRITE); memset(m, 0xcc, 4096); memcpy(m, pext, sizeof pext); mprotect(m, 4096, PROT_READ | PROT_EXEC);
    say("another function written over it", ((Big *)m)(0x0123456789abcdef, 0xf0f0) == 0xce);
    printf("%s\n", bad ? "FAIL" : "OK"); return bad != 0;
}
