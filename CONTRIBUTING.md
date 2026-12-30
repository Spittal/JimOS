# Contributing to JimOS

Thanks for helping build a future for the OP-1.

## Before you start

- Read [SAFETY.md](SAFETY.md). It is short and it is not optional.
- Read [docs/to-be-replaced/architecture.md](docs/to-be-replaced/architecture.md) for the module rules.

## Workflow

1. Run `./jimos check` before opening a pull request; `--device` too if you
   touched anything under `core/`, `modules/` or `platform/bfin-sim/`.
2. One topic per pull request. Changes to SAFETY.md, `tools/check_safety.py` or
   `platform/op1/panel_sequence.def` go in their own pull request, with evidence.
   Allowlist entries go with the code that needs them, each citing its source.
3. If you change how something sounds, the golden test will fail. Listen to a
   render, update the hash, and explain the change in the commit message.
4. If you claim something is faster, include before and after benchmark numbers.
5. Log experiments in [docs/_further-reading/experiments](docs/_further-reading/experiments/README.md), including the
   ones that did not work.

## Style

- C17, 4-space indent, `snake_case`, `jim_` prefix on public symbols. `.clang-format` is the reference.
- Comments say why, not what. Every public header starts with a short explanation
  of the module's contract.
- Prefer small, boring, obviously correct code. Optimise only what a benchmark
  shows is hot.

## Clean room

Never copy Teenage Engineering code or assets into JimOS, and never commit
material derived from them. Describing observed behaviour (like the I²C writes in
docs/hardware.mdx) is fine; reproducing their implementation is not.
