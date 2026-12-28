# Troubleshooting x86-64-v3 programs on Linux

[Overview](../README.md) · [Português](TROUBLESHOOTING.pt-BR.md) · [Remove](../README.md#remove) · [Security](../SECURITY.md)

These checks cover [v1.2.0](https://github.com/LEIQUIze/ponte-v3/releases/tag/v1.2.0). Use disposable inputs. Replace `program` with a trusted executable. Never use manual translation for a JIT.

## Wrong results

Stop using the output even if the program exited successfully. On Ivy Bridge, LZCNT and TZCNT can execute as different instructions without a trap. The search can miss code that appears late, including library constructors. See the [known gaps](../README.md#limits).

1. Keep a clean copy of the input. Compare deterministic output with a compatible native build of the same version and options. For an independent comparison, the project also uses `qemu-x86_64 -cpu Haswell program` where applicable. [Reference limitations](TESTING.md#when-a-reference-is-wrong) matter.
2. `PONTE_V3=off program` bypasses automatic translation for that launch. A v3-only build may be refused, so this alone cannot produce a native reference.
3. [Report any mismatch privately](../SECURITY.md), even if it happens only once. Include versions and a small non-sensitive example. Never upload core dumps or raw logs. A successful rerun cannot establish that earlier output was safe.

## CPU ISA level is lower than required

Check the executable and any library named by the loader. If binutils is installed, inspect the file without starting it.

```sh
readelf -n program
```

Look for a GNU property such as `x86 ISA needed`. A v3 requirement is relevant here. A v4 requirement exceeds this release. A missing note does not rule out instructions used by the program or its libraries. Check the [CPU flags and tested hardware](../README.md#illegal-instruction-on-linux) before installing.

## Illegal instruction (SIGILL)

Verify the failed instruction or the build target first. AES-NI, RDRAND and AVX-512 are outside this release. Do not register arbitrary crashing programs.

For a known unmarked v3 executable you control, `ponte-v3 --remember program` sets a file attribute used by automatic startup. Undo it with `ponte-v3 --forget program`. A crash inside a library may leave the main executable unmarked.

## Automatic startup

Run `ponte-v3 --status` after [installation](../README.md#install). The service affects the whole system.

| Observation | Next step |
|---|---|
| `automatic starting: on` | Registration exists. Check output separately. Static binaries and setuid programs cannot use this path. |
| Kernel lacks the feature | Check `CONFIG_BINFMT_MISC_BPF`, binfmt_misc and `cpuid_fault`. Reinstalling the package cannot add a kernel feature. |
| Off for this boot | Check whether `ponte.v3=off` was selected at boot. |
| Off after a service restart | Inspect `systemctl status ponte-v3.service`. Restarting systemd-binfmt can clear registrations. If previously enabled, try `sudo systemctl restart ponte-v3.service`. |

If the kernel rejected registration, inspect `/run/ponte-v3.log` locally if present. For boot trouble, append `ponte.v3=off` to the kernel command line for one boot, then [disable or remove](../README.md#remove) the package.

## A program still refuses the CPU

A program may query CPUID directly. For a non-JIT program on a test machine, `ponte-v3 program` can expose the v3 level. If a library makes the check, `ponte-v3 --cpuid all program` extends interception. Neither changes the hardware.

For a non-sensitive reproduction, compare `PONTE_SLOW=on ponte-v3 program` with the normal run. A difference helps narrow the problem to translation. `PONTE_LOG=on ponte-v3 program` records translation details. Review and redact before sharing. Send silent errors through [Security](../SECURITY.md), other issues through [Contributing](../CONTRIBUTING.md).
