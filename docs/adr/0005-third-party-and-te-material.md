# ADR 0005: Third-party tools are pinned and fetched; TE material stays local

**Status:** accepted, 2026-11-28

## Decision

- Toolchains and the emulator are fetched at pinned versions (checksums or commit
  hashes) into `.cache/`, never vendored into the repository.
- Teenage Engineering firmware and assets live only under `local/` (git-ignored).
  Nothing derived from them is committed. (Until 2026-12-12 a tool, `stock_fw.py`,
  unpacked the R246 release there for the emulator; both are gone, ADR 0021.)
- JimOS is written clean-room: notes and specifications from observation are
  fine; copying TE code is not.

## Consequences

Contributors must supply their own firmware for emulator work, and anyone can
reproduce any build from the repository alone.
