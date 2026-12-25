// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-windows.c: a Windows program that requires x86-64-v3 (AVX2, FMA, BMI, LZCNT). Checks arithmetic and Windows exceptions on top of ponte.
// zig cc -target x86_64-windows-gnu -mcpu=x86_64_v3 -O2 -o test-windows.exe test-windows.c ; ponte-v3 wine test-windows.exe
#include <windows.h>
#include <immintrin.h>
#include <stdio.h>
static int bad;
static void say(const char *n, int ok) { printf("%-44s %s\n", n, ok ? "right" : "WRONG"); bad += !ok; }
static LONG CALLBACK on_exception(EXCEPTION_POINTERS *e) {  // the program repairs a division by zero and goes on
    static int times;
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_INT_DIVIDE_BY_ZERO || times++) return EXCEPTION_CONTINUE_SEARCH;
    e->ContextRecord->Rip += 2; e->ContextRecord->Rax = 77; return EXCEPTION_CONTINUE_EXECUTION;
}
static DWORD WINAPI counts(void *p) {
    unsigned long long s = (size_t)p, h = 0;
    for (int i = 0; i < 200000; i++) { s = s * 6364136223846793005ull + 1; h += _lzcnt_u64(s >> (i & 31)) * _pext_u64(s, 0xff00ff) + _tzcnt_u32((unsigned)s & 0xfff0); }
    return (DWORD)h;
}
static DWORD expected(unsigned long long s) {  // the same, without those instructions
    unsigned long long h = 0;
    for (int i = 0; i < 200000; i++) {
        s = s * 6364136223846793005ull + 1; unsigned long long v = s >> (i & 31), n = 0, x = 0; int k = 0; unsigned w = (unsigned)s & 0xfff0, z = 0;
        for (unsigned long long t = 1ull << 63; t && !(v & t); t >>= 1) n++;
        for (int b = 0; b < 24; b++) if (0xff00ff >> b & 1) x |= (s >> b & 1) << k++;
        while (z < 32 && !(w >> z & 1)) z++;
        h += n * x + z;
    }
    return (DWORD)h;
}
int main(void) {
    int r[4]; __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(7), "c"(0));
    printf("the program sees: AVX2 %d, BMI2 %d; Windows says AVX2 %d\n", r[1] >> 5 & 1, r[1] >> 8 & 1, IsProcessorFeaturePresent(40));
    int a[64], b[64], o[8], s = 0, e = 0; for (int i = 0; i < 64; i++) { a[i] = i * 7919; b[i] = i ^ 0x55; }
    __m256i t = _mm256_setzero_si256();
    for (int k = 0; k < 1000; k++) for (int i = 0; i < 64; i += 8) t = _mm256_add_epi32(t, _mm256_mullo_epi32(_mm256_loadu_si256((void *)(a + i)), _mm256_loadu_si256((void *)(b + i))));
    _mm256_storeu_si256((void *)o, t); for (int i = 0; i < 8; i++) s += o[i];
    for (int i = 0; i < 64; i++) e += a[i] * b[i] * 1000;
    say("integer AVX2", s == e);
    double x = 1.0 + 0x1p-30, y = _mm_cvtsd_f64(_mm_fmsub_sd(_mm_set_sd(x), _mm_set_sd(x), _mm_set_sd(1.0))); say("FMA with a single rounding", y == 0x1p-29 + 0x1p-60);
    HANDLE h[4]; DWORD d; int ok = 1;
    for (size_t i = 0; i < 4; i++) h[i] = CreateThread(0, 0, counts, (void *)(i + 11), 0, 0);
    for (size_t i = 0; i < 4; i++) { WaitForSingleObject(h[i], INFINITE); GetExitCodeThread(h[i], &d); ok &= d == expected(i + 11); }
    say("LZCNT, TZCNT and PEXT in 4 threads", ok);
    AddVectoredExceptionHandler(1, on_exception); int q = 5; __asm__ volatile("xorl %%ecx,%%ecx; movl $1,%%eax; xorl %%edx,%%edx; divl %%ecx" : "=a"(q) : : "rcx", "rdx");
    say("Windows exception (division by zero)", q == 77);
    printf("%s\n", bad ? "FAIL" : "ALL RIGHT"); return bad;
}
