#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# compare-with-qemu.sh DIR [qemu-x86_64]: the same test binary under ponte-v3 and under QEMU's user-mode emulation of a Haswell; the outputs must be
# equal. QEMU is an independent reference: it shares no code with ponte. ROUNDS=n changes how many operands each form gets (default 300).
set -u; O=$(realpath "${1:?directory}"); Q=${2:-qemu-x86_64}; N=${ROUNDS:-300}
command -v "$Q" > /dev/null || { echo "SKIPPED: $Q not found"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT
"$O/ponte-v3" --cpuid off "$O/difftest" "" "$N" > "$T/ponte" & "$Q" -cpu Haswell "$O/difftest" "" "$N" > "$T/qemu"; wait
n=$(grep -c . "$T/qemu")
if cmp -s "$T/ponte" "$T/qemu" && [ "$n" -gt 500 ]; then echo "QEMU and ponte agree on $n instruction forms, $N rounds each"; else echo "DIFFERENCE between QEMU and ponte"; diff "$T/ponte" "$T/qemu" | head -20; exit 1; fi
