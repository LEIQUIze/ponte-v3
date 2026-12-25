# Changelog

Versions follow [Semantic Versioning](https://semver.org/). What counts as the interface: the `ponte-v3` command, the `PONTE_*` variables, the
`user.ponte-v3` attribute and the `ponte.v3` kernel parameter.

## 1.2.0 - 2026-12-25

First public release. Versions 1.0 and 1.1 were used on one machine only and were never published.

### Fixed
- **Silent wrong results.** Three causes, all in the search for LZCNT and TZCNT, which this processor runs as other instructions without any error:
  - far from the start of a long function, the search discarded real instructions when fewer than 6 of its 16 trial decodings survived;
  - libraries under `/usr/lib` were never searched, even when compiled for x86-64-v3;
  - a library loaded where another had been unloaded was taken for the old one.
  Found by comparing brotli's output with QEMU's. Versions 1.0 and 1.1 should not be used.
- **Processes, threads and signals**, found by a separate review (another AI model instance) before publication: after `fork`, the child patched its parent's code, and could read its
  parent's memory; a signal during `dlopen` could block the program for good; a signal in the slow path could spoil vector registers; two threads could
  meet a half-changed jump; `sigsuspend` and similar calls with every signal blocked ended the program.
- Loops with more than 48 exits, programs with `GLIBC_TUNABLES` already set, programs with their own `memcpy` compiled for v3, and plug-ins found through
  RUNPATH now work.
- Flags after a memory fault that the program handles, inside a gather or a double-precision FMA.
- A program that rewrote its own code at an address ponte had patched would hang.
- Several crashes in a row turned the learning service off.
- BZHI, BLSR, BLSI and BLSMSK relied on BT leaving SF and OF alone, which Intel documents as undefined. It worked on Ivy Bridge and failed under
  QEMU. The carry flag is now set by instructions whose effect is fully defined.

### Changed
- Programs that start automatically see the true CPUID, so that JIT compilers inside them do not generate code that ponte cannot search.
- Code, messages, options and variables are in English.
- Whether a page can be read is now checked with a system call that sandboxes do not block.

### Added
- `tests/test-manual.c` checks integer instructions and their flags against Intel's manual. Releases carry an Arch Linux package made and tested by GitHub.
- `tests/check-emulated.sh` tests the translator on any x86-64 machine, inside QEMU's Ivy Bridge.
- `PONTE_MEM=off` patches code through `mprotect` instead of `/proc/self/mem`.
