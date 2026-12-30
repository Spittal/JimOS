# Your first module

<!-- An outline (the owner fills it in). The reference is the module guide, modules.md. -->

From nothing to a module playing on your OP-1: install the SDK, make a module, hear it, put it on the unit, share it.

## What you need

- An OP-1 (the original) running JimOS, and a USB cable.
- A computer: a Mac with Apple silicon, Linux (x64 or arm64), or Windows with WSL2.
- About ten minutes.

## Install the SDK

### macOS

- Apple silicon only.
- `xcode-select --install`: a C compiler, for a module's tests.
- `brew install spittal/jimos/jimos`, or `curl -fsSL https://jimos.biz/install | sh`.
- For the unit: `brew install libusb`.
- Check: `jimos --version`.

### Linux

- `sudo apt install build-essential python3 libusb-1.0-0` (or your distribution's packages).
- `curl -fsSL https://jimos.biz/install | sh` (puts `jimos` in `~/.local/bin`), or Homebrew on Linux.
- The udev rule, once, so you can reach the unit without root ([the module guide](https://jimos.biz/docs/modules/), step 1, "On Linux").
- Check: `jimos --version`.

### Windows

- WSL2: `wsl --install -d Ubuntu` in PowerShell as administrator, then restart.
- In Ubuntu: everything under Linux above. Keep your work in `~/`, not `/mnt/c`.
- usbipd-win, for the unit: `winget install usbipd`; `usbipd bind --busid BUSID` once; then
  `usbipd attach --wsl --auto-attach --busid BUSID` each session.
- Check: `jimos --version` in Ubuntu.

## Sign in (optional)

- Make an account on jimos.biz; `jimos login`.
- Your modules get your namespace, `biz.jimos.USERNAME`, and you can publish them.

## Make a module

- `jimos module new NAME`: a synth that plays from the first build.
- The other types: `--kind effect`, `drum`, `note`... ([the module guide](https://jimos.biz/docs/modules/), the table under step 2).
- What's in the folder: `module.json`, `NAME.c`, its header, its tests.

## Hear it

- In the simulator: `jimos module push NAME`, then `jimos sim --watch` (a window to play it in), `jimos screenshot`, `jimos sim --record`.
- On the unit: `jimos module push NAME --target device`. Where it shows up (synth mode, shift + T1).

## Change the sound

- Where the sound is made: `process` in `NAME.c`.
- An example to walk through: the saw becomes a sine (`jim_sine_at`, `jim/dsp/osc_sine.h`).
- Parameters: names, ranges, what the encoders do.
- The page: the UI kit's blocks, or your own `visual` / `draw`.
- The loop: edit, push, listen. No tests while the sound is moving.

## When it's settled

- `jimos module test NAME`: its tests.
- `jimos module build NAME`: the module file, and the rules it must pass.
- Optional: golden sounds and screens, `jimos module bench`.

## Keep it, share it

- `jimos module install NAME --target device`: on the unit at every start.
- `jimos publish NAME`: on jimos.biz, for every unit.
- New versions; `jimos yank`.

## When something goes wrong

- "no JimOS device found": the cable, the unit running JimOS; Linux: the udev rule; WSL2: usbipd attach.
- A module refused at build: what the message means ([the module guide](https://jimos.biz/docs/modules/), "The rules").
- A module stopped on the unit: `jimos log`, `jimos crash`.

## Next

- [The module guide](https://jimos.biz/docs/modules/): the services, the libraries, testing, the rules.
- [Drawing a screen](https://jimos.biz/docs/drawing/).
