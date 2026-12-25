// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// load.h: puts an ELF file in memory the way ld.so does, for the tests that read code without running it
#include "find.h"
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
typedef struct { uint8_t *base; size_t size, low; ElfW(Phdr) ph[64]; int n; Functions f; const char *name; } Image;  // address a of the file is at base + a - low
static Image load(const char *file) {
    Image m = {.low = ~0ul, .name = strrchr(file, '/') ? strrchr(file, '/') + 1 : file}; int fd = open(file, O_RDONLY); ElfW(Ehdr) h;
    if (fd < 0 || pread(fd, &h, sizeof h, 0) != sizeof h || memcmp(h.e_ident, ELFMAG, 4) || h.e_phnum > 64 || pread(fd, m.ph, h.e_phnum * sizeof *m.ph, h.e_phoff) < 0) { fprintf(stderr, "cannot read %s\n", file); exit(2); }
    m.n = h.e_phnum;
    for (int k = 0; k < m.n; k++) if (m.ph[k].p_type == PT_LOAD) { if (m.ph[k].p_vaddr < m.low) m.low = m.ph[k].p_vaddr; if (m.ph[k].p_vaddr + m.ph[k].p_memsz > m.size) m.size = m.ph[k].p_vaddr + m.ph[k].p_memsz; }
    m.low &= ~4095ul; m.size -= m.low;
    m.base = mmap(0, m.size + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); if (m.base == MAP_FAILED) exit(2);
    for (int k = 0; k < m.n; k++) if (m.ph[k].p_type == PT_LOAD && pread(fd, m.base + m.ph[k].p_vaddr - m.low, m.ph[k].p_filesz, m.ph[k].p_offset) < 0) exit(2);
    for (int k = 0; k < m.n; k++) if (m.ph[k].p_type == PT_GNU_EH_FRAME) m.f = functions_of(m.base + m.ph[k].p_vaddr - m.low, m.ph[k].p_memsz);
    close(fd); return m;
}
