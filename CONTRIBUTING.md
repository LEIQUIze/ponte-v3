# Contributing

Bug reports, test results from other processors, documentation fixes and code are all welcome. Test results from a Sandy Bridge or an AMD processor
without AVX2 would help the most: nobody has tried them.

## Before you start

- For anything larger than a small fix, open an issue first, so we can agree on the approach.
- [MAINTAINING.md](MAINTAINING.md) says how changes are reviewed.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) says where to start reading and which files are risky to change.

## What a change needs

1. **A test.** A new instruction goes into `tests/gen-difftest.sh`; a bug fix comes with the case that used to fail.
2. **`make check`** on a processor with AVX and without AVX2, if you have one, or `tests/check-emulated.sh build` anywhere else. Paste the output in the
   pull request.
3. **Honest documentation.** If a limit goes away or appears, update the README and the docs. Say what was measured, on which processor.
4. No secrets, core dumps, raw logs or personal paths in commits, issues or attachments.

Try to match the style of the file you are editing.

## Licence of your contribution

You keep your copyright. By sending a change you agree that it is distributed under the licence of the file it touches, named at its top or, for
files without a header such as this one, in `REUSE.toml` (GPL-3.0-or-later, or GPL-2.0-or-later for `src/ponte.bpf.c`), and you confirm that you have the right to send it. If you bring in code from elsewhere,
say where it comes from and under which licence, and keep its notices. There is no contributor agreement to sign.

## AI assistance

You may use AI tools; this project does. Say so in the pull request, and send only what you have read, understood and tested. You are responsible
for it, and you should be able to discuss it in review.
