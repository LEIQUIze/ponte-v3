// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-find.c FILE < list: loads an ELF file the way ld.so does, runs find_counts over its code and compares with the addresses on standard input
// (hexadecimal, one per line, from objdump). A missed one is an error: the program would compute wrong results in silence. An extra one is an error
// too: ponte would damage another instruction. The second pass, in blocks and without the table of functions, imitates stripped code.
#include "find.h"
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
static uint8_t *base; static uint8_t *want, *got; static size_t size;
static const uint8_t *view(const uint8_t *s, uint8_t *b) { (void)b; return s; }
static void found(const uint8_t *pc, const Insn *i) { (void)i; got[pc - base]++; }
static int compare(const char *pass, const char *name, int doubts) {
    long n = 0, missed = 0, extra = 0;
    for (size_t a = 0; a < size; a++) {
        n += want[a];
        if (want[a] && !got[a]) { if (missed++ < 8) printf("  MISSED at %zx\n", a); }
        if (got[a] && !want[a]) { if (extra++ < 8) printf("  NOT AN INSTRUCTION at %zx\n", a); }
        if (got[a] > 1) { printf("  found twice at %zx\n", a); extra++; }
    }
    printf("%s %s (%s): %ld LZCNT and TZCNT, %ld missed, %ld extra, %d uncertain\n", missed + extra ? "FAIL" : "OK", name, pass, n, missed, extra, doubts);
    memset(got, 0, size); return missed + extra != 0;
}
int main(int c, char **v) {
    int fd = c > 1 ? open(v[1], O_RDONLY) : -1; ElfW(Ehdr) h; ElfW(Phdr) ph[64];
    if (fd < 0 || pread(fd, &h, sizeof h, 0) != sizeof h || memcmp(h.e_ident, ELFMAG, 4) || h.e_phnum > 64 || pread(fd, ph, h.e_phnum * sizeof *ph, h.e_phoff) < 0) { fprintf(stderr, "cannot read the file\n"); return 2; }
    ElfW(Addr) low = ~0ul;
    for (int k = 0; k < h.e_phnum; k++) if (ph[k].p_type == PT_LOAD) { if (ph[k].p_vaddr < low) low = ph[k].p_vaddr; if (ph[k].p_vaddr + ph[k].p_memsz > size) size = ph[k].p_vaddr + ph[k].p_memsz; }
    low &= ~4095ul; size -= low;
    base = mmap(0, size + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); want = calloc(size, 1); got = calloc(size, 1);
    if (base == MAP_FAILED || !want || !got) return 2;
    Functions f = {0}, none = {0};
    for (int k = 0; k < h.e_phnum; k++) if (ph[k].p_type == PT_LOAD && pread(fd, base + ph[k].p_vaddr - low, ph[k].p_filesz, ph[k].p_offset) < 0) return 2;
    for (int k = 0; k < h.e_phnum; k++) if (ph[k].p_type == PT_GNU_EH_FRAME) f = functions_of(base + ph[k].p_vaddr - low, ph[k].p_memsz);
    char l[64]; while (fgets(l, sizeof l, stdin)) { size_t a = strtoul(l, 0, 16) - low; if (a < size) want[a] = 1; }
    const char *name = strrchr(v[1], '/') ? strrchr(v[1], '/') + 1 : v[1]; int bad = 0, d1 = 0, d2 = 0;
    for (int k = 0; k < h.e_phnum; k++) if (ph[k].p_type == PT_LOAD && ph[k].p_flags & PF_X) { const uint8_t *i = base + ph[k].p_vaddr - low, *e = i + ph[k].p_filesz; d1 += find_counts(&f, i, e, i, e, true, view, found); }
    bad |= compare("whole", name, d1);
    for (int k = 0; k < h.e_phnum; k++) if (ph[k].p_type == PT_LOAD && ph[k].p_flags & PF_X) {
        const uint8_t *i = base + ph[k].p_vaddr - low, *e = i + ph[k].p_filesz;
        for (const uint8_t *b = i; b < e; b += 65536) d2 += find_counts(&none, i, e, b, b + 65536 < e ? b + 65536 : e, true, view, found);
    }
    bad |= compare("in blocks, no table", name, d2);
    return bad;
}
