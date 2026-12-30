#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# check.sh DIR: checks the ponte built in DIR without another processor or administrator rights. The differential test runs twice, once through
# the translator and once through the C emulator written from Intel's manual: the results must be equal bit by bit.
set -u; O=$(realpath "${1:?directory}"); r=0
if grep -q ' avx2 ' /proc/cpuinfo || ! grep -q ' avx ' /proc/cpuinfo; then echo "SKIPPED: this test needs a processor with AVX and without AVX2 (here nothing would be translated)"; exit 0; fi
T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT
"$O/ponte-v3" "$O/test-sigaltstack" || r=1
GLIBC_TUNABLES=glibc.malloc.arena_max=2 "$O/ponte-v3" "$O/test-sigaltstack" > /dev/null || { echo "with GLIBC_TUNABLES already set: WRONG"; r=1; }
env --block-signal=ILL,SEGV "$O/ponte-v3" "$O/test-sigaltstack" > /dev/null || { echo "started with signals blocked: WRONG"; r=1; }

echo "processes, signals and threads:"
timeout -s KILL 60 "$O/ponte-v3" "$O/test-process" "$O/libsilent-a.so" "$O/libsilent-b.so" || r=1
if grep -qw cpuid_fault /proc/cpuinfo; then
  echo "the same, started through ponte's loader, as the kernel does:"
  timeout -s KILL 60 "$O/test-started" "$O/libsilent-a.so" "$O/libsilent-b.so" || { echo "WRONG"; r=1; }
fi

echo "LZCNT and TZCNT, which this processor executes wrong in silence:"
"$O/ponte-v3" "$O/test-silent" "$O/libsilent-a.so" "$O/libsilent-b.so" || r=1
# the same libraries in the system's folder, where the search starts differently. The change is seen only by this test
if unshare -rm true 2> /dev/null; then
  echo "the same, with the libraries under /usr/lib:"
  unshare -rm bash -c 'mount --bind "$0" /usr/lib/modprobe.d && exec "$0/ponte-v3" "$0/test-silent" /usr/lib/modprobe.d/libsilent-{a,b}.so' "$O" || r=1
else echo "skipped: libraries under /usr/lib (this system does not allow user namespaces)"; fi
"$O/ponte-v3" "$O/test-prefix" "$O/libprefix.so" || r=1

for m in off on; do ( export PONTE_SLOW=$m; "$O/ponte-v3" --cpuid off "$O/difftest" > "$T/$m" 2>&1; echo "exit $?" >> "$T/$m" ) & done; wait
n=$(grep -c . "$T/off")
if cmp -s "$T/off" "$T/on" && [ "$n" -gt 500 ] && grep -qx 'exit 0' "$T/off"; then echo "instruction test: $n lines equal on both paths"; else echo "instruction test: DIFFERENCE ($n lines)"; diff "$T/off" "$T/on" | head -5; r=1; fi
for m in off on; do PONTE_SLOW=$m "$O/ponte-v3" --cpuid off "$O/test-manual" || r=1; done
"$O/ponte-v3" --cpuid off "$O/fuzz-fma" 300000 || r=1
[ $r = 0 ] && echo "ALL RIGHT" || echo "SOMETHING FAILED"
exit $r
