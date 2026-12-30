// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// find.c: see find.h. The bytes F3 0F BD (or BC) may be an LZCNT, or part of the constant of another instruction. To know, one has to decode from a
// place where an instruction certainly starts. Missing one corrupts results in silence, so when in doubt this code believes the bytes: in real
// programs almost every occurrence is an instruction.
#include "find.h"
#include <string.h>

Functions functions_of(const uint8_t *h, size_t size) {
    Functions f = {0};
    if (size >= 12 && h[0] == 1 && h[2] == 0x03 && h[3] == 0x3b) {  // the only layout linkers write: 4-byte count, sorted table relative to the header
        int skip = h[1] == 0xff ? 4 : 8;
        memcpy(&f.n, h + skip, 4); f.tab = (const int32_t *)(h + skip + 4); f.base = h;
        if (f.n > (size - skip - 4) / 8) f.n = 0;  // damaged
    }
    return f;
}
static const uint8_t *function_start(const Functions *f, const uint8_t *p, bool *inside) {
    *inside = true; if (!f->n) return NULL;
    uint32_t a = 0, b = f->n;
    while (b - a > 1) { uint32_t m = (a + b) / 2; if (f->base + f->tab[2 * m] <= p) a = m; else b = m; }
    const uint8_t *i = f->base + f->tab[2 * a], *fde = f->base + f->tab[2 * a + 1]; int32_t begin; uint32_t size;
    if (i > p) { *inside = false; return NULL; }
    memcpy(&begin, fde + 8, 4); memcpy(&size, fde + 12, 4);  // the encoding all linkers use: start relative to its own place, then the length
    if (a == f->n - 1 && fde + 8 + begin == i) *inside = p < i + size;  // past the last one
    return i;
}

// Decodes from s on. Returns the start of the instruction that contains p, or NULL if it runs into bytes that are not an instruction.
static const uint8_t *walk(const uint8_t *s, const uint8_t *p, const uint8_t *end, View *view) {
    Insn i; uint8_t b[16];
    while (s < p) {
        int l = decode(view(s, b), end - s > 15 ? 15 : end - s, &i);
        if (!l) return NULL;
        if (s + l > p) break;
        s += l;
    }
    return s;
}
static bool is_count(const uint8_t *pc, const uint8_t *end, View *view, Insn *i) {
    uint8_t b[16];
    return pc && decode(view(pc, b), end - pc > 15 ? 15 : end - pc, i) && i->enc == ENC_LEG && i->opmap == 1 && i->pF3 && (i->op == 0xbd || i->op == 0xbc);
}
// Without a function to count from: decodes from 16 neighbouring points. No instruction is longer than 15 bytes, so at least one of them is a real
// start, and what it gives is right; the others fall into step with it or run into invalid bytes. All survivors usually agree. If they do not, starts
// farther away. Returns the most voted start; *sure = nobody disagreed.
static const uint8_t *vote(const uint8_t *seg, const uint8_t *p, const uint8_t *end, int farthest, View *view, bool *sure) {
    const uint8_t *best = NULL; *sure = false;
    for (int away = 112; away <= farthest && !*sure; away *= 4) {
        if (p - seg <= away) { const uint8_t *r = walk(seg, p, end, view); if (r) { *sure = true; return r; } break; }
        int votes[16] = {0}, total = 0, most = 0;
        for (int k = 0; k < 16; k++) { const uint8_t *r = walk(p - away + k, p, end, view); if (r && p - r < 16) { votes[p - r]++; total++; } }
        for (int k = 1; k < 16; k++) if (votes[k] > votes[most]) most = k;
        if (total) best = p - most;
        *sure = total && votes[most] == total;
    }
    return best;
}

int find_counts(const Functions *f, const uint8_t *seg, const uint8_t *end, const uint8_t *from, const uint8_t *until, bool tzcnt, View *view, Found *found) {
    const uint8_t *p = from, *fn = NULL, *at = NULL;  // at: start of an instruction of function fn, at or before p. Each function is decoded only once
    int doubts = 0; Insn i; bool mixed = f->n && f->base >= seg && f->base < end, inside;
    if (until > end - 3) until = end - 3;
    while (p < until && (p = memchr(p, 0xf3, until - p))) {
        const uint8_t *q = p + 1;
        // Every prefix decode.c steps over without a trace (decode.c:77) has to be stepped over here too, or the search walks past a real count: the
        // processor ignores a segment override on these operands and still runs the instruction as BSR or BSF.
        while (q < end - 2 && (*q == 0x66 || *q == 0x64 || *q == 0x65 || *q == 0x67 || *q == 0x2e || *q == 0x36 || *q == 0x3e || *q == 0x26)) q++;
        if (q < end - 2 && (*q & 0xf0) == 0x40) q++;
        if (q + 2 > end - 1 || q[0] != 0x0f || (q[1] != 0xbd && (q[1] != 0xbc || !tzcnt))) { p++; continue; }

        const uint8_t *s = function_start(f, p, &inside); if (mixed && !inside) { doubts++; p++; continue; }
        if (s && s >= seg) {
            if (s != fn) {
                fn = s; at = s; bool sure; const uint8_t *v;
                // far from the last known start (code without unwinding information): not worth decoding all the way if the neighbourhood is clear
                if (p - s > 65536 && (v = vote(seg, p, end, 448, view, &sure)) && sure) at = v;
            }
            if (at && at <= p) at = walk(at, p, end, view); else at = walk(s, p, end, view);
        } else fn = at = NULL;
        const uint8_t *pc = at;
        if (!is_count(pc, end, view, &i)) {
            // Inside another instruction, says the function; or there is no function to count from, or the decoding got lost. In the first case the vote of
            // the neighbourhood may overrule it: data in the middle of the code puts the decoding out of step
            bool sure; const uint8_t *v = vote(seg, p, end, at ? 112 : 1792, view, &sure);
            if (is_count(v, end, view, &i)) { doubts += !sure; pc = v; if (fn) at = v; }
            else if (!sure && !at && is_count(p, end, view, &i)) { doubts++; pc = p; }
            else { p++; continue; }
        }
        if (i.op == 0xbd || tzcnt) found(pc, &i);
        p = pc + i.len > p ? pc + i.len : p + 1;
    }
    return doubts;
}
