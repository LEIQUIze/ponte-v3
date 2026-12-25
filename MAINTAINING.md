# Maintaining ponte-v3

For whoever looks after the project, today or later. Nothing here depends on one person's computer: CI builds, tests and publishes everything.

## Reviewing a change

1. CI has to be green. It covers the translator, the emulator, the search, processes, signals and packaging. It does **not** cover CPUID interception, starting by the
   kernel, or speed: ask for the output of `make check` from an old processor when a change touches `ponte.c`, `loader.c`, `launch.c` or `ponte.bpf.c`.
2. Ask what happens if the change is wrong. A crash is bad; **a wrong result without an error is the worst thing this project can do.** Changes to `find.c`, `translate.c`,
   `emulate.c` and to the patching in `ponte.c` need a test that fails without them, and a second reader.
3. Never weaken a check to make it pass. If a check is wrong, show why, and add a test that proves the new check still catches what the old one caught. (`tables.S` and
   `test-manual.c` were born that way: the first run on GitHub compared tables of constants with instructions, and an old QEMU had a defect of its own.)
4. Do not run code from a pull request on a computer you care about.

## Making a release

1. Choose the version ([Semantic Versioning](https://semver.org/)). Put it in `packaging/arch/PKGBUILD` and `sbom.spdx.json`, and describe it in `CHANGELOG.md`, in a section
   `## VERSION - DATE`. Update `docs/TESTING.md` with results **of that version**.
2. Run `make check` on an old processor and `tests/kernel-integration.sh` in a virtual machine.
3. Merge, and wait for CI on `main`.
4. `git tag -a vVERSION -m "ponte-v3 VERSION" && git push origin vVERSION`

GitHub then repeats every check on that commit, makes the package in a clean container, writes the checksums, signs a statement of origin, and publishes a **pre-release**. If any
check fails, nothing is published: fix it and use a new version. Do not move a tag that was pushed; the release stops if the tag no longer points to what was tested.

5. Test it as a stranger would: download the files, `sha256sum -c`, `gh attestation verify`, install, `ponte-v3 --status`, uninstall.

A release stops being a pre-release when it has been confirmed on several processors, by several people, and the first item of the README's limits is shorter.

If a release turns out to give wrong results, say so at the top of its notes and in an advisory, and publish the correction as a new version. Do not delete it silently.

## The repository

- `main` is protected against deletion and rewriting. Work goes through pull requests.
- The actions and the build container are fixed by commit or digest (the Arch packages inside the container are the current ones: Arch has no other kind). Dependabot proposes updates every month; read what changed before merging.
- No secrets are stored in the repository or in its settings. The release uses the temporary token that GitHub gives each run.

## Handing it over

If the maintainer disappears, the GPL lets anybody continue. Fork it, keep the notices and [AUTHORS.md](AUTHORS.md), and say in the README that it is a continuation. People who
contribute regularly and review well can be invited as maintainers; ask in an issue.
