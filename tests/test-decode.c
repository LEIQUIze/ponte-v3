// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-decode.c: reads "objdump -d -w --insn-width=15" and compares the length of every instruction with what decode() gives
#include "decode.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void) {
    static char l[4096]; long total = 0, bad_count = 0, vex = 0;
    while (fgets(l, sizeof l, stdin)) {
        char *c = strchr(l, ':'); if (!c || c[1] != '\t') continue;
        uint8_t b[32] = {0}; int n = 0; char *q = c + 2;
        while (n < 15) { char *e; if (q[0] == ' ' || q[0] == '\t' || q[0] == '\n') break; b[n++] = strtoul(q, &e, 16); q = e + 1; if (e[0] != ' ') break; }
        char *m = strchr(c + 2, '\t'); if (!m || strstr(m, "(bad)") || strstr(m, ".byte")) continue;  // data, not instructions
        // objdump shows stray prefixes as instructions of their own; they are not instructions
        if (n == 1 && (b[0] == 0x66 || b[0] == 0x67 || (b[0] & 0xf0) == 0x40 || b[0] == 0xf0 || b[0] == 0xf2 || b[0] == 0xf3 || b[0] == 0x2e || b[0] == 0x3e || b[0] == 0x64 || b[0] == 0x65 || b[0] == 0x9b)) continue;
        if (n > 1 && b[0] == 0x9b) continue;  // glued fwait (fstcw and the like): these are two instructions
        Insn i; int r = decode(b, 15, &i); total++; vex += i.enc != 0;
        if (r != n) { bad_count++; if (bad_count <= 12) printf("DIFFERS %d x %d: %s", r, n, l); }
    }
    printf("%s total=%ld vex/evex=%ld differences=%ld\n", bad_count ? "FAIL" : "OK", total, vex, bad_count);
    return bad_count != 0;
}
