
### Before you install

**This is a pre-release.** It has been tested on one Ivy Bridge processor. [Read the limits first](https://github.com/LEIQUIze/ponte-v3#limits): a gap in one part of it means wrong results without any error.

| File | For |
|---|---|
| `ponte-v3-…-x86_64.pkg.tar.zst` | Arch Linux: `sudo pacman -U FILE`. Built by GitHub from this tag |
| `ponte-v3-….tar.gz` | the source: `make`, `make check`, `sudo make install` |
| `ponte-v3-…-arch-recipe.tar.gz` | to build the Arch package yourself with `makepkg` |
| `ponte-v3-….spdx.json` | inventory of components and licences |
| `SHA256SUMS` | `sha256sum -c SHA256SUMS --ignore-missing` |

To check that a file was built here, from this code: `gh attestation verify FILE --repo LEIQUIze/ponte-v3`

[Install, use and uninstall](https://github.com/LEIQUIze/ponte-v3#install) · [If something goes wrong](https://github.com/LEIQUIze/ponte-v3/blob/main/docs/TROUBLESHOOTING.md) · [Report a problem](https://github.com/LEIQUIze/ponte-v3/issues/new/choose)
