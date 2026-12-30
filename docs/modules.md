# Writing a module

A JimOS module is a synth, an effect, a sequencer, a tape or any other piece the OS plays. It's a folder of C, built
into one `.jmod` file. The unit loads that file from its storage's `modules/` folder
([ADR 0018](https://github.com/Spittal/JimOS/issues/18)). This guide is for anyone writing one, inside the JimOS tree or in a folder of
their own: the first section gets one running, the rest is reference.

## How to work: prototype first, test later

Find the sound and the page first, by ear and by eye; test once they settle (the owner, 2026-12-12). The loop is
edit, push, play:

```sh
jimos module push hum --target device   # about a second: the unit swaps it in, still playing
jimos module push hum                   # or the simulator, then screenshot, record, ui
```

`push` builds the module and runs no tests, so the loop never waits on them. Write no golden hash or golden screen
while the sound is still moving: each would change with every edit. When it settles, run `jimos module test`, make
the goldens (listen and look first), and `jimos module build` checks the rules ("Testing" and "The rules", below).

## Your first module

Ten minutes: a module that works, tested, heard in the simulator, then running on a unit. Each command here is run
by JimOS's own checks as it is written (`tools/test_module_commands.py`); one that fails for you is JimOS's bug.

**1. The SDK.** A folder with everything for building a module: the published headers, the export table, the
Blackfin compiler, the host libraries for tests, the simulator, and one command, `jimos`. Each JimOS release has one
to download for each system (`jimos-sdk-VERSION-macos-arm64.tar.gz`, `-linux-x64`, `-linux-arm64`, beside its
`.sha256`). It needs `python3` and a C compiler for the tests (on a Mac, `xcode-select --install`). On a Mac (Apple
silicon) or Linux with Homebrew:

```sh
brew install spittal/jimos/jimos
```

Without Homebrew, the installer fetches the newest for your system, checks it, unpacks it in `~/.jimos/sdk/VERSION`
and puts `jimos` in `~/.local/bin` (nothing else is written):

```sh
curl -fsSL https://jimos.biz/install | sh
```

Or unpack a download anywhere and run its `bin/jimos`.

**On Linux,** first `sudo apt install build-essential python3 libusb-1.0-0` (or your distribution's packages). Linux
lets only root open a USB device until a udev rule says otherwise. Add JimOS's rule once, then replug the unit:

```sh
sudo tee /etc/udev/rules.d/70-jimos.rules <<'EOF'
SUBSYSTEM=="usb", ATTR{idVendor}=="1209", ATTR{idProduct}=="0001", ATTR{manufacturer}=="JimOS", \
  MODE="0660", GROUP="plugdev", TAG+="uaccess"
EOF
sudo udevadm control --reload-rules && sudo udevadm trigger
```

`jimos` prints the rule when it sees the unit but may not open it. The rule gives the unit to the user at the
computer (`uaccess`) and to the `plugdev` group.

**On Windows,** use WSL2 (ADR 0025): the Linux SDK runs there as it does on Linux.
1. In PowerShell as administrator: `wsl --install -d Ubuntu`, then restart. Then, in Ubuntu, everything under
   "On Linux" above, and either install command. Keep your modules in Ubuntu's home (`~/`), not under `/mnt/c`.
2. The unit reaches WSL2 through usbipd-win. In PowerShell: `winget install usbipd`, once. With the unit plugged in
   and running JimOS, `usbipd list` shows it (1209:0001); as administrator, `usbipd bind --busid BUSID`, once.
3. Each session: `usbipd attach --wsl --auto-attach --busid BUSID`, left running in its window. The unit leaves USB
   and comes back whenever it restarts (`jimos run`, a crash, switching it off and on), and `--auto-attach` hands
   it to WSL2 again each time.

`jimos` in WSL2 says so when the unit isn't attached. A native Windows SDK is planned (ADR 0025), not made.

Someone with a JimOS checkout makes one:

```sh
./jimos sdk export ~/jimos-sdk        # or `./jimos sdk path`: build/sdk, made or refreshed as needed
```

`jimos sdk --help` lists what it holds. From then on you need no JimOS source tree to write, test and build. A
module is built for the JimOS it runs on: use the SDK of the release on your unit (`jimos --help` ends with it). In
a checkout you need no export either: `./jimos module new|test|build|info|push` do the same for a folder outside
`modules/`, with the checkout's own SDK.

**2. Scaffold it.**

```sh
jimos module new hum   # a synth in ./hum  (new NAME [--kind KIND] [--namespace PREFIX] [DIR])
```

Its id is your namespace's when you're signed in (`jimos login`, step 7): `biz.jimos.USERNAME.hum`, publishable as
it is. Signed out it is `com.example.hum`, as below: change it before publishing (`id` in `module.json` and the
descriptor), or make it again signed in. `new` writes a module that works from the first build:
- `module.json`, the manifest ("module.json", below);
- `hum.c`: the descriptor and its callbacks. A synth is a polyBLEP saw through a state-variable lowpass, shaped by an
  ADSR, with four parameters (cutoff, resonance, release, level), a picture through `visual`, the cutoff as a note
  name through `show`, and "hello from hum" in the log;
- `include/jim/engines/hum.h`;
- a test of its own in `hum/tests/`: for the synth, a note sounds, block-size invariance, and silence after the
  release;
- a `CMakeLists.txt` for when the folder moves into a JimOS tree's `modules/`.

`--kind` chooses the type ("The manifest by type", below, says what each is). Every scaffold is a whole module of its
type that uses services only, and says a line in the log:

| `--kind` | What you get | Where the owner finds it |
|---|---|---|
| `synth` | the saw, filter and envelope above (the default) | synth mode: shift + T1, the engines |
| `drum` | the same on the drum channel | drum mode: shift + T1 |
| `effect` | a tone control, a dry/wet mix and a level; it passes its input at its initial values | shift + T3: the effects list of a channel or the master |
| `input` | the line input (asked for through the input service) through the effect's code | shift + mic: the inputs |
| `master` | the effect's code on the master, before its effects | mixer mode: shift + T2 |
| `note` | a note effect: every note played, and a second note above it | synth or drum mode: shift + the sequencer key |
| `modulator` | a triangle wave that moves another module's parameter | shift + T4: the modulators list |
| `clock` | the tempo's page (the transport service) and a click on each beat | shift + tempo: the clocks |
| `utility` | a page with no audio, counting an encoder's turns | settings (shift + help), utilities |
| `synth-expression` | a page showing four of the synth channel's expression settings and asking for changes | synth mode: shift + T2 |
| `drum-expression` | the same for the drum's dynamic envelope | drum mode: shift + T2 |

A multitrack, a mixer and a recorder have no scaffold (`new` says so): each is a whole part of the instrument. Start
from JimOS's own, `modules/tape`, `modules/mixer` and `modules/recorder`.

**3. Test it.**

```sh
jimos module test hum   # its tests, on this computer: "test_hum.c: passed"
```

**4. Hear it in the simulator.** The SDK carries the simulator: JimOS itself, built for your computer.

```sh
jimos module push hum                 # built as a host library, into the simulator's folder
jimos ui --do "instrument synth hum; down c4; wait 300ms"   # the log, then the screen as JSON
jimos screenshot hum.png --do "instrument synth hum; press synth"   # its page: look at it
jimos sim --watch --do "instrument synth hum; press synth"   # a window: play it with the mouse or the keyboard
jimos sim --record hum.mp4 --do "instrument synth hum; down c4; wait 1s; up c4"   # needs ffmpeg
jimos module remove com.example.hum   # out of that folder again
```

- The log says `loaded com.example.hum (sim), isolated`, then your line: `com.example.hum: hello from hum`.
- `jimos sim --watch` is the simulator in real time in a window (SDL2: `brew install sdl2`, or `libsdl2-dev`), the
  unit drawn around its screen. A click holds a key, the wheel turns an encoder, and the computer's keys play it
  (`jimos watch --keys` lists them). It watches the same folder while it runs: push again and the new build
  replaces the old at once, sound and all. `jimos sim` alone, at a terminal, runs it in real time with commands
  typed (its usage is in `platform/sim/main.c`), and `jimos watch --target sim` attaches a window to it.
- In a checkout the same are `./jimos module push ~/hum --target sim`, `./jimos ui`, `screenshot`, `sim`.
- `instrument synth NAME` (or `drum`; a name or an id) is the simulator's shortcut for an instrument. Any other
  type is chosen as its owner chooses it, with the keys in the table: an effect with
  `--do "press synth; down shift; press t3; up shift; press enc4; turn enc4 40; press enc4"`.
- `./jimos test` (the core's sessions, `tests/ui/`) and a module's own sessions don't see what you pushed, on
  purpose: a session says itself what is installed.
- To try it as an installed module, read at the simulator's start as the unit reads its own:
  `./jimos module install ~/hum --target sim --store DIR`, then `./jimos sim --store DIR`.

**What it costs.** From the checkout too: `./jimos module bench ~/hum` loads its module file for the unit into JimOS in
the Blackfin simulator and plays it at every setting's ends, against the budget the unit holds each call to ("What a
module costs: `jimos module bench`", below). Nothing to write for it.

**5. Build it for the unit, and run it there.**

```sh
jimos module build hum                      # hum/build/com.example.hum-0.1.0.jmod (the unit's) and .sim.jmod
jimos module info hum/build/com.example.hum-0.1.0.jmod   # its header: kind, sizes, stack, capabilities
jimos module push hum --target device       # into RAM, to try it: gone at power-off
jimos log --for 10                          # "info  com.example.hum: hello from hum"
jimos screenshot unit.png --target device   # what the unit shows
jimos record bug.jss --for 30               # what you play on it as a session: jimos sim --script bug.jss
jimos module install hum --target device    # into the storage's modules/ folder: now and at every start
jimos module remove com.example.hum --target device
```

`build` checks the manifest against your descriptor, compiles for the Blackfin, links against the export table alone
and measures the stack; it refuses with the reason ("The rules", below). `push` and `install` build the folder
first. The unit's commands need libusb (on a Mac `brew install libusb`; on Linux and WSL2 step 1's) and a unit
running JimOS, plugged in by USB. In a checkout: `./jimos module push ~/hum --target device`, `./jimos log`...

**6. Make it yours.**
1. Change `id` to a name under your namespace: your account on jimos.biz has `biz.jimos.USERNAME`
   (`biz.jimos.yourname.hum`), or use a reverse domain you own (`com.yourname.hum`). Set it in `module.json` and the
   descriptor; it is the module's name forever.
2. Rename the parameters; their names are the help.
3. Write your sound. Need something from the OS (the tempo, the time, a file)? Declare its capability in
   `module.json` and it is in your `config` ("The services", below).

**7. Publish it.** The registry at jimos.biz lists it and serves its file to every unit. Your account (sign up on
the site) has a namespace, `biz.jimos.USERNAME`: a module whose id starts with it is yours to publish.

```sh
jimos login         # a code here and in the browser: approve this computer, signed in on jimos.biz
jimos publish hum   # its module.json, hum/build/'s module file and the screen it names (screen.png)
jimos yank biz.jimos.yourname.hum 0.1.0 --reason "plays too loud"   # out of the listings (unyank: back in)
```

A version is published once and never changes: publish a fix as a new version. `jimos login --token` takes a token
made on the site's account page instead (for CI); `jimos logout` forgets the saved one.

### Privileged: what it means, and why you almost certainly don't want it

Your module runs **isolated**: in the processor's user mode, writing only its own memory, with a time budget. If it
crashes it is stopped and named on screen, and the rest plays on. Every type runs this way, JimOS's own tape, mixer
and recorder included, and every service and library works the same isolated.

`"privileged": true` in `module.json` takes all of that away. The module runs as JimOS's own code does: a wild
pointer can write anywhere, a fault restarts the unit, and nothing stands between your code and the hardware. Think
of a container run with `--privileged`: it is there, and it is highly advised against (the owner, 2026-12-09: "only
request privilege access if you absolutely need to"). The tools say "privileged: runs outside isolation" first of
all about such a module, and its owner may reasonably not install it. None of JimOS's modules declares it. If you
think you need it, a service is missing from JimOS: say which. The details are in "Isolated or privileged", below.

## What a module uses: libraries, services and the contract

A module uses three kinds of thing ([ADR 0020](https://github.com/Spittal/JimOS/issues/20), section 2a). Each has its
own shape:

- **The contract** (`jim/module.h`, the module ABI: [ADR 0007](https://github.com/Spittal/JimOS/issues/7)) is what you give the OS.
  - It is one `const jim_module` descriptor with your id, kind, name, parameters and memory.
  - It also holds the callbacks the OS calls: `init`, `handle_event`, `process`, and optionally `draw` or `visual`,
    `show`, `save`, `load` and others.
  - Until JimOS 1.0.0 it is always ABI 1, and a module is built for the JimOS it runs on: when the contract
    changes, rebuild the module. Nothing in a file tells one built before a change from one built after (no format
    history in beta software: the owner, 2026-12-12). The `.jmod` header's format version (`JIM_MODFILE_VERSION`) is
    1, the only one: the loader refuses any other ("a module file of another format version"), and so does
    `jimos module info`.
- **Libraries** are code you call directly, as you would any C library: fixed point, oscillators, filters, envelopes,
  the FFT, drawing and the UI kit.
  - They have no state of their own: everything they work on is yours, in your state.
  - The exact list is the export table, `core/os/exports.list`, reviewed and grouped by header. A module file that
    imports anything else is refused when it is built.
- **Services** are what the OS does for you: the song's tempo and position, the input, the time, the screen's safe
  area, a line in its log.
  - Each service is a small table of function pointers in your `config`, for example `config->log`.
  - You get one only when `module.json` declares its **capability**. Without it the pointer is null.
  - What your manifest declares, you have: nobody grants it (ADR 0020, section 1). `jimos module install`, `info` and
    `list` show the owner what you declared, so declare only what you use. Installing over an older file, `install`
    also says what the new one declares beyond it; a privileged module asks the owner for a yes before it is written
    (`--yes`, `-y`, answers it; with no terminal and no `--yes` it is refused). `push` never asks (issue #99).
  - The capabilities: `log`, `radio`, `power`, `time`, `time-set`, `input`, `output`, `transport`, `screen`,
    `screen-set`, `system`, `motion`, `samples`, `storage`, `expression`, `midi`, `sends`, `levels`, `usb-out`,
    `history`, and for a tape, a mixer and a recorder `tracks` and `album` ("The services", below, has each).

The state is yours. The OS gives you memory by role (your `state`, `bulk` for big buffers) and may move it between
calls, so keep no pointers into it.

Everything shared is a service. You read a service's state (`config->transport->state`: the tempo, the position, the
groove) and ask for changes with its requests (`jim_transport_tempo(...)`). The core decides; you never write its
state (docs/architecture.md, principles 6 and 8).

**What `init` is given** (`jim_module_config`) is your memory, the contract's one number, and services:

| Field | What it is |
|---|---|
| `max_frames` | the contract: the largest block `process()` will be asked for |
| `bulk`, `bulk_bytes` | your big memory (the descriptor's `bulk_size`), possibly less than asked |
| `idle_scratch`, `audio_scratch` (and their `_bytes`) | fast memory lent for the length of one `idle()` or `process()` call |
| `log`, `radio`, `power`, `time`, `input`, `output`, `transport`, `screen`, `screen_set`, `system`, `motion`, `samples`, `storage`, `time_set`, `tracks`, `album`, `expression`, `midi`, `sends`, `levels`, `usb_out`, `history` | the services, each null without its capability ("The services", below) |

## module.json

```json
{
  "schema": 1,
  "id": "com.example.hum",
  "version": "0.1.0",
  "kind": "synth",
  "abi": 1,
  "name": "hum",
  "description": "A saw through a lowpass, one voice.",
  "license": "MIT",
  "authors": ["You"],
  "capabilities": ["log"]
}
```

The manifest is [ADR 0016](https://github.com/Spittal/JimOS/issues/16)'s.

- `id`, `kind`, `name` and `abi` are also in the descriptor. They must be equal, and the build checks it. The
  descriptor stays what the unit runs.
- `version` is semver, with ADR 0016's rules:
  - *major* when a saved sound may sound different or a control moved;
  - *minor* when something was added that leaves every saved sound as it was;
  - *patch* for a fix that changes neither.
- `description` is one line, at most 160 characters. `name` is at most 12 (`JIM_NAME_MAX`).
- Optional fields:
  - `capabilities`: the services you use (ADR 0020). Each is written into the file's header, in the requests word's
    bits 8-31. The names are the list above ("What a module uses"). Each is given as declared. A name that isn't one
    is refused by the build; one ADR 0020 plans but JimOS doesn't build yet is refused saying so.
  - `bulk_min`: the least big memory it can work with (ADR 0013, 4; at most its `bulk_size`; absent: all or nothing).
  - `cpu`, once the measuring tool exists (ADR 0016 section 4).
  - `"privileged": true`: the module runs outside isolation. **Don't, unless it can't run isolated** ("Isolated or
    privileged", below); `jimos module check` warns when it could.
  - `"privileged_reason"`: a sentence saying why, shown to the owner by `jimos module install` and `info`. Optional.
- Never in it: what the build knows better (state size, `bulk_size`, `state_version`, the stack, the imports).
  `jimos module info` shows them, computed.

## The manifest by type

A module has one **type** (its `kind`; ADR 0020, section 3: the owner, 2026-12-09). The type says where the core puts
the module and what it calls. There is nothing else to set, in the descriptor or anywhere: what the core must know
before it calls a module is its type and its capabilities, all from `module.json` (they travel in the `.jmod`
file's header). A type may have settings of its own, plain keys in `module.json`; none has one today.

A key that no module has is refused, and so is a setting of
another type, by `jimos module check`, `jimos module build` and `./jimos check`; the message lists the keys the
type does have. `jimos module info` prints a module's settings with the defaults filled in. This reference is
written from the tools' own table (`tools/mkjmod.py`, `TYPES`): `python3 -I tools/check_modules.py --write-docs`
after changing it, and `./jimos check` fails when the two differ.

<!-- the manifest by type: written by tools/check_modules.py --write-docs from tools/mkjmod.py -->
Every `module.json` has these keys:

| Key | | What |
|---|---|---|
| `schema` | required | 1 |
| `id` | required | reverse-DNS, lower case, stable for ever: `org.example.hum` |
| `version` | required | semver: `1.2.0` |
| `kind` | required | the module's type, one of the types below (one a module, never a list) |
| `abi` | required | the module ABI it is built for (1 until JimOS 1.0.0) |
| `name` | required | shown on screen, 1 to 12 characters |
| `description` | required | one line, at most 160 characters |
| `license` | required | an SPDX identifier: `MIT` |
| `authors` | required | a list of names, at least one |
| `capabilities` | optional | the services it uses (ADR 0020): a list of names; each is given, every other is null |
| `privileged` | optional | `true`: it runs outside isolation (ADR 0019); leave it out unless it must |
| `privileged_reason` | optional | why it must, shown at install |
| `bulk_min` | optional | the least big memory it can run with, bytes (default: the descriptor's `bulk_size`) |
| `cpu` | optional | its measured cost: an `average` and a `worst` block (ADR 0016, section 4) |
| `screen` | optional | a PNG of its page, 320 x 160, in its folder: `screen.png`; shown where it is listed (a registry requires one to publish) |

A key that isn't here or in the module's type below is refused, by `jimos module check` and by the
build (`mkjmod`), with the keys the type has. `jimos module info` prints a type's settings with the
defaults filled in.

**`synth`**

| | |
|---|---|
| What it is | An instrument for the synth channel: it plays the notes it is sent. |
| Its place and keys | The synth channel's source: synth mode's T1. Shift + T1: the engines, one chosen swapping the engine alone (the expression, effects and modulators kept); shift + 1-8: a sound, loaded whole, in the sound browser. The first in that list (by name) fills the place on a fresh start, until another is chosen. |
| Settings of its own | none |
| Capabilities it typically declares | `expression`, `input`, `samples`, `transport`, `motion` |
| What the core calls | `init`, `handle_event` (notes, parameters, taps, bend, stop), `process`; `draw` or the kit's blocks; `save`, `load`, `presets`. |

**`drum`**

| | |
|---|---|
| What it is | A drum instrument for the drum channel: the keyboard's 24 keys are its notes 36 to 59. |
| Its place and keys | The drum channel's source: drum mode's T1. Shift + T1: the engines; shift + 1-8: a sound, in the sound browser. The first in that list (by name) fills the place on a fresh start. |
| Settings of its own | none |
| Capabilities it typically declares | `expression`, `input`, `samples`, `transport` |
| What the core calls | As a synth. |

**`effect`**

| | |
|---|---|
| What it is | It transforms the sound given to it, in place. |
| Its place and keys | A channel's or the master's effects rack (T3 in synth, drum and mixer mode; shift + T3: the effects list, where one is added, moved, removed). Every installed effect is offered in every effects list. Every rack starts empty. |
| Settings of its own | none |
| Capabilities it typically declares | `transport`, `log` |
| What the core calls | `init`, `handle_event`, `process` (always, on silence too: a channel's effects run whether or not its source sounds); `draw` or the kit's blocks. |

**`input`**

| | |
|---|---|
| What it is | It gives the input channel its sound: one of the platform's inputs, passed through, or its own. |
| Its place and keys | The input channel's source: the mic key (its page, monitoring on); shift + mic: the inputs to choose from. The first in that list (by name) fills the place on a fresh start. |
| Settings of its own | none |
| Capabilities it typically declares | `input`, `radio`, `samples` |
| What the core calls | `init` (it asks for its route), `handle_event`, `process`; `draw` or the kit's blocks. |

**`note`**

| | |
|---|---|
| What it is | A note effect: it takes the notes played and gives notes (a sequencer, an arpeggiator). No audio. |
| Its place and keys | A channel's sequencer place: the sequencer key in synth and drum mode; shift + it: the sequencers to choose from. Empty until one is chosen (the key takes the first). |
| Settings of its own | none |
| Capabilities it typically declares | `transport`, `midi` |
| What the core calls | `init`, `handle_event` (the notes played), `notes` (once a chunk); `draw` or the kit's blocks; `save`, `load`. |

**`modulator`**

| | |
|---|---|
| What it is | It gives an offset the core adds to one parameter of another module (an LFO; the value, moved by a level, the notes, the tilt or MIDI). |
| Its place and keys | A channel's or the master's modulators (T4; shift + T4: the list). Its parameters 2 and 3 are the core's: the target and its parameter. |
| Settings of its own | none |
| Capabilities it typically declares | `transport`, `motion`, `levels` |
| What the core calls | `init`, `handle_event`, `modulate` (once a chunk); `draw` or the kit's blocks. |

**`multitrack`**

| | |
|---|---|
| What it is | The multitrack: it records what is heard and plays its tracks into the mix. |
| Its place and keys | The tape key. Shift + tape: the multitracks to choose from. The first in that list (by name) fills the place on a fresh start. |
| Settings of its own | none |
| Capabilities it typically declares | `transport`, `tracks` |
| What the core calls | `init`, `handle_event` (its keys), `process`; `draw`; `save`, `load`; its `settings`. |

**`mixer`**

| | |
|---|---|
| What it is | It mixes the multitrack's tracks and the live sound into the master. |
| Its place and keys | Mixer mode's T1. Shift + T1: the mixers to choose from. The first in that list (by name) fills the place on a fresh start. |
| Settings of its own | none |
| Capabilities it typically declares | `tracks` |
| What the core calls | `init`, `handle_event`, `process`; `draw`; `save`, `load`. |

**`recorder`**

| | |
|---|---|
| What it is | It records the master after its effects (the album) and plays it back. |
| Its place and keys | The COM key. Shift + COM: the recorders to choose from. The first in that list (by name) fills the place on a fresh start. |
| Settings of its own | none |
| Capabilities it typically declares | `album`, `transport` |
| What the core calls | `init`, `handle_event`, `process`, `background`; `draw`. |

**`clock`**

| | |
|---|---|
| What it is | The tempo's page and the click: it asks the transport for the tempo. |
| Its place and keys | The tempo key. Shift + tempo: the clock modules to choose from, and `none` (E336). The first installed fills the place until another is chosen. |
| Settings of its own | none |
| Capabilities it typically declares | `transport` |
| What the core calls | `init`, `handle_event`, `process` (the click); `draw` or the kit's blocks. |

**`utility`**

| | |
|---|---|
| What it is | A page about the unit itself, with no audio. |
| Its place and keys | Settings (shift + help), utilities. Its page is a page like any module's: parameters with values the host keeps (or `endless` ones, turned by detents), taps, the keys it asks for, help built from what it declares. A blue click goes back to the list. One with its own `draw` has the whole screen, the bar's rows too; without one the core draws its parameters as the kit's blocks, and the bottom bar. |
| Settings of its own | none |
| Capabilities it typically declares | `system`, `screen`, `screen-set`, `power`, `time`, `time-set`, `storage`, `log` |
| What the core calls | `init` each time it opens, `handle_event` (`JIM_EVENT_PARAM` for a parameter with a value, `JIM_EVENT_TURN` for an endless one, taps, keys, shown), `draw` or `show` and `visual`, `idle`, `animating`, all in the main loop; never `process`. |

**`synth-expression`**

| | |
|---|---|
| What it is | The page of the synth channel's expression: it shows the settings the core keeps (play mode, glide, velocity, the voice count and the rest), asks for changes through the expression service, and supplies the envelope's curve and the tuning ("The envelope's curve", below). No audio. |
| Its place and keys | Synth mode's T2. Shift + T2: the expressions to choose from. The first in that list (by name) fills the place on a fresh start; with none the notes play with the settings as they are. |
| Settings of its own | none |
| Capabilities it typically declares | `expression` |
| What the core calls | `init`, `handle_event` (turns, taps, the keys it asks for, shown), `background` (where it asks for a curve), `draw` or the kit's blocks; never `process`. |

**`drum-expression`**

| | |
|---|---|
| What it is | The page of the drum channel's expression: the dynamic envelope over each hit. |
| Its place and keys | Drum mode's T2. Shift + T2: the expressions to choose from. The first in that list (by name) fills the place on a fresh start. |
| Settings of its own | none |
| Capabilities it typically declares | `expression` |
| What the core calls | As a synth expression. |

**`master`**

| | |
|---|---|
| What it is | The master's own page and stage (E300, E332), open for whatever a module developer wants to do there (the owner, 2026-12-09): a page in mixer mode and, if it has a `process`, the first stage on the master's sound. None ships with JimOS. |
| Its place and keys | Mixer mode's T2. Shift + T2: the installed master modules to choose from, and `none`. The first in that list (by name) fills the place on a fresh start; `none`, once chosen, is kept. With none installed T2 says so. In the signal path its `process` comes after the mixer and before the master's effects rack (T3), which the master's modulators (T4) move: channels and tape, the mixer, the master, the master's effects, then the recorder, the click (never recorded), the output. |
| Settings of its own | none |
| Capabilities it typically declares | `output`, `transport`, `midi`, `log` |
| What the core calls | `init`, `handle_event` (turns, taps, the keys it asks for, shown), `draw` or the kit's blocks, `idle`; `save`, `load` (kept with the setup). `process` is optional: with one it is given the master's stereo sound and returns it in place, every block, on silence too; without one it is a page only and the audio path never calls it. It needs `init`, `handle_event`, and `draw` or a named first parameter. It may declare any capability, as any module; it runs isolated. |
<!-- the manifest by type: end -->

### What a descriptor must have

The core refuses a module whose descriptor lacks what its type needs, with the reason in the log (`refused: ...`).
The rule (ADR 0020, section 4; E324): **what your type doesn't need, leave out.** Nothing is written only to be
there: no empty function, no placeholder name.

- **Every type:** the ABI's version, an `id`, a `name` of 1 to 12 characters, `init` and `handle_event`.
- **Controls:** name the ones you use, each 1 to 12 characters (a parameter's, a tap's). A parameter without a name
  is unused: no block on the page, no line in help, no value sent, and a turn of its encoder does nothing. Name
  them by their index (`.params = { [MY_PARAM_GAIN] = { "gain", 0 } }`) and leave the rest out. `"-"` is no longer
  a convention: the core would show a control called "-", so `jimos module build` and the tree's check refuse it.
  A module may name none at all.
- **Checked before the unit:** `jimos module build` (mkjmod) and `./jimos check` (tools/check_modules.py) apply
  the same rule to the compiled descriptor, so a module the core would refuse is refused at build, with the reason.
- **`process`** is for a type with audio:
  - a synth, a drum, an effect, an input, a clock, a tape, a mixer and a recorder must have one;
  - a note module and a modulator have none (leave it null: it is never called). Their work is `notes` and
    `modulate`, which they must have;
  - a utility and an expression have none; a master module's is optional.
- **A utility, an expression, a master module:** a page, so `draw` or a named first parameter (a utility: either,
  or neither).
- **A modulator's** white and orange are the core's (the target, and the target's parameter): whatever it names
  there isn't shown.
- **A synth and a drum** can't ask for the number keys (they are the sound keys).

### The master

The type `master` (E300's "master secondary", renamed and moved before the effects by the owner's decisions 4 and 5
of 2026-12-10, E332) is open on purpose (the owner, 2026-12-09: "open for whatever module developers want to
do"; ADR 0020, section 3). JimOS ships none: mixer mode's T2 is empty until the owner installs one and chooses
it from shift + T2's list, where "none" empties the place again.

- **Its page** is any module's: your own `draw()` (docs/drawing.md) or the kit's blocks from your parameters, `show`
  and `visual`; turns, taps and the keys you ask for arrive in `handle_event` while it is on screen; `idle()` for
  main-loop work; `save` and `load` keep its state with the setup. It needs `init`, `handle_event`, and either
  `draw` or a named first parameter.
- **Its `process()` is optional.** With one, the core calls it every block with the master's stereo sound, in place
  (`in` and `out` are the same buffers: read each frame before you write it), on silence too. Without one (leave it
  null) the module is a page only and the audio path never calls it.
- **Where it sits:**

  ```
  synth, drum and input channels (source, then its effects) + the tape
      -> the mixer
      -> the master's process()                                <- here
      -> the master's effects rack (T3, in order), moved by the master's modulators (T4)
      -> the recorder (the album records it, and adds its playback)
      -> + the click (never recorded) -> the output's meter -> out
  ```

  So what it does is heard and recorded, the master's effects come after it (a compressor or a channel strip here,
  the EQ and the rest of the rack after), the click is not passed through it, and the master's modulators (T4) can't
  aim at it: they aim at channels' modules and the master's effects. An empty place costs the audio path a compare.
- **What it may declare:** any capability, as any module (`output` for the master's peak and the volume knob,
  `transport`, `time`, `storage`, `log`...). It has no settings of its own in `module.json`. It runs isolated.
- **The overload guard** bypasses it as it bypasses an effect (the newest put or inserted first, its sound passed
  through; a removal gives it another go). **Limits today:** one at a time; white's click doesn't switch it off
  (choose "none").
- **To start one:** `./jimos module new NAME --kind master` writes a working one (a level, its page from one
  parameter), `./jimos module install DIR --target device` puts it on a unit. None is in the tree.

## The libraries

One line for each published header. The SDK's `lib/exports.list` names every function in each.

| Header | What it gives |
|---|---|
| `jim/module.h` | the contract: the descriptor, events, actions, the config, the services' tables, `JIM_COLD` |
| `jim/dsp/fixed.h` | `q31`/`q15`, saturating add and multiply, `q31_shl_sat` (a gain of 2^n), `q31_soft_clip`, `q31_crossfade`, `JIM_INLINE` (inline) |
| `jim/dsp/osc_sine.h` | the sine oscillator: a phase accumulator, a table, a note's phase increment |
| `jim/dsp/osc.h` | the oscillators: saw, square, pulse, triangle and sine added to a buffer, every harmonic at its level and the rest 80 dB down; hard sync, 70 dB |
| `jim/dsp/fm.h` | FM: a sine operator modulated by a buffer, added to one or fed back into itself (inline) |
| `jim/dsp/svf.h` | the zero-delay-feedback state-variable filter: design from a pitch and a damping, `jim_svf_step`, `jim_svf_lowpass` |
| `jim/dsp/wave.h` | wavetables: a cycle built from its harmonics' levels, read at any pitch, 55 to 73 dB clean |
| `jim/dsp/twice.h` | distortion at twice the sample rate: up, down, and the dry in step; a clipper's aliases 15 to 20 dB lower; `jim_fold`, a wave folder |
| `jim/dsp/ladder.h` | the ladder low-pass, 24 dB an octave: in tune and as resonant at every cutoff, with a soft clip in its loop |
| `jim/dsp/resonator.h` | a mode of something struck: a sine that dies away, its pitch and its length exact; a few make a bar, a bell or a skin |
| `jim/dsp/env.h` | the ADSR envelope at control rate (gate on and off, one tick at a time; inline) |
| `jim/dsp/drum_env.h` | the drum channel's dynamic envelope, for a drum source |
| `jim/dsp/voice.h` | the shared voice bank: eight voices, glide, unison, bend, the OP-1's voice modes |
| `jim/dsp/pitch.h` | semitones and cents into a playback rate or a phase increment (`JIM_PITCH_SEMITONE`) |
| `jim/dsp/sample.h` | sample playback and recording: heads, steps, gain, reversing |
| `jim/dsp/fft.h` | the FFT: complex and real transforms, a Hann window, magnitudes in dB |
| `jim/dsp/groove.h` | the song's groove as a sequencer reads it (the transport service's `state->groove`) |
| `jim/dsp/ring.h` | a ring of words: a delay line in bulk memory, read and written in bursts, at a moving or fractional delay too, by two words or, brighter, four (inline) |
| `jim/dsp/noise.h` | random numbers: white, pink (3 dB down an octave), a hash, a smooth random curve (inline) |
| `jim/dsp/smooth.h` | a control's glide, which lands exactly; a straight ramp; the one-pole low-pass; the DC blocker (inline) |
| `jim/dsp/level.h` | how loud a buffer is: its mean level, a follower, octaves and dB for a picture (inline) |
| `jim/dsp/math.h` | 2^x and log2 in fixed point, octaves to and from dB |
| `jim/dsp/scope.h` | a scope's capture: min/max columns fed from `process()` (inline) |
| `jim/dsp/tick.h` | the transport's clock inside a block: where the next tick starts (inline) |
| `jim/gfx.h` | drawing on the lent canvas: rectangles, images, text, colours, small string helpers (`jim_decimal`, `jim_str_copy`) |
| `jim/path.h` | vector paths: lines, curves, arcs and circles, stroked or filled, antialiased, in `JIM_SUB` sub-pixels |
| `jim/ui.h` | the UI kit: a page's blocks, lists, empty states, big values, scopes, meters, icons, the encoders' colours |
| `jim/input.h` | keys and encoders by name (`JIM_ENCODER_1`...), as events carry them |

`ui.h` still declares some of the core's own page builders. The export table doesn't have them, so a module that
calls one fails to build with the name.

An oscillator, a filter and an envelope: the heart of the scaffolded synth. `init` designs the filter and the envelope,
a note tunes the oscillator and opens the gate, and `process` runs:

```c
#include "jim/dsp/env.h"
#include "jim/dsp/osc.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/svf.h"

/* on a note: */
jim_osc_tune(&s->osc, jim_pitch_increment(note * JIM_PITCH_SEMITONE));
jim_adsr_gate_on(&s->env);
/* the filter, when a control moves (main loop or event, not per sample): */
s->coefs = jim_svf_design(cutoff_pitch, jim_svf_damping(resonance));

/* process(): */
jim_svf filter = s->filter;                  /* in a local around the loop */
for (uint32_t done = 0, span; done < frames; done += span) {
    if (s->tick_left == 0) {                 /* the envelope at control rate, every TICK (32) frames */
        s->level = jim_adsr_tick(&s->env, &s->shape);
        s->tick_left = TICK;
    }
    span = frames - done < s->tick_left ? frames - done : s->tick_left;
    s->tick_left -= span;
    q31 saw[TICK + JIM_OSC_TAIL];
    jim_osc_begin(saw, s->tail, span);       /* the last pass's unfinished samples (osc.h says why) */
    jim_saw_add(saw, &s->osc, 0, Q15_MAX, span);
    jim_osc_advance(&s->osc, span);
    jim_osc_end(s->tail, saw, span);
    for (uint32_t n = 0; n < span; n++) {
        const q31 out = q31_mul_q31(jim_svf_lowpass(&filter, &s->coefs, saw[n]), s->level);
        out_left[done + n] = out_right[done + n] = out;
    }
}
s->filter = filter;
```

A piece of DSP a second module needs moves into the libraries (`core/dsp`), with its semantics, tests and a 64-bit
reference; then both call it (AGENTS.md, "Writing a module").

## The services

A service is a table in `config`, or null if `module.json` doesn't declare its capability or the platform lacks it.
Call one through its helper, which checks for null. Keep the pointer in your state at `init`. It points at the core's
table, not into your state, so the state can still move.

Every service but the log has the same three parts (ADR 0020, section 2):

- **State**: `service->state`, a small read-only struct the core keeps current. Read it anywhere, `process()`
  included. Each field is whole; two fields may be a moment apart.
- **Requests**: functions that ask the core for a change. They return 0 (asked) or -1 (refused: a value out of range,
  or the core's queue full). The core decides and carries the request out between audio blocks or in the main loop,
  so the state follows a little later: show the state, not what you asked for.
- **Change**: the state's settings are among the core's signals (ADR 0017), so your page is drawn again when one
  changes. Nothing to poll or subscribe to. What moves all the time (a level, the seconds) is not signalled: a page
  showing it says so with `animating`.

| Service | Capability | State (`->state`) | Requests |
|---|---|---|---|
| `config->log` | `log` | none | `jim_log(log, level, text)` |
| `config->radio` | `radio` | `freq`, `freq_min`, `freq_max` (10 kHz), `rssi`, `snr`, `busy`, `deemphasis` | `jim_radio_tune(radio, freq)`, `jim_radio_seek(radio, direction)`, `jim_radio_deemphasis(radio, us)` |
| `config->power` | `power` | `percent`, `charging`, `low`, `usb` | none |
| `config->time` | `time` | `year`, `month`, `day`, `weekday`, `hour`, `minute`, `second`, `set`, `day_seconds`, `uptime_s` | none (setting the clock is its own capability: `time-set`) |
| `config->time_set` | `time-set` | none | `jim_time_set(set, year, month, day, hour, minute, second)` |
| `config->output` | `output` | `speaker`, `cable`, `volume`, `load`, `peak` | none |
| `config->input` | `input` | `route`, `monitor`, `cable`, `gain_half_db`, `gain_applied`, `peak` | `jim_input_route(input, route)`, `jim_input_gain(input, half_db)`, `jim_input_monitor(input, on)`, `jim_input_take(input, id)` |
| `config->transport` | `transport` | `clock` (`tick`, `tick_fraction`, `frames_per_tick_q16`, `bpm_x100`, `beats_per_bar`, `running`), `tempo_x100`, `rate_q16`, `grid_q16`, `armed`, `recording`, `changed_by`, `groove`; the table's `who` | `jim_transport_tempo`, `_meter`, `_rate`, `_start`, `_stop`, `_arm`, `_record`, `_locate`, `_groove` |
| `config->screen` | `screen` | `width`, `height`, `safe_x0`, `safe_y0`, `safe_x1`, `safe_y1`, `refresh_us`, `refreshes` | none |
| `config->screen_set` | `screen-set` | none | `jim_screen_set_safe_area(set, left, top, right, bottom)` |
| `config->system` | `system` | `os_version`, `os_version_number`, `abi`, `fast_free`, `fast_bytes`, `big_free`; the table's `id`, `version`, `installed` | none |
| `config->motion` | `motion` | `x_mg`, `y_mg`, `z_mg` (milli-g), `readings` (the table is the state) | none |
| `config->samples` | `samples` | `indexing()`; isolated: `state->done`, `state->result` | `count(folder)`, `entry(folder, index, out)`, `read(path, frame, into, max_bytes)` |
| `config->storage` | `storage` | `done`, `result`, `free_bytes`, `used`, `files` | `jim_storage_list`, `_read`, `_write`, `_remove`, and `_open`, `_append`, `_close` for a file larger than your memory: your own folder, `data/<your id>/` |
| `config->expression` | `expression` | `serial`, `channel`, `count`, `setting[]`: your channel's expression | `jim_expression_set(style, setting, value)` |
| `config->tracks` | `tracks` | `count`, `lent`, `track[]`: each track's block of audio, for a mixer; `stereo`: the linked pairs | the multitrack's: `link` (its stereo pairs) and the song's |
| `config->album` | `album` | `saved`, `first`, `end`: the ring over a recording longer than a recorder's memory; `name`, `named`: a name typed in the core's entry, or a recording read back's (E360, E362); `frames`, `given`: the length of the recording in storage, when the core gives it | `jim_album_name`: the core's entry, lent; `jim_album_tell`: your name, for the WAV |
| `config->midi` | `midi` | `received`, `queue[]` (read with a `jim_midi_reader`), `now`, `sent`, `dropped`, `listen`, `send_channel`, `mpe` | `jim_midi_note_on`, `_note_off`, `_control`, `_program`, `_bend`, `_pressure`, `_poly_pressure`, `_realtime` (all `jim_midi_send`) |
| `config->sends` | `sends` | `lent`, `bus[send][side]`: the two buses to the master's send effects, inside `process()` | none: add into a bus |
| `config->usb_out` | `usb-out` | `lent`, `pairs`, `stream[pair][side]`: what a computer hears while settings' "usb out" chooses you, inside `process()` | none: add into a stream (`jim_usb_out_add`) |
| `config->history` | `history` | none | `jim_history_step(history, id, name)`: one of your steps, for the undo; `jim_history_wipe(history)`: all of them gone |
| `config->levels` | `levels` | `chunks`, `live`, `tracks`, `track[]`: a peak a chunk of the live sound and of each tape track | none |

Isolated or privileged, a service works the same. Isolated, a request leaves your call in its exchange with the core
and is taken after the call, if your file declares the capability (16 requests a call).

**Declared is given** (the owner, 2026-12-09, E276: "just asking for the grant in the manifest file is good enough").
Every capability your manifest declares is yours however the file arrives: `install`, `push`, or a `.jmod` copied
into `modules/` in disk mode. There is no grant, no `--grant`, no question on the unit.

- Three capabilities change the unit for everyone or keep something on it: `screen-set`, `storage` and `time-set`.
  The tools name
  them when they show a module (`jimos module install`, `info`, `list`), and the stack's second page shows them on
  the unit, so the owner can see who has them.
- A table can still be null: the platform doesn't have the thing (no radio, no storage in that image). Check the
  pointer and work without it.

**`log`**: a line in JimOS's log, which `jimos log` reads on the unit and the simulator prints on stderr.

```c
s->log = config->log;                                   /* in init */
jim_log(s->log, JIM_LOG_INFO, "hello from hum");        /* JIM_LOG_DEBUG, _INFO, _WARN, _ERROR */
```

- The core prefixes your id: `[  12.345] info  com.example.hum: hello from hum`.
- A line has at most `JIM_LOG_LINE_MAX` (63) characters. The rest is cut, and control characters become spaces.
- You may call it from anywhere, `process()` included. It only copies the line into a queue, and the main loop writes
  it out. The audio path's queue holds 8 lines and the main loop's 32. When a queue is full, the line is lost, and the
  core says how many were.
- It is rate-limited per module: a bucket of `JIM_LOG_BURST` (20) lines, refilled at `JIM_LOG_RATE` (10) a second.
  - A line over the rate is dropped.
  - The next line let through is preceded by "N lines suppressed (over its rate)".
- `write` returns 0 if the line was queued and -1 if it was dropped.
- Isolated, a line goes out through the call's exchange with the core: two lines a call, the rest dropped. Privileged,
  it is a direct call.

**`radio`** (null on a platform without a receiver): the FM receiver.

```c
s->radio = config->radio;                               /* in init */
jim_radio_tune(s->radio, 9370);                         /* 93.7 MHz */
jim_radio_seek(s->radio, +1);                           /* the next station up */
jim_radio_deemphasis(s->radio, JIM_RADIO_DEEMPHASIS_50); /* the region's de-emphasis: 50 or 75 us */
```

- Frequencies are in 10 kHz. `state->freq` is what the receiver is tuned to (0 until it has said), within
  `state->freq_min` to `freq_max` (64 to 108 MHz); a tune outside them is refused.
- `state->rssi` (dBuV) and `state->snr` (dB) are the signal; `state->busy` is 1 while it powers up, tunes or seeks.
- The receiver is powered while the input's route is the radio. The state follows what it reports, ten times a
  second then.
- `state->deemphasis` is the FM de-emphasis in microseconds: 75 (the Americas, Korea; the receiver's own) until 50
  (Europe, Asia, Australia) is asked for. The core keeps it across restarts, whichever input is chosen.
- The FM input module (`modules/input_radio`) is built on it.

**`power`** (null on a platform with no battery): the battery, read only.

```c
s->power = config->power;                               /* in init */
if (s->power && s->power->state->low) { /* about to run out: save what matters */ }
```

- `state->percent` is the charge, 0 to 100, an estimate; -1 until the platform has read it.
- `state->charging` and `state->low` (the unit goes to standby soon) are 0 or 1.
- `state->usb` is 1 while the USB cable carries power, whatever is at its other end: a computer or a charger, the
  battery full or not. On the OP-1 it is the USB controller's own reading of the cable's power wire (E277).
- `state->computer` is 1 while a computer talks on the cable (its USB traffic). A charger reads 0, and so does a
  computer asleep. Added at the end of the state (E277).
- The core keeps it from the gauge about once a second.

**`time`**: the date and the time of day from the unit's real-time clock, and the time since JimOS started.
Read only.

```c
s->time = config->time;                                 /* in init */
const jim_time_status *t = s->time->state;              /* t->hour, t->minute; t->uptime_s */
```

- `state->year` (2026), `month` (1-12), `day`, `weekday` (0 Monday to 6 Sunday), `hour`, `minute`, `second`.
- `state->set` is 0 when the clock only counts from its reset: the date then means nothing. A set clock can still be
  wrong: it is whatever it was last set to (`time-set`, below; `jimos clock set`).
- `state->year` is 0 on a platform with no clock. `state->uptime_s` counts on every platform.
- In the main loop (`draw`, `idle`, `show`) the fields agree with each other. In `process()` read `day_seconds`
  (seconds since midnight) or `uptime_s`: one word each.
- The change signal follows the minute. A page showing seconds says `animating`.
- `modules/status` is the example: a utility page with one row for each of these services' states.

**`time-set`**: setting the unit's clock (E278; SAFETY.md S11).

```c
s->set = config->time_set;                              /* in init; null unless declared, or with no clock */
jim_time_set(s->set, 2026, 12, 9, 17, 41, 0);           /* the date and the time it is now; 0 asked, -1 refused */
```

- One request: the date and the time of day it is now, as the unit keeps them. That is local time: the unit has
  no zone and no daylight saving.
- The core checks it: a real date from 2011-01-01 to 2099-09-18 (what the clock's day count holds), hour 0-23,
  minute and second 0-59. Anything else is refused (-1) and nothing changes.
- The clock takes a new time on its own one-second tick, so it lands one to two seconds after you ask; the seconds
  that pass meanwhile are added. Then `time`'s state reads it and its signal follows. Show the state, and what you
  asked for only as "being set" until the state agrees. It is right to about half a second.
- Ask only when the unit's owner said so, on your page (a key, a click): never at start, never by itself.
- `modules/clock` is the example: the utility page that shows the date and time and sets them with the four
  encoders. From a computer: `jimos clock` reads the unit's clock, `jimos clock set` sets it to the computer's.

**`input`**: the input channel. Which of the platform's inputs it hears, its gain, whether it is heard with
the other channels, its level, and whether a cable is in the input jack.

```c
s->input = config->input;                               /* in init */
jim_input_gain(s->input, 12);                           /* +6 dB asked; s->input->state->gain_applied follows */
```

- `state->route` is a `JIM_ROUTE_*`: `MIC`, `LINE`, `RADIO`, `USB`, `MASTER` (what the unit plays, a chunk late; the
  input channel is never heard on it), or `NONE` when an input module makes the sound
  itself (the library). `jim_input_route(input, JIM_ROUTE_LINE)` asks for one; anything else is refused. An input
  module asks for its route at `init` and when its page is shown (`JIM_EVENT_SHOWN`).
- `state->gain_half_db` is the gain asked for, -48 to +80 (-24 to +40 dB), and `state->gain_applied` what the
  hardware gave. `jim_input_gain` keeps a value within the range.
- `state->monitor` is 1 while the input is heard (the mic key), and so recorded by the tape.
  `jim_input_monitor(input, 1)` asks.
- `state->cable` is 1 with a cable in the input jack (0 where the platform can't tell).
- `state->peak` is the input channel's level, 0 to 32767 (full scale): each 64 frames' peak, falling to a third in
  0.2 s. The core measures it before monitoring, so it moves with monitoring off. It has no change signal: a page
  showing it says `animating`.
- `jim_input_take(input, id)` offers a sample (`jim_sample_entry.id`, from `config->samples`) to the sample-based
  instrument on screen: the core reads it from storage and loads it. The library's orange click.
- In `process()` and `handle_event()` `route`, `monitor` and the gains hold still and agree: the core publishes them
  before each chunk. A request lands before the next chunk; the platform's part (the input switched, the gain set)
  follows in the main loop.
- The mic, line, USB and radio inputs, the library and both samplers are built on it.

**`output`**: what the unit's sound goes out through, and how loud it is. Read only.

```c
s->output = config->output;                             /* in init */
const uint32_t level = s->output ? s->output->state->peak : 0;   /* the master's, 0-32767 */
```

- `state->speaker` is 1 while the built-in speaker plays; `state->cable` is 1 with a cable in the output jack (the
  core turns the speaker off then).
- `state->volume` is the volume knob, 0 (down) to 1000 (up), or -1 on a platform that reads none. What the knob does
  to the sound is the platform's: the core's sound is the same at any position.
- `state->peak` is the master's level, 0 to 32767: what leaves the core (after the master's effects, the click and
  the recorder, before the volume knob), each 64 frames' peak, falling to a third in 0.2 s. The core starts measuring
  when the first module is given this service.
- `state->load` is the audio path's share of its time over the last second, per mille (the bottom bar's meter), or -1
  where the platform can't measure it.
- `peak` and `load` have no change signal: a page showing them says `animating`.
- `modules/status` shows all of it.

**`transport`**: the song's time. Every sequencer, the tape and anything synced to the tempo read it, and
ask it for changes.

```c
s->transport = config->transport;                       /* in init */
s->clock = s->transport ? &s->transport->state->clock : 0;   /* the ticks, for process() */
jim_transport_tempo(s->transport, 9000);                /* 90 BPM asked; state->tempo_x100 follows */
```

- `state->clock` is the position and the tempo as heard: `tick` (96 a beat, `JIM_PPQN`) and `tick_fraction` at the
  block's first frame, `frames_per_tick_q16`, `bpm_x100` (the tempo times the rate), `beats_per_bar`, and `running`
  (the transport plays). `jim/dsp/tick.h` turns it into the ticks that fall in a block.
- `state->tempo_x100` is the tempo asked for (40 to 300 BPM) and `state->rate_q16` the playback rate (the tape's
  speed: 65536 as recorded, 32768 to 131072). Setting the tempo puts the rate back to 1: a new grid (the OP-1's
  rule). `state->grid_q16` is a tick at the tempo and rate 1, in frames: where the tape's bars are.
- `state->armed` is 1 while rec is held; `state->recording` while something records (the tape says so).
- `state->groove` is the song's groove (ADR 0014): `jim_groove_at(&state->groove, tick, beats_per_bar)` says how late
  a step sounds and how its velocity is scaled.
- The requests: `jim_transport_tempo(t, bpm_x100)`, `_meter(t, beats)` (1 to 16), `_rate(t, rate_q16)`, `_start(t)`,
  `_stop(t)` (stopped, nothing records), `_arm(t, on)`, `_record(t, on)`, `_locate(t, frames)` (the song's position
  in frames at rate 1: the tick there on the next chunk) and `_groove(t, type, amount)` (a `JIM_GROOVE_*`, -100 to
  100). A tempo or a rate out of range is kept within it; anything else out of range is refused.
- Requests land before the next chunk, in the order asked, the last one winning: decide from the state, ask, and show
  the state.
- **Who asked.** `state->changed_by` is who asked last: 0 for the core (a key, the shell), else the asking module's
  `transport->who`. `state->changed_by == s->transport->who` is your own change coming back. Two copies of one module
  (a delay on two channels) share a `who`.
- In `process()` and `handle_event()` the state holds still and agrees: the core publishes it before each chunk. In
  the main loop (`draw`, `idle`, `background`) take a consistent copy: `jim_transport_read(s->transport, &copy)`.
- Change: the tempo, the rate, the meter, running, armed and recording are signals. The position moves all the time:
  a page showing it says `animating`.
- The tape, endless, the arpeggiator, the tempo page, the delay, the LFO and the filter (`fwfft`) are built on it.

**`screen`**: what you may know about the screen that isn't a picture. Read only.

```c
s->screen = config->screen;                             /* in init */
const jim_screen_status *v = s->screen->state;          /* v->width, v->height; v->safe_x0 .. v->safe_y1 */
```

- `state->width` and `height` are the whole screen. `state->safe_x0`, `safe_y0`, `safe_x1`, `safe_y1` are the safe
  area, the part the bezel doesn't hide (x0 <= x < x1). While you draw, `jim_ui_safe()` gives the same rectangle.
- `state->refresh_us` is the time of one refresh of the panel (about 23.8 ms on the OP-1: 42 a second), 0 where the
  platform has none to lock to. `state->refreshes` counts them, as of the last main-loop pass; it has no signal.
- The safe area is a signal: a page is drawn again when it changes.
- Whether your own page is showing isn't here: it is each copy's own, and comes as `JIM_EVENT_SHOWN`.
- Drawing isn't a service: the core calls your `draw()` with a canvas it lends ("Drawing", below).

**`screen-set`**: setting the safe area.

```c
s->set = config->screen_set;                            /* in init; null unless declared */
jim_screen_set_safe_area(s->set, 0, 0, 3, 13);          /* the pixels hidden left, top, right, bottom */
```

- The core applies it in the main loop, logs it ("safe: left 0 top 0 right 316 bottom 146 rect 0,0,317,147") and
  keeps it until the next start. One that leaves less than half the screen either way is refused.
- The safe-area finder (`modules/safearea`) is built on it and on `screen`.

**`system`**: JimOS itself, and who you are in it. Read only.

```c
s->system = config->system;                             /* in init */
jim_log(s->log, JIM_LOG_INFO, s->system->state->os_version);   /* "0.1.4" */
```

- `state->os_version` is JimOS's version as text and `state->os_version_number` as major << 16 | minor << 8 | patch.
  `state->abi` is the module ABI the core speaks.
- `state->fast_free` of `state->fast_bytes` is the shared fast memory (L1 on the unit) not yet given to a module's
  state; `state->big_free` is the largest block of big memory a module's `bulk_size` could still be given. The core
  asks about once a second. No signal: a page showing them says `animating`.
- The table's own fields are about you: `system->id` (your descriptor's) and `system->version` (your file's, as
  major << 16 | minor << 8 | patch).
- `system->installed` and `installed_count` list every module the unit has (E288), each a `jim_system_installed`:
  its `name` (24 characters), `kind` and `state_size`, how it `runs` (`JIM_SYSTEM_ISOLATED` or
  `JIM_SYSTEM_PRIVILEGED`), the capability bits its manifest `declared`, and of those the ones that change the unit
  or keep something on it, `changes`. They are the core's copies, read only: no module is handed another's descriptor.
  `system->capability(bit)` is a bit's manifest name. The stack's second page (orange, "runs") shows them.
- `modules/status` shows all three on its second page (orange turned).

**`tracks`**: the multitrack's tracks, a block at a time (E285). Read only.

```c
s->tracks = config->tracks ? config->tracks->state : 0;         /* in init */
for (uint32_t t = 0; s->tracks && t < s->tracks->lent; ++t) {   /* in process() */
    const q31 *track = s->tracks->track[t];                     /* `frames` long, this call's */
}
```

- `count` is how many mono tracks the multitrack has (0: none is placed); `lent` is how many of `track[]` are lent
  for this block: `count` while a mixer mixes them, else 0. At most `JIM_TRACKS_MAX` (16).
- **A multitrack** (a tape) writes track t < `lent` into `track[t]` and the live sound it lets through into its
  outputs; with `lent` 0 it sums its tracks into its outputs itself. A track with nothing in it all
  this call: set its bit in `*silent` (when `silent` isn't null) instead of writing zeros, and nobody spends time on it.
- **A mixer** reads them with its input (the live sound) and writes the mix; with `lent` 0 it passes its input.
- **Stereo pairs** (E353): bit p of `stereo` says tracks 2p and 2p + 1 are linked, 2p the left and 2p + 1 the right.
  Each is still a mono track; a mixer pans the pair hard left and right. The multitrack says which with
  `jim_tracks_link(config->tracks, bits)` (from `handle_event` or `background`; an isolated one's is taken after the
  call, so ask again while `stereo` differs); for any other module `link` is null. 0 when no multitrack is placed.
- Any other module with the capability may read them in `process()`. Only the multitrack writes them.
- The buffers are lent for the call: they hold this block and nothing after it. In the main loop read `count` only.
- A tape and a mixer use their plain `process()`, as every type does.
- **The song** (E302; a multitrack alone, where there is storage; else `config->tracks->song` is null): a
  recording longer than your memory, kept on the storage in chunks you number, with a table you write. Ask from
  `background()`, one request a call: `jim_tracks_fetch` (a chunk read into your `bulk`), `jim_tracks_keep` (a
  chunk written), `jim_tracks_commit` (the table, after the chunks it names; the chunks it no longer names are then
  removed) and `jim_tracks_table` (the table read back). Each names a place by its offset in your `bulk`. The
  answers come later, in order: `song->done` counts them and `song->result[n % JIM_SONG_RESULTS]` is request n's
  (the bytes, or -1). Never wait for one in `process()`: play silence until the chunk is there.

**`album`**: a recorder's memory as a ring over a recording longer than it (E285), and the recording's name (E360,
E362).

- The ring is your `bulk`: frame f lives at bulk frame f % (`bulk_bytes` / 4).
- `state->saved` is how many frames the core has taken to the storage while you record: never record more than a
  ring past it (stop instead). Until the core starts taking a new recording it still holds the last one's: a
  `saved` past your head means nothing is unsaved yet. `state->first` and `end` are the frames the ring holds for
  playback; outside them, play silence and hold the playhead until the core brings them.
- The core learns what you do from the contract: `bulk_recording`, `bulk_used`, `bulk_wanted`.
- Null: no ring; the recording is what fits.
- **A recording is its WAV** (the owner, 2026-12-12): one file, `album/recording.wav`, and nothing beside it. The
  core writes the audio, your name (a LIST/INFO chunk with INAM) and what your `save()` gives when the recording
  ends, in a chunk of its own (`jims`, behind your id and `state_version`) that it never reads. So `save()` holds
  only what the file can't say for itself (JimOS's recorder: the overview's columns and their zoom), never the
  length or the name.
- Read back at start: `load()` is given what `save()` wrote, if the file holds it for your id and version; then
  `state->frames` is the recording's length (from the WAV's audio) and `state->given` counts one more: unless you
  are recording, take `frames` as your length from `idle()` or `background()` (note `given` at `init()`). A WAV with
  no saved state in it, one copied in over USB, is read back the same way, without `load()`: show what you can
  (JimOS's recorder: the length, an empty overview). The core gives a length the same way when a recording ends
  shorter than you made it (the storage full).
- The recording's name is yours (E362): keep it in your state and draw it yourself. A recording read back gives you
  its name as a typed one comes (`name`, `named`, below). The
  core lends you its text entry, so you needn't take the arrow keys: `jim_album_name(album)` from `idle()` or
  `background()` opens it over your page with the name you told last in it ("ALBUM" while none), and it takes the
  keys until an orange click gives the name typed back or a blue click leaves it. Given back, `state->name` is it
  and `state->named` counts one more: take it as yours from `idle()` or `background()` (note `named` at `init()`, so
  a name typed before you were put isn't taken).
- `jim_album_tell(album, name)` from `idle()` or `background()` tells the core your name ("" none) whenever it
  changes (0 told, -1 not: try again). The core writes it into the WAV as a LIST/INFO chunk with INAM after the
  audio, when the recording is saved; a name told after that rewrites the WAV in the background (a copy, a piece a
  pass; the old file plays until the new one is whole), your saved state copied into it again.
  A new recording starts unnamed: the recorder clears its name on T1. The recorder asks for the entry on T4.

A tape's and a recorder's big memory is their role's share (docs/memory.md). Isolated, it is lent to them in whole
4 MB pages (E286): on the unit a tape has 24 MB (27 privileged) and a recorder's ring 4 MB (6 privileged).

**`motion`**: the accelerometer.

```c
s->motion = config->motion;                             /* in init; null without the capability or the chip */
const int tilt = s->motion ? s->motion->x_mg : 0;       /* milli-g: lying flat, z_mg is about +1000 */
```

- `x_mg`, `y_mg`, `z_mg` in milli-g and `readings`, which changes with each new value (about 10 a second on the
  OP-1; 0: none yet). Read it anywhere, `process()` included.
- The core asks the platform only while a module given the capability is placed somewhere in the unit.
- In the simulator: `tilt X Y Z`.

**`samples`**: the sample library (the files under `samples/`), read only.

```c
s->samples = config->samples;                           /* in init */
const int32_t n = s->samples->count("drums");           /* in idle() or background(): the files in a folder */
```

- `count(folder)` ("" the top: the folders), `entry(folder, index, &entry)` (a `jim_sample_entry`: its path, name,
  bytes, frames, whether it is a folder, its id) and `read(path, frame, into, max_bytes)` (16-bit mono frames from
  `frame` on: the bytes read, 0 past the end, -1 not a sample, -2 the storage isn't ready).
- They read the storage: milliseconds. Main-loop code only (`idle()`, `background()`), never `process()`.
- A privileged module is answered at once. **Isolated**, each answers `JIM_ASKED`: the core carries the request out
  when your callback returns, writes the entry or the frames into your own memory (at most `JIM_SAMPLES_READ_MAX`,
  8192 bytes a read: ask again from where it ended), then `samples->state->done` counts up and `state->result` is the
  answer. Two requests a callback. Ask only from `idle()` or `background()`; a pointer that isn't your own memory is
  refused.
- With two requests in a callback, `result` is the second's. `modules/library` (E289) shows one way to wait: one
  kind of request a pass, `animating` while it waits so the passes come, and a mark in the first read's last
  frame to tell whether it was read whole.
- `indexing()` is 1 while the library is still being read after start.

**`storage`**: your own folder of files on the unit, `data/<your id>/`. Settings, presets, anything you want
kept across a restart. The owner sees it in disk mode and with `jimos ls data/<your id>`.

```c
s->files = config->storage;                             /* in init; null unless declared, or with no storage */
/* in background() or idle(): */
int32_t r = jim_storage_write(s->files, "settings", s->text, bytes);   /* the whole file, replaced */
r = jim_storage_read(s->files, "settings", 0, s->text, sizeof s->text); /* from an offset: the bytes read */
```

- Four requests: `jim_storage_list(files, index, &entry)` (the `index`-th file by name: its name and size),
  `_read(files, name, offset, into, max)`, `_write(files, name, data, bytes)`, `_remove(files, name)`.
- **Names:** 1 to 24 characters of a-z, 0-9, space, `.`, `_`, `-`, not starting with a dot. No folders, no path.
- **Sizes:** JimOS sets no limit on a file, on how many, or on how much in all (the owner, 2026-12-09: "let's just
  not set storage limits unless it becomes a problem"). The storage itself is the limit, and it is everyone's: the
  owner's tapes and samples are on it. `state->used` and `state->files` say what you hold after each request, and
  `state->free_bytes` what the storage has left. A full storage answers `JIM_STORAGE_FAILED`.
- A read gives at most 8192 bytes: ask again from where it ended. A write replaces the whole file, from your own
  memory, in one request: after a power cut you have the old one or the new, never half. So a file is as big as the
  buffer you can hold it in.
- **A file larger than your memory** (issue #78; the tape's stems): written as it grows. `jim_storage_open(files,
  name, head_bytes)` (a header of at most `JIM_STORAGE_HEAD_MAX` bytes to come, written last, when you know its
  sizes), then `jim_storage_append(files, data, bytes)` a piece at a time (the answer: the bytes taken, at most 8192;
  0: the storage is busy, offer them again), then `jim_storage_close(files, head)` until it answers 0 (1: not done
  yet, ask again; negative: it failed and the old file stays). `jim_storage_close(files, 0)` drops it. Until it is
  whole, the old file is the one read. One such file is written at a time in all JimOS: `open` answers
  `JIM_STORAGE_BUSY` while another is (another module's, the album's, a push from a computer), so ask again later.
  Unloaded with one open, yours is dropped.
- **Where from:** `idle()` or `background()` only (the main loop's top). Never `process()`; `init`, `handle_event` and
  drawing are answered `JIM_STORAGE_NOT_NOW` when you run isolated. Note what to save and ask at your next
  `background()`.
- **The answer** is `JIM_ASKED`: the core carries the request out when your callback has returned (from the main
  loop's top: a callback's own stack is too small for the storage's work), reading from or writing into your own
  memory, then `state->done` counts up and `state->result` is the answer: 0, the bytes read, or a negative
  `JIM_STORAGE_*` code (`_BAD_NAME`, `_NOT_READY`: not mounted yet or a computer has the disk, ask again later;
  `_NO_FILE`, `_FAILED`, `_REFUSED`). Two requests a callback; a third, or one that can't be
  taken, answers `JIM_STORAGE_NOT_NOW` at once. It is the same isolated or privileged. The tape uses it for its
  stems (modules/tape/tape.c, "the stems"); `tests/test_services.c` shows every request and its answer.
- Don't write often: it is flash, and it wears. Save when something settled, not on every turn. Nothing stops you
  (the ration E270 built is gone with the other limits): it is yours to get right.

**`sends`**: the two FX sends (E357). The master has two send effects (the mixer key's shift + T3 list ends with "fx
send 1" and "fx send 2"); each hears a stereo bus and its sound returns into the mix before the master's own effects.
Inside your `process()`, while `config->sends->state->lent` is 1, add what you send into `bus[k][0]` and `bus[k][1]`
(each the call's `frames` long) with `q31_add_sat`; never overwrite, since another module may have sent first. A bus is
null when its send has no effect: skip it and spend nothing. The core zeroes the buses each chunk and lends them while
the channels, the tape and the mixer run; a module running later (a master effect, the recorder) finds `lent` 0.
Isolated, the buses are lent in your call's exchange and copied back. The mixer is the example: post-fader, post-pan,
blue and green on its page.

**`usb-out`**: what a computer hears over USB audio (issue #124). The master is the core's own stream and the one at
start; settings' "usb out" lists, after it, every placed module that declares `usb-out`, by its name, and the one
chosen is heard in the master's place. Not saved: master again at each start, and when the module chosen leaves its
place. While you are chosen, `config->usb_out->state->lent` is 1 inside your `process()`: add what the computer should
hear into `stream[pair][0]` and `stream[pair][1]` (each the call's `frames` long; `pairs` of them), with `q31_add_sat`
or `jim_usb_out_add(state, pair, left, right, frames)`. The unit offers a computer two formats: stereo (`pairs` 1) and
eight channels (`pairs` 4, channels 1-8 as pairs 0-3; chosen on the Mac in Audio MIDI Setup's "Format"). `pairs` follows
the computer's choice from one chunk to the next, so read it in every `process()`. The core zeroes them each chunk,
so what you don't send is silence. Isolated, the streams are lent in your call's exchange and copied back. The input
modules (mic, line in, fm radio) are the example: each sends what it gives the input channel, so a computer records
the input with the unit as its audio interface. A tape is lent the streams in the call that lends it the tracks; the
tape here sends its tracks, track N on channel N, so a computer records the eight as eight tracks. Sending costs the
render about 95 per mille more at eight channels: the three pairs past the first are in SDRAM (E429).

```c
s->usb_out = config->usb_out ? config->usb_out->state : 0;          /* in init */
(void)jim_usb_out_add(s->usb_out, 0, out_left, out_right, frames);  /* in process(): sent only while chosen */
```

**`history`**: the undo (issue #127). Shift + stop takes back the last step, from any page; held, the history is a
list (orange moves through it, up does steps again), and letting go of stop goes there. It keeps 50 steps. A turn of
one of your parameters is a step for free, without this capability: the core keeps the value, so it puts it back
(an endless parameter is not: a seek, a scroll). What is yours alone (a take recorded, an edit, a pattern's notes, an
action) you make a step with `jim_history_step(config->history, id, name)`: `id` your own number for it (0 to 65535),
`name` what the list and the pop-up say ("take", "lift"; with your name before it, "tape: lift"). Call it from
`background()` or `idle()`, never from `process()` or `handle_event()`: note the change there and make the step in
your next `background()`. You keep what undoing it needs. The core sends `JIM_EVENT_UNDO` (`value` the id, as
`(uint16_t)value`; `velocity` 1 to undo it, 0 to do it again) and `JIM_EVENT_HISTORY_GONE` (`value` the id) when it
leaves the history (the oldest past 50, or an undone step when a new one is made), so you can let go of what you kept.
Steps are the place's: the same module in two places has two histories in one list, and a step whose module leaves
its place leaves the history, as do all of a place's steps when a module is put there.
`jim_history_wipe(config->history)`, from the main loop too, takes every step your place made out of the history
(each still sent its `JIM_EVENT_HISTORY_GONE`): for a change nothing before it can be undone across, as the tape's
"erase tape", which frees the room its steps kept. Installing, removing or swapping a module is never a step. The
core's test multitrack (tests/modules/reel.c) is the small example: its "clean heads" setting is a step. The tape
(modules/tape/tape.c) is the full one: it keeps its tables from before and after each step in its big memory, makes a
take a step once it ends and a slide or its speed once their turns rest, and keeps the sound a kept step needs until
the step leaves.

```c
s->history = config->history;                           /* in init */
if (e->type == JIM_EVENT_UNDO && (uint16_t)e->value == STEP_CLEAN) { s->clean = !e->velocity; }  /* handle_event */
if (s->made) { s->made = 0; (void)jim_history_step(s->history, STEP_CLEAN, "clean"); }         /* background */
```

**`midi`**: USB MIDI (E313). What arrives from a keyboard or a computer, as the core took it, and messages sent out.

```c
s->midi = config->midi;                                 /* in init */
jim_midi_open(&s->in, s->midi);                         /* a jim_midi_reader in your state: your place in it */

jim_midi_message m;                                     /* in process(), idle() or background() */
while (jim_midi_read(&s->in, &m)) {
    if (m.kind == JIM_MIDI_CONTROL && m.number == 1) { s->wheel = m.value; }   /* the mod wheel, 0-127 */
}
jim_midi_note_on(s->midi, 0, 60, 100);                  /* middle C out on channel 1 (jim_midi_note_off ends it) */
jim_midi_control(s->midi, 0, 74, 64);                   /* a controller out */
jim_midi_bend(s->midi, 0, -8192);                       /* a bend out, -8192..8191 */
jim_midi_realtime(s->midi, JIM_MIDI_CLOCK);             /* the clock, _START, _CONTINUE, _STOP */
```

- **The core already plays MIDI.** A note that arrives plays the instrument the keyboard plays, at the velocity
  sent; a pitch bend bends it; controller 123 ends every note MIDI started. You don't do that again. The service is
  for the rest: controllers, program changes, pressure, the clock, and for watching what was played.
- **The promise.** A note inside JimOS is JimOS's own event (`jim_event`: the note, the velocity, the frame), with
  MIDI's numbers. It is translated once, at the USB edge, and nothing is lost on the way. A `jim_midi_message` holds
  what the wire held, and what you send goes out as the same bytes:

  | On the wire | `kind` | `channel` | `number` | `value` | `bend` |
  |---|---|---|---|---|---|
  | `8n note vel` | `JIM_MIDI_NOTE_OFF` | n | the note | the release velocity | 0 |
  | `9n note vel`, vel 1-127 | `JIM_MIDI_NOTE_ON` | n | the note | the velocity | 0 |
  | `9n note 00` | `JIM_MIDI_NOTE_OFF` | n | the note | 0 | 0 |
  | `An note p` | `JIM_MIDI_POLY_PRESSURE` | n | the note | the pressure | 0 |
  | `Bn c v` | `JIM_MIDI_CONTROL` | n | the controller | its value | 0 |
  | `Cn p` | `JIM_MIDI_PROGRAM` | n | the program | 0 | 0 |
  | `Dn p` | `JIM_MIDI_PRESSURE` | n | 0 | the pressure | 0 |
  | `En lsb msb` | `JIM_MIDI_BEND` | n | 0 | 0 | -8192 to 8191 (0: the centre) |
  | `F2 lsb msb` | `JIM_MIDI_SONG_POSITION` (in only) | 0 | 0 | 0 | 0 to 16383 |
  | `F8`, `FA`, `FB`, `FC` | `JIM_MIDI_CLOCK`, `_START`, `_CONTINUE`, `_STOP` | 0 | 0 | 0 | 0 |

  - `channel` is 0 to 15: MIDI's channels 1 to 16. Numbers and values are 0 to 127.
  - One thing is folded: a note on with velocity 0 is the note off it means.
  - Not carried: system exclusive, MIDI time code, song select, tune request, active sensing, reset.
  - The notes the core plays from them carry the same numbers once more: `JIM_EVENT_NOTE_ON` with `note` and
    `velocity` (1-127), `JIM_EVENT_NOTE_OFF` with `note` and the release velocity in `velocity`, `JIM_EVENT_BEND`
    with `value` the bend times 4 (the 14 bits as Q15, nothing rounded away). The unit's own keys make the same
    events at velocity 100.
- **MPE** (per-note expression, E314). A plain stream is played exactly as above. Once the controller declares an
  MPE lower zone (the MPE configuration message: registered parameter 6 on channel 1, `B0 65 00`, `B0 64 06`,
  `B0 06 mm`, with mm the number of member channels; 0 ends the zone), `state->mpe` is mm and each member channel
  (`channel` 1 to mm) is one note with expression of its own. What the core makes of it, for the instrument the
  keyboard plays:

  | On a member channel n | The event |
  |---|---|
  | a note on | `JIM_EVENT_NOTE_ON`, its id the channel (1 to 15), then the channel's standing values |
  | a note off | `JIM_EVENT_NOTE_OFF` with the same id |
  | a pitch bend `En` | `JIM_EVENT_EXPRESSION`: `JIM_EXPRESS_BEND`, the id, `value` the bend times 4 |
  | channel pressure `Dn p` | `JIM_EXPRESS_PRESSURE`, the id, `value` p times 258 (0 to 32766) |
  | controller 74 `Bn 4A v` | `JIM_EXPRESS_TIMBRE`, the id, `value` v times 258 |
  | registered parameter 0 | the expression's note bend range, in semitones (0 to 96) |

  - A note's id is `JIM_NOTE_ID(event)`: the note event's `value`. An expression event has the kind in `param`, the
    id in `velocity`, and the value in `value`.
  - The standing values: after a note on come the channel's bend, pressure and controller 74 as they stand, each if
    one ever arrived on the channel, as `JIM_EVENT_EXPRESSION` with `JIM_EXPRESS_START` added to the kind (the note
    starts there).
  - A bend's `value` is Q15 of the expression's note bend range (setting 16): 48 semitones when a zone starts,
    until registered parameter 0 on a member channel (`Bn 65 00`, `Bn 64 00`, `Bn 06 s`) makes it s.

  - The master channel (1): its notes and its pitch bend are plain ones, for the whole instrument. Its channel
    pressure and controller 74 are every note's: `JIM_EVENT_EXPRESSION` with id 0 and `note` `JIM_NOTE_ALL`.
  - Poly pressure (`An note p`) is that note's pressure on any channel, zone or none: the id on a member channel,
    else id 0 and the note's number. It is the one thing a plain stream does that it didn't before E314.
  - Channels above the zone stay plain. An upper zone (the message on channel 16) is taken only as far as its member
    channels leave the lower zone; its notes play as plain ones.
  - A zone made, changed or ended ends every note MIDI started.
  - Up to 16 notes with ids sound at once; one more ends the oldest.
  - Every message is still in the queue as it arrived, whatever the core made of it.
  - An instrument plays the events through the shared voices ("Per-note expression", under `expression` below).
    JimOS's own instruments do; an instrument that doesn't takes the notes as plain ones and ignores the rest.
- **Reading.** `state->received` counts every message since start and `state->queue` holds the last
  `JIM_MIDI_QUEUE` (64). A `jim_midi_reader` is your place in it: `jim_midi_open` at `init` (you start from what
  arrives after), then `jim_midi_read` until it returns 0. Every module has its own reader and sees every message,
  the notes and bends too.
  - Read from `process()` for the tightest timing, or from `background()` (every main-loop pass) or `idle()` (your
    page showing).
  - A reader 64 or more behind has lost the oldest: `reader.lost` counts them. A keyboard's stream never gets there
    if you read every block or every pass. A page read only while it shows will, and should say so or not care.
- **When.** `m.frame` is the message's place in the core's count of audio frames, and `state->now` is that count
  now: the message arrived `now - m.frame` frames ago. The stamp is the block the core took it in. USB hands messages
  to the main loop, so that is as exactly as the unit knows; it is not sample-exact.
- **The clock** (`JIM_MIDI_CLOCK`, 24 a quarter note; `_START`, `_CONTINUE`, `_STOP`, `_SONG_POSITION`) is delivered
  and nothing more. JimOS's transport doesn't follow it. A module with `transport` too can: measure the clocks'
  frames and ask for a tempo.
- **Sending.** A request returns 0 (asked) or -1 (refused: a kind you can't send, a channel, number or value out of
  range, a note on with velocity 0, or too many at once). The core sends it from the main loop, in the order asked.
  - From the main loop: `JIM_MIDI_SENDS_A_PASS` (8) a pass, all modules together. From `process()` or
    `handle_event()`: 16 a block. Refused over that: ask again the next pass.
  - `JIM_MIDI_OUT` (64) messages may wait. One over that is dropped and counted in `state->dropped`.
  - `state->sent` counts what was handed to USB, the unit's own keys' notes among them. With no computer on the
    cable a message goes nowhere, silently.
- **Channels.** Today the unit takes every channel (`state->listen` is 0xFFFF) and its own keys send on channel 1
  (`state->send_channel` is 0). You send on the channel you name. Neither can be changed yet.
- Nothing of the state is signalled. A page showing what arrives says `animating` while it moves (a page of blocks
  with a `show` is drawn again then too).
- Isolated or privileged it works the same. No module of the tree uses it. In the simulator: `midi b0 01 40` is a
  message from outside, `expect midi out 90 3c 64` the next one sent.

**`levels`**: how loud the live sound and each of the tape's tracks are (E356). Read only.

```c
s->levels = config->levels ? config->levels->state : 0;   /* in init */
const uint32_t live = s->levels ? s->levels->live : 0;    /* anywhere, modulate() and process() included: 0-32767 */
```

- `live` is the live sound: the channels summed (the synth, the drum, the input while heard), before the tape hears
  it. `track[t]` is track t + 1 as the mixer hears it (the tape's, at its own gain; a held mute scene's tracks
  fade to 0), for t below `tracks`; past it, 0.
- Each is one chunk's peak (at most 64 frames), the larger channel's, 0 to 32767 (full scale): nothing held, nothing
  smoothed. Follow it, hold it or meter it at your own speed. `chunks` goes up by one a chunk.
- `tracks` is the tape's track count while a mixer mixes them (the tracks service's `lent`: the usual case). With no
  tape, or a tape and no mixer, it is 0: the tape then sums its tracks inside itself, where nothing is measured.
- The core writes a chunk's levels after making its sound. A modulator runs at a chunk's start, so it reads the chunk
  before's: 1.5 ms late, the same for every module.
- The core measures from the first module given the service on: about 4 simulator cycles a sample, the live sound's
  two channels and the tape's tracks (E356).
- No change signal: a page showing a level says `animating`.
- `modules/value` is built on it: a modulator moving its target by a level, among its other sources.

**`expression`**: how a channel's notes are played, the same for every instrument put on the channel (ADR 0020,
section 3). The synth channel's is the envelope, the play mode, glide, unison and the bend range; the drum
channel's is the dynamic envelope over each hit. It is the core's state, saved with the sound, exactly as the
transport is the core's. Two types of module use it:

- **An instrument** (`synth`, `drum`) reads it and plays by it.
- **An expression module** (`synth-expression`, `drum-expression`) is the page on T2 that shows it and asks for
  changes. It keeps no setting itself.

Your table is your own channel's: the synth channel's for a synth and a synth expression, the drum channel's for a
drum and a drum expression. Any other type gets null.

*The state* is a row of settings, each a Q15 value from 0 to `Q15_MAX` (32767): `state->setting[i]` for `i` below
`state->count`. `state->serial` changes whenever a setting does, and is never 0. `state->channel` is 0 for the synth
channel, 1 for the drum's.

The synth channel's settings (`count` 19; the numbers are `jim/dsp/voice.h`'s `jim_voice_setting`). The first four
are the expression module's own: the core keeps them and saves them with the sound, and plays nothing by them (the
envelope it plays is the curve the module supplies, below). JimOS's page uses them for its four knobs:

| # | Setting | Default | Range: what 0 to 32767 means |
|---|---|---|---|
| 0 | the module's own (JimOS's page: attack) | 5570 (4.8 ms) | 1 ms to 10 s, exponential in the value |
| 1 | the module's own (decay) | 26541 (2.4 s) | 5 ms to 10 s to fall 60 dB towards the sustain level |
| 2 | the module's own (sustain) | 22936 (70 %) | the level held, linear, 0 to 1 |
| 3 | the module's own (release) | 25230 (1.7 s) | 5 ms to 10 s to fall 60 dB |
| 4 | play mode | 0 (poly) | one of four, at `i * 32767 / 3`: 0 poly, 10922 mono, 21844 legato, 32767 unison; a value between two is the nearer |
| 5 | glide | 0 (off) | 0 is off; above it, a time from 5 ms to 2 s (what it is the time of: setting 10) |
| 6 | unison | 9830 (15 cents) | the detune of unison's outer voices, 0 to 50 cents |
| 7 | bend range | 2621 (2 semitones) | 0 to 24 semitones, rounded to whole ones |
| 8 | note priority | 0 (last) | mono, legato and unison: which held note sounds. One of three, at `i * 32767 / 2`: last played, lowest, highest |
| 9 | glide when | 0 (always) | one of two: 0 every note glides; 32767 only a note played while another is held (legato) |
| 10 | glide kind | 0 (fixed time) | one of two: 0 the glide's time constant is the setting's time whatever the distance; 32767 a constant rate, an octave in the setting's time |
| 11 | velocity | 32767 (on) | how much of a note's level its velocity shapes, linear: 0 none (every note at full level), 32767 all of it |
| 12 | velocity on times | 16383 (none) | centred. Above: a softer note plays the curve slower, up to two octaves (4x) at velocity 0 with the setting at its top. Below: faster. A note at 127 always plays the curve as written |
| 13 | key tracking, level | 16383 (none) | centred. At the top a note is 6 dB louder an octave above middle C (never past full level) and 6 dB quieter an octave below; at the bottom the other way |
| 14 | key tracking, times | 16383 (none) | centred. At the top the curve plays twice as fast an octave above middle C and half as fast an octave below; at the bottom the other way |
| 15 | voices | 32767 (8) | 1 to 8, at `(n - 1) * 32767 / 7`: the voices poly uses (the oldest is taken for one more) and unison stacks (up to its four) |
| 16 | note bend range | 16383 (48 semitones) | 0 to 96 semitones, rounded to whole ones: the range of a note's own bend (per-note expression, below) |
| 17 | pressure | 32767 (level) | one of two: 0 off, 32767 level: what a note's pressure does to its level |
| 18 | bend glide | 5242 (11.2 ms) | how long a bend takes to arrive (the channel's and a note's own), a time constant, in two halves as the LFO's speed is free or synced (E352). 0 to 16383 free: 0 at once, otherwise 1 ms to 2 s, exponential in the value (`JIM_VOICE_BEND_FREE(n)`: the grid of 101 over the half). 16384 to 32767 synced to the tempo: one of six at `16384 + i * 16383 / 5`, 1/32, 1/16, 1/8, 1/4, 1/2 note, a bar (`JIM_VOICE_BEND_SYNCED(i)`). The default is the bend as it always was, 1/16 of the distance a 32-frame tick |

- A curve's speed (settings 12 and 14) is one of 49 steps an eighth of an octave apart, from 1/16 to 4 times; the
  steps of the curve are the same ones, taken more or less often.
- Every default plays as JimOS did before the setting was there (E293).
- A synced setting follows the tempo the state carries beside the row (`state->frames_per_tick_q16`,
  `state->beats_per_bar`: the clock's, kept current while the bend glide is synced; E352). `JIM_EXPRESSION_FOLLOW`
  hands it to the voices: an instrument does nothing more.

The drum channel's settings (`count` 4; `jim/dsp/drum_env.h`'s `jim_drum_env_setting`):

| # | Setting | Default | Range: what 0 to 32767 means |
|---|---|---|---|
| 0 | attack | 32767 (100 %) | the level at the hit's start, linear, 0 to 1 |
| 1 | middle | 32767 (100 %) | the level over the plateau |
| 2 | release | 32767 (100 %) | the level at the hit's end |
| 3 | region | 16383 (the middle third) | where the plateau sits: it starts at value x 2/3 of the hit and lasts a third |

- `jim_voice_shown(setting, value)` gives a synth setting in its unit (microseconds, tenths of a percent or of a
  cent, semitones, the mode's number), for a page that shows it in words.
- The defaults sit on a grid of 101 values (`n * 32767 / 100`, rounded down), the steps JimOS's own pages take. The
  state takes any value in range.
- **Settings are only ever added at the end of a row.** `count` grows (up to `JIM_EXPRESSION_MAX`, 20); a setting
  never changes its number or its meaning. Read the ones you know and ignore a larger count. E314 added 16 and 17;
  a sound saved before then loads with their defaults.

*An instrument* declares `"expression"`, keeps a reader in its state and asks it at the start of `handle_event()`
and of `process()`. It costs one load and a compare when nothing changed:

```c
#include "jim/dsp/voice.h"

typedef struct hum_state {
    jim_voices shared;             /* the library's eight voices: they play the settings */
    jim_expression_reader style;
} hum_state;

jim_expression_open(&s->style, config ? config->expression : 0);      /* in init, after jim_voices_init */

if (jim_expression_changed(&s->style)) {                              /* at the start of handle_event() */
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));     /* your own handling of the voices' news */
}
if (jim_expression_changed(&s->style)) {                              /* at the start of process() */
    (void)JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state);          /* the expression alone: shallow calls */
}
```

- `JIM_EXPRESSION_FOLLOW` gives the voices the state's settings (`jim_voices_follow`) and, when they changed, its
  shapes: the envelope's curve and the tuning (`jim_voices_shapes`; E292).

- A drum calls `jim_drum_env_follow(&s->shape, s->style.state->setting)` in both places.
- Without the capability (or in a host that gives no expression) the reader never reports a change, and the
  library plays its own defaults: the same values as the table's, but for sustain (22937).
- An instrument that doesn't use the library can still read the row and play by it its own way. One that doesn't
  declare the capability plays however it likes, and T2 on its channel says that it doesn't use an expression.
- The per-note work is the library's (`jim/dsp/voice.h`, `jim/dsp/drum_env.h`): don't write it again.

*Per-note expression* (E314; MPE over USB MIDI, the `midi` section above). A note may carry an id, so the same
pitch can sound twice, and each note may have its own bend, pressure and timbre. An instrument on the shared voices
plays it with a block in its state and three lines (every instrument JimOS ships does, E326):

```c
typedef struct hum_state {
    jim_voices shared;
    jim_voices_expression expression;   /* the notes' own bend, pressure and timbre: 112 bytes */
} hum_state;

jim_voices_expressive(&s->shared, &s->expression);                    /* in init, after jim_voices_init */

case JIM_EVENT_NOTE_ON:
    follow(s, jim_voices_note_on_id(&s->shared, event->note, event->velocity, JIM_NOTE_ID(event)));
    break;
case JIM_EVENT_NOTE_OFF:
    follow(s, jim_voices_note_off_id(&s->shared, event->note, JIM_NOTE_ID(event)));
    break;
case JIM_EVENT_EXPRESSION:
    jim_voices_express(&s->shared, event->velocity, event->note, event->param, event->value);
    follow(s, 0);                                                     /* a bend at the note's start: its pitch now */
    break;
```

- **The bend** is added to the voice's pitch, beside the channel's bend: `increment` and `moved` say so, as for any
  pitch change. Its range is the expression's setting 16, and it arrives in the bend glide's time (setting 18), as
  the channel's bend does.
- **The pressure** is in the voice's `velocity`, the factor you already multiply your level by: a quarter of the
  level at no pressure, all of it at full (12 dB), when setting 17 is `level`. A note that never had a pressure keeps
  its level. Nothing to add to `process()`.
- **More**: `s->expression.note[i].pressure` and `.timbre` are voice i's, 0 to 127 as MIDI has them (timbre is 64
  until one arrives). Read them at your control tick, after `jim_voices_tick`, for brightness or whatever your
  instrument has. Test `s->shared.expressed` (nonzero: some note has expression) once a tick, not once a voice,
  so the plain case costs nothing: gears and hottub do (`control_tick`; E326 measured a test a voice at 6 cycles a
  voice a tick).
- **A test**: `tests/support/expression.h`'s `jim_test_pressure_swells` (a note pressed swells) and
  `jim_test_timbre_brightens`, from your module's test.
- A value that comes with the note's start (`JIM_EXPRESS_START`) lands at once; any other is approached, 1/16 of the
  distance a tick (about 50 ms to settle), so a coarse controller doesn't step.
- In mono, legato and unison the note that sounds has every voice and its expression goes to all of them; a held
  note that isn't sounding has none.
- Without the block the voices take every note as a plain one and ignore expression: `jim_voices_note_on_id` is
  then `jim_voices_note_on`. The block is optional because a synth's fast state is 1792 bytes (docs/memory.md):
  check your `state_size` before adding it.
- A note effect that passes notes on keeps the event's `value` (the id) as it came; a note it makes has none (0),
  so two notes never share an id (E327: endless's recorded keys, the note scaffold's played note).
- Costs (the Blackfin simulator's cycles, an instruction-level estimate, E314): nothing arriving, 1 cycle a voice
  a tick; an expression event about 1000; a tick with all eight notes' bend and pressure on their way about 450 a
  voice (81 steady).
- In a test: send the events to `handle_event` and render. In the simulator: `midi b0 65 00`, `midi b0 64 06`,
  `midi b0 06 0f` declares the zone; `expect audio pitch 261.6` and `expect audio peak > 700` measure what sounds
  (`tests/ui/mpe.jss`).

*An expression module* declares `"expression"`, names a parameter for each setting it shows, marks them all `endless`
(the values are the core's, so the host keeps none for you), and asks for a change on each turn:

```c
static void handle_event(void *state, const jim_event *event)
{
    page *p = state;
    if (event->type == JIM_EVENT_TURN && p->style && event->param < p->style->state->count) {
        const int32_t now = p->style->state->setting[event->param];
        jim_expression_set(p->style, event->param, now + event->value * 327);   /* a detent about 1 % */
    }
}
```

- `jim_expression_set` returns 0 (asked) or -1 (a setting your channel doesn't have, or the core's queue is full).
  A value out of range is kept within 0 to 32767.
- The reducer applies requests before the next chunk of audio, in the order asked. **Draw what the state says, never
  your own copy**: a sound loaded changes the settings as a request does, and your page is drawn again when they
  change.
- Two turns can arrive before the state shows the first. JimOS's own pages remember the last value they asked for
  until `serial` moves on, and count the second turn from it (`modules/playstyle/playstyle.c`).
- Keep no setting in your state. Then another module of your type can take your place (shift + T2 on the unit) and
  the sound is the same.
- With no expression module installed, T2 says so and notes play with the settings the channel has.
- Test either kind against `jim/expression_host.h`: an expression for a host without the core, which the runner uses
  too (`JIM_HOST_EVENT_EXPRESSION` in a runner's timeline sets a setting).

### The envelope's curve

The synth channel's envelope is not four settings: it is a **curve** an expression module supplies (`jim/dsp/curve.h`;
E292). The module describes level over time beforehand, off the audio path, from any maths it likes; the shared
voices play it back, the same in every instrument on the channel. JimOS's own page makes an ADSR; yours can make
anything the format holds.

**The format** (`jim_curve`, 100 bytes): up to 8 segments, the *held* ones first, then the *released* ones.

```c
typedef struct jim_curve_segment {
    q31 target;      /* the level it goes to: 0..Q31_MAX (HOLD: 0) */
    q31 rate;        /* how fast, by kind (below) */
    uint8_t kind;    /* JIM_CURVE_LINE, _FALL, _EASE, _HOLD */
    uint8_t zero[3]; /* 0 */
} jim_curve_segment;
typedef struct jim_curve {
    jim_curve_segment segment[8]; /* the held ones, then the released ones; the rest zero */
    uint8_t held;                 /* 1..7 */
    uint8_t released;             /* 1 or more; held + released at most 8 */
    uint8_t loop;                 /* 0: wait after the last held segment; 1..held: go round again from that segment */
    uint8_t zero;                 /* 0 */
} jim_curve;
```

A segment goes from wherever the level is to its `target`. The voices take a step every control tick: 32 frames,
1378.125 a second (0.73 ms).

| Kind | What it does | `rate` | Make it with |
|---|---|---|---|
| `JIM_CURVE_LINE` | a straight line, up or down; ends exactly on the target | the step a tick, 25971 (full scale in 60 s) to `Q31_MAX` (at once) | `jim_curve_line_step(us)`: full scale in `us` |
| `JIM_CURVE_FALL` | an exponential fall towards the target; a level at or below the target goes straight to it | the factor a tick, 0 to 2147304254 | `jim_curve_fall_factor(us)`: 60 dB in `us`, 5 ms to 60 s |
| `JIM_CURVE_EASE` | the same from either side: a level below the target rises to it as a capacitor charges | as FALL | `jim_curve_fall_factor(us)` |
| `JIM_CURVE_HOLD` | the level stays where it is | ticks, 1 to 65535 (47.5 s) | `jim_curve_hold_ticks(us)` |

- A FALL or an EASE ends, the level exactly the target, when it is within -80 dB of full scale of it: for a move of
  the whole scale about a third longer than the time you gave `jim_curve_fall_factor` (the time to -60 dB).
- **Key down**: the held segments play in order from the level the voice is at (0 for a new voice). After the last:
  with `loop` 0 the level waits at that segment's target until the key is released (so it can't be a HOLD); with
  `loop` n the held part goes round again from segment n (counted from 1).
- **Key up**, at any moment: the first released segment, from the level the voice is at, so nothing jumps. The last
  released segment's target must be 0 (and it can't be a HOLD): the voice ends when it gets there.
- A new note on a sounding voice (mono's retrigger, a voice taken) starts the held part again from the level it is at.
- The exact arithmetic, the same on every target, is `jim_curve_step` in the header.

**A worked example: an ADSR.** Attack 10 ms, decay 300 ms to 60 %, release 500 ms:

```c
#include "jim/dsp/curve.h"

static void adsr(jim_curve *c)
{
    *c = (jim_curve){ .held = 2, .released = 1 };                     /* loop 0: wait at the sustain level */
    c->segment[0] = (jim_curve_segment){ Q31_MAX, jim_curve_line_step(10000), JIM_CURVE_LINE, { 0 } };
    c->segment[1] = (jim_curve_segment){ Q31_MAX / 10 * 6, jim_curve_fall_factor(300000), JIM_CURVE_FALL, { 0 } };
    c->segment[2] = (jim_curve_segment){ 0, jim_curve_fall_factor(500000), JIM_CURVE_FALL, { 0 } };
}
```

`jim_curve_classic(&c, rise, fall, level, end)` makes exactly this shape from four knob values (0 to 32767, the
times exponential in the knob: the attack 1 ms to 10 s, the falls 5 ms to 10 s); `jim_curve_line_knob_us` and
`jim_curve_fall_knob_us` give those knobs' times for a page to show.

**One that is not an ADSR**: nothing for 200 ms, a soft rise, then a pulse between full and a quarter for as long
as the key is held:

```c
static void swell(jim_curve *c)
{
    const q31 pulse = jim_curve_fall_factor(150000);
    *c = (jim_curve){ .held = 4, .released = 1, .loop = 3 };          /* after segment 4, round again from 3 */
    c->segment[0] = (jim_curve_segment){ 0, jim_curve_hold_ticks(200000), JIM_CURVE_HOLD, { 0 } };
    c->segment[1] = (jim_curve_segment){ Q31_MAX, jim_curve_fall_factor(400000), JIM_CURVE_EASE, { 0 } };
    c->segment[2] = (jim_curve_segment){ Q31_MAX / 4, pulse, JIM_CURVE_EASE, { 0 } };
    c->segment[3] = (jim_curve_segment){ Q31_MAX, pulse, JIM_CURVE_EASE, { 0 } };
    c->segment[4] = (jim_curve_segment){ 0, jim_curve_fall_factor(800000), JIM_CURVE_FALL, { 0 } };
}
```

**Asking for it.** Keep the curve in your state (the core copies it from your own memory) and ask from
`background()` (or `idle()`), never from `handle_event()`:

```c
static void background(void *state)                     /* every main-loop pass, your page shown or not */
{
    page *p = state;
    const jim_expression_status *st = p->style->state;
    const uint32_t serial = st->serial;
    if (!p->reshape && serial == p->seen) {
        return;                                         /* nothing changed: two loads and a compare */
    }
    make(&p->curve, st->setting);                       /* from your four settings, or anything else */
    const int same = st->curve && jim_curve_same(st->curve, &p->curve);
    if (st->serial != serial) {
        return;                                         /* it changed while you read: next pass */
    }
    if (same || jim_expression_set_curve(p->style, &p->curve) == 0) {
        p->reshape = 0;
        p->seen = serial;
    }
}
```

- `jim_expression_set_curve` returns 0 (asked) or -1: not from the main loop (an isolated module: not from `idle()`
  or `background()`), the drum channel, or a curve `jim_curve_ok` refuses (a count, a kind, a level or a rate out of
  range, a nonzero spare byte). The core checks it again and keeps the old curve if it fails.
- It arrives before a later chunk of audio, a main-loop pass or more after the change. Notes that are sounding go on
  from the same place on the new curve.
- **Make the curve whenever the expression's `serial` moved, and compare** (as above), not only when your own knob
  turned: a sound loaded brings its settings and its curve, and one saved with another expression module brings a
  curve that isn't yours. The curve is saved with the sound.
- **Your settings are the row's first four** (`JIM_EXPRESSION_OWN`): the core keeps them and saves them with the
  sound and plays nothing by them. They mean what your module says (JimOS's page: attack, decay, sustain, release;
  another's might be a delay, a rise, a pulse, a release). Another expression chosen on the same sound reads the
  same four its own way.
- **A sound names its expression module** (E335): saved with it, by id, with the settings and the curve, and loaded
  with it (shift + 1-8), so a sound made with yours comes back with yours. Shift + T1 swaps the engine alone and
  leaves all of it as it is; a factory preset holds the settings at their start.
- With no expression module installed the channel keeps the curve it has.

**The limits.**

- At most 8 segments, held and released together; a level is 0 to full scale (no negative levels).
- A step every 0.73 ms: a LINE of one tick is the fastest change. A segment lasts at most 60 s (a HOLD 47.5 s).
- **The module is never asked about a note.** Every note of the channel plays the same curve. What differs a note
  is the core's: its level (velocity, key tracking: settings 11 and 13) and how fast the curve plays (settings 12
  and 14: one of 49 speeds from 1/16 to 4 times). A shape that is random each note, or depends on the keys held,
  needs a rule built into the core.
- One curve a channel: the level of each voice. An instrument's other envelopes (a filter's) are its own.
- An instrument that doesn't use the shared voices (`jim/dsp/voice.h`) plays the curve only if it reads it itself.

### The tuning

The synth channel's tuning is the other shape (`jim_tuning`, `jim/dsp/voice.h`), asked for the same way with
`jim_expression_set_tuning` (the same rules: your own memory, from `background()` or `idle()`, checked by
`jim_tuning_ok`, saved with the sound):

```c
typedef struct jim_tuning {
    int16_t offset[12]; /* added to every C, C sharp, ... B: tenths of a cent, -12000..12000 */
    int16_t reference;  /* added to every note: 0 is A = 440 Hz (432 Hz: -318; 442 Hz: 79; 415 Hz: -1013) */
    int16_t zero;       /* 0 */
} jim_tuning;
```

- All zero (the default) is twelve-tone equal temperament at A = 440 Hz.
- A note's pitch is its equal-tempered one plus its class's offset plus the reference, to 1/256 semitone (0.39
  cent), taken when the note starts: a held note keeps its pitch when the tuning changes.
- The table repeats every octave: twelve notes, not a pitch for each of 128 keys.
- Read it whole in the main loop as any shape: read `shapes` (it changes only when the curve or the tuning did),
  copy, read `shapes` again.

`modules/playstyle` (JimOS's page: four pages, the ADSR, the tuning with its scales) is the one to read.
`./jimos module new NAME --kind synth-expression` writes a small one to start from;
`./jimos module install DIR --target device` puts it on a unit, shift + T2 chooses it.

## Drawing

The core draws a module's page in one of two ways ([issue #30](https://github.com/Spittal/JimOS/issues/30), "Blocks").

- **Without `draw()`**, the page is the UI kit's blocks, one for each encoder. You can add two things:
  - `visual(state, canvas, x0, y0, x1, y1)` draws a picture in the top half.
  - `show(state, param, text, max)` gives a value in words ("c5", "x1.0", "1/4") and where its gauge stands, from 0 to
    1000. Return -2 to show the value the host's way.
  - The help is built from your parameters' names, taps and `key_help`. Your `help` lines are notes on anything else.
- **With `draw(state, canvas)`**, the whole screen is yours, once a frame, in screen coordinates.

In both cases:
- The canvas is lent. Draw on it only through `jim/gfx.h`, `jim/path.h` and `jim/ui.h`, and never touch
  `canvas->pixels`.
  - The core may record the calls and play them later, or check them first when you are isolated.
  - A picture you keep goes on screen with `jim_image`.
- These callbacks run in the main loop, never on the audio path, and only read the state. Mark them `JIM_COLD`.
- A screen that moves by itself says so with `animating`. It is drawn every frame while that is nonzero, and once
  more when it becomes zero: the frame that shows what you came to rest at (a meter at zero, a transport that reached
  its end). So `animating` is all a page needs to follow a change `process()` makes.
- Work too heavy for a frame (an FFT) goes in `idle()`, in `config->idle_scratch`.
- Motion goes by time, never frames. `jim/anim.h` has easing curves, a tween (from here to there in a set time) and
  a critically damped spring (a value following a moving target). They are header only, in integers, and their
  state holds no pointers, so it can live in your state. Advance a spring in `idle()`, read it in `draw()`, and say
  `animating` while `jim_tween_moving` or `jim_spring_moving` is true.

The style and the budget are [docs/drawing.md](drawing.md)'s: line widths, the encoders' colours, motion, and under
about 15 ms a frame. Read it before your first screen.

## Testing

- `tests/test_*.c` are your tests. They include `support/test.h`, which gives the runner (`RUN`), `CHECK` and
  `CHECK_EQ_I`, golden hashes and the 64-bit references.
- A test gives your module the services it reads as tables of its own: a `jim_*_status` the test sets, in a
  `jim_*_service` in the config (`modules/status/tests/test_status.c` does it for each). For the transport,
  `support/transport_quiet.h` has one whose requests are taken and do nothing:
  `static const jim_transport_service transport = JIM_TRANSPORT_QUIET(&song);`.
- `jimos module test DIR` builds each one on this computer with your sources and the SDK's host libraries, then runs it.

What a module must pass is what `jimos module build` checks ("The rules", below), the same for every module wherever
it lives (the owner, 2026-12-12). Everything here is a tool: use the ones that help. None is asked of a module because
of where it is kept, and JimOS's own modules are held to nothing more.

| Tool | What it catches | When it helps |
|---|---|---|
| A test that a note sounds and stops (the scaffold's) | silence, a stuck voice, a tail that never ends | always: it is written for you |
| Block-size invariance: the same sound in blocks of 1, 49 and 64 frames (the scaffold's). Split the blocks at an event's frame | state that depends on where a block ends: a counter reset each call, a ramp restarted | any module that makes or changes sound; the unit's blocks are not the simulator's |
| A golden hash of a rendered passage (`support/test.h`) | a change in the sound nobody meant, down to one bit | once the sound is settled and you change the code under it. It changes only on purpose: render, listen, then update the constant |
| The 64-bit references (`support/reference.h`) | a fixed-point operation that differs from its exact meaning | new arithmetic |
| The Blackfin simulator: `./jimos module test DIR --device` | what differs on the unit's processor: a 64-bit multiply become a library call, alignment, the stack | before the unit, when you have no unit, or when a test passes here and the unit disagrees |
| `./jimos module bench DIR` ("What a module costs", below) | a setting that costs more than isolation's budget | before installing on a unit; after a change to `process()` |
| A session (`.jss`): keys and encoders, then `expect ui` or `expect screen` against a golden | a page that changed, a key that stopped working | a module with a page worth keeping as it is |
| `./jimos screenshot out.png --do "..."`, `./jimos sim --record out.mp4 --do "..."` | what a person sees and hears | while writing it: look, listen |
| `jimos record bug.jss` while you play the unit: its keys and encoders, at their times, and the setup it saved, as a session | a bug heard on the unit, replayed in the simulator (`jimos sim --script bug.jss`); add `expect` lines and it is a failing test | when the unit misbehaves and you can play it again. Start from a mode key; it carries no samples or tapes (`store put` them) |
| Isolation on the unit (ADR 0019) | a fault, an overrun: the module is stopped and named, the rest plays on | always: it is the safety net, and needs nothing from you |

In a JimOS tree, `modules/<dir>/CMakeLists.txt` adds the tests with `jim_module_test`, labelled `module:<dir>`. They
run on the host with `ctest --preset host`, and for the Blackfin in its instruction simulator (`./jimos module test
modules/<dir> --device`; `SHARDS_BFIN K` splits a long one). `./jimos check` runs a module's tests when its folder
changed since they last passed, and every module's with `--all`. `./jimos check --device` is the core's run (its
tests, its benchmarks, its test modules): no module's Blackfin test is part of it.

A module's tests link no other module. An effect's test takes its input from the generated test signal
(`test/support/signal.h`: four seconds of chords, bursts, a quiet and a loud passage, a sweep and noise, the same
bits on every machine); a test that needs the core around its module, or a second module beside it, uses the module
host (`module_host.h`). Both are in the SDK ("The SDK's test support").

## The rules

These are checked by the build, by `mkjmod`, or on the unit:

- **Fixed point, no floating point.** The Blackfin has no FPU. `float` and `double` become library calls the export
  table doesn't have.
  - Use `q31` and `q15` through `jim/dsp/fixed.h`.
  - Avoid 64-bit multiplies in the audio path: they become `__muldi3` calls.
  - Divide in the main loop, not per sample (division is a library call).
- **No heap.** There is no `malloc`. A module owns no memory:
  - the descriptor's `state_size` and `bulk_size` are all it has, given at `init`;
  - a global is one copy for every place of your module (keep per-place memory in your state), and `const` where
    it can be;
  - `bulk` is in SDRAM, so read it in bursts (`jim/dsp/ring.h`).
- **Freestanding C17.** Only `stdint.h`, `stddef.h`, `stdbool.h`, `limits.h` and `stdalign.h`, plus the published
  headers.
- **Only exports.** `mkjmod` links your objects against the export table alone. A name outside it fails the build with
  its name. No hardware: a read or write of a memory-mapped register fails the build.
- **`JIM_COLD`** on everything off the audio path: `init`, drawing, `show`, help, menus. Audio first: `process()` must
  never be late.
- **The stack.** `mkjmod` measures each callback's deepest stack from the compiler's own figures (E331).
  - **Isolated** (the default), your callbacks run on a stack of their own, and that stack is the only limit (the
    owner, 2026-12-10: "limiting right now feels premature"). A callback the audio path may make (`init`,
    `handle_event`, `process`, `save`, `load`, `notes`, `modulate`, the `bulk_*` words) has the audio path's,
    1224 bytes; every other (`draw`, `visual`, `idle`, `background`, `show`, `controls`, `setting`, `animating`)
    the main loop's, 256 KB. `mkjmod` refuses a file over them and warns within an eighth of them. On the unit,
    running past the end is a fault: the module is stopped, as for any fault, and nothing else is touched (a guard
    page lies below each stack).
  - **Privileged**, it runs on the core's own stack, and `mkjmod` and the loader hold it to `jim/modfile.h`'s
    `JIM_MODFILE_STACKS`: `process` 400 bytes, `handle_event` 276, `init` 136, `draw` 1288, `visual` 1204, `idle`
    1060, `background` 256, `show` 152, most others 128.
  - Either way, keep big arrays in your state, not on the stack: the audio path's stack is small, and the state is
    where your memory is meant to be.
  - A call through a pointer `mkjmod` can't follow is counted from the SDK's `lib/stacks.json` (the services by name),
    or from a `stack_calls.json` in your folder (`calls`, `unreached`, `recursion`, as `tools/stack_calls.json` in the
    tree).
- **Events you don't know are ignored**, and every callback returns quickly. Isolated, a callback that overruns its
  time budget is stopped.

## Isolated or privileged

A module file runs **isolated** unless its manifest says `"privileged": true`
([ADR 0019](https://github.com/Spittal/JimOS/issues/19), SAFETY.md S10). **Ship isolated.** Every kind runs isolated (E285, E288);
privileged is highly advised against (the owner, 2026-12-09: "only request
privilege access if you absolutely need to ... [as] in Docker, it should be highly advised against if you don't need
it").

**Isolated**, each callback runs in the processor's user mode:
- It writes only its own memory: its states, its bulk and its static data, in pages of the isolation arena taken as
  they are needed, and what the call hands it (docs/memory.md, "An isolated module's memory"):
  - a state, or anything up to 4 KB, in a 4 KB page; 4 to 16 KB in small pages in a row;
  - more in a 1 MB page (six of those for all isolated modules), or the one 4 MB page for more than 1.5 MB;
  - with none free a bulk gets less, as the ABI allows: run with what you get;
  - a call reaches two of your pages for nothing; each further one it touches costs about 170 cycles (E267). Keep
    what `process()` reads together.
- Your static variables work: one copy for every place of your module, in your own memory (E254). What a place needs
  is still its state.
- It reaches no hardware, and it has a time budget: 400 000 cycles a call from the audio path (a third of a block),
  100 ms from the main loop, 400 ms for `init()`.
- One that faults, causes a bus error or overruns is stopped and unloaded, named on screen, and the rest plays on.
- It has the whole UI kit: `draw()` and `visual()` run the kit's own code in user mode, into a list in its draw
  window, which the core checks before it joins the frame (E234). The worst a bad module can draw is anything inside
  its own area, for a frame.
- Its services' requests and log lines are taken after the call.
- On the unit, an isolated call costs about 590-800 cycles to get in and out (E253); a drawing call about 4 000
  more, plus the list's check (a heavy page about 20 % over privileged: E236). chef, isolated or privileged, costs
  the same per mille (E224).

**Before it loads, a file is checked** (E250), privileged or isolated: by `mkjmod` when you build it and by the loader
on the unit, with the same words. `jimos module push` prints the unit's reason whole. A file is refused for:
- an instruction a module has no use for: `its code: RTI at +0x388` (RTI, RTX, RTN, RTE, IDLE, CLI, STI, RAISE, EXCPT,
  CSYNC, SSYNC, TESTSET, FLUSH, FLUSHINV, IFLUSH, EMUEXCPT, ABORT; USP, SEQSTAT, SYSCFG and the RETx registers moved,
  pushed or popped);
- a hardware register's address: `its code: an address in the processor's registers at +0x...`;
- a jump out of itself: `its code: a jump, call or loop to outside its code or into an instruction at +0x...`;
- relocations or sections that don't fit together.

Compiled C that keeps to the exports never meets these. The check is a first line; user mode is the protection.

**Privileged**, a module runs exactly as JimOS's own code: supervisor mode, direct calls, memory by role.

- `"privileged": true` in your manifest is all it takes (E276): the file loads privileged however it arrives. Nobody
  is asked: no option of a tool, no question on the unit.
- **What you give up, and what the owner does:**
  - a fault in your module restarts the unit (a crash report) where an isolated module is stopped, named on
    screen, and the rest plays on;
  - nothing fences your code from the hardware or from JimOS's memory: a wild pointer can do anything (SAFETY.md S10
    says what that can mean);
  - the tools print "privileged: runs outside isolation" before anything else about your module, and an owner who
    reads that may reasonably not install it.
- **You don't need it for your kind.** Every kind runs isolated, the tape, the mixer, the recorder (E285) and the
  utilities (E288) too, and every export works isolated. `jimos module check` and the build warn (they don't fail)
  whenever a module declares it. If a service doesn't give you what you need isolated, that is a missing piece of
  JimOS: say so, and say why in `"privileged_reason"` meanwhile (optional).
- **What isolation costs the three biggest on the unit** (E290, per mille of the processor): the tape 123 against
  108-114 playing, the mixer 22-24 against 11-12, the recorder 8 against 2; a tape has 24 MB against 27 and a
  recorder's ring 4 MB against 6.
- None of JimOS's own modules declares it. The last was the sample library's page (E289): it now waits for the
  samples service's answer, as you must ("The services", `samples`).
- Isolated, `config->idle_scratch` and `audio_scratch` are null: use your state and bulk.
- `./jimos module list --target device` says which module runs how. `./jimos module info X.jmod` says what a file
  declares: privileged or isolated, and its capabilities.

## The SDK's test support

What `jimos sdk export` carries for a module's tests, so a module's folder builds and passes its tests with the SDK
alone, wherever it is. A test includes these as `"support/..."`; the same test source builds in a JimOS tree and
from an exported SDK.

| Include | What it gives |
|---|---|
| `support/test.h` | `RUN`, `RUN_HOST`, `CHECK`, `CHECK_EQ_I`, the golden hash (`test_hash_stereo`) |
| `support/module_checks.h` | `jim_test_descriptor`, `jim_test_named`: what every test asks of its descriptor |
| `support/expression.h` | `jim_test_pressure_swells`: per-note expression in an instrument |
| `support/transport_quiet.h` | `JIM_TRANSPORT_QUIET`: a transport service whose requests do nothing |
| `support/input_service.h` | `jim_test_input`: an input service whose requests are counted and land in a state the test sets |
| `support/note_runner.h` | a note effect run in chunks on the core's clock (`note_run_go`) |
| `support/signal.h` | the generated test signal an effect's golden renders |
| `jim/runtime/runner.h`, `jim/scenarios.h` | one module through a timeline of events; the shared scenarios |
| `jim/manifest.h` | `JIM_MANIFEST_<FOLDER>`: what your `module.json` declares, written by the build |
| `support/module_host.h` | the module host: the core around your module (below) |

The core's own test support stays in the tree and is not for a module's test: the 64-bit reference of the
fixed-point sweeps, the NAND in memory and the HAL with nothing behind it.

**The module host** (`support/module_host.h`) is for a test that needs the core around its module: the real core in
the test's process, with no hardware. The test never includes a header of the core or links it by name.

| Call | What it does |
|---|---|
| `jim_host_start()` | the core at its start; again: back to it (places emptied, the transport stopped at 120 BPM) |
| `jim_host_add(m, JIM_MANIFEST_METRONOME)` | your module installed, with what its `module.json` declares |
| `jim_host_install("test.reel.noise")` | another module your test needs: a test module's file (host only) |
| `jim_host_put(m, values)`, `jim_host_remove(m)` | put where its kind belongs; its place emptied |
| `jim_host_event(m, &event)` | an event for it, at the next block's start |
| `jim_host_key`, `jim_host_press`, `jim_host_turn` | the unit's keys and encoders, by name |
| `jim_host_note(note, velocity)` | a note, as MIDI brings one |
| `jim_host_midi(status, data1, data2)`, `jim_host_midi_out(message)` | any MIDI message in; what went out, oldest first |
| `jim_host_input(left, right, frames)` | the platform's input from the next block on |
| `jim_host_run(left, right, frames, block)` | the core's output, the main loop's pass after each block |
| `jim_host_locate(frames)` | the song moved there: the beat falls where the test expects it |
| `jim_host_transport()` | the transport as modules read it |
| `jim_host_ui("name")` | the screen drawn, then that record's value, as `expect ui` reads it |
| `jim_host_clock_start`, `_tempo`, `_publish`, `_advance` | the core's clock alone, for a test that calls its module itself |
| `jim_host_transport_alone(&clock)` | the core's transport alone: a service for a module the test calls itself |
| `jim_host_transport_other()` | the same transport for someone else's request (a key's, another module's) |
| `jim_host_transport_alone_state()` | its state, as the module reads it |
| `jim_host_transport_clock(tick, fraction, length)` | its ticks, the test's to move |
| `jim_host_asked(JIM_HOST_ASK_LOCATE, &last)` | how many requests of a kind the module made; the last one's value |
| `jim_host_asked_forget()` | the count from here |

The transport alone carries each request out with the core's reducer at once (a tempo asked puts the rate back to 1,
stop ends recording) and counts what the module under test asked: `jim_transport_tempo(jim_host_transport_other(),
9000)` is a tempo set by someone else.

`modules/metronome/tests/test_metronome.c` runs a clock's module in it; `modules/mixer/tests/test_mixer.c` installs
a tape beside its mixer; `modules/tape/tests/test_tape.c` calls its module itself and takes the transport alone. In
a tree the test links it with `jim_module_test(... LIBS jim_engine_<dir> jim_module_host)`.

**Sessions** are in the folder too: `tests/ui/*.jss`, their goldens beside them in `tests/ui/golden/`.
`jimos module test DIR` (in a tree: `./jimos module test DIR`) runs them after the C tests, in the simulator.
- Your module is installed among **the test modules** of every kind but its own: a small module of each kind, made
  for tests (tone and tone 2 the synths, hit and hit 2 the drums, reel the tape, desk the mixer, disc the recorder,
  tick the clock, gain and gain 2 the effects, octave the note effect, ramp the modulator, feed and feed 2 the
  inputs, style and drum style the expression pages, count and card the utilities). A list of modules is by name,
  and the first of a list fills its place on a fresh start (ADR 0018), so the session has no other module of your
  module's kind: whatever its name, your synth is the synth channel's source, your tape the tape, and an effect, a
  note effect or a modulator is the only row of its list, for the session to put in a place. The places your module
  doesn't fill hold a test module: a tape's session has a mixer (desk), an effect's has a sound to change (tone).
- A session that wants a second module of your kind (a list with two rows, an engines column to scroll) loads a
  test module of it: `module load build:jmod/test/test.octave.jmod`. Yours keeps its place; the list then shows both,
  by name.
- The test modules are the SDK's (`host/sim/jmod/test/`, the set `seed-tests.bin`; in a tree, `tests/modules/`).
  They are the simulator's files only: never bundled, never on a unit. No other author's module is in the session,
  so a change to someone else's module can't fail yours.
- `module load self` in a session loads your module's file again, as a push does.
- A session whose first line is `boot seed none` has your module alone; `boot seed tests` the test modules and
  yours (each place takes its list's first by name, yours or a test module's); `boot seed bundled` JimOS's bundled
  set, as on a unit your module was installed on.
- A few more test modules are in no set, for a session about two modules working together to load:
  `module load build:jmod/test/test.take.jmod`. **take** (`test.take`) is an instrument that takes a sample (big
  memory the core fills, `load` and `bulk_used`: its page says `take.length`); **hand** (`test.hand`) is an input
  that makes its own sound and hands a sample over (an orange click: the first file of the library's folder
  `samples`, through the samples service and `jim_input_take`; its page says `hand.sample`); **reel pairs**
  (`test.reel.pairs`) is a tape of eight tracks that link in pairs (track key n links or parts tracks 2n - 1 and
  2n, through `jim_tracks_link`; its page says the word as `reel.stereo`). **reel hum** (`test.reel.hum`) is a tape
  whose track 1 sounds while it runs; **reel noise** (`test.reel.noise`) one whose four tracks each carry noise
  while it runs, the same from every start, and which sums them itself when no mixer does (a C test installs it
  with the module host's `jim_host_install`). So an instrument's session about its input, an input's about the
  instrument it hands to and a mixer's about linked tracks need no other author's module.
- A session can still load one particular other module: `module load build:jmod/org.jimos.tape.jmod` (the SDK's
  `host/sim/jmod/`). It then fails when that module changes what the session looks at. None of JimOS's own
  modules' sessions does.
- `--update-goldens` writes the goldens; a session's name after `DIR` runs that one. Look at every PNG it writes.

**The moved-state check** (ADR 0013, docs/memory.md): `jimos module build` builds the SDK's `test/support/moved.c`
with your module and runs it before a module file is written. A module whose state can't be moved between
`process()` calls is refused there. In a tree it is also the test `moved_<dir>`, on both targets.

`jimos sdk check` proves the whole of this on one of the tree's modules: `modules/metronome` copied out beside a
freshly exported SDK, built there, its C tests and its session passed with the SDK alone (about 3 s).
`jimos sdk check --all` does it for every folder of `modules/`, C tests and sessions, and prints which pass (about
half a minute; not in `./jimos check`).

## JimOS's own modules: the tree's `modules/`

Every module JimOS ships is one folder under `modules/`, laid out as any author's would be:

```
modules/<dir>/
  module.json                 the manifest
  CMakeLists.txt              its library, jim_engine_<dir>, and its tests (jim_module_test)
  include/jim/engines/<dir>.h its public header: extern const jim_module jim_engine_<dir>;
  <dir>.c, screen.c, ...      its sources; private headers beside them
  tests/test_<name>.c         its tests
  tests/ui/<name>.jss         its sessions, their goldens in tests/ui/golden/
```

`<dir>` is a C identifier (`input_mic`). The id (`org.jimos.input.mic`) needn't match it.

```sh
./jimos module list                      # every module: id, version, kind, ABI, whether the package carries it (--json)
./jimos module info gears                # its manifest and computed fields (a folder, a folder name or an id; --json)
./jimos module test modules/gears        # exactly its tests on the host, its sessions too (--device: the C tests
                                         # in the Blackfin simulator too; --update-goldens: its sessions' goldens)
./jimos module check modules/gears       # module.json against the descriptor, its layering, its tests (--device)
./jimos module build modules/gears       # its library for both targets, check, the stack, then the module file
./jimos module bench modules/gears       # what it costs as the unit runs it ("What a module costs", below)
```

`build` writes `build/modules/<id>-<version>.manifest.json` and `.descriptor.json`, then the `.jmod` with
`tools/mkjmod.py`. `./jimos check` checks every folder's `module.json` against its compiled descriptor
(`tools/check_modules.py`). It also scaffolds every type `jimos module new` writes and builds each for the unit
with a freshly exported SDK alone, outside the tree (`jimos sdk check`); the ctests `test_module_scaffold_KIND`
play each in the simulator; `tools/test_module_commands.py` runs every command of this guide's first section but
the unit's; and `tools/check_module_docs.py` checks that every name this guide gives (a function, a `config`
field, a capability, a type, a verb, a path) exists.

The bundled set (`JIM_BUNDLED_MODULES` in the root CMakeLists.txt) is a list of the `.jmod` files the firmware
package carries as a payload, and nothing more (the owner, 2026-12-12): a module on it is built, checked, loaded and
removed as any other, and has no right another lacks.
- It is seeded into the folder on the first start of each new set.
- Its order is the order the files are read in: the order a list shows a kind's modules in, and which of a kind
  fills a fixed place on the very first start. From then on the saved setup names the module in each fixed place
  (the tape, the mixer, the recorder, the clock, the input, each channel's source and expression page); the first
  installed of a kind fills a place only when the setup names none, or names one that is gone (ADR 0018, "The fixed
  places").
- A module the owner removed is never written back, and one the owner replaced is kept (ADR 0018, section 5).
- `jimos-os-empty` is the image with no payload: it starts with no modules, saying so.
- In the simulator, the modules are host libraries in the same `.jmod` wrapping, seeded the same way
  (`jimos-sim --seed none` starts it empty).

To add one to the tree:
1. Make `modules/<dir>/` (a folder from `jimos module new` moves in as it is).
2. Add `add_subdirectory(modules/<dir>)` to the root `CMakeLists.txt`. If the package should carry it, also add its
   folder name to `JIM_BUNDLED_MODULES` there.
3. Its library links only `jim_engine_api`, `jim_dsp` and, to draw, `jim_gfx` and `jim_ui` (`tools/check_layers.py`).
4. `./jimos module check modules/<dir>` checks its manifest and its layering and runs its own tests. What it
   costs: `./jimos module bench modules/<dir>` (below), if you want to know before the unit tells you.

A module here must pass what any module must, and no more: "Testing" and "The rules", above. Advice on writing a good
one (memory by role, motion, L1 and big memory) is in AGENTS.md's "Writing a module".

## What a module costs: `jimos module bench`

`./jimos module bench DIR|ID|FILE.jmod [--out run.json]` (E404) measures a module the way the unit runs it, with
nothing written for it: its module file (built here by mkjmod, or by the SDK for a folder outside this tree) is loaded
into the core in the Blackfin simulator (bench/module_bench.c) as the unit loads a pushed one, isolated unless it is
privileged, and put where its kind goes: a channel's source, an effect after a saw, the note effect, a modulator routed
to the saw, the master's place, the tape (also recording and rolling), the mixer beside a tape lending eight tracks,
the clock, the recorder. A utility has no place in the audio path. The core sends the values (on whole shown steps, as
a fresh module gets them: E399), the notes (a chord of eight, velocity 100) and the audio, in the unit's 128-frame
blocks. The cases: the initial values, each setting at six even steps (a choice: each value), every setting at 0, every
one at the top, every one where it alone was dearest, and an instrument's chord two octaves down and up. A line a case:

```
module bench | grind 32767 | chunk mean 118773 | chunk worst 119136 | cpu/1000 204 | budget/1000 297
```

`chunk` is its `process()` (a note effect's `notes()`, a modulator's `modulate()`) for one 64-frame chunk, timed as
isolation times it; `budget/1000` is its worst call from the audio path (an event's too) against
`JIM_ISOLATE_BUDGET_AUDIO` (400,000 cycles, each call: at 1000 the unit stops the module); `cpu/1000` is its share of
the audio time, every audio-path call counted. The initial case also gives the core's own meter for its place
(`meter/1000`, the figure the unit's log shows). Then its screen, where a mode key shows its page: a frame drawn as the
unit draws it, and its `draw()` alone. It exits 1
if a case is over the budget and says which cases are within 1.25 times of it: module code on the unit has run 1.1 to
1.25 times the simulator's cycles (E398), so those are the cases to measure on the unit. `--out` keeps the figures as
a run for `jimos perf diff`, before and after a change.

The simulator is the quick look; the unit decides (`jimos perf capture` with the module installed). One bench runs at
a time in a checkout (the program is built around the module file).
