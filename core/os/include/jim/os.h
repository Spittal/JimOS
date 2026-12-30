/*
 * The JimOS core, as a platform drives it. The platform owns the main loop,
 * the clock and the screen's memory; the core owns what happens.
 *
 *   jim_os_start(w, h, safe, now)  once: the screen's size, and `safe`, the
 *                                part of it the user can see (jim/ui.h, the
 *                                safe area); presents the first frame
 *   jim_os_draw(&canvas)         from jim_hal_present: draws the scene into a
 *                                canvas (the whole screen, or one tile of it)
 *   jim_os_input(&event, now)    for each key or encoder event, in order
 *   jim_os_tick(now)             often (every frame at least): presents if
 *                                anything changed
 *
 * Time is in milliseconds from any origin, never going back. In the simulator
 * it is virtual, so a session is the same every run.
 *
 * What the last frame showed can be read back as data through the UI kit's
 * record (jim/ui.h: jim_ui_count, jim_ui_item_at, jim_ui_find).
 */
#ifndef JIM_OS_H
#define JIM_OS_H

#include <stdint.h>

#include "jim/module.h"
#include "jim/gfx.h"
#include "jim/input.h"

#define JIM_OS_VERSION "0.3.3"

void jim_os_start(int width, int height, jim_rect safe, uint32_t now_ms);
/* Draws the current scene, clipped to `target` (jim/gfx.h: a canvas covers part of the screen). The same pixels
 * whichever way the screen is split into canvases (tests/test_os_tiles.c). */
void jim_os_draw(const jim_canvas *target);
void jim_os_input(const jim_input *event, uint32_t now_ms);
void jim_os_tick(uint32_t now_ms);
/* The platform found that the last run crashed (E69): a page with these lines (at most JIM_OS_CRASH_LINES, each
 * cut to JIM_UI_VALUE_MAX - 1 characters) until the next input, which only closes it. */
#define JIM_OS_CRASH_LINES 4
/* The power switch moved (E74): 0 off, 1 on. Off while something still powers the unit (USB: E73), the OS goes
 * to standby: every held note released, the screen black, input ignored, no screensaver. On again, it carries on
 * where it was. */
void jim_os_power(int on, uint32_t now_ms);
/* 1 while in standby (E74, E83: the switch off, or the battery ran low): the platform may power the panel down. */
int jim_os_standby(void);
/* E483: the LED strip while the screen is off or the screensaver is up and the unit is plugged in: how many of the five
 * are lit now (0-5), or JIM_OS_LEDS_METER: the strip isn't the battery's now (the level meter's, or dark in standby). */
#define JIM_OS_LEDS_METER (-1)
int jim_os_charge_leds(uint32_t now_ms);
void jim_os_crash(const char *const *lines, int count);
/* The same page for a module file the OS stopped while running (ADR 0019: a fault, an overrun, a refused gate): titled
 * "module stopped", not as a crash of the last run. */
void jim_os_module_stopped(const char *const *lines, int count);
/* The start screen (the owner, 2026-12-06): with `on`, jim_os_start puts up the JimOS logo animating in, and keeps it
 * until the setup kept across restarts is back and its samples have loaded (at least the animation's 1.8 s, at most
 * 8 s); input and MIDI are ignored meanwhile. The unit shows it; the simulator only when a session asks ("splash").
 * Before jim_os_start (the simulator's "splash": after it, up from then). */
void jim_os_splash(int on);
/* For the setup kept across restarts (live.c): the mode on screen (synth, drum, tape, mixer: os.c's order), and the
 * mode put back as it was saved (an unknown one ignored). */
int jim_os_mode_now(void);
void jim_os_restore_mode(int mode);
/* E358: the four mute scenes (each a mask of tape tracks, bit t track t + 1; 0: none chosen), for the setup kept
 * across restarts: read, and put back. */
#define JIM_OS_SCENES 4u
void jim_os_scenes(uint16_t out[JIM_OS_SCENES]);
void jim_os_set_scenes(const uint16_t in[JIM_OS_SCENES]);

/*
 * Sound (E48). The core plays the modules installed (ADR 0018: the files in the storage's modules/, modules.h)
 * from the keyboard (f3 is MIDI 53; left and right shift by octaves), the four encoders their parameters. A
 * platform or a test may put one in a slot itself, with its state memory (state_size bytes, aligned as the module
 * says), before jim_os_start.
 *
 * The platform pulls audio: jim_os_audio renders `frames` (at most JIM_OS_AUDIO_MAX) stereo Q31 frames at
 * 44.1 kHz. Input reaches it through a single-producer, single-consumer queue, so jim_os_audio may run in an
 * interrupt while jim_os_input runs in the main loop.
 */
#define JIM_OS_AUDIO_MAX 512u
void jim_os_set_engine(const jim_module *engine, void *state, uint32_t state_size);
/* The slots (M4, tape.md T1): a module for each, chained synth -> tape -> out; the mode keys show the slot's screen
 * and give it the encoders, taps and the keys it asks for (synth mode: the synth slot; tape mode: the tape slot).
 * jim_os_set_engine is the synth slot. `bulk` is the big memory the module may ask for (bulk_size; SDRAM on the
 * unit), already zeroed by the platform (the unit clears it by memory DMA: E40), up to bulk_bytes, or null. A module of the wrong kind for its slot is
 * refused. */
/* JIM_SLOT_DRUM (E98): drum mode's instrument, a synth-kind module; mixed with the synth before the tape.
 * JIM_SLOT_INPUT (ADR 0008): the input channel's source, an input-kind module that reads the platform's input (its
 * process() input); with none, the input is heard as it comes. */
/* ADR 0009 (M5): JIM_SLOT_MIXER, a mixer between the multitrack and the master (it gets the multitrack's tracks; with
 * none they are summed as they come); JIM_SLOT_RECORDER, in place after the master's effects (it hears the master and
 * adds its playback); JIM_SLOT_CLOCK, the tempo's module (its clock_out sets the tempo; its process() makes the click,
 * added to every output before the recorder). */
typedef enum jim_slot {
    JIM_SLOT_SYNTH, JIM_SLOT_TAPE, JIM_SLOT_DRUM, JIM_SLOT_INPUT, JIM_SLOT_MIXER, JIM_SLOT_RECORDER, JIM_SLOT_CLOCK,
    JIM_SLOTS
} jim_slot;
void jim_os_set_module(jim_slot slot, const jim_module *module, void *state, uint32_t state_size, void *bulk,
                       uint32_t bulk_bytes);
void jim_os_audio(q31 *left, q31 *right, uint32_t frames);
/* Sound in (M3.15, E80): the platform hands over the input frames that line up with the next jim_os_audio call,
 * stereo Q31, before making it, from the same context (the audio interrupt on the unit); null when it has no
 * input. Kept for that one block: the input channel's source (JIM_SLOT_INPUT) gets it as its process() input. While
 * the mic key has the input on (tape.md T8), the input channel is heard with the others, so the tape records it. */
void jim_os_audio_in(const q31 *left, const q31 *right, uint32_t frames);

/* Issue #124: the platform's buffers for what a computer hears over USB audio, `pairs` stereo pairs (streams[2p] the
 * left, streams[2p + 1] the right); null or 0: none. Issue #125: each JIM_OS_USB_FRAMES long, a chunk (on the unit
 * they fit in L1): each chunk the core fills them with what the chosen module sends (jim_os_usb_out), silence where it
 * sends nothing, and hands them to jim_hal_usb_audio; while the master is chosen it hands the master and leaves them
 * alone. Set from the same context as jim_os_audio, before it. */
#define JIM_OS_USB_FRAMES 64u
void jim_os_audio_usb(q31 *const *streams, uint32_t pairs);
/* Issue #124: the stereo pairs the computer takes now (1 to the pairs given jim_os_audio_usb; it may change as the
 * computer chooses), from the next chunk on. Any context. */
void jim_os_audio_usb_taken(uint32_t pairs);

/*
 * The slot graph (ADR 0008, issue #36). Units: three channels (synth, drum, input), the tape, the
 * master. A channel's place 0 is its source (a jim_slot above), places 1..n its insert effects in order; the master's
 * place 0 is the master's (a JIM_MODULE_MASTER: mixer mode's T2, E300, E332; empty unless the owner
 * chooses one), its places 1..n its effects. Each block: every active channel (source, then its inserts), summed; the
 * tape and the mixer; the master's process(), if it has one; the master's effects; the recorder; the click (never recorded, E333).
 */
typedef enum jim_unit {
    JIM_UNIT_SYNTH, JIM_UNIT_DRUM, JIM_UNIT_INPUT, JIM_UNIT_TAPE, JIM_UNIT_MASTER,
    JIM_UNIT_MIXER, JIM_UNIT_RECORDER, JIM_UNIT_CLOCK, /* ADR 0009: each only its place 0 */
    JIM_UNITS
} jim_unit;
#define JIM_CHAIN_MAX 8u /* effects a channel or the master may hold (the CPU is the real limit) */
/* ADR 0009: the synth's and the drum's note effect (a sequencer, an arpeggiator), before the source: its notes() each
 * chunk, at their frames; it plays the source while on (jim_os_note_on). */
#define JIM_NOTE_PLACE (1u + JIM_CHAIN_MAX)
/* ADR 0020, section 3 (E283): the synth's and the drum's expression page (a JIM_MODULE_SYNTH_EXPRESSION, a
 * JIM_MODULE_DRUM_EXPRESSION): T2. No audio: only its events and its drawing. */
#define JIM_STYLE_PLACE (2u + JIM_CHAIN_MAX)
/* E357: the master's two send effects (the mixer key's T3 list, "fx send 1" and "fx send 2"), at the places a channel
 * gives its note effect and its expression, which the master has neither of. Each hears its send bus (the sends
 * service: jim/module.h) and returns into the mix before the master's own effects. */
#define JIM_SEND_PLACE JIM_NOTE_PLACE
/* ADR 0009: a channel's or the master's modulators (an LFO), each routed to one parameter. */
#define JIM_MODS_MAX 8u /* as effects (the owner, 2026-12-03) */
#define JIM_MOD_PLACE (3u + JIM_CHAIN_MAX)
#define JIM_PLACES (JIM_MOD_PLACE + JIM_MODS_MAX)
/* Memory for modules (docs/memory.md): `fast` (L1 on the unit) for the states process() reads, `slow` (SDRAM) for big
 * memory and the rest. The core keeps a share of each kind for a few roles (the multitrack, the channels' sources, the
 * mixer, the album's recorder: memory.h), carved from the regions given before the first module is put; every other
 * module shares the rest. Before jim_os_start. Either may be null. Starts the memory again: forgets regions given. */
void jim_os_memory(void *fast, uint32_t fast_bytes, void *slow, uint32_t slow_bytes); /* first, before any other jim_os_* */
/* Fast memory modules may use inside idle() (jim_module_config.idle_scratch, E101): on the unit, the screen's strip
 * buffer, which only drawing uses. Before any module is set. */
void jim_os_idle_scratch(void *p, uint32_t bytes);
/* A module the user may add (the effects browser). 0, or -1 if the catalogue is full. */
int jim_os_catalogue_add(const jim_module *module);
/* Adds `module` (an effect) at `place` (1..length+1) of a channel or the master, ready to sound at the next block;
 * 0, or -1 (and a log line saying why: full, no memory, not an effect, refused). */
int jim_os_insert(jim_unit unit, unsigned place, const jim_module *module);
/* Removes the effect at `place` (1..length); its memory is freed once the audio path has let go of it. 0 or -1. */
int jim_os_remove(jim_unit unit, unsigned place);
/* Moves the effect at `place` one step earlier (delta -1) or later (+1) in its chain, between blocks. 0 or -1. */
int jim_os_move(jim_unit unit, unsigned place, int delta);
/* ADR 0009, the host side of M5 (the Presets and Sampler lanes). Main loop only. */
#define JIM_OS_NO_VALUE (-1) /* in a values array: keep that parameter's shown value */
/* More regions of fast or big memory (the unit's other L1 banks; its 24 MB after the code), after jim_os_memory and
 * before the first module: no module is named, the core decides who uses them. */
void jim_os_memory_fast_more(void *fast, uint32_t bytes);
void jim_os_memory_big_more(void *big, uint32_t bytes);
/* The instruments a channel (JIM_UNIT_SYNTH, JIM_UNIT_DRUM) may hold; 0, or -1 if full or refused. */
int jim_os_instrument_add(jim_unit channel, const jim_module *module);
unsigned jim_os_instruments(jim_unit channel, const jim_module *const **list);
/* A channel's source at run time: its state (and bulk) from the arenas; init; the library's `sample` (null or "":
 * none) into bulk; load(state, data, bytes, version) if bytes (with a sample and no data: load(state, NULL,
 * sample_bytes, 0)); the values (q15; JIM_OS_NO_VALUE, or null: the module's initial ones); the old source's notes
 * stopped (JIM_EVENT_STOP) and its memory freed once the audio path has let go. 0, or -1 with the channel unchanged. */
int jim_os_set_source(jim_unit channel, const jim_module *module, const int16_t *values, const void *data,
                      uint32_t bytes, uint16_t version, const char *sample);
/* Any unit's place 0 (but the master's) works the same way: the input's, the mixer's, the recorder's, the clock's
 * (null: empty it; a synth or drum channel keeps its source). jim_os_put is it with nothing loaded, for any place a
 * module is put rather than inserted: a place 0, JIM_NOTE_PLACE, a modulator's place. */
int jim_os_put(jim_unit unit, unsigned place, const jim_module *module);
/* M7: MIDI from outside (USB MIDI): a message's status and two data bytes (0 for those a message doesn't have). Note
 * on and off, any channel, play what the keyboard plays (the instrument chosen last; through its note effect while
 * that's on), at the velocity sent; a note on with velocity 0 is a note off; control change 123 (all notes off) stops
 * every note MIDI started; a pitch bend bends that instrument (E313). Every message jim/module.h's midi service
 * carries (the channel messages, the clock, start, continue, stop, song position) is also left in its ring for the
 * modules that read it; the rest is ignored. Main loop. */
void jim_os_midi(uint8_t status, uint8_t data1, uint8_t data2);
/* Issue #73: the same, for a platform that caught the message when it arrived: `frame` is jim_os_midi_now()'s count
 * then, and what the midi service's readers see as the message's time (jim_os_midi stamps it with the count at the
 * call: a main-loop pass late or more, which a clock can't be). jim_os_midi_now: any context. */
void jim_os_midi_at(uint8_t status, uint8_t data1, uint8_t data2, uint32_t frame);
uint32_t jim_os_midi_now(void);
/* M7: MIDI for outside: the keyboard's notes as they're played (note on and off, channel 1), then what modules asked
 * to send (E313: the midi service; any channel message, the clock, start, continue, stop), oldest first, a message a
 * call: 1 and its three bytes (0 for those it doesn't have), or 0 when there's none. The platform sends them (USB
 * MIDI). Main loop. */
int jim_os_midi_out(uint8_t message[3]);
/* The note effect on or off (it starts on when put): off, it gets JIM_EVENT_STOP, its last notes reach the source,
 * and the keyboard plays the source again. 0, or -1 (none there). */
int jim_os_note_on(jim_unit channel, int on);
int jim_os_note_is_on(jim_unit channel);
/* A modulator's target (ADR 0009): modulator `mod` (0..JIM_MODS_MAX-1) of a channel or the master moves parameter
 * `param` of the module at (target, place) (-1: none). Its base is what that parameter's screen shows; each chunk the
 * modulator's offset is added and sent when it changed. Targets follow their places when a chain changes; a removed
 * target in the modulator's own unit is dropped. A target in another unit's place (the master's modulators aim at
 * the channels': issue #91) that is empty, or emptied, is kept as missing: no route meanwhile, its place held still
 * (saved as it is), and live again once a module arrives there. 0, or -1. */
int jim_os_route(jim_unit unit, unsigned mod, jim_unit target, unsigned place, int param);
/* 1 if modulator `mod`'s target is missing (its place in another unit empty: jim_os_route). */
int jim_os_route_missing(jim_unit unit, unsigned mod);
/* A live module's load() given `data` (copied) from the audio path between process() calls: only a module with
 * a multitrack or a mixer (jim_os_live_loadable: kept across restarts). 0, or -1 (not such a module, too big, or busy). */
#define JIM_STATE_LIVE_MAX 256u
int jim_os_load_live(jim_unit unit, unsigned place, const void *data, uint32_t bytes, uint16_t version);
/* E285: whether `m`'s load() may be given its live state (a multitrack's, a mixer's: jim/module.h,
 * JIM_MODULE_MULTITRACK). */
int jim_os_live_loadable(const struct jim_module *m);
/* A modulator's target as the main loop knows it (following the chain's changes): 0, or -1 if it has none. */
int jim_os_route_of(jim_unit unit, unsigned mod, jim_unit *target, unsigned *place, int *param);
/* The modulators' order in their list (T4): `order` gets (or, `set`, gives) each list row's modulator 0..7. */
void jim_os_mod_order(jim_unit unit, uint8_t order[JIM_MODS_MAX], int set);
/* A module put at a place already loaded (a modulator from a sound), as jim_os_set_source does a source. 0, or -1. */
int jim_os_put_loaded(jim_unit unit, unsigned place, const jim_module *module, const int16_t *values, const void *data,
                      uint32_t bytes, uint16_t version);
/* The synth channel's expression (T2; ADR 0020, section 3, E283): its settings as q15 (jim/module.h's
 * jim_expression_status; those the channel doesn't have 0) and, E292, its curve and tuning, read, or asked for whole
 * (the reducer applies it before the next chunk; until the state shows it, reading gives what was asked). Sounds
 * keep it (core/os/src/sound.c). Setting: every setting the channel has (JIM_EXPRESSION_SYNTH_SETTINGS), its curve and
 * its tuning. The drum channel has none of these: zeros, and setting it does nothing. */
void jim_os_voice_bank(jim_unit channel, int16_t out[JIM_EXPRESSION_MAX], jim_curve *curve, jim_tuning *tuning);
void jim_os_set_voice_bank(jim_unit channel, const int16_t *in, const jim_curve *curve, const jim_tuning *tuning);
/* The drum channel's expression (T2 in drum mode: the dynamic envelope, jim/dsp/drum_env.h): its four settings as
 * q15, read, or asked for whole, the same way. Sounds keep it (core/os/src/sound.c). */
void jim_os_drum_env(int16_t out[4]);
void jim_os_set_drum_env(const int16_t in[4]);
/* Fast memory modules may use inside process() (jim_module_config.audio_scratch): shared, not kept. Before any
 * module is set. */
void jim_os_audio_scratch(void *p, uint32_t bytes);
/* An effect added already loaded, as jim_os_set_source prepares a source. 0, or -1. */
int jim_os_insert_loaded(jim_unit unit, unsigned place, const jim_module *module, const int16_t *values,
                         const void *data, uint32_t bytes, uint16_t version, const char *sample);
/* A place's values set (q15; JIM_OS_NO_VALUE entries, endless and unnamed parameters left alone) and sent. */
void jim_os_set_values(jim_unit unit, unsigned place, const int16_t values[JIM_PARAM_COUNT]);
/* A place's big memory and its size, or null. */
const void *jim_os_slot_bulk(jim_unit unit, unsigned place, uint32_t *bytes);
/* The library sample loaded into a place, its path ("" none); whether what its module uses of bulk changed since (a recording):
 * then saving it writes a new sample (jim_samples_add) and tells the host its name with jim_os_slot_sample_saved. */
const char *jim_os_slot_sample(jim_unit unit, unsigned place);
int jim_os_slot_sample_changed(jim_unit unit, unsigned place);
void jim_os_slot_sample_saved(jim_unit unit, unsigned place, const char *name);
/* 1 if the effect at `place` is bypassed: over budget, its sound passes through (ADR 0008 stage 1). */
int jim_os_bypassed(jim_unit unit, unsigned place);
/* The player's on and off for an effect (places 1..length) or a modulator (white's click; the owner, 2026-12-03):
 * off, its process (a modulator's modulate) isn't called, so it costs nothing; an effect's sound passes through, a
 * modulator's target goes back to its base. The guard leaves it be; a module put or inserted starts on. 0, or -1. */
int jim_os_set_off(jim_unit unit, unsigned place, int off);
int jim_os_is_off(jim_unit unit, unsigned place);
/* How many effects a channel or the master holds, and the module at a place (0: a channel's source), or null. */
unsigned jim_os_chain_length(jim_unit unit);
const jim_module *jim_os_slot_module(jim_unit unit, unsigned place);
/* Issue #124: what a computer hears: the module at `place` of `unit`, lent the usb-out service's streams from the next
 * chunk on, or the master (unit JIM_UNITS). Main loop. 0, or -1 if the platform gave no buffers (nothing is sent). The
 * caller tells the platform (jim_hal_usb_out) and checks a module chosen is still the one placed. */
int jim_os_usb_out(jim_unit unit, unsigned place);
/* A slot's share of the audio time over the last second, per mille (0 where the platform has no cycle counter), and
 * all of them together. */
uint32_t jim_os_cpu(jim_unit unit, unsigned place);
uint32_t jim_os_cpu_total(void);
/* Whether the meters measure: 1 where the platform has a cycle counter, or while pretending. */
int jim_os_cpu_metered(void);
/* For a platform without a cycle counter (the simulator's "cpu" command): the total reads `per_mille` from now, as
 * if measured (the shell's meter, the guard's refusals); -1 measures again. */
void jim_os_cpu_pretend(int32_t per_mille);

/* Frames presented since start. */
uint32_t jim_os_frames(void);
/* 1 if a change waits for the next frame (the frame clock, E78), or a module has yet to handle an event (E90): the
 * screen doesn't show it yet. */
int jim_os_pending(void);
/* E146: a main-loop pass timed by stage: begun, each stage marked as it ends (its name kept, a string literal), and
 * ended: a pass over 20 ms is logged with its stages over 1 ms ("loop: long pass: ..."). Main loop. */
void jim_os_pass_begin(void);
void jim_os_pass_mark(const char *stage);
void jim_os_pass_end(void);
/* E306: the longest pass since the last call, logged with its stages over 1 ms ("loop: longest pass: us N, ..."):
 * the platform's report every 10 s. */
void jim_os_pass_report(void);

/* Module files (ADR 0018, jim/modfile.h): modules added while the OS runs. A module of an id already here (built in
 * or loaded) is replaced at the next block boundary, its places keeping their values and, where its state is the same
 * shape, their state; a loaded module unloaded puts back what it replaced. Nothing is kept across a restart but the
 * modules folder's .jmod files (the .jmod files in modules/), which load at start and whenever the drive's files change. Main loop
 * only. Each returns 0, or -1 and why (a short sentence, also logged and shown). */
struct jim_export;
/* Once, before jim_os_start: where module files' code and data go (on the unit within a CALL of the core: E215), the
 * names modules may import, and how to make written code visible to the processor (null: nothing to do). Without it,
 * module files are refused. */
void jim_os_module_setup(void *code, uint32_t bytes, const struct jim_export *exports, uint32_t count,
                         void (*code_written)(const void *p, uint32_t bytes));
/* A module file in memory (copied: `file` may go once this returns). `origin`: where it came from ("usb", "sim"). */
int jim_os_module_load(const void *file, uint32_t bytes, const char *origin, char *why, uint32_t max);
/* A module the platform has linked itself (the simulator's host libraries): `release(handle)` once it is let go. */
int jim_os_module_add(const jim_module *module, const char *origin, void *handle, void (*release)(void *handle),
                      char *why, uint32_t max);
/* The loaded module of `id` gone (what it replaced back); `why` is logged after its id. 0, or -1: none, or busy. */
int jim_os_module_unload(const char *id, const char *why);
/* What the last load or unload did, as a line (the developer's push reads it back). */
const char *jim_os_module_last(void);
/* The module of `id` in the lists or at a place, or null. */
const jim_module *jim_os_module_find(const char *id);
/* The simulator's module files (a host library inside: jim/modfile.h's JIM_MODFILE_MACHINE_HOST): `open` makes the
 * library's module ready from its bytes, with what releases it; null if it can't. Once, before jim_os_start. */
void jim_os_module_host(const jim_module *(*open)(const void *library, uint32_t bytes, void **handle,
                                                  void (**release)(void *handle)));

/* The bundled set (ADR 0018, section 5): the image's module files as one payload (tools/mkseed.py), kept by
 * the platform for as long as the OS runs, or null. On the first start of a new payload they are written into the
 * modules folder by the seed rules (the record: system/seeded); while a file there is byte for byte one of them it is
 * linked from this copy rather than read again. With no storage they are loaded into RAM. Once, before jim_os_start. */
void jim_os_module_payload(const void *payload, uint32_t bytes);
/* No platform names a module (ADR 0018, "The fixed places"): once the modules folder has been read and before the
 * saved setup comes back, each fixed place (a channel's source and expression page, the tape, the mixer, the clock,
 * the recorder, the input, the master module's) takes the module the saved setup names for it, or with none named (or
 * that one gone) the first of its kind's list, which is by name; one the owner emptied stays empty; the chains start
 * empty. */
/* The first reading of the modules folder (the seed, the defaults) done now rather than a step a main-loop pass: for a
 * platform whose storage is ready at once (the simulator). */
void jim_os_module_start_now(void);

/* Privileges (ADR 0019 as amended 2026-12-09, SAFETY.md S10). A module file runs isolated (user mode, its own
 * memory, a budget) unless its manifest declares `"privileged": true` (the .jmod header's request,
 * JIM_MODFILE_PRIVILEGED): then it runs as built-in code does. Declared is given, as a capability is (ADR 0020,
 * section 1): no grant, no question on the unit, no file of grants (E276). */
/* A capability by its manifest name ("storage"), or null: no such bit (JIM_MODFILE_CAP_*). */
const char *jim_os_capability_name(uint32_t bit);
/* E278: the real-time clock set to a date and a time of day, for the platform's own asker (`jimos clock set`, a
 * developer command the owner runs: SAFETY.md S5, S11). Checked as the time-set service's request is (a real date,
 * 2011-01-01 to 2099-09-18) and carried out the same way: it lands within about two seconds. 0: asked; -1: refused
 * (not such a date, or no clock here). Main loop. */
int jim_os_clock_set(uint32_t year, uint32_t month, uint32_t day, uint32_t hour, uint32_t minute, uint32_t second);
/* Whether the loaded module `m` runs with privileges (1), isolated (0), or isn't a loaded module (-1). */
int jim_os_module_privileged(const jim_module *m);
/* ADR 0020: the capabilities the loaded module `m` has: those its file's manifest declares (jim/modfile.h's
 * JIM_MODFILE_CAP_*; declared is given, section 1 as amended, E276); every one for a module that isn't a file (one the
 * platform linked in itself: a host test's). */
uint32_t jim_os_module_capabilities(const jim_module *m);
/* The capabilities the loaded module `m`'s manifest declares, for what the core itself decides by them (E281: a
 * source that declares "input" hears the platform's input). As jim_os_module_capabilities, but none for a module that
 * isn't a file and wasn't declared: the core does nothing unasked. */
uint32_t jim_os_module_declared(const jim_module *m);
/* A module the platform links in itself (a host test's, which has no file): what its module.json says, as a file's
 * header would (`requests`: JIM_MODFILE_CAP_*; the build writes each module's as
 * JIM_MANIFEST_<FOLDER> in the tests' jim/manifest.h). From then on it has those capabilities and no other. Up to 8; 0, or
 * -1 (full). Before the module is put anywhere. */
int jim_os_module_declare(const jim_module *m, uint32_t requests);
/* The version of the loaded module `m`'s file (major << 16 | minor << 8 | patch); 0 for one that isn't a file. */
uint32_t jim_os_module_version(const jim_module *m);
/* Issue #104: `m`'s version and where its file came from, as a line for its help ("version 1.2.0, from jimos.biz"),
 * from system/sources (its installer's line for this file: "ID VERSION CRC FROM", the CRC its header's), the seed
 * record, or how it was loaded. Empty for a module no file brought. Reads the storage: once, as help opens. */
void jim_os_module_origin(const jim_module *m, char *out, int max);



#endif
