# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
#
# make                  build everything into build/
# make check            self-test: translator against emulator (needs a processor with AVX and without AVX2)
# make check-portable   the tests that run on any x86-64 machine
# make install          DESTDIR works as usual. With a PREFIX other than /usr, the units and scripts/kernel.sh need their paths edited

CC      ?= gcc
CLANG   ?= clang
PREFIX  ?= /usr
LIBDIR  ?= $(PREFIX)/lib/ponte-v3
UNITDIR ?= $(PREFIX)/lib/systemd
B       := build
WARN    := -Wall -Wextra

ALL := $(B)/libponte_v3.so $(B)/ponte-v3 $(B)/ld-ponte-v3.so $(B)/ponte.bpf.o

all: $(ALL)
tests: $(B)/difftest $(B)/test-sigaltstack $(B)/test-decode $(B)/test-find $(B)/test-silent $(B)/libsilent-a.so $(B)/libsilent-b.so $(B)/libtables.so $(B)/test-process $(B)/test-started $(B)/test-manual $(B)/fuzz-fma $(B)/test-prefix $(B)/libprefix.so

$(B):
	mkdir -p $@

# The library runs inside other programs: hidden symbols, no stack protector (it runs before TLS is ready), first in the constructor order.
$(B)/libponte_v3.so: src/ponte.c src/translate.c src/emulate.c src/decode.c src/find.c src/gate.S src/ponte.h src/translate.h src/decode.h src/find.h $(B)/private.o | $(B)
	$(CC) -O2 -march=ivybridge -fPIC -shared $(WARN) -fvisibility=hidden -fno-stack-protector -Wl,-z,initfirst -o $@ $(filter %.c %.S %.o,$^) -ldl -lm

$(B)/private.o: src/private.c | $(B)
	$(CC) -O2 -march=ivybridge -fPIC $(WARN) -fno-builtin -fno-tree-loop-distribute-patterns -fno-stack-protector -c -o $@ $<

$(B)/ponte-v3: src/launch.c src/remember.c src/emulate.c src/decode.c src/ponte.h src/decode.h | $(B)
	$(CC) -O2 -march=ivybridge $(WARN) -DLIBDIR='"$(LIBDIR)"' -o $@ $(filter %.c,$^) -lm

# The loader runs before libc exists: freestanding, position independent, no external symbols.
LOADER := $(CC) -O2 -march=x86-64 -mno-red-zone -fPIE -static-pie -nostdlib -ffreestanding -fno-stack-protector -fno-builtin -fcf-protection=none $(WARN) \
	  -Wl,-z,noexecstack,-z,relro,-z,now,--no-dynamic-linker
$(B)/ld-ponte-v3.so: src/loader.c | $(B)
	$(LOADER) -DLIBDIR='"$(LIBDIR)"' -o $@ $<

$(B)/ponte.bpf.o: src/ponte.bpf.c | $(B)
	$(CLANG) -O2 -g -fdebug-compilation-dir=. -Wall -target bpf -idirafter /usr/include/$(shell $(CC) -print-multiarch) -c $< -o $@

$(B)/difftest-list.h: tests/gen-difftest.sh tests/difftest-extra.h | $(B)
	cd tests && bash gen-difftest.sh ../$@

# Built for plain AVX on purpose: every v3 instruction in it is written out in assembly, so the compiler cannot add others.
$(B)/difftest: tests/difftest.c $(B)/difftest-list.h
	$(CC) -O1 -w -mno-red-zone -mavx -I$(B) -Itests -o $@ $<

$(B)/test-sigaltstack: tests/test-sigaltstack.c | $(B)
	$(CC) -O2 -march=x86-64-v3 -Wall -o $@ $<

$(B)/test-decode: tests/test-decode.c tests/load.h src/find.c src/decode.c src/find.h src/decode.h | $(B)
	$(CC) -O2 $(WARN) -Isrc -Itests -o $@ $(filter %.c,$^)

$(B)/test-find: tests/test-find.c tests/load.h src/find.c src/decode.c src/find.h src/decode.h | $(B)
	$(CC) -O2 $(WARN) -Isrc -Itests -o $@ $(filter %.c,$^)

$(B)/libtables.so: tests/tables.S | $(B)
	$(CC) -shared -o $@ $<

$(B)/libprefix.so: tests/prefix.S | $(B)
	$(CC) -shared -o $@ $<

# Two libraries of the same size, so that the second lands where the first was
$(B)/libsilent-a.so $(B)/libsilent-b.so: $(B)/libsilent-%.so: tests/silent.S | $(B)
	$(CC) -shared -DN=3000 -DSALT=$(if $(filter a,$*),1,2) -o $@ $<

$(B)/test-process: tests/test-process.c | $(B)
	$(CC) -O1 -mavx $(WARN) -pthread -o $@ $<

# The same test, started the way the kernel does it, but without the kernel: the program itself names ponte's loader, one that looks for the library here
$(B)/test-started: tests/test-process.c src/loader.c $(B)/libponte_v3.so | $(B)
	$(LOADER) -DLIBDIR='"$(abspath $(B))"' -o $(B)/ld-ponte-v3-test.so src/loader.c
	$(CC) -O1 -mavx $(WARN) -pthread -Wl,--dynamic-linker=$(abspath $(B))/ld-ponte-v3-test.so -o $@ $<

$(B)/test-silent: tests/test-silent.c | $(B)
	$(CC) -O1 -mavx $(WARN) -o $@ $<

$(B)/test-prefix: tests/test-prefix.c | $(B)
	$(CC) -O1 -mavx $(WARN) -o $@ $<

# Plain AVX, like difftest: the only foreign instructions are the ones written out in assembly
$(B)/test-manual: tests/test-manual.c | $(B)
	$(CC) -O1 -mavx $(WARN) -o $@ $<

$(B)/fuzz-fma: tests/fuzz-fma.c | $(B)
	$(CC) -O2 -Wall -o $@ $< -lm

check: all tests check-portable
	bash tests/check.sh $(B)

check-portable: $(B)/test-decode $(B)/test-find $(B)/libsilent-a.so $(B)/libtables.so $(B)/libprefix.so
	bash tests/check-decode.sh $(B)

install: all
	install -Dm755 $(B)/ponte-v3 $(DESTDIR)$(PREFIX)/bin/ponte-v3
	install -Dm755 $(B)/libponte_v3.so $(B)/ld-ponte-v3.so -t $(DESTDIR)$(LIBDIR)
	install -Dm644 $(B)/ponte.bpf.o -t $(DESTDIR)$(LIBDIR)
	install -Dm755 scripts/kernel.sh $(DESTDIR)$(LIBDIR)/kernel
	ln -sfn $(PREFIX)/bin/ponte-v3 $(DESTDIR)$(LIBDIR)/ponte-v3
	install -Dm644 systemd/ponte-v3.service -t $(DESTDIR)$(UNITDIR)/system
	install -Dm644 systemd/ponte-v3-learn.path systemd/ponte-v3-learn.service -t $(DESTDIR)$(UNITDIR)/user
	install -Dm644 COPYING LICENSES/GPL-2.0-or-later.txt -t $(DESTDIR)$(PREFIX)/share/licenses/ponte-v3

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/ponte-v3 $(DESTDIR)$(UNITDIR)/system/ponte-v3.service
	rm -f $(DESTDIR)$(UNITDIR)/user/ponte-v3-learn.path $(DESTDIR)$(UNITDIR)/user/ponte-v3-learn.service
	rm -f $(addprefix $(DESTDIR)$(LIBDIR)/,libponte_v3.so ld-ponte-v3.so ponte.bpf.o kernel ponte-v3)
	rm -f $(addprefix $(DESTDIR)$(PREFIX)/share/licenses/ponte-v3/,COPYING GPL-2.0-or-later.txt)

clean:
	rm -rf build

.PHONY: all tests check check-portable install uninstall clean
