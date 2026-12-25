# How ponte-v3 works

## The problem

Ivy Bridge lacks AVX2, FMA3, BMI1, BMI2, LZCNT and MOVBE. It does have AVX, F16C, PCLMULQDQ, POPCNT and SSE4.2, and ponte never touches those.

Three facts about the hardware shape the design:

1. **Most missing instructions raise an invalid-opcode fault.** On this processor a fault costs about 24 microseconds. Emulating on every execution
   would be hopeless; translating once is not.
2. **LZCNT and TZCNT do not fault.** The processor ignores the prefix and runs them as BSR and BSF, which give a different result. An emulator that
   only waits for faults would corrupt data in silence, so ponte has to find these two before they run.
3. **CPUID can be intercepted.** Ivy Bridge and later can make CPUID fault in user mode (`arch_prctl(ARCH_SET_CPUID)`). ponte uses that to answer
   that the v3 level exists, but only where that is useful.

## Starting a program

```
exec ──> kernel: does ponte.bpf.c recognise the file?
           no  ──> ordinary ld.so, nothing else happens (about 2 us)
           yes ──> the kernel loads the program itself, but with ld-ponte-v3.so in place of ld.so
                     └─> maps the real ld.so, asks it to load libponte_v3.so, removes its own traces
                           └─> the program starts, with its own arguments, environment and /proc/self/exe
```

`ponte.bpf.c` recognises two marks: the GNU property that compilers put in the ELF file, and the file attribute `user.ponte-v3`, for programs that
use v3 without saying so. The verdict is cached per file; changing the file or the mark changes its ctime, and with it the cache key.

`ponte-v3 program` reaches the same state without the kernel's help: it sets the same variables, and a small helper process answers CPUID during
start-up through ptrace.

## Running it

1. A missing instruction raises SIGILL. The handler in `ponte.c` decodes from there on (`decode.c`) and hands the sequence to `translate.c`.
2. The translator emits equivalent code near the original and replaces the instruction with a jump. From then on there is no fault. A loop stays
   entirely inside its translation.
3. Some AVX2 instructions have an exact twin in AVX1 of the same length (`vpand` and `vandps`, for example). Those are swapped in place and cost
   nothing.
4. Whatever the translator does not handle goes through `gate.S` to `emulate.c`, a C implementation written from Intel's manual. It is slow, handles
   every operand form, and is also the reference the translator is tested against.
5. If a memory access inside a translation faults, the handler rebuilds the registers and the address the original program would have had, and
   delivers the signal to the program.

### Patching code that other threads may be running

`write_code` first writes an invalid byte, so a thread that arrives falls into the handler and waits for the lock; then the middle; then the first
byte. `membarrier(SYNC_CORE)` makes the other cores refetch. When a five-byte jump does not fit, the jump is "punned": its last bytes are bytes that
already exist in the program, and a stub is placed wherever that forces it to land. Whoever changes the byte after a punned jump has to give it a new stub first.

### Processes, threads and signals

One lock covers translating, patching and searching. Three rules keep it safe:

- **In a signal handler** all other signals are blocked already. **Anywhere else**, the lock is taken with every signal blocked (`lock_quiet`), because a
  handler could need a translation and wait for the thread it interrupted.
- **`fork()` waits for the lock**, so the child never inherits it taken. `_Fork` and a bare `clone` do not wait. `/proc/self/mem` is open only while the lock is held: an open one would keep
  pointing to the parent, and the child would patch its parent's code.
- **The handler calls nothing that could need a translation itself.** Its memory and string functions are its own (`private.c`).

Around every signal handler of the program, `call_app` saves the scratch space of translations, since the signal may have arrived in the middle of one.

### Finding LZCNT and TZCNT

A miss here corrupts results without any error, so this is the part to be most careful with. `find.c` looks for the bytes of the two instructions and
decides whether an instruction really starts there, or the bytes belong to the constant of another one:

- It decodes each function once, from its start, which it knows from the module's unwinding table.
- Where there is no table, it decodes from 16 neighbouring points. No instruction is longer than 15 bytes, so one of the points is a real start, and
  the others fall into step with it or run into invalid bytes. If the survivors disagree, it starts farther away.
- When the neighbourhood disagrees it goes with the majority, and `PONTE_LOG=on` counts those cases.
- A few linkers put constants in the code segment. There, only what lies between the first and the last function of the table is searched, so that constants are not touched.

Each one found gets an invalid byte in its place, so it faults and is translated like any other. `ponte.c` decides what to search, and when:

| Code | Searched for | When |
|---|---|---|
| the program and its own libraries | both | before it runs |
| libraries under `/usr/lib` | LZCNT, which code for older processors never contains | before it runs |
| the same, once an instruction this processor lacks shows up in it: it was built for v3 | both | at that moment |
| glibc | nothing: it asks CPUID, gets the truth, and ponte's own handler runs its code | |
| memory that `ld.so` did not load (Windows programs, code written at run time) | both | at its first missing instruction |

Large modules start without execute permission, in blocks of 64 KB, and each block is searched when the program first reaches it. After a `dlclose`,
everything known about the old addresses is forgotten. A patch is trusted only while the memory still holds what ponte wrote there.

### Exact FMA

A fused multiply-add rounds once. Single precision goes through double. Double precision uses the method of Sylvie Boldo and Guillaume Melquiond,
*Emulation of FMA and correctly rounded sums: proved algorithms using rounding to odd* (IEEE Transactions on Computers, 2008): a product split in two
exact parts, two exact sums, a tail rounded to odd, one final sum. Cases outside its safe range go to the emulator. `--fast-fma` gives this up for
speed, and is inexact.

### Who sees AVX2 in CPUID

Once the program has started, libraries see the truth, because their native AVX1 and SSE4 routines beat translated AVX2 ones. While they load, they see the
v3 level, which `ld.so` needs in order to accept them.

A program that the kernel starts through ponte also sees the truth, from its first instruction on. It was compiled for v3, so it has no reason to ask, and if it carries a JIT
compiler, that compiler must not generate code for a processor that is not there. A program started with `ponte-v3 program` sees the v3 level,
because the usual reason to do that is a program that asks and refuses. `--cpuid app`, `all` and `off` change this.

## Where to start reading

| File | Role | Risk of a change |
|---|---|---|
| `src/decode.c` | instruction lengths and fields | self-contained; `tests/check-decode.sh` covers it well |
| `src/emulate.c` | C semantics of each instruction | self-contained; the differential test covers it |
| `src/translate.c` | code generation | needs care with flags and borrowed registers; the differential test covers it |
| `src/find.c` | finds LZCNT and TZCNT | small, but an error corrupts results in silence; `tests/check-decode.sh` and `tests/test-silent.c` cover it |
| `src/ponte.c` | signals, patching, CPUID, what to search and when, child programs | the delicate part: runs in signal handlers, with threads |
| `src/private.c` | memory and string functions for the signal handler | small; hidden inside the library |
| `src/gate.S` | entry of the slow path | knows the layout of `State` in `ponte.h` |
| `src/loader.c` | stand-in for `ld.so` | runs before libc; an error here stops the program from starting |
| `src/ponte.bpf.c` | the kernel's recogniser | must pass the kernel's verifier; an error only turns automatic starting off |
| `src/launch.c`, `src/remember.c` | the command line | ordinary code |

To add an instruction: teach `is_v3` and `emulate` about it, add it to `tests/gen-difftest.sh`, make the test pass with `PONTE_SLOW=on`, and only
then write the fast version in `translate.c`.

## Variables for debugging

| Variable | Effect |
|---|---|
| `PONTE_LOG=on` | prints counters and the slowest instructions when the program ends |
| `PONTE_PROFILE=on` | sampling profile of the translations |
| `PONTE_SLOW=on` | no translation: everything through the emulator. If a bug disappears with this, it is in the translator |
| `PONTE_SWEEP=off`, `on` | no search for LZCNT and TZCNT (wrong results!), or a complete search in the system's libraries too |
| `PONTE_MEM=off` | patch code through `mprotect` instead of `/proc/self/mem`; needed inside QEMU |
| `PONTE_CPUID=auto`, `app`, `all`, `off` | who sees the v3 level |
| `PONTE_FORCE=on` | stay active on a processor that already has AVX2 (nothing faults there, so little is exercised) |

## Conventions

The code is compact: several short statements share a line, and lines go up to about 160 columns. A name that would clash with another ends in an
underscore (`copy_`, `first_`).
