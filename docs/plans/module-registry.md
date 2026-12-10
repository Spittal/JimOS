# A module registry over HTTP

**Status:** plan, 2026-12-09, from the owner's direction ("we should create a plan for a registry that works via
HTTP"). Nothing here is built. The decisions marked **owner** are open.

## What it is

A place on the web that lists JimOS modules and serves their `.jmod` files, and the commands in `jimos module` that
read it. The unit has no network: the computer's tool fetches a file, checks it, and installs it with the commands that
exist today (ADR 0018; SAFETY.md S5). A file fetched by hand and dropped into `modules/` in disk mode works too.

## Principles

1. **A registry is static files.** An index and the module files, served by any web server or a static host. No
   server code, no accounts, no database: nothing to run, nothing to breach, and anyone can mirror or host their own.
2. **What a module declares is shown before it is installed** (changed 2026-12-09 with ADR 0019 and 0020's
   amendments, E276: a module has what its manifest declares, privileges included, with no owner's grant). So:
   - a listing must show `privileged` plainly, with the author's reason when there is one, and the capabilities that
     change the unit or keep something on it (`storage`, `screen-set`);
   - the tool prints the same, read from the file itself and not from the index, before it installs, and stops for
     a yes when the file is privileged (**owner:** whether that yes is wanted; today's `install FILE` doesn't ask);
   - isolation still protects the unit from every module that doesn't declare `privileged`. **It protects nothing
     against one that does:** a privileged file from a registry runs as JimOS's own code (SAFETY.md S10). The
     registry and the author are then what the owner trusts.
3. **What is installed is what was listed.** The index carries each file's SHA-256; the tool refuses a file that
   differs. The file's own check (E250) and the manifest check run before anything goes to the unit.
4. **The tool tells the registry nothing.** Plain GETs, a generic client name, no unit id, no account, no telemetry.
5. **More than one registry.** The tool reads a list of registry URLs; JimOS's own is the default, an author's or a
   group's can be added. An id found in two registries is taken from the first unless the owner says otherwise.

## The layout

```
<registry>/index.json                       every module, every version, small
<registry>/index.json.sig                   the index's signature (step 3)
<registry>/m/<id>/<version>/abi<N>/<id>.jmod
<registry>/m/<id>/<version>/module.json     the manifest as built
<registry>/m/<id>/<version>/screen.png      one screenshot from the simulator (optional)
```

`index.json`:

```json
{
  "schema": 1,
  "name": "JimOS modules",
  "updated": "2026-12-09",
  "modules": {
    "org.jimos.delay": {
      "name": "delay", "kind": "effect", "license": "MIT", "authors": ["JimOS contributors"],
      "description": "A stereo delay whose time glides like tape ...",
      "source": "https://.../modules/delay",
      "versions": [
        { "version": "1.0.0", "abi": 1, "os": ">=0.2.0", "capabilities": ["transport"],
          "privileged": false,
          "file": "m/org.jimos.delay/1.0.0/abi1/org.jimos.delay.jmod",
          "bytes": 9120, "sha256": "…", "crc": "…" }
      ]
    }
  }
}
```

- `capabilities` and `privileged` (with `privileged_reason` when the manifest has one) are the manifest's: what the
  module will have once installed (ADR 0020), shown before install. The tool checks them against the file's header
  and refuses a file that declares more than its listing says.
- `os` and `abi` say which images a file fits. Until JimOS 1.0.0 the ABI number stays 1 and changes without notice, so
  until then `os` is an exact version and the registry is rebuilt with each release (see "Before 1.0.0").
- `crc` is the `.jmod` header's CRC: the number the unit's module list gives, so the tool can tell an installed file
  from a listed one without reading it back.

## The commands

```sh
./jimos module search delay              # the registries' modules matching a word (or --kind effect)
./jimos module info org.example.hum      # a listed module: what it is, versions, what it declares
./jimos module fetch org.example.hum     # download and check into the cache; nothing goes to the unit
./jimos module install org.example.hum[@1.2.0] --target device
./jimos module outdated --target device  # installed modules with a newer listed version that fits this image
./jimos module update [ID] --target device
./jimos module registry list|add URL|remove URL
./jimos module publish DIR --to PATH     # write a registry's files for one module into a local folder
```

- `install ID` is `fetch` then today's `install FILE`: the same S5 developer commands. Before it writes, it prints
  what the module declares (privileged first). Nothing is bound to a file's CRC any more, so `update` compares the
  new version's declarations with the installed one's and prints what it adds ("now privileged", "now storage"): an
  update should never widen what a module may do unseen.
- `install` picks the newest version whose `os` and `abi` fit the image running on the unit (the tool already reads
  both over USB).
- The cache is `~/.cache/jimos/modules/` on the computer, keyed by SHA-256.
- `publish` writes into a folder; it never uploads. The folder is a registry: serve it, or send its change to a
  registry's repository.
- The SDK's `jimos-module` gets the same `search`, `info`, `fetch`, `install` and `publish`.

## Trust, in steps

1. **HTTPS and the hash** (first version). The tool refuses plain `http://` except for `localhost`. The index's
   SHA-256 binds each file. A registry that lies can serve a bad module: isolated, it is fenced; declaring
   `privileged`, it is not (principle 2). Steps 3 and 4 matter more for that.
2. **The file's own checks.** The manifest check, the code scan (E250), size limits on the index (a few MB) and on a
   file (the unit's own limit) before anything is parsed further or sent.
3. **A signed index.** The registry's key signs `index.json` (Ed25519; `minisign`'s format); the tool keeps the key it
   first saw for a registry and refuses an index signed by another. This protects against a taken-over host, not
   against a bad author.
4. **Built from source** (JimOS's own registry). A module enters by a change to the registry's repository naming a
   source repository and a commit; the registry's CI builds the `.jmod` with the SDK, runs `jimos module check` and
   the module's tests, and publishes what it built. What is listed can then be rebuilt and compared by anyone.

Not planned: accounts, uploads to a server, ratings, download counts, payment.

## Before 1.0.0

The ABI is 1 and still changing (the owner, 2026-12-09), so a file built for one image may not load on the next.
Until 1.0.0 the registry lists files per JimOS version and JimOS's own registry rebuilds every listed module from
source for each release; a module that no longer builds is left out of that release's list and its author told.
This is the strongest reason for step 4 early: a registry of binaries would break at every release.

## On the unit

Nothing new is needed to install. Worth adding later, each its own piece:
- the module browser showing where a module came from and its version (the tool writes a small `system/sources` file:
  id, version, registry name);
- what a module declares, on the unit: the stack's second page shows it today (E276).

## Safety

- No new device write: `install` and `update` use S5's existing developer commands to a running JimOS image, and the
  storage only through them. No tool writes a `/Volumes/` path. SAFETY.md needs no change; if a later step adds a new
  kind of write (the `system/sources` file is a file write through the existing `push`), it stays inside S5 as written.
- A fetched file is untrusted data on the computer too: the tool parses it with the existing bounded readers and
  never executes anything from it. The simulator's host-library form of a module (machine 1) is **never** fetched or
  listed: a registry serves Blackfin files only.
- The firmware itself is not distributed by this registry.

## Building it, in order

1. The index format and `publish` to a local folder; `tools/test_registry.py` against a folder served on `localhost`.
2. `registry`, `search`, `info`, `fetch` with the cache, the hash and the checks; tests with bad indexes (oversized,
   wrong hash, path escapes in `file`, plain http, a host-library file).
3. `install ID`, `outdated`, `update` on the simulator target, then on the unit.
4. JimOS's own registry: a repository whose CI builds the default set and the examples from source and publishes the
   static files. **owner:** where it lives.
5. The signed index.
6. `system/sources` and the browser's line.

## For the owner to decide

- **Where JimOS's registry is hosted** (a static host under the project's repository is the cheapest; a domain of its
  own can come later without changing the format).
- **Who may be listed** in JimOS's own registry: anyone whose module builds and passes its checks, or reviewed
  entries only. (Others can always host their own.)
- **Binaries or source-built only** for JimOS's registry: this plan recommends source-built, licences permitting;
  a closed module would then need its author's own registry.
- **Whether a registry may list privileged modules at all.** A privileged file runs privileged once installed
  (ADR 0019 as amended), so listing one is offering code that isolation doesn't fence. Recommended for JimOS's own
  registry: only source-built ones (step 4), shown plainly, with a yes asked by the tool before install.
