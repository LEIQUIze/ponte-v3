# Security

## Reporting a problem

Please use [private vulnerability reporting](https://github.com/LEIQUIze/ponte-v3/security/advisories/new) rather than a public issue. Say what an
attacker needs and what they gain, and include the smallest program that shows it. Do not attach core dumps: they may hold private data.

This is a volunteer project. Expect an answer in days, not hours. Only the latest release receives fixes. If it can give wrong results without an
error, treat that as a security problem and report it the same way.

## What ponte-v3 is trusted with

| Part | Runs as | What it can touch |
|---|---|---|
| `ponte.bpf.c` | inside the kernel, checked by its verifier | reads the headers, the GNU note and one attribute of every program that is started, and may choose `ld-ponte-v3.so` as its loader |
| `kernel on` and `kernel off` | root, once at boot | loads the program above and registers it in `binfmt_misc` |
| `ld-ponte-v3.so` and `libponte_v3.so` | whoever starts the program, inside v3 programs only | the memory of that program, including its code |
| `ponte-v3 --learn` | the user | checks the user’s recent local core dumps for SIGILL, looks back at most 120 seconds and can mark eligible executables with a file attribute |

Nothing here uses the network.

## Design rules worth attacking

- ponte stays out of programs that gain privileges when they start (setuid, setgid, file capabilities): `ld-ponte-v3.so` hands them to the ordinary
  `ld.so` without loading the library. A v3 program that root starts is entered, as root.
- The file attribute `user.ponte-v3` can only be set by someone who can already write to the program, and all it does is change the loader.
- When the kernel starts the program, the variables used during start-up are removed before it begins, and its children inherit nothing. With
  `ponte-v3 program` they stay, so that its v3 children work too.
- If the recogniser is missing or rejected, programs start as they always did.

## Known weak points

- ponte's translations live in memory that stays writable and executable while the program runs. A program that has a memory-safety bug is easier to
  exploit with ponte than without it.
- It writes its patches through `/proc/self/mem`, opened for each patch and closed right after. A sandbox that forbids opening files makes it fall back
  to `mprotect`; one that ends the program on any forbidden call would end it.
- During start-up with `ponte-v3 program`, any process of the same user may attach to it with ptrace, even where the system restricts that (Yama). The
  permission ends before the program's own code runs.
- ponte gives no protection against a malicious v3 program. It runs with the user's rights, as it would on a newer processor.
- The code has been reviewed only by AI models. A review by a person would be very welcome.
