#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# compare-program.sh DIR [-l LIBRARIES] PROGRAM [arguments...]: runs a real x86-64-v3 program under ponte and under QEMU's Haswell, with the same standard
# input, and compares what they print. LIBRARIES is a folder with the program's own v3 libraries. QEMU=path chooses another qemu-x86_64.
# Example: tests/compare-program.sh build -l ~/v3/usr/lib ~/v3/usr/bin/brotli -5 -c < file
# If they differ, also compare with an ordinary build before blaming ponte: glibc chooses other routines for sine, logarithm and the like on a
# processor with FMA, and their last bit may differ.
set -u; ulimit -c 0; O=$(realpath "${1:?directory}"); shift; L=; [ "${1:-}" = -l ] && { L=$(realpath "$2"); shift 2; }
T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT; [ -t 0 ] && : > "$T/in" || cat > "$T/in"
env ${L:+LD_LIBRARY_PATH="$L"} "$O/ponte-v3" "$@" < "$T/in" > "$T/ponte" 2> "$T/ponte.err"; a=$?
"${QEMU:-qemu-x86_64}" -cpu Haswell ${L:+-E LD_LIBRARY_PATH="$L"} "$@" < "$T/in" > "$T/qemu" 2> /dev/null; b=$?
if [ $a = $b ] && cmp -s "$T/ponte" "$T/qemu" && [ -s "$T/qemu" ]; then echo "equal: $(wc -c < "$T/qemu") bytes, exit $a"; exit 0; fi
echo "DIFFERENT: ponte gave $(wc -c < "$T/ponte") bytes and exit $a, QEMU $(wc -c < "$T/qemu") bytes and exit $b"; tail -3 "$T/ponte.err"; exit 1
