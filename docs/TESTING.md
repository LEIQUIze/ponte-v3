# Testing ponte-v3

Most of these need a processor with AVX and without AVX2. On anything newer the instructions simply run, and nothing would be tested.

| Command | What it proves | Where it runs | Time |
|---|---|---|---|
| `make check` | translator and emulator agree on 545 instruction forms; `fork`, signals and threads around the translations; no LZCNT or TZCNT is missed in the test libraries; FMA equals glibc's; a small signal stack is enough; plus everything in the next line | old processor | 30 s |
| `make check-portable` | the decoder and the search for LZCNT and TZCNT agree with objdump on this machine's libraries | any x86-64 | 10 s |
| `tests/check-emulated.sh build` | translator, emulator and search, with ponte inside QEMU's imitation of an Ivy Bridge, against its imitation of a Haswell | any x86-64 with `qemu-x86_64` 8 or later | 1 to 2 min |
| `ROUNDS=1000 tests/compare-with-qemu.sh build` | the same 545 forms against QEMU, an independent implementation | old processor with `qemu-x86_64` | seconds to minutes |
| `build/ponte-v3 --cpuid off build/test-manual` | 39 integer forms and their flags against the definitions in Intel's manual, with no other implementation involved | old processor | 1 s |
| `build/ponte-v3 --cpuid off build/fuzz-fma 10000000 SEED` | double-precision FMA on adversarial operands | old processor | minutes |
| `tests/compare-program.sh build [-l LIBRARIES] PROGRAM ...` | a real v3 program prints the same under ponte and under QEMU | old processor with `qemu-x86_64` | depends |
| `tests/kernel-integration.sh V3DIR` | automatic starting, end to end | **as root, in a virtual machine** | 15 s |

The differential test takes two more arguments that select a rounding mode, FTZ and DAZ: `build/difftest "" 300 0x6000` rounds towards zero.

## Results of version 1.2.0

On an i3-3227U with kernel 7.3.9 and glibc 2.44, on 2026-12-25:

- `make check`: 545 forms equal; 300,000 FMA draws, 0 differences; 2.8 million instructions decoded, 0 differences.
- `test-manual`: 39 forms, 20,000 draws each, translator and emulator: 0 wrong.
- `compare-with-qemu.sh`: 545 of 545 forms equal to QEMU 11.1.4.
- `check-emulated.sh`: translator and emulator, 545 of 545 each.
- `kernel-integration.sh`: 29 of 29, in a virtual machine with the same kernel; 2.1 to 2.5 microseconds per native program started.
- `test-process`: all right, through the command and through the loader that the kernel uses.
- `fuzz-fma`: 10 million adversarial draws on this version and 118 million on its drafts, 0 differences. The 192 FMA forms in four MXCSR modes (three rounding modes, FTZ with DAZ): 0 differences.
- `check-decode.sh` on 144 files of CachyOS's x86-64-v3 packages (programs, libraries, and many small modules of Python): 11.7 million instructions and 3,951 LZCNT and TZCNT. And on
  6 large libraries of Arch Linux, compiled for any x86-64: 11.4 million and 223. No instruction differs, no LZCNT or TZCNT was missed, and none was found where there is none.
- `test-find` on 157 programs and libraries, from LLVM to Blender's: 68,710 LZCNT and TZCNT, none missed, none extra.
- 95 runs of CachyOS programs with their v3 libraries, twice each (libraries in an ordinary folder and under `/usr/lib`): brotli at all 12 levels, zstd,
  xz, gzip, FLAC, x264 and dav1d with and without assembly, OpenSSL digests and ciphers, SQLite, ripgrep, gawk, Python. 92 equal to QEMU's output for
  the same files. For two 1080p videos QEMU ran out of time, and the output equals that of the native decoder. For the 16 tasks in Python, the output
  equals that of the native build; QEMU differs in one of them, because glibc chooses FMA routines for sine and logarithm on a Haswell.
  Most used inputs of a few megabytes; `tests/compare-program.sh` repeats any of them.
- Polars, a multithreaded Python library that needs AVX2, FMA and BMI: two runs, both equal to QEMU's. Python's process pools by `fork`, `forkserver` and `spawn` also give the right results.
- A Windows program under Wine: integer AVX2, FMA, LZCNT/TZCNT/PEXT in four threads, and a Windows exception.

## The published package

On 25 December 2026 we used the files of version 1.2.0 as a stranger would: in a new Arch Linux system (the official bootstrap image, in a container on the i3-3227U), from the public
addresses, without an account.

- Downloaded everything, checked `SHA256SUMS`, installed the package, used it and removed it. Nothing was left behind. The signed statement of origin was checked outside that system, with
  `gh attestation verify`: all five files are right.
- brotli from CachyOS's x86-64-v3 packages stops there with `Illegal instruction`. Through `ponte-v3` it compressed and decompressed 2.2 MB, and gave back the same bytes.
- Built the package again from `ponte-v3-1.2.0-arch-recipe.tar.gz`, `make check` included. Every installed file is identical, byte for byte; only makepkg's records of the building
  computer (`.BUILDINFO`, `.MTREE`) differ. This needs the same versions of the compilers, and `SOURCE_DATE_EPOCH` set to the date of the commit.

A container has no kernel of its own, so automatic starting was not part of this. The files that do it are identical to those that passed the 29 checks above.

## What is not tested

- Any processor other than the i3-3227U.
- Commercial games, anti-cheat, and long daily use.
- A memory fault in the middle of a translated sequence under Wine (on Linux it is handled, and was tested by hand; there is no automatic test).
- Programs that generate their own v3 code at run time, beyond one small case in `test-silent.c`.
- The lists of the 157 programs and the inputs of the 95 runs are not in the repository; the scripts accept any program.
- Every place listed under the first limit in the README, where ponte may arrive too late.
- A plug-in opened and closed by two threads at once. A review saw wrong results there with a delay added on purpose, and none without it.
- Security review by people outside the project.

A test that passes shows agreement on the operands it drew, not correctness in general. Two lessons from this version:

- Version 1.1 passed every test it had, and still corrupted brotli's output: nothing compared the *search* for LZCNT and TZCNT with a reference.
- The first draft of 1.2.0 passed all the tests above, and a separate review, by another AI model instance, then broke it with a plain `fork`, a signal during `dlopen`, and two
  threads. `tests/test-process.c` exists since then.

## When a reference is wrong

A comparison proves something only if both sides look at the same thing and the reference is right. The first runs on GitHub failed for three reasons, and none was ponte:

- **Tables in the middle of the code.** Ubuntu's OpenSSL keeps 177 KB of constants between its functions. `objdump` lists them as instructions, and its newer versions
  read the byte `D5` as a prefix that older ones did not know: 259 differences with binutils 2.42, 544 with 2.47, none of them inside a function. `test-decode` now leaves a
  table out, but only if an instruction reads it as memory, or takes its address and `objdump` finds bytes in it that are no instruction. Code written by hand still has to
  agree: 13,531 instructions in that library. This is evidence, not certainty: handwritten code in the same gap as a table, that nothing in a known function calls or
  points to, could still be left out. The test prints how much it left out and how much of that disagreed. `tests/tables.S` has one function for each case it must not lose.
- **`objdump` out of step.** Without symbols it can glue the end of a text to the first bytes of the next function. This was hidden on the computer where ponte was written,
  because Arch Linux offers the symbols as a download and `objdump` used them. The tests no longer do. The unwinding table tells them where functions really begin, and a
  function whose beginning `objdump` ran over is listed again from its first byte and compared like the others.
- **QEMU 8.2 gives BLSI the opposite carry flag.** `test-manual` was written to settle it. When a version of QEMU contradicts the manual, `check-emulated.sh` says so and
  ignores its opinion about that instruction only.

## Continuous integration

GitHub's machines have AVX2, so CI there runs `make check-portable` and `tests/check-emulated.sh`, in Ubuntu 24.04 and in Arch Linux: two versions each of the
compiler, binutils and QEMU. It also makes the Arch package, installs it, and removes it. That covers the translator, the emulator and the
search, but not CPUID interception, starting by the kernel, threads or speed. If you have an old processor, please also run `make check` and paste its
output in the pull request.
