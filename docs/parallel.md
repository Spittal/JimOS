# Working in parallel: several agents, one unit

**Status:** in force from 2026-12-02. The owner's direction: speed JimOS up with several agents working at once,
sequenced so they don't conflict, on the unit or in the code.

Read this before starting work as one of several agents. AGENTS.md and SAFETY.md still apply in full; this adds
the rules for sharing.

**Working alone, none of this is visible.** The first device command claims the unit for you, every later one
renews the claim, and nothing is ever refused. If the claim can't be kept (say `~/.cache` isn't writable), the
tools warn and go ahead.

## What is shared, and how each is protected

| Shared | What goes wrong | Protection |
|---|---|---|
| **The unit** (one OP-1, one USB cable) | one agent's RAM run replaces another's image; two agents' `jimos do` input and `jimos log` lines mix | **the unit's claim** (below): one holder at a time, enforced by the tools |
| **The code** | two agents edit the same file, or one builds on an API another is changing | one checkout on `main`; a worktree and branch only for an agent working beside another; **lanes** that own files; the module ABI frozen before modules fan out |
| **Budgets** (L1 code and data, audio CPU, main-loop time) | each change fits alone, together they don't | the Platform lane keeps the allowances (below); L1 also fails the link |
| **The experiment log** (sequential E numbers) | two agents both write "E93" | reserve a number on `main` first (below) |
| **Safety approvals and releases** | — | the owner only, as before (SAFETY.md) |

## The unit's claim

Every use of the unit goes through `tools/op1_usb.py`'s `Device`. That covers `jimos run`, `do`, `log`,
`screenshot` and `crash` with `--target device` (the default), and `op1_usb.py --reboot`. Each use first checks
the unit's **claim** (`tools/device_lock.py`):

- **If nobody holds it, or the claim has expired,** the caller takes it, for 15 minutes.
- **If the caller already holds it,** using the unit renews it for 15 minutes from now. A longer claim made on
  purpose is never shortened.
- **If someone else holds it,** the command is refused at once, saying who holds it, their note, until when,
  and what they last did. `jimos run` is refused before it builds or gates anything.

```sh
jimos device status                                   # who holds the unit
jimos device claim --for 60 --note "soak: 8 tracks"   # hold it longer, saying why (1-480 minutes)
jimos device claim --wait 30                          # wait up to 30 minutes for it to be free, then claim it
jimos device release                                  # give it back when done
jimos device release --force                          # break another holder's claim: the owner only, after asking
```

**Who you are.** The holder's name is `$JIMOS_AGENT` if set, otherwise the checkout's directory name. Each
worktree made by `./jimos worktree` is `jimos-NAME`, so agents in worktrees get distinct names without setting
anything. The main checkout is `jimos`: the platform lane's.

**One holder, several processes.** One holder's processes share the claim: following the log in one process
while sending input from another works.

**What the unit is running.** `jimos run` records which image it sent, from which checkout and commit, and
whether there were uncommitted changes. `jimos device status` shows it, even after the claim has ended. The next
holder then knows what is on the unit, and that the last run came from a different branch.

**Crashed agents.** A claim expires by itself, so a crashed or abandoned agent frees the unit within 15 minutes
of its last use, or at the end of the time it claimed.

**Where it lives.** The claim is `~/.cache/jimos/device.claim` (or `$JIMOS_LOCK_DIR`), outside every checkout,
so all worktrees see the same one. Reads and writes are serialised with `flock`.

**The owner.** To play the unit by hand without an agent's RAM run arriving mid-tune, claim it as yourself:
`JIMOS_AGENT=owner ./jimos device claim --for 60 --note "playing"`.

**What it doesn't cover.**
- **The TE-BOOT upload disk.** Copying a package to the upload disk (SAFETY.md S5's procedure) is done by
  hand, at the owner's request, and isn't guarded. Claim the unit before you do it.

**For agents without the unit.** Work in the simulator: that's about 99% of the work (developer-experience.md).
When the unit's word is needed, finish with a short **device check**: the `jimos do` input to send, and the log
lines and screen to expect, in the branch's experiment entry. The platform lane holds the unit and runs device
checks in turn.

## How this compares with shared hardware labs

Teams that share boards between developers and CI usually put a lock in front of each board:
- **labgrid** has `acquire`/`release` for a board (a "place"), reservations that wait for a free board, and
  `--kick` to break a stale lock after asking its holder.
- **LAVA** queues jobs per board type, and runs health checks between jobs so a broken board is taken out of
  use.
- **Jenkins** has the Lockable Resources plugin, around pipeline stages.

The unit's claim is the same idea, scaled to one board on one desk. It differs from them in three ways, on
purpose:
- **It's taken implicitly.** In labgrid you acquire before every use. Here the first use claims the unit, so one
  developer, or one agent, never has to think about it.
- **It refuses at once by default.** Waiting is `--wait`. An agent refused the unit should go back to the
  simulator rather than sit in a queue.
- **There is no health check between holders.** Each `jimos run` sends a fresh image and starts it, and TE-BOOT
  stays reachable whatever ran (SAFETY.md). The recorded image says what the last holder left.

If JimOS ever has a lab of several units, or CI on hardware, labgrid is the tool to adopt.

## The main checkout and worktrees

**Working in the main checkout (`jimos`), commit to `main`** (the owner, 2026-12-07). No lane branch, no worktree:
run the checks AGENTS.md asks for, commit, push. That is the default, and the only way when one agent works.

A worktree is for a second agent working at the same time, so the two don't edit one checkout. When its work is
merged, remove it and delete its branch: the repository goes back to one checkout and one branch (2026-12-07: the
lanes' worktrees and branches were folded into `main` and removed).

```sh
./jimos worktree drums             # ../jimos-drums on a new branch lane/drums from main
./jimos worktree --remove drums    # when merged (then: git branch -d lane/drums)
```

The script links the main checkout's git-ignored `.cache` (the Blackfin toolchain), `local` (TE material and the
data sheets: never committed, SAFETY.md S6) and `docs/research`. It checks git ignores the links. Each worktree
builds into its own `build/`, so builds don't mix.

**Merging.**
1. Rebase on `main`.
2. Run `./jimos check`, and also `./jimos check --device` when `core/` changed. A change to a module alone
   doesn't need it: the Blackfin simulator is a tool its author may use (AGENTS.md, "Writing a module").
3. Push to `main`, as AGENTS.md says.

Small, frequent merges beat a long branch: the other lanes see changes sooner.

## Lanes: who owns which files

An agent works in one lane, and edits files its lane owns. Another lane's file needs a change? Ask that lane's
agent, through the owner or a note in the experiment entry; don't edit it. Tests and docs for your own work are
always yours to add.

| Lane | Owns | Uses the unit? |
|---|---|---|
| **Platform** (the main checkout) | `platform/op1/`, `op1.ld`, `tools/` for the device (`op1_usb.py`, `device_lock.py`, `mkldr.py`, `mkpkg.py`, `check.py`, `bootstrap-toolchain.sh`), the safety files (with the owner, SAFETY.md) | **yes**: holds the unit and runs other lanes' device checks |
| **Core / ABI** | `core/engine` (`module.h`: the module ABI), `core/os`, `core/hal/include` (with Platform for the device side) | no: the simulator |
| **UI kit** | `core/ui`, `core/gfx` | no |
| **Tooling** | `tools/jimos.py`'s simulator verbs, `platform/sim`, `platform/host`, module files and `jimos push` on the host side, `jimos new/dev` | no |
| **A module** (one agent each: drums, sequencer, LFO, drive...) | `modules/<name>/` with its tests, its sessions (`modules/<name>/tests/ui/`) and its plan | no: hands device checks to Platform |

Shared files every lane may touch, carefully: the root and `tests/` `CMakeLists.txt` (one line to add a
target), `docs/experiments/README.md` (your own entries), and `docs/plans/` (your lane's plan).

## The order (2026-12-02)

**Phase 1: foundations, three lanes at once.** These are the critical path. Modules wait on them.
- **Platform** (this thread):
  - code space: the instruction cache and code in SDRAM, measured against the video underrun (M4.5's
    prerequisite);
  - interrupt-driven I2C (M3.7);
  - per-module CPU meters (M4.4).
- **Core / ABI:** the tempo service, the slot chain and the effect slot (M4.2, M4.3). **The ABI freeze** ends
  this phase: `module.h` is versioned, and later changes need the Core lane and the owner.
- **Tooling:** the module file format and loading modules in the simulator (M4.5's host side), then `jimos new`
  and `jimos dev` (M4.8).

**Phase 2: modules, one agent each,** after the freeze. Several run at once (4–5 is reasonable): drum voice,
sequencer, LFO and modulation, drive, the mic input module (M4.7). They work in the simulator; Platform runs their
device checks.

**Later, gated by the owner:** storage (NAND, SAFETY.md), so a tape survives power-off.

## The experiment log

Entries keep their sequential numbers. To avoid two agents writing the same one, **reserve the number on `main`
first**:
1. Commit and push just the heading (`## E93: <title> (in progress, <lane>)`) to `docs/experiments/README.md`.
2. Fill in the entry as you work.

If a push fails because someone reserved the same number, take the next one. (A one-file-per-experiment layout
may replace this once several lanes run.)

## Budgets

The unit's limits are shared: L1 code (48 KB plus 16 KB), L1 data, the audio CPU (late 0 is the bar) and
main-loop time (smooth frames). [system-budget.md](plans/system-budget.md) has the overall split between audio,
UI and the rest.

**Today (E95).** L1 code holds 21.9 of 48 KB: the audio path only. Everything else, about 37.5 KB, is in SDRAM
and runs through the instruction cache. A module's audio code (`process` and what it calls) costs L1; its drawing
and menus are `JIM_COLD` and cost nothing there. Anything that adds more than 2 KB to L1 asks the Platform lane
first.

**Allowances (next).** Per-module allowances for L1 code and audio CPU go in system-budget.md, with a check at
merge, once the per-module CPU meters (M4.4) can measure them.

**How each limit is enforced.** L1 overflows fail the link. A module's audio CPU is held by isolation on the unit (a
call over its budget stops the module, ADR 0019): that is the limit, for every module alike. `jimos module bench`
(E404) is the tool that says beforehand what a module costs, for any author who wants to know, and the unit's meters
say what it does cost (`jimos perf capture`, the Platform lane). The core's own cost is the benchmarks in `bench/`.
