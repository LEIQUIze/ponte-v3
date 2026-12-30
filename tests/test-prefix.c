// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-prefix.c LIBRARY: the two LZCNT of prefix.S. The second carries a CS override that the processor ignores, so it is the same instruction, and an
// old processor runs it as BSR just the same. Looks first at the bytes, to see which of the two the search replaced, and then at the results.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
typedef int Count(int x);
static int bad;
static void say(const char *what, int ok) { printf("%-66s %s\n", what, ok ? "right" : "WRONG"); bad += !ok; }
static int zeros(unsigned x) { int n = 0; while (n < 32 && !(x >> (31 - n) & 1)) { n++; __asm__ volatile("" : "+r"(n)); } return n; }  // the same count without LZCNT
int main(int c, char **v) {
    if (c < 2) return 2;
    setvbuf(stdout, NULL, _IOLBF, 0);
    void *l = dlopen(v[1], RTLD_NOW); if (!l) { printf("%s\n", dlerror()); return 1; }
    const uint8_t *one = dlsym(l, "prefix_plain_at"), *two = dlsym(l, "prefix_seg_at");
    Count *plain = (Count *)dlsym(l, "prefix_plain"), *seg = (Count *)dlsym(l, "prefix_seg");
    if (!one || !two || !plain || !seg) { printf("%s\n", dlerror()); return 1; }

    // The bytes before anything is called: the first call turns the mark into a jump. 0x06 is what mark_count leaves on an instruction it found.
    uint8_t a = one[0], b = two[0];
    if (a == 0x06) say("the search found the lzcnt behind a cs override too", b == 0x06);
    else printf("(nothing is marked here: that line needs ponte on a processor without LZCNT, or PONTE_FORCE)\n");

    int e = zeros(1);
    say("lzcnt", plain(1) == e);
    int got = seg(1);
    say("the same instruction with a cs override before it", got == e);
    if (got != e) printf("(it answered %d, which is what BSR answers: the processor ran it as BSR and nothing noticed)\n", got);
    printf("%s\n", bad ? "FAIL" : "OK"); return bad != 0;
}
