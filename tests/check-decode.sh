#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# check-decode.sh DIR [program or library...]: compares with objdump, on real code, the length of every instruction and the place of every LZCNT and
# TZCNT. Runs on any x86-64 machine.
set -u; O=$(realpath "${1:?directory}"); shift; r=0; export LC_ALL=C
if [ $# = 0 ]; then
  mapfile -t libs < <(ldconfig -p | awk '/x86-64/ && $1 ~ /^lib(c|m|crypto|stdc\+\+|zstd)\.so\.[0-9]+$/ {print $NF}' | sort -u)
  set -- "$O/libsilent-a.so" "${libs[@]}"
fi
T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT
for l in "$@"; do
  objdump -d -w --insn-width=15 "$l" > "$T/code"
  printf '%s: ' "$(basename "$l")"; "$O/test-decode" < "$T/code" || r=1
  awk -F'\t' '$3 ~ /^(lzcnt|tzcnt|repz bs[fr]) / {sub(/:.*/, "", $1); gsub(/ /, "", $1); print $1}' "$T/code" | "$O/test-find" "$l" || r=1
done
exit $r
