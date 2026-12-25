# Roadmap

Ideas, not promises. Each one is open: say in an issue that you are working on it.

## Good places to start

- Try ponte-v3 on another processor that has AVX and lacks AVX2, and report what happens.
- Package it for a distribution other than Arch.
- Add programs to the table of results, with the commands used.

## Known gaps

- **Static programs** (many written in Go) never load a shared library, so ponte cannot enter them. This needs another way in.
- **Sandy Bridge** lacks FSGSBASE, F16C and CPUID interception. The build would need another target and a different way to answer CPUID.
- **AMD processors without AVX2** have some of these instructions already. ponte should leave those native, and today it does not look.
- **`dlopen`**: a library's constructors run before the search for LZCNT and TZCNT. `dlmopen` and the libraries that glibc opens by itself are not searched.
- **Rare deadlocks and crashes** known from a review: `fork` while another thread flushes a stream made with `fopencookie`; children made with `_Fork` or a bare
  `clone` while a translation is in progress; a program that exports its own `fma` compiled for v3; code pages that are both writable and patched when
  `/proc` is missing.
- **Speed of byte shuffles and variable shifts**, and of LZCNT and TZCNT, the reasons brotli takes 2.4 times the native time.
- **Memory faults inside a translation under Wine** have no test.

## Research

- Translating ahead of time and keeping the result on disk.
- Longer traces across calls.

## Not planned

- AVX-512, AES-NI, RDRAND: programs that use them usually choose at run time and have an alternative.
- Getting around anti-cheat or anti-tamper protection.
