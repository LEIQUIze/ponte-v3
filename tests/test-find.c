// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-find.c FILE [DATA] < list: loads an ELF file the way ld.so does, runs find_counts over its code and compares with the addresses on standard input
// (hexadecimal, one per line, from objdump). A missed one is an error: the program would compute wrong results in silence. An extra one is an error
// too: ponte would damage another instruction. The second pass, in blocks and without the table of functions, imitates stripped code.
// DATA has the ranges that test-decode proved to be tables of constants. objdump's opinion about them does not count, but anything found there does: it is a
// constant that ponte would change.
#include "load.h"
static uint8_t *base; static uint8_t *want, *got, *data; static size_t size;
static const uint8_t *view(const uint8_t *s, uint8_t *b) { (void)b; return s; }
static void found(const uint8_t *pc, const Insn *i) { (void)i; got[pc - base]++; }
static int compare(const char *pass, const char *name, int doubts) {
    long n = 0, missed = 0, extra = 0, constants = 0;
    for (size_t a = 0; a < size; a++) {
        if (data[a]) { if (got[a] && constants++ < 8) printf("  CONSTANT CHANGED at %zx\n", a); continue; }
        n += want[a];
        if (want[a] && !got[a]) { if (missed++ < 8) printf("  MISSED at %zx\n", a); }
        if (got[a] && !want[a]) { if (extra++ < 8) printf("  NOT AN INSTRUCTION at %zx\n", a); }
        if (got[a] > 1) { printf("  found twice at %zx\n", a); extra++; }
    }
    int bad = missed + extra + constants != 0;
    printf("%s %s (%s): %ld LZCNT and TZCNT, %ld missed, %ld extra, %ld constants changed, %d uncertain\n", bad ? "FAIL" : "OK", name, pass, n, missed, extra, constants, doubts);
    memset(got, 0, size); return bad;
}
int main(int c, char **v) {
    if (c < 2) return 2;
    Image m = load(v[1]); Functions none = {0}; base = m.base; size = m.size; want = calloc(size, 1); got = calloc(size, 1); data = calloc(size, 1);
    if (!want || !got || !data) return 2;
    char l[64]; while (fgets(l, sizeof l, stdin)) { size_t a = strtoul(l, 0, 16) - m.low; if (a < size) want[a] = 1; }
    FILE *d = c > 2 ? fopen(v[2], "r") : NULL; size_t x, y;
    while (d && fscanf(d, "%zx %zx", &x, &y) == 2) if (x >= m.low && y <= size + m.low) memset(data + x - m.low, 1, y - x);
    int bad = 0, d1 = 0, d2 = 0;
    for (int k = 0; k < m.n; k++) if (m.ph[k].p_type == PT_LOAD && m.ph[k].p_flags & PF_X) { const uint8_t *i = base + m.ph[k].p_vaddr - m.low, *e = i + m.ph[k].p_filesz; d1 += find_counts(&m.f, i, e, i, e, true, view, found); }
    bad |= compare("whole", m.name, d1);
    for (int k = 0; k < m.n; k++) if (m.ph[k].p_type == PT_LOAD && m.ph[k].p_flags & PF_X) {
        const uint8_t *i = base + m.ph[k].p_vaddr - m.low, *e = i + m.ph[k].p_filesz;
        for (const uint8_t *b = i; b < e; b += 65536) d2 += find_counts(&none, i, e, b, b + 65536 < e ? b + 65536 : e, true, view, found);
    }
    bad |= compare("in blocks, no table", m.name, d2);
    return bad;
}
