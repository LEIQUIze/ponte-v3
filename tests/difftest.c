// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// difftest.c: differential test. Runs every instruction Ivy Bridge lacks with thousands of operands (register and memory, with and
// without overlap) and prints one digest per instruction. The same binary runs on ponte-v3 and on QEMU; the outputs must be equal.
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { uint8_t b[32]; } __attribute__((aligned(32))) Y;
static uint64_t s = 88172645463325252ull;
static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
static uint64_t h;
static void mist(const void *p, int n) { const uint8_t *b = p; for (int i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ull; } }
static Y A, B, C, D; static uint8_t mem[256] __attribute__((aligned(64)));
static int ROUNDS = 300;
static const uint32_t fesp[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x7f800000, 0xff800000, 0x7fc00001, 0x00000001, 0x807fffff, 0x00800000, 0x7f7fffff, 0xffc12345, 0x7f812345, 0x33800000, 0x4b800001, 0x3f800001};
static const uint64_t desp[] = {0, 1ull << 63, 0x3ff0000000000000, 0xbff0000000000000, 0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000001, 1, 0x800fffffffffffff, 0x0010000000000000, 0x7fefffffffffffff, 0xfff8000012345678, 0x7ff0000000000123, 0x3ca0000000000000, 0x4340000000000001, 0x3ff0000000000001};
static void draw(Y *y, int mode_) {
    for (int i = 0; i < 4; i++) { uint64_t v = rnd(); memcpy(y->b + 8 * i, &v, 8); }
    if (mode_ == 1) for (int i = 0; i < 32; i++) y->b[i] = (int8_t)(rnd() % 40);                       // small counts
    if (mode_ == 2) for (int i = 0; i < 8; i++) { uint32_t v = rnd() % 3 ? fesp[rnd() % 16] : (uint32_t)rnd(); if (rnd() % 4 == 0) { float f = (int)(rnd() % 2001 - 1000) / 8.0f; memcpy(&v, &f, 4); } memcpy(y->b + 4 * i, &v, 4); }
    if (mode_ == 3) for (int i = 0; i < 4; i++) { uint64_t v = rnd() % 3 ? desp[rnd() % 16] : rnd(); if (rnd() % 4 == 0) { double f = (int)(rnd() % 2001 - 1000) / 8.0; memcpy(&v, &f, 8); } memcpy(y->b + 8 * i, &v, 8); }
    if (mode_ == 4) for (int i = 0; i < 8; i++) { uint32_t e = 100 + rnd() % 56, v = (rnd() & 0x807fffff) | e << 23; memcpy(y->b + 4 * i, &v, 4); }     // ordinary floats
    if (mode_ == 5) for (int i = 0; i < 4; i++) { uint64_t e = 990 + rnd() % 70, v = (rnd() & 0x800fffffffffffffull) | e << 52; memcpy(y->b + 8 * i, &v, 8); }
    if (mode_ == 6) for (int i = 0; i < 8; i++) { uint32_t v = (rnd() & 0x80000000) | (uint32_t)rnd() % 50; memcpy(y->b + 4 * i, &v, 4); }          // indices and masks
}
#define LOAD "vmovaps %0,%%ymm1\n\tvmovaps %1,%%ymm2\n\tvmovaps %2,%%ymm3\n\tvmovaps %2,%%ymm9\n\t"
#define CLOBBERS : "xmm0", "xmm1", "xmm2", "xmm3", "xmm8", "xmm9", "xmm15", "memory"
// 3 forms: distinct registers, destination = first source, second source in unaligned memory
#define THREE(name_, mode_, inst, x) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { \
    int mo = (mode_); if (mo >= 0) { draw(&A, mo > 9 ? mo / 10 : mo); draw(&B, mo > 9 ? mo % 10 : mo); draw(&C, mo > 9 ? mo / 10 : mo); } memcpy(mem + 7, &B, 32); \
    __asm__ volatile(LOAD inst " %%" x "2,%%" x "1,%%" x "3\n\tvmovaps %%ymm3,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32); \
    __asm__ volatile(LOAD inst " %%" x "2,%%" x "1,%%" x "1\n\tvmovaps %%ymm1,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32); \
    __asm__ volatile(LOAD inst " %%" x "1,%%" x "2,%%" x "9\n\tvmovaps %%ymm9,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32); \
    __asm__ volatile(LOAD inst " %4,%%" x "1,%%" x "3\n\tvmovaps %%ymm3,%3" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(*(Y *)(mem + 7)) CLOBBERS); mist(&D, 32); } }
#define TWO(name_, mode_, inst, xd, xs) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { \
    draw(&A, mode_); draw(&B, mode_); draw(&C, mode_); memcpy(mem + 7, &B, 32); \
    __asm__ volatile(LOAD inst " %%" xs "2,%%" xd "3\n\tvmovaps %%ymm3,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32); \
    __asm__ volatile(LOAD inst " %%" xs "1,%%" xd "1\n\tvmovaps %%ymm1,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32); \
    __asm__ volatile(LOAD inst " %4,%%" xd "9\n\tvmovaps %%ymm9,%3" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(*(Y *)(mem + 7)) CLOBBERS); mist(&D, 32); } }
#define REG_ONLY(name_, mode_, inst, xd, xs) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { \
    draw(&A, mode_); draw(&B, mode_); draw(&C, mode_); \
    __asm__ volatile(LOAD inst " %%" xs "2,%%" xd "3\n\tvmovaps %%ymm3,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32); \
    __asm__ volatile(LOAD inst " %%" xs "1,%%" xd "1\n\tvmovaps %%ymm1,%3" :: "m"(A), "m"(B), "m"(C), "m"(D) CLOBBERS); mist(&D, 32); } }
#define MEM_ONLY(name_, mode_, inst, xd) static void name_(void) { h = 14695981039346656037ull; for (int k = 0; k < ROUNDS; k++) { \
    draw(&B, mode_); memcpy(mem + 32, &B, 32); \
    __asm__ volatile(LOAD inst " %4,%%" xd "9\n\tvmovaps %%ymm9,%3" :: "m"(A), "m"(B), "m"(C), "m"(D), "m"(*(Y *)(mem + 32)) CLOBBERS); mist(&D, 32); } }
#include "difftest-list.h"
int main(int c, char **v) {
    const char *so = c > 1 ? v[1] : NULL; if (c > 2) ROUNDS = atoi(v[2]);
    if (c > 3) { uint32_t m = 0x1f80 | strtoul(v[3], 0, 0); __asm__ volatile("ldmxcsr %0" :: "m"(m)); }  // rounding mode (bits 13-14), FTZ (0x8000), DAZ (0x40)
    for (unsigned i = 0; i < sizeof list / sizeof *list; i++) {
        if (so && !strstr(list[i].n, so)) continue;
        s = 88172645463325252ull + i * 7919; for (int k = 0; k < 8; k++) rnd();
        list[i].f(); printf("%-22s %016llx\n", list[i].n, (unsigned long long)h); fflush(stdout);
    }
}
