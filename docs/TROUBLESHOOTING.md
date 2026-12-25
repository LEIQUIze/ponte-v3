# Troubleshooting

## A program misbehaves

1. `PONTE_V3=off program`. If it still misbehaves, ponte is not the cause.
2. `PONTE_SLOW=on ponte-v3 program`. If the problem goes away, the bug is in the translator. If it stays, look at the emulator or at signal handling.
3. `PONTE_LOG=on ponte-v3 program` shows what was translated and which instructions took the slow path.
4. Report it with that output, the program's name and version, and `ponte-v3 --status`. Do not attach core dumps in public: they hold the program's
   memory, which may include private data.

To stop using ponte for that program: `ponte-v3 --forget program`. If the compiler marked it as v3, start it with `PONTE_V3=off`; `ld.so` will then
refuse it, as before.

## A program is refused with "CPU ISA level is lower than required"

`ponte-v3 --status` says whether automatic starting is on, and why not. Common reasons:

- The kernel lacks `CONFIG_BINFMT_MISC_BPF`. Use `ponte-v3 program`.
- Another package restarted `systemd-binfmt`, which clears all registrations. `ponte-v3.service` restarts with it; if it did not, run
  `sudo systemctl restart ponte-v3`.
- The program needs x86-64-v4 (AVX-512), which ponte does not do.
- The program is setuid or runs in a sandbox that hides `/usr/lib/ponte-v3`.

If the kernel refused the recogniser, the reason is in `/run/ponte-v3.log`.

## A program says that the processor is not supported

It asks CPUID by itself. Start it with `ponte-v3 program`, which answers that the v3 level exists. If a library is the one asking, try
`ponte-v3 --cpuid all program`. Do not do this with programs that contain a JIT compiler (JavaScript engines, emulators): see the first limit in the
README.

## A program gives wrong results

Compare with an ordinary build, or with `qemu-x86_64 -cpu Haswell program`. If only ponte differs, try `PONTE_SWEEP=on ponte-v3 program`, and please
report it either way, with the program's name and version: this is the most serious kind of bug here.

## A program crashes with "Illegal instruction"

It probably uses v3 without carrying the mark. If the learning unit is on, just start it again. Otherwise run `ponte-v3 --remember program`. When the
instruction is in a library, the program itself is not remembered; start it with `ponte-v3 program`.

If it still crashes, the instruction may be outside x86-64-v3 (AES-NI, RDRAND, AVX-512).

## The system has trouble

Automatic starting can be left out for one boot by adding `ponte.v3=off` to the kernel command line in the boot menu. Native programs do not depend on
ponte: with the service stopped, or its files gone, they start as always.
