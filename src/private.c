// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// private.c: the memory and string functions that ponte's signal handler uses. They are hidden inside the library on purpose. With the usual ones, the
// handler would run glibc's version for AVX2 whenever glibc believes in it, or the program's own version, if it brings one compiled for x86-64-v3; either
// would fault inside the handler. Simple loops: the handler moves few bytes. Built with -fno-builtin and -fno-tree-loop-distribute-patterns, so that the
// compiler does not turn a loop into a call to the very function it is in.
#include <stddef.h>
#include <stdint.h>
#define MINE __attribute__((visibility("hidden")))
MINE void *memcpy(void *restrict d, const void *restrict s, size_t n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) :: "memory"); return r; }
MINE void *memmove(void *d, const void *s, size_t n) {
    if ((uintptr_t)d - (uintptr_t)s >= n) return memcpy(d, s, n);
    uint8_t *a = d; const uint8_t *b = s; while (n--) a[n] = b[n];
    return d;
}
MINE void *memset(void *d, int v, size_t n) { void *r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(v) : "memory"); return r; }
MINE int memcmp(const void *x, const void *y, size_t n) { const uint8_t *a = x, *b = y; for (; n; n--, a++, b++) if (*a != *b) return *a - *b; return 0; }
MINE void *memchr(const void *p, int v, size_t n) {  // the search for LZCNT goes through all the code with this one: 16 bytes at a time
    const uint8_t *a = p, *end = a + n; typedef char V[16] __attribute__((may_alias)); (void)sizeof(V);
    for (; end - a >= 16; a += 16) {
        unsigned m; __asm__("movdqu %1, %%xmm0\n\tmovd %2, %%xmm1\n\tpxor %%xmm2, %%xmm2\n\tpshufb %%xmm2, %%xmm1\n\tpcmpeqb %%xmm1, %%xmm0\n\tpmovmskb %%xmm0, %0" : "=r"(m) : "m"(*(const V *)a), "r"(v) : "xmm0", "xmm1", "xmm2");
        if (m) return (void *)(a + __builtin_ctz(m));
    }
    for (; a < end; a++) if (*a == (uint8_t)v) return (void *)a;
    return NULL;
}
MINE size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
MINE char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; } }
MINE char *strrchr(const char *s, int c) { const char *r = NULL; for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
MINE int strncmp(const char *a, const char *b, size_t n) { for (; n; n--, a++, b++) { if (*a != *b) return (uint8_t)*a - (uint8_t)*b; if (!*a) break; } return 0; }
MINE int strcmp(const char *a, const char *b) { return strncmp(a, b, SIZE_MAX); }
