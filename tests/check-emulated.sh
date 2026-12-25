#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# check-emulated.sh DIR [qemu-x86_64]: exercises the translator and the emulator on ANY x86-64 machine: QEMU imitates an Ivy Bridge, ponte runs inside
# it, and the results are compared with those of QEMU imitating a Haswell, which has the instructions. This is what CI runs.
# It does not cover CPUID interception, starting by the kernel, threads or speed: for those, use check.sh on a real processor.
set -u; O=$(realpath "${1:?directory}"); Q=${2:-qemu-x86_64}; N=${ROUNDS:-60}; r=0
command -v "$Q" > /dev/null || { echo "$Q not found"; exit 1; }
ulimit -c 0  # some runs crash on purpose, and QEMU would leave memory dumps, with the environment inside, in the current folder
T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT
ivy() { "$Q" -cpu IvyBridge -E LD_PRELOAD="$O/libponte_v3.so" -E PONTE_MEM=off -E PONTE_CPUID=off -E PONTE_SLOW="$1" "${@:2}"; }
echo "without ponte these must fail (otherwise this check would prove nothing):"
if "$Q" -cpu IvyBridge "$O/difftest" vpaddb 1 > /dev/null 2>&1; then echo "  an AVX2 instruction ran: this QEMU does not imitate an Ivy Bridge"; exit 1; fi
if "$Q" -cpu IvyBridge "$O/test-silent" "$O/libsilent-a.so" "$O/libsilent-b.so" 2>&1 | grep -q 'function .*right$'; then echo "  LZCNT gave the right result: this QEMU does not imitate an Ivy Bridge"; exit 1; fi
echo "  they do"

"$Q" -cpu Haswell "$O/difftest" "" "$N" > "$T/reference" 2> /dev/null &
for m in off on; do ivy $m "$O/difftest" "" "$N" > "$T/$m" 2> "$T/$m.err" & done; wait
[ "$(grep -c . "$T/reference")" -gt 500 ] || { echo "the reference run failed"; exit 1; }
# QEMU is a witness, not a judge: some versions get an instruction wrong (8.2: the carry flag of BLSI). Intel's manual decides, and a witness that contradicts
# it loses its say about that instruction only
"$Q" -cpu Haswell "$O/test-manual" 3000 > "$T/witness" 2> /dev/null
grep -q "against Intel's manual" "$T/witness" || { echo "test-manual did not finish in the reference QEMU"; r=1; }
for x in $(sed -n 's/^WRONG \([a-z0-9]*\) .*/\1/p' "$T/witness" | sort -u); do
  echo "this version of QEMU contradicts Intel's manual about $x: $(grep -m1 "^$x " "$T/witness")"; for f in reference off on; do sed -i "/^i_${x}_/d" "$T/$f"; done
done
for m in off on; do ivy $m "$O/test-manual" 5000 2> /dev/null || r=1; done
n=$(grep -c . "$T/reference")
for m in off on; do
  [ $m = off ] && what=translator || what=emulator
  if cmp -s "$T/reference" "$T/$m"; then echo "$what: $n instruction forms equal to QEMU's Haswell, $N rounds each"
  else echo "$what: DIFFERENT from QEMU's Haswell"; diff "$T/reference" "$T/$m" | head -20; tail -3 "$T/$m.err"; r=1; fi
done
ivy off "$O/fuzz-fma" 20000 2> /dev/null || r=1
ivy off "$O/test-silent" "$O/libsilent-a.so" "$O/libsilent-b.so" 2> /dev/null || r=1
timeout -s KILL 400 "$Q" -cpu IvyBridge -E LD_PRELOAD="$O/libponte_v3.so" -E PONTE_MEM=off -E PONTE_CPUID=off "$O/test-process" "$O/libsilent-a.so" "$O/libsilent-b.so" 2> /dev/null || r=1
[ $r = 0 ] && echo "ALL RIGHT" || echo "SOMETHING FAILED"
exit $r
