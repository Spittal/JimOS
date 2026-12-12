/*
 * Module files (ADR 0018): a module built apart from the image, as a `.jmod`, loaded while the OS runs. Our own format,
 * written by tools/mkjmod.py from the module's Blackfin object:
 *
 *   header (JIM_MODFILE_HEADER bytes, little-endian; ADR 0016 section 2)
 *     0  "JMOD"                    32  bulk_size               72  relocations (file offset)   104 code bytes
 *     4  header version, 16 bits   36  bulk_min                76  their count                 108 rodata (block offset)
 *     6  header bytes, 16 bits     40  requests (below)        80  imports (file offset)       112 data (block offset)
 *     8  file bytes                44  state_version, 16 bits  84  their count                 116 bss (block offset)
 *    12  CRC-32 of bytes 16..end   46  machine, 16 bits       88  strings (file offset)       120 stacks (file offset)
 *    16  abi                       48  version (major.minor.patch, a byte each, from bit 16)
 *    20  kind                      52  image (file offset)     92  their bytes
 *    24  state_size                56  image bytes             96  id (strings offset)
 *    28  state_align               60  block bytes (image and the zeroed bss after it)
 *                                  64  block alignment         100 name (strings offset)
 *                                  68  the descriptor (block offset)                       124 padding (0)
 *   the image: code, read-only data, data (the block's first `image bytes`)
 *   relocations: 12 bytes each: where (block offset), type (JIM_RELOC_*), 0, target (an import's index, or
 *                JIM_RELOC_BASE: the block's own address), addend (signed)
 *   imports: a 32-bit strings offset each: the name, which must be in the core's export table (core/os/exports.def)
 *   strings: the id, the name and the imports' names, each ending in 0
 *   stacks: JIM_MODFILE_FIELDS 16-bit counts: the stack each callback takes with what it calls (0: none)
 *   requests (ADR 0019, ADR 0020): what the manifest declares, and how the file is laid out:
 *     bit 0 (JIM_MODFILE_PRIVILEGED): privileges ("privileged": true): the module runs as the core's own code does;
 *       without it, isolated.
 *     bit 1 (JIM_MODFILE_DATA_APART): its data and bss may be placed apart from its code (below).
 *     bits 2-7: 0 (a type's manifest settings would be bits here: tools/mkjmod.py's TYPES; no type has one).
 *     bits 8-31: the capabilities its manifest declares ("capabilities": [...]), a bit each (JIM_MODFILE_CAP_*): the
 *       services the core gives it. Declared is given; none is given undeclared (E276).
 *
 * The format's version (bytes 4-5, JIM_MODFILE_VERSION) says how the header is laid out AND how the structs the module
 * was compiled against are (jim/module.h's: the descriptor, the config, the services' states). Until JimOS 1.0.0 the
 * ABI number stays 1 while those may change (ADR 0007), so this is what tells a file built before a change from one
 * built after: it goes up with every such change, and a file of another version is refused ("a module file of another
 * format version"), never loaded as if it fitted. 2: the layout before 1.0.0's freeze (the requests at 40; the events,
 * the storage's codes and the states' fields as jim/module.h has them now).
 *
 * The machine (bytes 46-47): JIM_MODFILE_MACHINE_BLACKFIN, the layout above; or JIM_MODFILE_MACHINE_HOST, the
 * simulator's module file (tools/mkjmod.py host): the same header with abi, kind, version, id and name, and the image a
 * host library the platform opens (jim_os_module_host); no relocations, imports or stacks. Each platform refuses the
 * other's.
 *
 * The block is one piece of memory: its code runs where it lands, so on the unit it is placed where a built-in module's
 * code is (SDRAM through the instruction cache, within a CALL's reach of the core's L1 code: ADR 0013, E109). Every
 * call into the core is a direct CALL, patched at load time; nothing goes through a table on the audio path.
 *
 * Portable: the patching is byte arithmetic, tested on any host; only running the result needs a Blackfin.
 */
#ifndef JIM_MODFILE_H
#define JIM_MODFILE_H

#include <stdint.h>

#include "jim/module.h"

#define JIM_MODFILE_MAGIC 0x444F4D4Au /* "JMOD" as bytes */
#define JIM_MODFILE_VERSION 2u /* above: up with every change a module built before it can't fit */
#define JIM_MODFILE_HEADER 128u
#define JIM_MODFILE_RELOC 12u
#define JIM_MODFILE_DESCRIPTOR 272u /* sizeof(jim_module) in a file: the 32-bit target's (modfile.c asserts it) */
#define JIM_MODFILE_MAX (256u * 1024u) /* a file's bytes, at most */
#define JIM_MODFILE_HOST_MAX (4u << 20) /* a host module file's (the simulator's), at most */
#define JIM_MODFILE_MACHINE_BLACKFIN 0u
#define JIM_MODFILE_MACHINE_HOST 1u
/* The stack each of a PRIVILEGED module's callbacks may take with what it calls (ADR 0018), at most, in jim_module's
 * order of its function fields (JIM_MODFILE_FIELDS): what the built-in modules' deepest took when this was set (E215),
 * at least 128. A privileged module runs on the core's stack: tools/check_stack.py counts a module file taking exactly
 * these in every image, so one within them never takes the stack past what the image's check passed; mkjmod and the
 * loader refuse one over any of them. E303: background 256 (the tape's window, which asks the song of the core from
 * there; the image's worst case didn't move). An ISOLATED module isn't held to these (E331, below). */
#define JIM_MODFILE_FIELDS 18u /* init handle_event process draw animating idle save load bulk_used notes modulate
                                * controls background bulk_recording bulk_wanted setting visual show */
#define JIM_MODFILE_STACKS                                                                                            \
    { 136, 276, 400, 1288, 128, 1060, 128, 128, 128, 180, 128, 128, 256, 128, 128, 128, 1204, 152 }
/* E331 (the owner's decision 1, 2026-12-10: "limiting right now feels premature"): an ISOLATED module's callbacks run
 * on a user stack of their own (ADR 0019; platform/op1/src/isolate.c), with a guard page below it: running past its end
 * is a fault, which stops the module and nothing else. That stack is its only limit. A callback the audio path may make
 * (JIM_MODFILE_AUDIO_FIELDS: its bits in JIM_MODFILE_FIELDS' order) has the audio path's stack, every other the main
 * loop's; JIM_MODFILE_CALL_FRAME bytes at the top of either are the call's own (the callee's 12 bytes, 3 arguments).
 * mkjmod and the loader refuse a callback that needs more than its stack, and mkjmod warns near it. Where isolation
 * isn't on (no arena: never in a jimos-os image), an isolated module's calls are made directly, and the loader holds
 * it to JIM_MODFILE_STACKS as a privileged one. */
#define JIM_MODFILE_STACK_ISOLATED_AUDIO 1248u          /* the audio path's: its 4 KB context page less the exchange */
#define JIM_MODFILE_STACK_ISOLATED_MAIN (256u * 1024u) /* the main loop's: a quarter of the arena's MB 1 */
#define JIM_MODFILE_CALL_FRAME 24u
/* init handle_event process save load bulk_used notes modulate bulk_recording bulk_wanted */
#define JIM_MODFILE_AUDIO_FIELDS 0x67C7u
#define JIM_MODFILE_ID_MAX 64u

/* Relocation types: Blackfin's (GNU binutils' R_BFIN_*), as mkjmod writes them. A PC-relative reference inside the
 * block is resolved when the file is built; these are what depend on where the block lands or on the core. */
enum {
    JIM_RELOC_ABS32 = 1,  /* a 32-bit word: the address (R_BFIN_BYTE4_DATA: pointers in data) */
    JIM_RELOC_HI16 = 2,   /* a 16-bit immediate: the address's high half (R_BFIN_HUIMM16: "P0.H = x") */
    JIM_RELOC_LO16 = 3,   /* the low half (R_BFIN_LUIMM16: "P0.L = x") */
    JIM_RELOC_PCREL24 = 4 /* CALL or JUMP.L at `where` (the instruction's start): 24 bits of halfwords, +-16 MB */
};
#define JIM_RELOC_BASE 0xFFFFu
#define JIM_MODFILE_PRIVILEGED 0x1u /* the header's requests (offset 40): it runs privileged, not isolated */
/* E254: its data and bss (the block from data_at on) may be placed apart from its code and constants: mkjmod laid it
 * out so (the data 32-aligned, a gap before it, every reference on its symbol's side of data_at), so an offset of
 * data_at or more is the data's. jim_modfile_link_apart does it. */
#define JIM_MODFILE_DATA_APART 0x2u
/* ADR 0020's capabilities, the requests' bits 8-31 (tools/mkjmod.py's CAPABILITIES, in this order) */
#define JIM_MODFILE_CAP_LOG 0x100u   /* "log": the log service */
#define JIM_MODFILE_CAP_RADIO 0x200u /* "radio": the FM receiver */
#define JIM_MODFILE_CAP_POWER 0x400u /* "power": the battery and USB power, read only */
#define JIM_MODFILE_CAP_TIME 0x800u  /* "time": the date, the time of day, the time since start, read only */
#define JIM_MODFILE_CAP_INPUT 0x1000u /* "input": the input channel: route, gain, monitoring, level */
#define JIM_MODFILE_CAP_OUTPUT 0x2000u /* "output": the speaker, the jack, the volume, the master's level, read only */
#define JIM_MODFILE_CAP_TRANSPORT 0x4000u /* "transport": the tempo, the meter, the position, play and record */
#define JIM_MODFILE_CAP_SCREEN 0x8000u /* "screen": the screen's size, safe area and refresh, read only */
#define JIM_MODFILE_CAP_SYSTEM 0x10000u /* "system": JimOS's version, free memory, the module's own id */
#define JIM_MODFILE_CAP_SCREEN_SET 0x20000u /* "screen-set": setting the safe area, half the screen left at least */
#define JIM_MODFILE_CAP_MOTION 0x40000u /* "motion": the accelerometer, read only (E272) */
#define JIM_MODFILE_CAP_SAMPLES 0x80000u /* "samples": the sample library, read only (E272) */
#define JIM_MODFILE_CAP_STORAGE 0x100000u /* "storage": its own folder, data/<id>/, within the core's limits (E270) */
#define JIM_MODFILE_CAP_TIME_SET 0x200000u /* "time-set": setting the real-time clock (E278) */
#define JIM_MODFILE_CAP_TRACKS 0x400000u /* "tracks": the multitrack's tracks, a chunk at a time (E285) */
#define JIM_MODFILE_CAP_EXPRESSION 0x800000u /* "expression": its channel's expression, read and asked (E283) */
#define JIM_MODFILE_CAP_ALBUM 0x1000000u /* "album": a recorder's ring over a long recording (E285) */
#define JIM_MODFILE_CAP_MIDI 0x2000000u /* "midi": USB MIDI: what arrives, and messages out (E313) */
#define JIM_MODFILE_CAP_SENDS 0x4000000u /* "sends": the buses to the master's two send effects (E357) */
#define JIM_MODFILE_CAP_LEVELS 0x8000000u /* "levels": the live sound's and each tape track's level, read only (E356) */
#define JIM_MODFILE_CAPS 0xFFFFFF00u
/* Every capability a manifest declares is given (ADR 0020, section 1 as amended 2026-12-09; E276): none waits for the
 * owner. These are the ones that keep or change something on the unit, within the limits their services enforce: the
 * tools name them at install and the system service names them to a utility (`changes`), so the owner can see them. */
#define JIM_MODFILE_CAPS_CHANGING (JIM_MODFILE_CAP_SCREEN_SET | JIM_MODFILE_CAP_STORAGE | JIM_MODFILE_CAP_TIME_SET)

typedef struct jim_modfile_info {
    uint32_t file_bytes, abi, kind, state_size, state_align, bulk_size, bulk_min, version;
    uint16_t state_version, machine;
    uint32_t requests; /* JIM_MODFILE_PRIVILEGED, _DATA_APART and the JIM_MODFILE_CAP_* (bytes 40-43) */
    uint32_t stacks; /* file offset of the JIM_MODFILE_FIELDS stack counts */
    uint32_t image, image_bytes, block_bytes, block_align, descriptor;
    uint32_t relocs, reloc_count, imports, import_count, strings, strings_bytes;
    uint32_t code_bytes, rodata_at, data_at, bss_at;
    const char *id, *name; /* in the file */
    uint32_t crc;
} jim_modfile_info;

/* A name the core gives modules, and where it is (the platform's table, from core/os/exports.def), sorted by name. */
typedef struct jim_export {
    const char *name;
    const void *address;
} jim_export;

/* The table core/os/src/exports.c makes of core/os/exports.def (Blackfin images only: the platform hands it to
 * jim_os_module_setup). */
extern const jim_export jim_exports[];
extern const uint32_t jim_export_count;

/* Whether `file` is a module file this core can load: its structure, CRC, ABI and kind, and its code (jim_modfile_scan). Null, or why not (a short
 * sentence for the log and the screen). Fills `out` (its id and name point into `file`). */
const char *jim_modfile_check(const uint8_t *file, uint32_t bytes, jim_modfile_info *out);
/* E331: 1 if every callback's stack (the file's counts) fits what it runs on: `core` 1, the core's stack
 * (JIM_MODFILE_STACKS: a privileged module, or an isolated one where isolation isn't on); 0, its isolated user stack. */
int jim_modfile_stack_fits(const uint8_t *file, const jim_modfile_info *info, int core);
/* E250 (ADR 0019): the code's check, a first line in front of isolation: no instruction a module may not have (the
 * protected ones, the system registers, the caches', an address in the processor's registers), every jump inside the
 * module to an instruction of its own, every relocation on the field its kind patches and to the module or its export,
 * the sections in order. Null, or what is wrong and *at where (a block offset). jim_modfile_check runs it last and
 * answers with jim_modfile_refusal's words ("its code: RTI at +0x1a2": one buffer, main loop only). The manual's pages
 * and each opcode: modfile.c. */
const char *jim_modfile_scan(const uint8_t *file, const jim_modfile_info *info, uint32_t *at);
const char *jim_modfile_refusal(const char *what, uint32_t at);
/* A relocation against an export may name an address this far into it, at most (a data export's field). */
#define JIM_MODCHECK_IMPORT_ADDEND 0x10000u
/* The image placed at `block` (block_bytes, aligned to block_align), its bss zeroed, every import found in `exports`
 * and every relocation applied, then the descriptor checked against the header: null and *module, or why not. The
 * caller makes the code visible to the processor (the instruction cache) before anything calls it. */
const char *jim_modfile_link(const uint8_t *file, const jim_modfile_info *info, void *block, const jim_export *exports,
                             uint32_t count, const jim_module **module);
/* E254: the same, with its data and bss (block_bytes - data_at bytes, from data_at on) in `data` (32-aligned) instead
 * of the block's end: only for a file with JIM_MODFILE_DATA_APART. `data` null: as jim_modfile_link. */
const char *jim_modfile_link_apart(const uint8_t *file, const jim_modfile_info *info, void *block, void *data,
                                   const jim_export *exports, uint32_t count, const jim_module **module);
/* CRC-32 (IEEE 802.3, zlib's) of `bytes` at `p`, as the file's header keeps it (of bytes 16 to the end). */
uint32_t jim_modfile_crc32(const void *p, uint32_t bytes);
/* The folder of the modules folder a kind's files go in ("synth", "effect"...), or null. */
const char *jim_modfile_folder(uint32_t kind);

#endif
