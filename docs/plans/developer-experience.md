# Developer experience: the simulator and AI-first tooling

**Status:** plan, 2026-11-30, from the owner's direction:

- test about 99% of JimOS without hardware;
- keep every loop tight;
- assume almost all development is done by people working with AI coding
  agents.

The rule that follows from this: **every tool is something an agent can run,
read and act on, without a person relaying what a screen showed.** Today a
person photographs the OP-1 and describes it. That is the loop to remove.

## Three targets, one interface

| Target | What runs | Speed | Catches | Misses |
|---|---|---|---|---|
| **sim** (`platform/sim`) | the whole OS compiled for the Mac, against a simulated hardware layer | faster than real time (virtual clock) | logic, UI, audio output bit for bit (E4), modules, hot reload, crashes with a debugger and sanitizers | Blackfin-only bugs, drivers, real timing |
| **Blackfin simulator** (`bfin-elf-run`) | the core and modules on the real instruction set | slower than real time | Blackfin-only bugs, bit-exactness, cycle estimates | drivers, peripherals, cache and SDRAM timing |
| **device** | the unit | real time | the truth | it needs a person's hands to recover |

One unit is shared by every agent working at once: the device target takes the unit's claim first
([parallel.md](../parallel.md)).

The sim is where about 99% of development happens. The Blackfin simulator
proves that what the sim ran also holds on the Blackfin's instructions. The
device is for what only hardware can say: sound, power, battery, the panel.

The **same CLI** drives the sim and the device:

```sh
jimos run    --target sim|device       # build and start
jimos log    --target ...              # stream the log (JSON lines with --json)
jimos press  shift+T1                  # keys; jimos turn enc1 +5 for encoders
jimos screenshot out.png               # the 320x160 screen, exact pixels
jimos ui     --json                    # the widget tree: what is on screen, as text
jimos push   build/modules/delay.jmod     # hot-reload a module
jimos crash                            # the last crash, symbols resolved
jimos test   tests/ui/*.jss            # scripted sessions with expectations
```

## The hardware layer (HAL)

The sim is only as good as the boundary it plugs into. All device access goes
through a small set of headers (`jim/hal/*.h`):

- display: frame, present, brightness;
- input: key and encoder events;
- audio: block callback, input and output;
- power: battery, charging, switch, volume;
- time: the clock;
- log;
- USB control.

`platform/op1` implements them with the drivers and `platform/sim` with
models. The OS and modules include only the HAL, which `tools/check_layers.py`
enforces as it does today's layers.

Safety stays where it is. The guarded I²C driver, the panel script and any
NAND code live under `platform/op1`, behind the HAL, so the sim never needs
them and nothing above the HAL can reach them.

This boundary is an architectural decision. It gets an ADR when the first
HAL header lands.

## What makes it work well for agents

- **Headless first, and deterministic.**
  - The sim runs without a window by default, with a virtual clock: "press
    T1, wait 2 s, screenshot" finishes in milliseconds and gives the same
    pixels and audio every time.
  - `--window` opens the screen at 2x, with the keyboard and mouse as keys and
    encoders, and audio out, for people.
- **Text before pixels.** Screenshots are PNGs an agent can look at. Next to
  them, `jimos ui --json` gives the widget tree (names, values, bounds), which
  is exact and cheap to read. Both come from the same draw.
- **Scripted sessions as tests** (`.jss`: a line per step):

  ```text
  press synth
  turn enc1 +10
  wait 100ms
  expect ui synth.param[0] == 42
  expect screen golden/synth-blue.png
  expect audio hash 0x6c341377
  ```

  The golden screenshots and audio hashes are checked in, like today's
  engine goldens. A change shows up as a diff an agent can see, and a PR
  shows before and after images.
- **Record on the device, replay in the sim.** The device can record its
  input events with timestamps (`jimos record`). The sim replays them, and
  because the audio is bit-exact (E4), the same sound comes out. So a bug
  heard on hardware becomes a failing test on the Mac.
- **Errors that name the fix.** Every refusal (ABI version, a missing import,
  a safety rule, a golden mismatch) says what was expected, what was found,
  and where to look, in one line, with a non-zero exit code.
- **Machine-readable everywhere.** `--json` on every command, logs as JSON
  lines, exit codes that mean something.
- **An MCP server** (`tools/jimos-mcp`) exposing the CLI's verbs. An agent
  such as Claude Code can then run, press, screenshot, read the UI and log,
  and push a module, on the sim or the unit, as tool calls. Device commands
  follow SAFETY.md S5 exactly as the CLI's do.
- **Fast checks, in tiers.**
  - `scripts/check.sh --quick` runs in under 30 s: build, unit tests and sim
    UI tests for what changed.
  - `scripts/check.sh` and `--device` stay the full gates.
- **Docs that agents read.** AGENTS.md at the root, plus a short AGENTS.md in
  the module template (the ABI, the real-time rules, how to test). The module
  API docs are generated from the headers, so they can't drift.

## op1emu as the exact tier (superseded, ADR 0021: op1emu is no longer part of the repository)

To run JimOS fully, rather than just boot it, op1emu needs these, as patches
we keep small and offer upstream:

- **Key and encoder input:** the MCP23017 model driven from a script or
  socket, including the PG0 interrupt.
- **Audio out:** SPORT0 DMA to a WAV file or the Mac's audio output. It is
  already modelled with the codec as master at 44.1 kHz.
- **The USB device:** USB/IP on port 3240 exists. The same `jimos` verbs
  should work through it.
- **Battery gauge and power manager models,** once M3 finds the chips.
- **A control socket** for the same CLI verbs, and a headless mode.

## Order

Things land as soon as they pay off:

1. **Done (E36):** the HAL headers and a headless `platform/sim` that boots
   the OS to its first screen, with screenshot, log, press, turn, `ui`, and
   `expect` against goldens. The CLI is `./jimos test | ui | screenshot |
   sim`. The same core runs on the Blackfin as `jimos-os`, booted through
   TE-BOOT in op1emu. Every later M3 item is built sim-first.
2. **With M3's keys and sound:** the window, scripted sessions and goldens,
   and op1emu input and audio.
3. **With M3's USB work:** the same verbs on the device, and the MCP server.
4. **With M4:** hot reload in the sim (shared libraries), then on the device
   (`jimos push`), and record and replay.

## Exit criteria

- An agent with no hardware can:
  - build JimOS;
  - start it in the sim;
  - press keys and turn encoders;
  - read the screen as a PNG and as JSON;
  - hear the audio as a WAV file;
  - write a module and hot-reload it;
  - run the full test suite;
  all through the CLI or the MCP server.
- The same session script passes on the sim and in op1emu.
