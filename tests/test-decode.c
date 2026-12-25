// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-decode.c FILE [DATA [STEP]] < listing: reads "objdump -d -w --insn-width=15 FILE" and compares the length of every instruction with what decode() gives.
//
// Some libraries keep tables of constants in the middle of their code (OpenSSL does, in Ubuntu), and objdump lists them as if they were instructions. What
// that listing says about a table means nothing, so tables are left out, but only with evidence. The space between two functions of the unwinding table is cut
// at every address that an instruction inside a function mentions, and each piece is judged by how its beginning is mentioned:
//   - the target of a jump or call: code;
//   - read or written directly as memory: a table;
//   - only its address is taken (lea), which is done with tables and with functions alike: a table if objdump finds bytes in it that are no instruction,
//     and code otherwise.
// Everything that is not a table has to agree, including code written by hand, which has no entry in the unwinding table. What was left out is printed, with
// the number of disagreements in it, and the ranges go to the file DATA, for test-find.
//
// Without symbols, objdump can also glue the end of a text to the beginning of the function after it, and list the first instructions of the function out of
// step. The unwinding table says where functions begin, so that is noticed: those lines are not compared until both agree on where an instruction begins, which
// has to happen within 32 bytes. The addresses of those functions go to the file STEP, and the listing has to have them a second time, from their first byte on
// (check-decode.sh adds that to its end): a function whose beginning was not compared is an error.
#include "load.h"
#include <inttypes.h>
typedef struct { uint64_t at; uint8_t b[15], n; } Line;
static Line *line_; static size_t lines, room;
enum { FUNCTION = 1, USED_AS_DATA = 2, JUMPED_TO = 4, DATA = 8, EXECUTABLE = 16, ADDRESS_TAKEN = 32, NO_INSTRUCTION = 64, BEGINS = 128, RUN_OVER = 256, LISTED = 512 };
static bool transfers(const char *y) { return *y == 'j' || !strncmp(y, "call", 4) || !strncmp(y, "loop", 4); }
int main(int c, char **v) {
    if (c < 2) return 2;
    Image m = load(v[1]); uint16_t *kind = calloc(m.size + 1, sizeof *kind); if (!kind) return 2;
    uint8_t *again = calloc(m.size + 1, 1); if (!again) return 2;  // for each function that objdump ran over: how many bytes until both agree
    for (uint32_t k = 0; k < m.f.n; k++) {
        const uint8_t *start = m.f.base + m.f.tab[2 * k], *fde = m.f.base + m.f.tab[2 * k + 1]; uint32_t size; memcpy(&size, fde + 12, 4);
        if (start >= m.base && start + size <= m.base + m.size) for (uint32_t j = 0; j < size; j++) kind[start - m.base + j] |= j ? FUNCTION : FUNCTION | BEGINS;
    }
    uint64_t begin = 0, ours = 0; bool lost = false; long out_of_step = 0, never = 0;  // where the function begins that objdump ran over, and our own next instruction in it
    for (int k = 0; k < m.n; k++) if (m.ph[k].p_type == PT_LOAD && m.ph[k].p_flags & PF_X) for (size_t j = 0; j < m.ph[k].p_filesz; j++) kind[m.ph[k].p_vaddr - m.low + j] |= EXECUTABLE;
    static char l[4096];
    while (fgets(l, sizeof l, stdin)) {
        char *p = strchr(l, ':'); if (!p || p[1] != '\t') continue;
        if (lines == room) { room = room ? room * 2 : 1 << 16; line_ = realloc(line_, room * sizeof *line_); if (!line_) return 2; }
        Line *i = &line_[lines++]; memset(i, 0, sizeof *i); i->at = strtoull(l, 0, 16) - m.low; char *q = p + 2, *e;
        while (i->n < 15 && *q != ' ' && *q != '\t' && *q != '\n') { i->b[i->n++] = strtoul(q, &e, 16); q = e + 1; if (*e != ' ') break; }
        while (lost && ours < i->at && ours + 15 < m.size) { Insn d; int r = decode(m.base + ours, 15, &d); if (r <= 0) { ours = m.size; break; } ours += r; }
        if (lost && ours == i->at) { lost = false; if (ours < m.size) again[begin] = ours - begin; }
        if (lost && i->at - begin > 32) { printf("LOST at %" PRIx64 ": objdump and decode() do not agree on any instruction of the function there\n", begin + m.low); never++; lost = false; }
        if (lost) { out_of_step++; i->n = 0; continue; }
        for (int j = 1; j < i->n && i->at + j < m.size; j++) if (kind[i->at + j] & BEGINS) { lost = true; begin = ours = i->at + j; kind[begin] |= RUN_OVER; }
        if (i->at < m.size) kind[i->at] |= LISTED;
        char *t = strchr(p + 2, '\t');
        if (!t || strstr(t, "(bad)") || strstr(t, ".byte")) { i->n = 0; if (i->at < m.size) kind[i->at] |= NO_INSTRUCTION; continue; }  // objdump itself says so
        if (i->at < m.size && !strncmp(t + 1, "udb", 3)) kind[i->at] |= NO_INSTRUCTION;  // byte D6, undefined on purpose; objdump called it "(bad)" until 2.45
        if (i->at >= m.size || !(kind[i->at] & FUNCTION)) continue;
        // what this instruction, which certainly is one, says about other addresses: "# address" is memory, "jmp address" and "call address" are code
        char *x = strchr(t, '#'), *y = t + 1; uint64_t a;
        if (x && (a = strtoull(x + 1, 0, 16) - m.low) < m.size) kind[a] |= strncmp(y, "lea", 3) ? USED_AS_DATA : ADDRESS_TAKEN;
        for (int w = 0; w < 4 && !transfers(y); w++) { while (*y > ' ') y++; while (*y == ' ') y++; }  // prefixes come first: "addr32 call", "bnd jmp", "notrack jmp"
        if (transfers(y)) { while (*y > ' ') y++; while (*y == ' ') y++; if (strchr("0123456789abcdef", *y) && *y && (a = strtoull(y, 0, 16) - m.low) < m.size) kind[a] |= JUMPED_TO; }
    }
    if (!lines) { printf("FAIL %s: no listing to compare with\n", m.name); return 1; }
    if (lost) { printf("LOST at %" PRIx64 ": the listing ends before objdump and decode() agree\n", begin + m.low); never++; }
    FILE *step = c > 3 ? fopen(v[3], "w") : NULL;
    for (size_t a = 0; a < m.size; a++) if (kind[a] & RUN_OVER) {
        if (step) fprintf(step, "%zx\n", a + m.low);
        // every instruction until there has to be in the listing, as an instruction: one line alone says nothing about the next ones
        for (size_t j = a; j <= a + again[a] && j < m.size;) {
            Insn d; int r = decode(m.base + j, 15, &d);
            if (r <= 0 || !(kind[j] & LISTED) || kind[j] & NO_INSTRUCTION) { printf("NOT COMPARED at %zx: objdump ran over the beginning of the function at %zx\n", j + m.low, a + m.low); never++; break; }
            j += r;
        }
    }
    if (step) fclose(step);
    FILE *out = c > 2 ? fopen(v[2], "w") : NULL; size_t left_out = 0;
    for (size_t a = 0, e; a < m.size; a = e) {
        e = a + 1; if (!(kind[a] & EXECUTABLE) || kind[a] & (FUNCTION | JUMPED_TO) || !(kind[a] & (USED_AS_DATA | ADDRESS_TAKEN))) continue;
        bool table = kind[a] & USED_AS_DATA; table |= kind[a] & NO_INSTRUCTION;
        while (e < m.size && kind[e] & EXECUTABLE && !(kind[e] & (FUNCTION | JUMPED_TO | USED_AS_DATA | ADDRESS_TAKEN))) table |= kind[e++] & NO_INSTRUCTION;
        if (!table) continue;
        for (size_t j = a; j < e; j++) kind[j] |= DATA;
        left_out += e - a; if (out) fprintf(out, "%zx %zx\n", a + m.low, e + m.low);
    }
    if (out) fclose(out);
    long total = 0, vex = 0, bad = 0, hand = 0, skipped = 0, ignored = 0, none = 0;
    for (size_t a = 0; a < m.size; a++) none += (kind[a] & (NO_INSTRUCTION | DATA)) == NO_INSTRUCTION;
    for (size_t k = 0; k < lines; k++) {
        Line *i = &line_[k]; const uint8_t *b = i->b; int n = i->n;
        if (!n || i->at >= m.size) continue;
        // objdump shows stray prefixes as instructions of their own, and glues fwait to what follows
        if (n == 1 && (b[0] == 0x66 || b[0] == 0x67 || (b[0] & 0xf0) == 0x40 || b[0] == 0xf0 || b[0] == 0xf2 || b[0] == 0xf3 || b[0] == 0x2e || b[0] == 0x3e || b[0] == 0x64 || b[0] == 0x65 || b[0] == 0x9b)) continue;
        if (n > 1 && b[0] == 0x9b) continue;
        Insn d; int r = decode(b, 15, &d);
        if (kind[i->at] & DATA) {  // a table: the disagreement does not count, but it is shown, so that a person can look at the bytes
            skipped++; if (r != n && ignored++ < 12) printf("  in the table around %zx: %d here, %d in objdump\n", i->at + m.low, r, n);
            continue;
        }
        total++; vex += d.enc != 0; hand += !(kind[i->at] & FUNCTION);
        if (r != n && bad++ < 12) printf("DIFFERS at %zx%s: %d here, %d in objdump, bytes %02x %02x %02x %02x\n", i->at + m.low, kind[i->at] & FUNCTION ? "" : " (outside known functions)", r, n, b[0], b[1], b[2], b[3]);
    }
    if (!total) { printf("FAIL %s: nothing was compared\n", m.name); return 1; }
    printf("%s %s: %ld instructions (%ld VEX or EVEX, %ld outside known functions), %ld differences; left out: %zu bytes of tables, which objdump lists as %ld instructions, %ld of them different; %ld places elsewhere that objdump calls no instruction; %ld lines out of step\n",
           bad || never ? "FAIL" : "OK", m.name, total, vex, hand, bad, left_out, skipped, ignored, none, out_of_step);
    return bad || never;
}
