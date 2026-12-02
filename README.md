# JimOS

**A faster, open, more capable operating system for the original Teenage Engineering OP-1.**

JimOS is a from-scratch firmware for the OP-1 (2011–2022, ADSP-BF524 Blackfin). It
keeps what makes the OP-1 the OP-1, the four encoders and the immediacy, and
rebuilds everything underneath for performance and openness:

- **Faster:** DSP designed for the chip: fixed point at 44.1 kHz, hot code and
  voice state in on-chip L1 memory, every cycle measured.
- **Open:** instruments and effects are plugins behind a small, stable C ABI.
  The built-in engines use the same API as everyone else.
- **More capable:** room for more tracks, more effect slots and more voices.
- **For the future:** develop on a laptop with no device attached: render to
  WAV, test bit-exact against the Blackfin build, boot in an emulator.

> **Status: M3, hardware baseline.** JimOS boots on a real OP-1 through
> TE-BOOT, draws on its screen and talks over USB. Next are keys, sound,
> battery and power. See [the roadmap](docs/plans/roadmap.md).

## Safety first

The OP-1 is no longer made. [SAFETY.md](SAFETY.md) lists the rules that keep
every unit recoverable, and `scripts/check.sh` enforces them. Read it before
writing code that could ever run on a device.

## Quick start (macOS)

```sh
brew install cmake ninja llvm@15

cmake --preset host && cmake --build --preset host   # native build
ctest --preset host                                  # tests
./jimos test                                         # the whole OS in the simulator, against golden screens
./jimos screenshot shot.png --do "press drum; turn enc1 5"
./build/host/platform/host/jimos-render chords out.wav   # hear it

scripts/bootstrap-toolchain.sh   # bfin-elf GCC + simulator (~15 min, once)
scripts/check.sh --device        # everything CI runs, plus Blackfin tests and cycles

scripts/bootstrap-emulator.sh    # op1emu, pinned + our patches
```

To boot TE-BOOT in the emulator you need your own copy of the stock firmware:

```sh
python3 -I tools/stock_fw.py extract ~/Downloads/op1_246.op1   # into local/, never committed
scripts/emu-teboot.sh
```

## Layout

| Path | What | May depend on |
|---|---|---|
| `core/dsp` | fixed-point DSP primitives | nothing |
| `core/engine` | the module ABI (`jim/module.h`, ADR 0007) | dsp |
| `core/runtime` | drives engines through event timelines | dsp, engine |
| `scenarios` | shared inputs for renders, tests and benchmarks | dsp, engine |
| `core/gfx`, `core/hal`, `core/ui`, `core/os` | drawing, the hardware layer, the UI kit, the JimOS core | see docs/architecture.md |
| `engines/*` | instruments | dsp, engine |
| `platform/host` | Mac/Linux: offline renderer | anything |
| `platform/sim` | `jimos-sim`: the whole OS on this computer, headless | anything |
| `platform/bfin-sim` | Blackfin simulator runtime | anything |
| `platform/op1` | the device (allowlist only, so far) | anything |
| `tests`, `bench` | run on host and in the Blackfin simulator | anything |
| `tools`, `scripts` | checks, generators, bootstrap, emulator runs; `tools/research` holds the original analysis scripts | n/a |
| `docs` | architecture, decisions, hardware notes, experiments, plans (`docs/research` is local only) | n/a |

## Documentation

- [Architecture](docs/architecture.md) and [decisions](docs/adr/)
- [Hardware notes](docs/hardware/): boot chain, I²C bus
- [Roadmap](docs/plans/roadmap.md): milestones and the module types
- [Developer experience](docs/plans/developer-experience.md): the simulator and AI-first tooling
- [UI kit](docs/plans/ui-kit.md): one look and feel for every module
- [Experiment log](docs/experiments/README.md): what we tried and measured
- Research (`docs/research/`, local only, git-ignored): the stock firmware teardown and the custom-firmware landscape that led here
- [Contributing](CONTRIBUTING.md)

## Credits

JimOS stands on community work: [op1emu](https://github.com/op1emu/op1emu)
(emulator, MIT), the op1-sdk project's toolchain notes, and years of OP-1
reverse-engineering by op1hacks, op1r, Hundekraft and Opus. JimOS contains no
Teenage Engineering code or assets.

## License

[MIT](LICENSE). Modules may use any license their authors choose.
