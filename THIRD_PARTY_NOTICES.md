# Third-party software and publications

We know of no source code from other projects in this repository; [COPYRIGHT.md](COPYRIGHT.md) says why that is worded with care. What follows is needed to build, run or test ponte-v3, and comes from your distribution.

| Component | Used for | Licence | Ends up in what we build? |
|---|---|---|---|
| [GNU C Library](https://www.gnu.org/software/libc/) | every program and the library link to it | LGPL-2.1-or-later | no, linked at run time |
| [GCC](https://gcc.gnu.org/) headers and support code | compiling | GPL-3.0-or-later with the GCC Runtime Library Exception | small support code, covered by the exception |
| [libbpf](https://github.com/libbpf/libbpf) headers `bpf_helpers.h` and `bpf_tracing.h` | `src/ponte.bpf.c` | LGPL-2.1-only OR BSD-2-Clause | macros and declarations only |
| Linux kernel user-space headers | system calls and BPF | GPL-2.0 WITH Linux-syscall-note | declarations only |
| Linux kernel interfaces | `src/ponte.bpf.c` declares the few structures and functions it uses, written from the kernel's documentation and from the type information of a running kernel, not from its examples | GPL-2.0-only | names and types only |
| [LLVM/Clang](https://llvm.org/) | compiling `src/ponte.bpf.c` | Apache-2.0 WITH LLVM-exception | no |
| [bpftool](https://github.com/libbpf/bpftool) | loading the kernel's recogniser | GPL-2.0-only OR BSD-2-Clause | no, run as a program |
| [systemd](https://systemd.io/) | services, `coredumpctl` | LGPL-2.1-or-later and others | no, run as a program |
| [Zstandard](https://facebook.github.io/zstd/) | reading compressed core dumps | BSD-3-Clause OR GPL-2.0-only | no, run as a program |
| [GNU binutils](https://www.gnu.org/software/binutils/) (`objdump`), [Wine](https://www.winehq.org/), [Zig](https://ziglang.org/) | some of the tests | GPL-3.0-or-later, LGPL-2.1-or-later, MIT | no, run as programs |
| [libnotify](https://gitlab.gnome.org/GNOME/libnotify) | optional desktop notices | LGPL-2.1-or-later | no, run as a program |
| [QEMU](https://www.qemu.org/) | independent reference in the tests | GPL-2.0-only and others | no, run as a program |

## Publications

- Intel, *Intel 64 and IA-32 Architectures Software Developer's Manual*: the meaning of each instruction.
- Sylvie Boldo and Guillaume Melquiond, *Emulation of FMA and correctly rounded sums: proved algorithms using rounding to odd*, IEEE Transactions on
  Computers 57(4), 2008: the method behind the exact double-precision FMA.
- *System V Application Binary Interface, AMD64 Architecture Processor Supplement*: the x86-64-v3 level and the mark that compilers leave in programs.

## Names

Intel, Ivy Bridge, Haswell, AMD and other names belong to their owners and are used here only to say what the software works with. Nobody named in this
repository, distributions included, has endorsed or reviewed ponte-v3.
