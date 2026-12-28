# Ponte-v3 — x86-64-v3 Linux programs on CPUs without AVX2

[Português do Brasil](README.pt-BR.md) · [Compatibility](#status) · [Troubleshooting](docs/TROUBLESHOOTING.md) · [Install](#install) · [Remove](#remove) · [Security](SECURITY.md)

If a Linux program requires AVX2 and your CPU has AVX but lacks AVX2, try a compatible native build first. When only an x86-64-v3 binary is available, Ponte-v3 can translate missing instructions such as AVX2, FMA and BMI while the rest runs natively. Tests cover one Intel Ivy Bridge processor.

> **Experimental pre-release v1.2.0 — silent wrong results are possible.** Avoid valuable data, JITs and late-loaded plug-ins. Read the [limits](#limits). If output differs, stop and [report privately](SECURITY.md).

## Illegal instruction on Linux

| Symptom | First check |
|---|---|
| `CPU ISA level is lower than required` | Check which ISA level the program or a library requires. This translator does not cover v4. |
| `Illegal instruction` (SIGILL) | Check the build requirements and libraries. The signal alone cannot identify missing AVX2. |
| The program starts but output changes | Discard the output and follow the [silent error checklist](docs/TROUBLESHOOTING.md#wrong-results). |

Check which CPU features Linux exposes to the application.

```sh
grep -m1 '^flags' /proc/cpuinfo
```

Already have `avx2`? Investigate other causes first. No `avx`? This build is unsuitable. AVX without AVX2 is only a first filter. Check the hardware and build constraints below.

## How AVX2 emulation works

Ponte translates sequences of missing instructions into code the CPU can execute. A [software emulator](docs/ARCHITECTURE.md) handles instructions the translator cannot process. This does not add hardware AVX2 support. Some instructions can produce the wrong result without triggering `SIGILL`, so compare the output with a native reference.

## Status

The [v1.2.0 pre-release](https://github.com/LEIQUIze/ponte-v3/releases/tag/v1.2.0) has one tested configuration. See the [test results and gaps](docs/TESTING.md).

| Hardware | Evidence |
|---|---|
| Developed and tested on | Intel Core i3-3227U (Ivy Bridge), Arch Linux, kernel 7.3, glibc 2.44 |
| Other processors with AVX and without AVX2 (Sandy Bridge, AMD Bulldozer to Steamroller, Jaguar) | **untested**; the build targets Ivy Bridge and uses FSGSBASE and F16C, so Sandy Bridge would need changes |
| Processors with AVX2 | ponte stays out of the way |
| Certification | none; this is an independent project, not affiliated with Intel, AMD, Arch Linux or CachyOS |

## Install

**Arch Linux** · Use a test system with ordinary glibc. Automatic startup affects the whole system and requires systemd, `cpuid_fault` and a kernel with `CONFIG_BINFMT_MISC_BPF`. Static binaries and v3-only glibc are out of scope.

Download the package below and `SHA256SUMS` from [pre-release v1.2.0](https://github.com/LEIQUIze/ponte-v3/releases/tag/v1.2.0) into an empty directory. Missing files are skipped. Continue only if the exact package reports `OK`.

```sh
sha256sum -c SHA256SUMS --ignore-missing
```

```sh
sudo pacman -U ponte-v3-1.2.0-1-x86_64.pkg.tar.zst
```

For a one-off manual test on a compatible CPU, run `ponte-v3 program` with a trusted executable in place of `program`. Avoid JITs. To opt into system-wide automatic startup on a test machine, run

```sh
sudo systemctl enable --now ponte-v3.service
ponte-v3 --status
```

`automatic starting: on` confirms registration. If it stays off, see [startup checks](docs/TROUBLESHOOTING.md#automatic-startup). Compare a known v3 program’s output with a native build on the same disposable input. If they differ, stop and [report privately](SECURITY.md) without core dumps.

Optional crash learning can inspect several of your recent local core dumps after `SIGILL` and mark eligible executables for automatic translation. Enable it with `systemctl --user enable --now ponte-v3-learn.path` only if you want that behavior.

### Build from source

v1.2.0 ships an Arch package only. Other distributions are untested. Building requires GCC, Clang, make, libbpf headers, bpftool, zstd and systemd.

```sh
make
make check                 # on the old processor: about 30 seconds
sudo make install
sudo systemctl daemon-reload
```

To build the Arch package yourself, run `makepkg` in [`packaging/arch`](packaging/arch).

If automatic startup was enabled, restart it after upgrading with `sudo systemctl restart ponte-v3`.

## Remove

To skip automatic translation for one boot, append `ponte.v3=off` to the kernel command line. For permanent removal, first turn off the learning unit if you turned it on, because the package manager cannot do that for your user. Skip the first command below if learning was never enabled. On Arch Linux:

```sh
systemctl --user disable --now ponte-v3-learn.path
sudo pacman -R ponte-v3
```

If you installed from source, replace the pacman command with `sudo systemctl disable --now ponte-v3` and `sudo make uninstall`. The learning unit can leave a timestamp file at `$XDG_STATE_HOME/ponte-v3` (default `~/.local/state/ponte-v3`). Its modification time records the last check. The `user.ponte-v3` attribute can remain on marked executables. To remove a mark, run `ponte-v3 --forget program` before uninstalling.

## Use

With the service on, eligible compiler-marked binaries can start automatically. Replace `program` with the executable path. Avoid manual mode for JITs.

| To | Run |
|---|---|
| see whether automatic starting is on | `ponte-v3 --status` |
| remember a program that uses v3 without saying so (common in Rust) | `ponte-v3 --remember program` |
| undo that | `ponte-v3 --forget program` |
| run one program through ponte by hand | `ponte-v3 program arguments` |
| bypass automatic translation once | `PONTE_V3=off program` |
| disable automatic startup | `sudo systemctl disable --now ponte-v3`, or `ponte.v3=off` on the kernel command line |

Without kernel integration, a manual test may still be possible on a compatible CPU. Static binaries are unsupported. Automatic startup excludes setuid programs and does not cover AppImages, Windows programs under Wine or programs inside Flatpak. Do not assume that a game or a JIT is safe to run manually.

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

Use a native build for results that matter.

The others:

- No AVX-512, AES-NI, RDRAND or other extensions outside x86-64-v3.
- The sticky exception flags in MXCSR may end up with extra bits set after operations on infinities.
- A signal that arrives in the middle of a translation shows the handler the address of the translation, not the original one.
- Programs with anti-cheat or anti-tamper protection may reject a library that patches code in memory. A program that copies or checksums its own
  code sees the patches.
- Libraries that choose their routines while they load (IFUNC) see the v3 level, and pick the routines that have to be translated: right, but slower.
- The program's glibc must be an ordinary one. A system or container where glibc itself was compiled for x86-64-v3 does not work.
- The published tests do not cover commercial games or extended daily use.

## Documentation

[Pre-release files](https://github.com/LEIQUIze/ponte-v3/releases/tag/v1.2.0) · [CI results](https://github.com/LEIQUIze/ponte-v3/actions/workflows/ci.yml) · [Report a non-security issue](https://github.com/LEIQUIze/ponte-v3/issues/new/choose)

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
