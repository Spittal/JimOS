# ADR 0013: Module memory by role

**Status:** accepted 2026-12-05 (the owner). Built: E144. The budget: [docs/memory.md](../memory.md).

## Context

The unit has two kinds of memory modules use: fast (L1, about 64 KB of data, ten times faster: what `process()` reads
every sample) and big (SDRAM, 64 MB: samples, tracks, delay lines). Until now the platform placed some modules by name:
the tape's state in a 6 KB block of bank A and its tracks in the 31 MB below the code, a 2 KB block of bank B "for the
synth", the tape's and sub's code in L1. Everything else took what was left, first come, first served; the album's
recorder took all the big memory but a fixed reserve, tuned for one set of modules. And a swap (a sound loaded) put
the new state beside the old one, so a source swapped while its fast memory was held landed in slow memory (E140).

The owner (2026-12-05): JimOS doesn't assume which module a user runs; a third-party multitrack must be treated as the
tape is. First come, first served alone makes the same setup cost differently depending on what loaded first.

## Decision

1. **The platform hands the core regions of memory, and names no module.** Fast: L1 banks A2, B and A's room. Big:
   `.slow` and the 31 MB below the code.
2. **The core keeps a share of each kind for a few roles, whatever module holds the role** (`core/os/src/memory.c`):
   the multitrack (fast 5.4 KB, big 31 MB), the synth's source (1.3 KB), the drum's source (1.1 KB), the mixer
   (0.75 KB), the album's recorder (big 6 MB: its ring; sides stream to storage past it). Each share is sized for the
   biggest in-tree module of the role.
3. **Every other module shares the rest, first come, first served**: fast memory first for its state, else big memory.
4. **A module bigger than its role's share** gets less big memory (modules already may) or a slow state, and the log
   says so. Nothing is refused for it.
5. **A swap reuses the role's share, in the core, for every swap** (a sound loaded, the setup restored, a sample
   taken). Fast: the new state starts wherever there is room, and once the old one is let go the audio path copies it
   into the share between chunks (`CMD_MOVE`); the main loop leaves the module alone meanwhile. Big: memory can't be
   copied that way (a state points into it), so the old module goes first and the new one follows into the share once
   the audio path has let go (a pass or two).
6. **ABI 7 amendment: a module's state holds no pointers into itself** (it may be moved between `process()` calls).
   The core checks before moving; a state that points into itself stays where it is, logged.
7. **No module's code is placed by name**: every module's code runs from SDRAM through the instruction cache; L1 code
   keeps the core's audio path.
8. **`check.sh` prints each L1 bank's room** and fails under 256 bytes free (`tools/check_l1.py`).

## Amendment: shares sized from the manifests (2026-12-08)

**Status:** accepted 2026-12-08 (the owner, asked whether modules should request their memory in the manifest
instead: keep the roles, size them from what the installed modules ask, and add a minimum for big memory: "Yeah, you
can make those changes"). Not built.

Decision 2 sized each share for the biggest *in-tree* module of its role, so a third-party module bigger than that
runs with a slow state. With ADR 0016 every module's request can be read before it loads (the `.jmod` header: state
size and alignment, `bulk_size`), so:

1. **The roles stay.** They decide who gets fast memory when requests compete; a module's request alone doesn't
   (first come, first served is what this ADR removed).
2. **Each role's share is sized from the modules installed for it**: the biggest request among them, fast and big
   apart. Built-in modules' requests are known when the image is built; a module file's, from its header when the core
   starts (and again when the installed modules change). The shares are fixed then, never while playing.
3. **When the shares don't fit beside the shared rest**, each falls back to today's in-tree size, and the log names the
   module that didn't get its full share: decision 4's behaviour, unchanged.
4. **`bulk_min`** (ADR 0016's manifest): the least big memory a module can work with. The core gives between
   `bulk_min` and `bulk_size`; below `bulk_min` it refuses the module, with the reason, rather than starve it. Absent:
   `bulk_size`, all or nothing. Written by the module's author in `module.json`; the build carries it into the `.jmod`
   header, and for built-in modules into a table the core reads. Whether it later becomes a descriptor field is the
   Core/ABI lane's call.

Everything else stays: the rest is shared first come, first served; a swap reuses the role's share; states hold no
pointers into themselves. `docs/memory.md`'s list of share sizes changes when this is built.

## Consequences

- The tape's state and tracks, sub's state, the mixer's: where they were, but by role. Sources moved after a swap
  return to fast memory (E140 fixed; also a leak: the 2 KB block's states were never freed).
- The tape's code from SDRAM: 10.7 % of the processor at rest against 10.5 % from L1 (E144).
- The album's ring is 6 MB (0:35 of room shown) where it took all but 8 MB; the shared big memory has room for a
  sampler, a drum sampler, the library and a swap. The 8 MB reserve and the shell's "free the old instrument first"
  are gone.
- Shares are kept even while their role is empty: memory set aside, not used by others.
