#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# kernel-integration.sh V3DIR: proves automatic starting with the running kernel. RUN IT AS ROOT IN A VIRTUAL MACHINE: it turns the kernel's
# registration on and off and briefly enables BPF statistics.
# Needs: ponte-v3 installed, a processor without AVX2 (or a VM that hides it), CONFIG_BINFMT_MISC_BPF, python3, zstd, rg, gcc with -m32 support (optional).
# V3DIR holds programs compiled for x86-64-v3, for example from a distribution that ships them (CachyOS, or your own build):
#   marked by the compiler: zstd gawk python3.14      using v3 without the mark: fd rg sqlite3      from this repository: test-sigaltstack and,
#   in a folder called "silent": test-silent libsilent-a.so libsilent-b.so
set -u; V=$(realpath "${1:?directory with x86-64-v3 programs}"); [ "$(id -u)" = 0 ] || { echo "run as root, in a virtual machine"; exit 2; }
W=$(mktemp -d /tmp/ponte-test.XXXXXX); chmod 755 "$W"; cp -R "$V"/* "$W"/; cd "$W" || exit 2; K=/usr/lib/ponte-v3/kernel; good=0; bad=0
is() { if [ "$2" = "$3" ]; then good=$((good + 1)); else bad=$((bad + 1)); echo "FAILED: $1 (expected '$3', got '$2')"; fi; }
ulimit -c 0  # some of these crash on purpose
first() { "$@" 2>&1 | head -1 | tr -d '\0'; }
printf 'int main(void){return 7;}' > s.c; gcc -O1 -static -o static s.c 2>/dev/null; gcc -O1 -m32 -o p32 s.c 2>/dev/null
$K off > /dev/null; is "before: ld.so refuses v3" "$(first ./zstd --version | grep -c 'ISA level')" 1
is "turn on" "$($K on; echo $?)" "$(printf 'x86-64-v3 programs now start through ponte, with no special command\n0')"
is "status" "$(ponte-v3 --status)" "automatic starting: on"
is "marked: zstd starts" "$(first ./zstd --version | grep -c 'Zstandard CLI')" 1
head -c 2000000 "$(ldconfig -p | awk '/libcrypto\.so\.3 .*x86-64/ {print $NF; exit}')" > e; ./zstd -q -3 e -o e.zst && zstd -q -d e.zst -o s; is "v3 zstd compresses, the native one decompresses, identical" "$(cmp e s && echo yes)" yes
is "the program is still itself, with a clean environment" "$(./python3.14 -c 'import os,sys; print(os.readlink("/proc/self/exe") == sys.argv[1], sys.argv[2:], [k for k in os.environ if k in ("LD_PRELOAD","GLIBC_TUNABLES") or k.startswith("PONTE")])' "$W/python3.14" a 'b c')" "True ['a', 'b c'] []"
is "v3 child of a v3 program" "$(./python3.14 -c 'import subprocess; print(subprocess.run(["./gawk","BEGIN{print 6*7}"],capture_output=True,text=True).stdout.strip())')" 42
is "a native child does not load ponte" "$(./python3.14 -c 'import subprocess; print(subprocess.run(["bash","-c","grep -c libponte /proc/$$/maps"],capture_output=True,text=True).stdout.strip())')" 0
./fd --version > /dev/null 2>&1; is "unmarked: crashes the first time" $? 132
ponte-v3 --remember ./fd ./rg ./sqlite3 ./test-sigaltstack > /dev/null
is "remembered: fd (Rust)" "$(first ./fd -d1 . /etc | grep -c .)" 1; is "remembered: rg (Rust) equals the native one" "$(./rg -c a e)" "$(rg -c a e)"
is "remembered: sqlite3" "$(./sqlite3 :memory: 'with recursive c(x) as (select 1 union all select x+1 from c where x<9999) select sum(x*x) from c')" 333283335000
is "small signal stack" "$(./test-sigaltstack)" "small signal stack: right"
ponte-v3 --forget ./rg; ./rg --version > /dev/null 2>&1; is "forgotten: crashes again" $? 132
echo 'int main(void) { return __builtin_cpu_supports("avx2") != 0; }' > c.c
if gcc -O1 -Wl,-z,x86-64-v3 -o cpu c.c 2>/dev/null; then
  ./cpu; is "started automatically, a program sees the processor that is there" $? 0; ponte-v3 ./cpu; is "started by the command, it sees the v3 level" $? 1
else echo "skipped: what programs see in CPUID (no compiler)"; fi
if [ -d silent ]; then mount --bind silent /usr/lib/modprobe.d; is "LZCNT and TZCNT in libraries under /usr/lib" "$(ponte-v3 silent/test-silent /usr/lib/modprobe.d/libsilent-{a,b}.so | tail -1)" OK; umount /usr/lib/modprobe.d; fi
is "native: nothing of ponte in the process" "$(bash -c 'grep -c ponte /proc/$$/maps')" 0
for p in static p32; do [ -e $p ] || { echo "skipped: $p (no compiler support)"; continue; }; python3 -c 'import os,sys; os.setxattr(sys.argv[1], "user.ponte-v3", b"1")' $p; ./$p; is "$p with the mark stays native" $? 7; done
printf '#!%s/gawk -f\nBEGIN { print "script" }\n' "$W" > r.sh; chmod +x r.sh; is "script whose interpreter is v3" "$(./r.sh)" script
cp zstd suid; chmod 4755 suid; is "privileged program (setuid): ponte stays out" "$(setpriv --reuid 1000 --clear-groups ./suid --version 2>&1 | grep -c 'ISA level')" 1
is "without ponte by choice: PONTE_V3=off" "$(PONTE_V3=off first ./zstd --version | grep -c 'ISA level')" 1
mkdir -p j v; cp zstd j/; is "sandbox without ponte: the usual message, not a new error" "$(unshare -m bash -c 'mount --bind v /usr/lib/ponte-v3; j/zstd --version' 2>&1 | grep -c 'ISA level')" 1
is "40 programs at the same time" "$(for _ in $(seq 40); do ./zstd --version & done 2>/dev/null | grep -c Zstandard)" 40
cp /usr/bin/true nothing; echo 1 > /proc/sys/kernel/bpf_stats_enabled; for ((i = 0; i < 300; i++)); do ./nothing; done; echo 0 > /proc/sys/kernel/bpf_stats_enabled
bpftool prog show 2>/dev/null | sed -n 's/.*recognise.*run_time_ns \([0-9]*\) run_cnt \([0-9]*\).*/\1 \2/p' | awk '{printf "cost per native program started: %.1f us\n", $1/$2/1000}'
$K on > /dev/null; is "turning on again redoes the registration" "$(first ./zstd --version | grep -c 'Zstandard CLI')" 1
$K off > /dev/null; is "turning off restores the ordinary behaviour" "$(first ./zstd --version | grep -c 'ISA level')" 1; is "nothing is left behind" "$(find /proc/sys/fs/binfmt_misc /sys/fs/bpf -maxdepth 1 -name '*ponte*' | wc -l)" 0
is "the ponte-v3 command still works" "$(first ponte-v3 ./zstd --version | grep -c 'Zstandard CLI')" 1
echo "kernel integration: $good right, $bad wrong"; cd /; rm -rf "${W:?}"; [ $bad = 0 ]
