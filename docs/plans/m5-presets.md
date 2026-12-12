# M5: Presets (the sound browser, save and recall, drum kits)

**Status:** built in the simulator, 2026-12-02, the Presets lane (m5-stock-parity.md), on the core's host side
(ADR 0009, eb0a246) and storage (d7ff233). Built:
- the format;
- drumsynth's save, load and kits;
- factory presets;
- `jim_ui_columns`;
- the browser, with save new and delete;
- sounds 1-8.

Sessions: `presets`, `presets_drum`, `presets_save`, `sounds`. The os.c hooks are marked "Presets hook", for the
Platform lane to take or redo.

## What the stock firmware does (the OP-1 guide v2.2, PDF pages 11-15)

- **5.7, changing sound:** the sound keys 1-8 are eight instant sounds. Shift + 1-8 opens a list of every preset:
  blue picks the engine, green the preset. Shift + T1 changes only the engine; a sound (shift + 1-8) changes
  all of T1-T4 (engine, envelope, effect, LFO).
- **5.8, saving a sound:** hold a sound key five seconds. The sound goes to a "snapshot" folder, named from the
  date and time. Sounds 1-8 are themselves files in a "user" folder. On a computer you can rename them (ten
  characters at most) and make folders. Option 2: lift a sound into the tape, and drop it back later.
- **5.9, file structure:** synth and drum presets live in their own folders. Each file is audio with the engine's
  data inside, so a computer can play a preview of it.
- **6.1-6.7, drum mode:** sounds 1-8 are drum kits. A kit is a recording with its in and out points laid out
  across the keys, or a D-box synth sound. Factory kits share one layout (kick, snare, rimshot, tambourine...),
  so a running sequence still makes sense after a kit change. D-box saves like the synth: hold a sound key.

## What JimOS does

### A sound, the eight sound keys

- **A sound** is a channel's whole setup: its source module, the source's parameter values, the source's own
  state (a drum kit), and the channel's insert effects (ADR 0008, T3) with their values and state. That's
  stock's "all four of T1-T4". The envelope and play mode (Voice lane) are parameters of the source, so they come
  with it. An LFO's routing gets a chunk once modulation exists.
- **Sounds 1-8, per instrument** (synth and drum, as stock). The number keys 1-8 pick a sound in synth and drum
  modes. Before switching, the shell snapshots the sound in play into a RAM copy (at most `JIM_SOUND_MAX` bytes),
  then loads the one picked. Only one sound per channel is instantiated; the other seven are blobs in slow
  memory: 2 × 8 × 2 KB = 32 KB of SDRAM. Notes held on that channel are released first.
- At start, sounds 1-8 are the first eight factory presets of the channel's catalogue, in order. When storage
  survives power-off, they come from `sounds/<channel>/live/1..8` instead (open question 3).
- The breadcrumbs show the sound: `synth / 3 sub: bass`. Help's key row gains "1-8: sounds" and
  "shift + 1-8: browse".

### Entering the browser: shift + 1-8, and shift + T1

- **Shift + a number key** browses for that sound, and switches to it first, as stock does. Stock users already
  know it.
- ~~**Shift + T1** browses for the sound in play.~~ **Shift + T1 is the engines alone** (E335, the owner,
  2026-12-10: "If I hit shift + T1 to change engine it just swaps engine and nothing else"; 5.7 above): the list of
  what T1 can hold, as every place's, and one chosen swaps the engine, the expression, effects and modulators kept.
  A sound, shift + 1-8, is loaded whole: its engine, its expression module (by id, the EXPR chunk), its settings and
  curve; a factory preset holds the expression at its start.
- **Not shift + the mode key.** The mode key pressed again belongs to the module (`JIM_MKEY_MODE`, the tape's
  erase), and stock doesn't use it for this.

Both enter the sound's current preset in column 2 (column 1 when it has none).

### The browser: two columns, navigated the JimOS way (the owner, 2026-12-02)

Column 1 holds the channel's engines (its instrument catalogue: synth sub, sine; drum drumsynth, then the
sampler lane's). Column 2 holds the highlighted engine's presets, in this order:
- **init**: the module's declared initial values and no state, so it is never empty;
- the factory presets, from the module's descriptor;
- the user's presets, from storage, sorted by name and drawn with a small mark;
- **save new preset**, last (like the effects list's "add new effect").

The active column is drawn bright and the other dim. The sound's current preset carries a dot.

| Where | Control | Does | Help line |
|---|---|---|---|
| column 1 | orange turn | moves among the engines (nothing loads) | orange turn: scroll engines |
| column 1 | orange click | enters column 2 | orange click: its presets |
| column 1 | blue click | leaves the browser; the sound stays as loaded | blue click: back |
| column 2 | orange turn | moves, and **loads the preset under the cursor** (audition: play the keys while scrolling, as stock does) | orange turn: scroll presets |
| column 2 | orange click | keeps it and goes to the sound's page (T1) | orange click: keep it |
| column 2 | blue click | back to column 1 | blue click: engines |
| column 2, a user preset | shift + orange click | a pop-up "delete bass 2?": orange click deletes, any other key keeps it (as the effects list) | shift: delete it |
| column 2, "save new preset" | orange click | saves the sound as it was **when the browser opened** as a new user preset of its engine, named `<engine> NN` (the first free number, 12 characters at most), then highlights it | orange click: save it |
| anywhere | 1-8 | the sound keys still switch sounds (the browser follows) | 1-8: sounds |
| anywhere | a mode key, T1, T3 | leaves the browser, as from any list | - |
| anywhere | the keyboard | plays the sound loaded (that's how you audition) | - |

The browser is the shell's, so the white and green encoders do nothing in it. Help's title follows the cursor:
`sound 3 / sub` in column 1, `sound 3 / sub / bass` in column 2.

**Auditioning, then leaving.** Scrolling column 2 changes the sound for real. Blue click in column 1 leaves
with whatever was last loaded: no undo, as stock. "Save new preset" saves the sound as it was when the browser
opened, so you can audition, come back to the save row and save the tweak you came in with. (Open question 1:
should a blue click from column 2 restore the sound you came in with?)

**Overwriting.** In v1 you save a new preset and delete the old one. Stock has no overwrite either; holding a
sound key saves a new snapshot. Overwrite and rename wait for a text entry and the owner's call (open question 2).

**Factory presets** are read-only. Shift + orange click on one does nothing, and help says "factory: read-only".

### The format: a JimOS sound file (`.jsnd`)

Our own chunked binary format. None of TE's .aif layout is used. All integers are little-endian and every
chunk is padded to 4 bytes. The encoder and decoder are pure functions, so the host tests them byte for byte.

```
header   "JSND", u32 format (2), u32 bytes after the header, u32 CRC-32 of those bytes
chunk    4-char tag, u32 length, data, padding
  NAME   the preset's name: 1-12 printable ASCII characters
  CHAN   u8: 0 synth, 1 drum (which channel's browser lists it)
  MODL   one per module, in place order: u8 place (0 the source, 1..8 its effects), u8 id length, the id
         ("org.jimos.sub"), u16 the module's state version, u8 value count (8), the values as q15 (i16;
         -1 for one the host keeps none of: unnamed or endless), u8 sample name length, the sample's name
         in the library (0: none), u32 state length, the state blob
  (later) LFO
```

- **One format** (until JimOS 1.0.0): a file of any other `format` number is refused, and so is one with a chunk
  this format doesn't have. The chunks as they are now: `core/os/src/sound.h`.
- **An unknown module id** isn't loaded. The browser doesn't list a preset whose source isn't installed (column 1
  only lists installed engines), and a missing effect is dropped with a log line.
- **The module's state version** goes to its `load`, which refuses another version's blob (then the values
  alone are applied). Values are q15, like `params[].initial`, so a finer host resolution later costs nothing.
- **Sizes:** a whole sound is at most `JIM_SOUND_MAX` (2 KB), and each state blob at most `JIM_STATE_MAX`
  (512 B). The drum kit is 24 × 8 × 2 = 384 B.
- **Samples live in a library, apart from sounds** (the owner, ADR 0009, as the OP-XY): a sound only names its
  sample (`MODL`'s sample name). On saving, the host writes a new recording to `samples/` from the module's
  `bulk` (`bulk_used`) and puts its name there. On loading, the host fills `bulk` from the library before
  `load()`. A missing sample loads the sound without it, with a log line.
- **Build variants:** sub's id changes with its build flags (`org.jimos.sub-mono`), so such a build doesn't list
  plain sub's presets. That's correct, but say so in the browser's empty cases.

### Factory presets, drum kits

- Each module's factory presets live **in its descriptor** (need 2): a name, eight q15 values and an optional
  const state blob. They are compiled into the image and need no storage, and the module's lane owns them.
- sub: about 8 (init, bass, pluck, pad, lead, brass, sweep, sub only). sine: 4 (init, bell, soft
  keys, organ). The Voice lane's envelope and play mode values are included once they land. I write the tables
  and hand them over as patches if the engine files aren't granted.
- **Drum kits:** drumsynth's sound is its kit (the 24 × 8 control table is its state blob). There are 4 factory
  kits (standard, tight, boomy, lo-fi), all in drumsynth's **one key layout**, like stock's 6.6: kick, kick 2,
  snare, snare 2, rim, clap, hat, open hat, three toms... So a sequence survives a kit change. The
  drumsampler's kit (its slices and points) is its state blob too, with its recording named from the sample
  library: that part is the Sampler lane's.
- Copying one key's sound to another inside a kit (stock's lift and drop on keys) is the drum module's, not mine.
  Lift and drop of a whole sound to the tape (guide 8.9) is out of scope for M5.

### Where the code goes (files I'd own)

| File | What |
|---|---|
| `core/os/src/sound.c`, `sound.h` (new, private) | the `.jsnd` encoder and decoder (pure: buffers in, buffers out); a sound's snapshot from the live channel, and applying one to it |
| `core/os/src/browser.c`, `browser.h` (new, private) | the browser's state, drawing (UI kit only) and input; sounds 1-8 |
| `core/os/src/os.c` (Core lane's) | **a few hooks only, granted or done by the Core lane**: route keys and turns to `browser_input` while it's open, and call `browser_draw`; S1-S8 and shift + T1 in synth and drum modes; the breadcrumb; help's key row |
| `tests/test_sound_format.c`, `tests/ui/presets*.jss`, goldens | mine |
| factory tables in `modules/sub`, `modules/sine`, `modules/drumsynth` | the Voice lane's and the drum module's files: granted, or sent to them as patches |

## Needs (from the core, the storage service and the module contract)

1. **Module contract (ABI 6): a module's own state, saved and loaded.**
   `uint16_t state_version;`
   `uint32_t (*save)(const void *state, void *out, uint32_t max);` writes what the host's values don't hold
   (the kit, slice points) and returns its length (0: nothing). It runs in the main loop, `JIM_COLD`, and
   reads state the way `draw` does.
   `int (*load)(void *state, const void *in, uint32_t bytes, uint16_t version);` returns 0, or -1 to refuse.
   It is called only on a state **not in the audio graph**, after `init`, so it never races `process`. Both are
   optional: a module without them is fully described by its parameter values (sine, sub today).
2. **Module contract (ABI 6): factory presets in the descriptor.**
   `const jim_module_preset *presets; uint8_t preset_count;` where
   `jim_module_preset = { const char *name; q15 values[JIM_PARAM_COUNT]; const void *state; uint32_t state_bytes; }`
   (`state` null: init's). Names are 12 characters at most, checked by `refusal()` like the rest.
3. **Core: changing a channel's source at run time.** It takes a module and optional values and a blob. The
   steps: release the channel's held notes, take the source out of the audio graph and wait for the audio path
   to let go, then (re)allocate the state from the arena if the module changed. Then `init`, then `load`, then
   the values, and back into the graph. One block of silence on that channel is fine. The same memory is reused
   when the module is the same, so a sampler's `bulk` is never needed twice. Today `jim_os_set_module` is
   before-start and platform-owned memory.
4. **Core: the same for an effect,** `init` + `load` + values before `jim_os_insert` puts it in the graph (an
   insert taking an optional blob and values), and `jim_os_remove` of the whole chain.
5. **Core: an instrument catalogue per channel,** `jim_os_instrument_add(jim_unit channel, const jim_module *)`,
   like `jim_os_catalogue_add` for effects. The platform registers sub and sine for synth, drumsynth for drum.
   Without it the browser's column 1 has nothing to list.
6. **Core: setting a place's values** (`jim_audio_values` plus `send_param` for each) from `core/os` code
   outside os.c: a small internal function I can call from browser.c.
7. **Storage service: four calls, main loop only, synchronous** (it may take milliseconds; the shell shows
   "saving"):
   ```
   int     jim_store_list(const char *dir, unsigned index, char name[JIM_STORE_NAME_MAX], uint32_t *bytes); /* 0, -1 past the end; sorted by name */
   int32_t jim_store_read(const char *dir, const char *name, void *buf, uint32_t max);   /* bytes read, or -1 */
   int     jim_store_write(const char *dir, const char *name, const void *buf, uint32_t bytes); /* atomic: the old file or the new, never half */
   int     jim_store_remove(const char *dir, const char *name);
   ```
   Directories are created on write, one or two levels deep: `sounds/synth/org.jimos.sub`. Names are up to 16
   characters from `[a-z0-9 ._-]`, with `.jsnd` added by me. Files are small (2 KB here). Recordings (`DATA`)
   are the Sampler lane's need.
8. **Storage backends:** in the simulator, files under a directory each session starts empty (`jimos test`), so
   goldens never depend on the last run. On the unit, until the NAND review, a RAM store in SDRAM (64 KB is plenty
   for sounds) that's gone at restart, per the owner's decision.
9. **Simulator and tooling:** a `.jss` way to check the store (`expect store sounds/synth/org.jimos.sub/sub 01`)
   and to pre-load a file into it (`store put PATH FILE`), so recall from storage is tested too.
10. **UI kit: two columns side by side** (`jim_ui_columns`: two `jim_ui_row` lists, one active and bright, one
    dim, each recorded as `list.left` and `list.right`, with a mark per row for "user" and "current"). Also
    plain number-key icons 1-8 for help's key row (today S1-S8 draw as the tape's in, out and loop).
11. **A rule for the shell:** in synth and drum modes the number keys 1-8 are the shell's sound keys. A synth
    module's `keys` mask may not claim S1-S8 (checked in `refusal()` for synth-kind modules), or the sound keys
    would vanish with some engines.

## Tests

- `tests/test_sound_format.c` (host, and the Blackfin simulator in `--device`): round trip of every factory
  preset; one sound's exact bytes as a golden; a bad CRC, truncation, a chunk longer than the file, a newer
  format, an unknown chunk (skipped) and an unknown module (refused); a blob over `JIM_STATE_MAX`; a 12-character
  name and a 13-character one.
- `tests/ui/presets.jss`, with goldens: shift + T1 opens on the current preset; orange scrolls column 1 and
  nothing loads; an orange click enters; orange scrolls and each preset loads (`expect ui label.enc1`, values);
  blue back and blue out; help in each column; "save new preset" writes `sub 01` (`expect store`), lists it
  with its mark, and a fresh session that pre-loads it recalls it; the delete pop-up; factory is read-only.
- `tests/ui/sounds.jss`: 1-8 switch sounds, and each keeps its edits and its effects chain (add a drive on 2,
  switch to 1 and back: still there); held notes released on a switch.
- `tests/ui/presets_drum.jss`: drum mode lists drumsynth's kits. Loading a kit changes a key's controls
  (`expect ui` on drumsynth's screen), and an edited kit saved and recalled is identical.
- Audio: one render per factory preset through `jimos-render` with `audio_stats.py` (no clipping, sane level),
  listened to before the tables are committed.

## Order

1. With the frozen ABI 6 (needs 1-2): the format and its tests; the factory tables.
2. With needs 3-6: sounds 1-8, then the browser (factory presets only), in the simulator.
3. With the storage service (7-9): save, delete, the user's presets; the session tests.
4. The drum kits and the layout; a device check for the Platform lane (switching sounds while playing: no
   clicks beyond the one block, no late audio).

## The owner's answers (2026-12-02), and my defaults

1. **After an audition,** a blue click keeps the last preset loaded, as stock does.
2. **Save new + delete, with automatic names,** is enough for M5. Renaming comes later.
3. **Sounds 1-8 across power-off:** wait for NAND. Until then they're lost at restart.
4. **Samples live in a library apart from sounds** (see the format).
5. **Effects (my default):** a sound with effects replaces the channel's chain. A sound without (every
   factory preset) keeps it, so auditioning presets never strips the effects you added.
6. **Engine only (my default):** no separate path. Choosing another engine in column 1 plays its init and
   keeps the effects (5), which is what stock's shift + T1 does.
