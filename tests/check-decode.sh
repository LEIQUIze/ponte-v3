#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# check-decode.sh DIR [program or library...]: compares with objdump, on real code, the length of every instruction and the place of every LZCNT and
# TZCNT. Runs on any x86-64 machine.
set -u; O=$(realpath "${1:?directory}"); shift; r=0; export LC_ALL=C
unset DEBUGINFOD_URLS  # otherwise objdump downloads symbols, where the distribution offers them, and the result depends on the computer
T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT
if [ $# = 0 ]; then
  # first the test itself: a wrong length has to be noticed everywhere but in a table of constants, and an empty listing is no success
  "$O/test-decode" "$O/libtables.so" < /dev/null > /dev/null && { echo "the test accepts an empty listing"; r=1; }
  strip -o "$T/bare.so" "$O/libtables.so"; objdump -d -w --insn-width=15 "$T/bare.so" | "$O/test-decode" "$T/bare.so" > "$T/out" && grep -q '; [1-9][0-9]* lines out of step$' "$T/out" || { echo "the test does not notice that objdump is out of step"; cat "$T/out"; r=1; }
  for s in tables_known:1 tables_orphan:1 tables_by_hand:1 tables_by_pointer:1 tables_by_prefix:1 tables_after_text:1 tables_last:1 tables_constants:0 tables_read:0; do
    a=$(nm "$O/libtables.so" | awk -v n="${s%:*}" '$3 == n {print $1}')
    { objdump -d -w --insn-width=15 "$O/libtables.so"; printf '%s:\t90 90 90\tnop of three bytes, which does not exist\n' "$a"; } | "$O/test-decode" "$O/libtables.so" > "$T/out"; [ $? = "${s#*:}" ] || { echo "the test is blind at ${s%:*}"; cat "$T/out"; r=1; }
  done
  mapfile -t libs < <(ldconfig -p | awk '/x86-64/ && $1 ~ /^lib(c|m|crypto|stdc\+\+|zstd)\.so\.[0-9]+$/ {print $NF}' | sort -u)
  set -- "$O/libtables.so" "$O/libsilent-a.so" "${libs[@]}"
fi
for l in "$@"; do
  objdump -d -w --insn-width=15 "$l" > "$T/code" || { echo "objdump failed on $l"; r=1; }
  "$O/test-decode" "$l" "$T/data" < "$T/code" || r=1
  awk -F'\t' '$3 ~ /^(lzcnt|tzcnt|repz bs[fr]) / {sub(/:.*/, "", $1); gsub(/ /, "", $1); print $1}' "$T/code" | "$O/test-find" "$l" "$T/data" || r=1
done
exit $r
