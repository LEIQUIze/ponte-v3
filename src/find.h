// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// find.h: finds LZCNT and TZCNT in the code of a module. This processor does not fault on them: it ignores the prefix and runs BSR or BSF, and the
// result is wrong in silence. So each of them has to be found, with its exact first byte, before the program reaches it.
#pragma once
#include "decode.h"
#include <stddef.h>

typedef struct { const int32_t *tab; const uint8_t *base; uint32_t n; } Functions;  // where functions are, from .eh_frame_hdr; n = 0: unknown
Functions functions_of(const uint8_t *eh_frame_hdr, size_t size);

// Gives the original code at s: s itself, or a copy in b (15 bytes) if something was patched there.
typedef const uint8_t *View(const uint8_t *s, uint8_t *b);
// Called for each instruction found. pc is its first byte, prefixes included.
typedef void Found(const uint8_t *pc, const Insn *i);

// Searches [from, until), a part of the code segment [seg, end). tzcnt = false: only LZCNT, which code compiled for older processors never contains
// (TZCNT does appear there, written as "rep bsf", where both give the same result). If the table of functions is itself inside [seg, end), the linker put
// constants there too, before or after the code: only what lies between the first and the last known function is searched. Returns how many finds were not certain.
int find_counts(const Functions *f, const uint8_t *seg, const uint8_t *end, const uint8_t *from, const uint8_t *until, bool tzcnt, View *view, Found *found);
