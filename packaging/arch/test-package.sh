#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# test-package.sh PACKAGE: installs the package, checks what it put on the system, and removes it. RUN IT AS ROOT IN A THROWAWAY CONTAINER OR VIRTUAL MACHINE.
# It checks packaging only. Whether ponte works is for tests/check.sh (old processor) and tests/check-emulated.sh (anywhere).
set -u; export LC_ALL=C; P=$(realpath "${1:?package}"); r=0; [ "$(id -u)" = 0 ] || { echo "run as root, in a container"; exit 2; }
for t in strings pacman find; do command -v $t > /dev/null || { echo "$t is missing: nothing can be checked"; exit 2; }; done
is() { if [ "$2" = "$3" ]; then echo "right  $1"; else echo "WRONG  $1 (expected '$3', got '$2')"; r=1; fi; }
here() { find /usr /etc -path /usr/share/doc -prune -o -name '*ponte*' -print 2> /dev/null | sort; }
is "nothing of ponte before" "$(here)" ""
pacman -U --noconfirm "$P" > /tmp/install.log 2>&1; is "it installs" $? 0; is "without complaints" "$(grep -iE '^(error|warning)|command not found|No such file' /tmp/install.log)" ""
is "every file is in place, unaltered" "$(pacman -Qkk ponte-v3 2>&1 | grep -v '^ponte-v3: [0-9]* total files, 0 altered files$')" ""
for f in /usr/bin/ponte-v3 /usr/lib/ponte-v3/{libponte_v3.so,ld-ponte-v3.so,ponte.bpf.o,kernel} /usr/lib/systemd/system/ponte-v3.service; do is "$f" "$([ -s "$f" ] && echo there)" there; done
is "no service turned on by itself" "$(find /etc/systemd /usr/lib/systemd -name 'ponte*' -path '*wants*' | wc -l)" 0
is "a native program still runs, and ld.so has nothing to say" "$(ponte-v3 echo hello 2>&1)" hello
is "it says what is missing here" "$(ponte-v3 --status | grep -c 'automatic starting')" 1
# the package may be opened by anybody: nothing of the machine that built it, beyond the neutral folder names of the build
is "no home folder in the files" "$(pacman -Qlq ponte-v3 | while read -r f; do [ -f "$f" ] && strings -a "$f" | grep -E '/home/|/root/|/Users/' | sed "s|^|$f: |"; done | head -5)" ""
pacman -R --noconfirm ponte-v3 > /dev/null 2>&1; is "it uninstalls" $? 0
is "nothing of ponte after" "$(here)" ""
[ $r = 0 ] && echo "PACKAGE RIGHT" || echo "PACKAGE WRONG"; exit $r
