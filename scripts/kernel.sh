#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# kernel.sh on|off|status: puts ponte into, and takes it out of, the way the kernel starts programs (binfmt_misc with BPF). Installed as
# /usr/lib/ponte-v3/kernel and called by ponte-v3.service. "on" again redoes the registration (packages do that when they upgrade).
set -u; D=${PONTE_LIBDIR:-/usr/lib/ponte-v3}; B=/proc/sys/fs/binfmt_misc; P=/sys/fs/bpf/ponte-v3
fail() { echo "ponte-v3: $*" >&2; exit 1; }
remove() { [ -e $B/ponte-v3 ] && echo -1 > $B/ponte-v3; rm -rf /sys/fs/bpf/ponte-v3; }
case ${1:-status} in
  on)
    grep -q ' avx2 ' /proc/cpuinfo && { echo "this processor already has AVX2: ponte is not needed"; exit 0; }
    grep -q ' cpuid_fault ' /proc/cpuinfo || fail "this processor cannot intercept CPUID; use the command: ponte-v3 program"
    [ -e $B/register ] || mount -t binfmt_misc binfmt_misc $B 2>/dev/null; [ -e $B/register ] || fail "the kernel has no binfmt_misc"
    grep -qa binfmt_misc_ops /sys/kernel/btf/vmlinux || { echo "this kernel ($(uname -r)) lacks CONFIG_BINFMT_MISC_BPF: automatic starting stays off; use: ponte-v3 program"; exit 0; }
    remove; mkdir -p $P
    bpftool struct_ops register "$D/ponte.bpf.o" $P > /run/ponte-v3.log 2>&1 || { remove; fail "the kernel refused the recogniser; the command 'ponte-v3 program' still works. Details: /run/ponte-v3.log"; }
    { echo ':ponte-v3:B::::ponte_v3:D' > $B/register && echo "+ld $D/ld-ponte-v3.so" > $B/ponte-v3 && echo 1 > $B/ponte-v3; } || { remove; fail "the kernel refused the registration"; }
    echo "x86-64-v3 programs now start through ponte, with no special command";;
  off) remove; echo "ponte no longer takes part in starting programs; the command 'ponte-v3 program' still works";;
  status)
    if [ -e $B/ponte-v3 ] && grep -q enabled $B/ponte-v3; then echo "automatic starting: on"; elif ! grep -qa binfmt_misc_ops /sys/kernel/btf/vmlinux 2>/dev/null; then echo "automatic starting: this kernel ($(uname -r)) lacks the feature; use: ponte-v3 program"; exit 1
    elif grep -qw 'ponte.v3=off' /proc/cmdline; then echo "automatic starting: off for this boot, as requested (ponte.v3=off)"; exit 1
    else echo "automatic starting: off. To turn it on: sudo systemctl start ponte-v3"; exit 1; fi;;
  *) sed -n '4,5s/^# //p' "$0"; exit 2;;
esac
