# ponte-v3

[![ci](https://github.com/LEIQUIze/ponte-v3/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/LEIQUIze/ponte-v3/actions/workflows/ci.yml)
[![version](https://img.shields.io/github/v/release/LEIQUIze/ponte-v3?include_prereleases&label=version)](https://github.com/LEIQUIze/ponte-v3/releases)
[![licence](https://img.shields.io/badge/licence-GPL--3.0--or--later-blue)](COPYING)

Run Linux programs compiled for **x86-64-v3** on processors that have AVX but not AVX2, such as Intel's Ivy Bridge (2012).

[Português](README.pt-BR.md) · **[Download](https://github.com/LEIQUIze/ponte-v3/releases)** · [Install](#install) · [Limits](#limits) · [Documentation](#documentation) · [Report a problem](https://github.com/LEIQUIze/ponte-v3/issues/new/choose)

Some distributions and projects now ship programs that need AVX2, FMA, BMI1, BMI2, LZCNT and MOVBE. On an older processor they stop with
`CPU ISA level is lower than required` or `Illegal instruction`. With ponte-v3 installed, they start like any other program: the parts that already
run natively stay native, and only the missing instructions are translated, once, into equivalent AVX1, SSE4.2 and integer code.

**This is translation, not hardware support.** Your processor does not gain AVX2. Tested programs give the right results, some at native speed and some
at less than half of it. It also has one serious kind of limit, which you should [read before relying on it](#limits). ("Ponte" is Portuguese for "bridge".)

**Is it for you?** Run `grep -o -w -m1 avx2 /proc/cpuinfo`. If it prints `avx2`, you do not need this. If it prints nothing, and
`grep -o -w -m1 avx /proc/cpuinfo` prints `avx`, it may help.

## Status

**Experimental.** Releases are pre-releases until people have confirmed it on more than one processor.

| | |
|---|---|
| Developed and tested on | Intel Core i3-3227U (Ivy Bridge), Arch Linux, kernel 7.3, glibc 2.44 |
| Other processors with AVX and without AVX2 (Sandy Bridge, AMD Bulldozer to Steamroller, Jaguar) | **untested**; the build targets Ivy Bridge and uses FSGSBASE and F16C, so Sandy Bridge would need changes |
| Processors with AVX2 | ponte stays out of the way |
| Certification | none; this is an independent project, not affiliated with Intel, AMD, Arch Linux or CachyOS |

## Install

**Arch Linux:** download `ponte-v3-…-x86_64.pkg.tar.zst` and `SHA256SUMS` from the [latest release](https://github.com/LEIQUIze/ponte-v3/releases), then:

```sh
sha256sum -c SHA256SUMS --ignore-missing
sudo pacman -U ponte-v3-*-x86_64.pkg.tar.zst
sudo systemctl enable --now ponte-v3.service
systemctl --user enable --now ponte-v3-learn.path      # optional: learn from crashes
```

**Check that it works:** `ponte-v3 --status` should say `automatic starting: on`. Then start a program that used to be refused.

**Other distributions:** there are no packages for them, because nobody has tested any. Build from source; you need gcc, clang, make, libbpf headers, bpftool,
zstd and systemd:

```sh
make
make check                 # on the old processor: about 30 seconds
sudo make install
sudo systemctl daemon-reload
sudo systemctl enable --now ponte-v3.service
systemctl --user enable --now ponte-v3-learn.path      # optional: learn from crashes
```

To build the Arch package yourself, run `makepkg` in [`packaging/arch`](packaging/arch).

To upgrade, install the new version and run `sudo systemctl restart ponte-v3`.

**To remove it**, first turn off the learning unit if you turned it on, because the package manager cannot do that for your user. Then, on Arch Linux:

```sh
systemctl --user disable --now ponte-v3-learn.path
sudo pacman -R ponte-v3
```

If you installed from source, replace the second line with `sudo systemctl disable --now ponte-v3` and `sudo make uninstall`. Two things stay behind, and both
are harmless: the notes of the learning unit in `~/.local/state/ponte-v3`, which you can delete, and the `user.ponte-v3` attribute on the programs that you or that
unit marked. Nothing else in your programs was changed.

## Use

Nothing, in most cases. With the service on, a program marked as x86-64-v3 by its compiler just starts.

| To | Run |
|---|---|
| see whether automatic starting is on | `ponte-v3 --status` |
| remember a program that uses v3 without saying so (common in Rust) | `ponte-v3 --remember program` |
| undo that | `ponte-v3 --forget program` |
| run one program through ponte by hand | `ponte-v3 program arguments` |
| run a program without ponte | `PONTE_V3=off program` |
| turn everything off | `sudo systemctl disable --now ponte-v3`, or `ponte.v3=off` on the kernel command line |

Automatic starting needs a kernel with `CONFIG_BINFMT_MISC_BPF` (7.x). On other kernels the `ponte-v3 program` command still works.

It does **not** happen by itself for static programs, AppImages, Windows programs under Wine, setuid programs (ponte refuses to enter them, on
purpose) and programs inside Flatpak. `ponte-v3 wine program.exe` works by hand, `ponte-v3 ./Program.AppImage` should too (untested), and static programs do
not work at all.

## How fast

CPU time on the i3-3227U, best of three. "Native" is Arch's ordinary build of the same program; "v3" is CachyOS's x86-64-v3 build, with its own v3
libraries, running through ponte. One machine: read these as an order of magnitude, and measure your own programs before drawing conclusions.

| Work | Native | v3 through ponte | Ratio |
|---|---:|---:|---:|
| gawk, summing fields | 0.75 s | 0.66 s | 0.88 |
| gzip -6 | 2.72 s | 2.51 s | 0.92 |
| lua, numeric loop | 1.71 s | 1.70 s | 0.99 |
| xz -2 | 2.39 s | 2.38 s | 0.99 |
| zstd -3 | 0.47 s | 0.59 s | 1.27 |
| brotli -5 | 2.31 s | 5.66 s | 2.45 |

If a program has an ordinary build, that build is the better choice. ponte-v3 is for the ones that do not. The same zstd run takes 2.8 s under QEMU's
user-mode emulation, which translates everything. For native programs, the check at start-up costs about 2 microseconds each.

## How it is tested

- 545 instruction forms give the same results through the translator, through a separate C emulator, and under QEMU 11, which is independent of this project.
- 95 runs of real x86-64-v3 programs (zstd, brotli, xz, gzip, FLAC, x264, dav1d, OpenSSL, SQLite, Python, ripgrep, gawk) give the right output, with
  their libraries inside and outside `/usr/lib`. The reference is QEMU running the same files for 92 of them, and an ordinary build for 3.
- The search for LZCNT and TZCNT, which an old processor runs wrong without any error, agrees with objdump on 157 programs and libraries.
- The decoder agrees with objdump on 23 million instructions: 144 files from x86-64-v3 packages, and 6 large ordinary libraries.
- Translated double-precision FMA equals glibc's exact `fma()` on millions of adversarial operands.
- `fork`, signals and threads around the translations have a test of their own, written after a separate review, by another AI model instance, broke an earlier draft.
- 29 checks of automatic starting run in a virtual machine with a real kernel, setuid programs and sandboxes included.

[docs/TESTING.md](docs/TESTING.md) says how to repeat them and what they do not cover.

## Limits

**Read this one first.** Ivy Bridge does not refuse LZCNT and TZCNT: it runs them as BSR and BSF, with a different result and no error. ponte has to find
each of them before it runs, and a miss means a program that computes wrong results in silence. In the 157 programs and libraries of our tests none was missed, but
that is evidence, not proof, and there are places where the search can arrive too late:

- the constructors of a library opened with `dlopen`, which run before the search;
- code that a program writes at run time (JIT compilers). Programs that start automatically are told the truth about the processor, so their JIT
  compilers should not use these instructions. Programs started with `ponte-v3 program` are told that they have them: do not run a JIT that way;
- Windows programs under Wine, until their first missing instruction of another kind;
- TZCNT of zero in a library under `/usr/lib`, until that library's first missing instruction;
- code before the first or after the last known function, in the few files whose constants share the code segment;
- libraries opened with `dlmopen`, and those that glibc opens by itself (name services, character sets);
- a plug-in that two threads open and close at the same time (seen only with a delay added on purpose);
- an LZCNT right after data placed in the middle of code, which only handwritten assembly does. The opposite can happen too: a constant in the middle
  of code that holds the same bytes would be changed.

For results that matter, compare with an ordinary build at least once.

The others:

- No AVX-512, AES-NI, RDRAND or other extensions outside x86-64-v3.
- The sticky exception flags in MXCSR may end up with extra bits set after operations on infinities.
- A signal that arrives in the middle of a translation shows the handler the address of the translation, not the original one.
- Programs with anti-cheat or anti-tamper protection may reject a library that patches code in memory. A program that copies or checksums its own
  code sees the patches.
- Libraries that choose their routines while they load (IFUNC) see the v3 level, and pick the routines that have to be translated: right, but slower.
- The program's glibc must be an ordinary one. A system or container where glibc itself was compiled for x86-64-v3 does not work.
- Commercial games and long daily use are not tested.

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how it works, file by file, and where to start reading
- [docs/TESTING.md](docs/TESTING.md): the tests and their blind spots
- [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md): diagnosis and recovery
- [CONTRIBUTING.md](CONTRIBUTING.md): how to help, even without an old processor
- [MAINTAINING.md](MAINTAINING.md), [ROADMAP.md](ROADMAP.md), [CHANGELOG.md](CHANGELOG.md), [SECURITY.md](SECURITY.md)

## Licence and authorship

ponte-v3 is free software under the [GNU GPL, version 3 or later](COPYING). You may use, study, change, sell and redistribute it; if you distribute a
modified version, you must offer its source under the same terms. The one exception is `src/ponte.bpf.c`: it runs inside the kernel, which is
under version 2, so it is under the GPL, version 2 or later.

The project was started and is directed by [LEIQUIze](https://github.com/LEIQUIze). Most of the code was written by an AI model under that direction.
[COPYRIGHT.md](COPYRIGHT.md) explains what that means for authorship and rights.
