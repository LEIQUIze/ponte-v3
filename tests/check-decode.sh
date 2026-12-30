#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# check-decode.sh DIR [program or library...]: compares with objdump, on real code, the length of every instruction and the place of every LZCNT and
# TZCNT. Runs on any x86-64 machine.
set -u; O=$(realpath "${1:?directory}"); shift; r=0; export LC_ALL=C
unset DEBUGINFOD_URLS  # otherwise objdump downloads symbols, where the distribution offers them, and the result depends on the computer
T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT
from() {  # from FILE ADDRESS: the listing of the first 49 bytes or more from there on. The last ones asked for are left out, because the end can cut an instruction
  local s=$((16#$2)) x a
  objdump -d -w --insn-width=15 --start-address="$s" --stop-address=$((s + 64)) "$1" | while IFS= read -r x; do
    a=${x%%:*}; a=${a// /}; if [[ $x == *:$'\t'* ]] && [ $((16#$a)) -lt $((s + 49)) ]; then printf '%s\n' "$x"; fi
  done
}
if [ $# = 0 ]; then
  # first the test itself: a wrong length has to be noticed everywhere but in a table of constants, and an empty listing is no success
  "$O/test-decode" "$O/libtables.so" < /dev/null > /dev/null && { echo "the test accepts an empty listing"; r=1; }
  strip -o "$T/bare.so" "$O/libtables.so"; objdump -d -w --insn-width=15 "$T/bare.so" > "$T/code"
  "$O/test-decode" "$T/bare.so" "$T/data" "$T/step" < "$T/code" > "$T/out" && { echo "the test does not notice that objdump ran over the beginning of a function"; cat "$T/out"; r=1; }
  [ -s "$T/step" ] || { echo "the test does not say where objdump was out of step"; r=1; }
  while read -r s; do from "$T/bare.so" "$s"; done < "$T/step" >> "$T/code"
  "$O/test-decode" "$T/bare.so" < "$T/code" > "$T/out" || { echo "the test does not accept a function that was listed again"; cat "$T/out"; r=1; }
  { objdump -d -w --insn-width=15 "$T/bare.so"; while read -r s; do from "$T/bare.so" "$s" | sed 1q; done < "$T/step"; } |"$O/test-decode" "$T/bare.so" > "$T/out" && { echo "the test accepts a function of which only the first instruction was listed again"; r=1; }
  { cat "$T/code"; printf '%s:\t90 90 90\tnop of three bytes, which does not exist\n' "$(tail -1 "$T/step")"; } | "$O/test-decode" "$T/bare.so" > "$T/out" && { echo "the test is blind in a function that was listed again"; r=1; }
  for s in tables_known:1 tables_orphan:1 tables_by_hand:1 tables_by_pointer:1 tables_by_prefix:1 tables_after_text:1 tables_run_over:1 tables_last:1 tables_constants:0 tables_read:0; do
    a=$(nm "$O/libtables.so" | awk -v n="${s%:*}" '$3 == n {print $1}')
    { objdump -d -w --insn-width=15 "$O/libtables.so"; printf '%s:\t90 90 90\tnop of three bytes, which does not exist\n' "$a"; } | "$O/test-decode" "$O/libtables.so" > "$T/out"; [ $? = "${s#*:}" ] || { echo "the test is blind at ${s%:*}"; cat "$T/out"; r=1; }
  done
  mapfile -t libs < <(ldconfig -p | awk '/x86-64/ && $1 ~ /^lib(c|m|crypto|stdc\+\+|zstd)\.so\.[0-9]+$/ {print $NF}' | sort -u)
  [ ${#libs[@]} -ge 3 ] || { echo "only ${#libs[@]} of the system's libraries were found: that is not enough real code"; r=1; }
  set -- "$O/libtables.so" "$O/libsilent-a.so" "$O/libprefix.so" "${libs[@]}"
fi
for l in "$@"; do
  objdump -d -w --insn-width=15 "$l" > "$T/code" || { echo "objdump failed on $l"; r=1; }
  : > "$T/step"; "$O/test-decode" "$l" "$T/data" "$T/step" < "$T/code" > "$T/out"; bad=$?
  if [ -s "$T/step" ]; then  # objdump ran over the beginning of these functions: list them again, from the right place, and compare everything
    while read -r s; do from "$l" "$s"; done < "$T/step" >> "$T/code"
    "$O/test-decode" "$l" "$T/data" < "$T/code" > "$T/out"; bad=$?
  fi
  cat "$T/out"; [ "$bad" = 0 ] || r=1
  # The prefixes objdump writes out before the mnemonic have to be allowed here, or the reference loses the very instructions the search is most likely
  # to walk past. LOCK is left out on purpose: that form raises an invalid-opcode fault instead of running as BSR in silence, so it is not this hazard.
  awk -F'\t' '$3 ~ /^((cs|ss|ds|es|fs|gs|addr32|data16|rex[.WRXB]*) )*(lzcnt|tzcnt|repz bs[fr]) / {sub(/:.*/, "", $1); gsub(/ /, "", $1); print $1}' "$T/code" | "$O/test-find" "$l" "$T/data" || r=1
done
exit $r
