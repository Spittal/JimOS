// A module file (.jmod) read and checked as the unit's loader checks it (ADR 0022: the registry checks every upload).
// A port of core/os/src/modfile.c's jim_modfile_check and jim_modfile_scan, in the same order and with the same
// words, so a file the registry takes is one the unit takes; scripts/registry.test.mjs holds the two to each other
// (jimos-modcheck, the C check, over every built module file and the deliberately bad ones) and to tools/mkjmod.py's
// reading of the header. Then what the registry adds: a Blackfin file only, every import in the core's export table.
// The format: core/os/include/jim/modfile.h. Plain TypeScript (erasable syntax), so Node runs it in the tests as is.
import tables from "../generated/registry.json" with { type: "json" };

const F = tables.file;
const MACHINE_HOST = 1;
const RELOC_ABS32 = 1, RELOC_PCREL24 = 4, RELOC_HI16 = 2, RELOC_LO16 = 3, RELOC_BASE = 0xffff;
const KIND_FIRST = 1, KIND_LAST = 14; // jim_module_kind's JIM_MODULE_SYNTH and JIM_MODULE_MASTER
const HOST_MAX = 4 << 20;
const EXPORTS = new Set(tables.exports);
const CAPABILITIES = Object.entries(tables.capabilities) as Array<[string, { bit: number; what: string; changing: boolean }]>;

export interface Jmod {
  id: string;
  name: string;
  version: string;
  versionKey: number; // the header's word: major << 16 | minor << 8 | patch, for ordering
  kind: string;
  abi: number;
  bytes: number;
  crc: string; // 8 hex digits, as the unit's module list and mkjmod show it
  requests: number;
  privileged: boolean;
  capabilities: string[];
  changing: string[];
  imports: string[];
  stateSize: number;
  bulkSize: number;
  bulkMin: number;
  block: number;
  code: number;
}

export class Refused extends Error {}

const u16 = (b: Uint8Array, at: number) => b[at] | (b[at + 1] << 8);
const u32 = (b: Uint8Array, at: number) => (b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (b[at + 3] << 24)) >>> 0;
const i32 = (b: Uint8Array, at: number) => u32(b, at) | 0;
const sext = (v: number, bits: number) => (v & (1 << (bits - 1)) ? v - (1 << bits) : v);
/** [at, at + n) inside [0, size) */
const inside = (at: number, n: number, size: number) => at <= size && n <= size - at;

let crcTable: Uint32Array | undefined;
export function crc32(data: Uint8Array): number {
  if (!crcTable) {
    crcTable = new Uint32Array(256);
    for (let i = 0; i < 256; i++) {
      let c = i;
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
      crcTable[i] = c >>> 0;
    }
  }
  let c = 0xffffffff;
  for (let i = 0; i < data.length; i++) c = crcTable[(c ^ data[i]) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

interface Info {
  machine: number; abi: number; kind: number; stateSize: number; bulkSize: number; bulkMin: number; version: number;
  requests: number; stacks: number; image: number; imageBytes: number; blockBytes: number; blockAlign: number;
  descriptor: number; relocs: number; relocCount: number; imports: number; importCount: number; strings: number;
  stringsBytes: number; codeBytes: number; rodataAt: number; dataAt: number; bssAt: number; crc: number;
}

const decoder = new TextDecoder("utf-8", { fatal: true });

/** string_at: a 0-terminated string of 1 to `max` characters at `at` of the strings, or null. */
function stringAt(file: Uint8Array, f: Info, at: number, max: number): string | null {
  if (at >= f.stringsBytes) return null;
  for (let n = 0; at + n < f.stringsBytes && n <= max; n++) {
    if (file[f.strings + at + n] === 0) {
      if (!n) return null;
      try {
        return decoder.decode(file.subarray(f.strings + at, f.strings + at + n));
      } catch {
        return null;
      }
    }
  }
  return null;
}

/** jim_modfile_check: null if the unit would load it, else the loader's words. */
export function check(file: Uint8Array): { why: string | null; info?: Info; id?: string; name?: string } {
  const bytes = file.length;
  if (bytes < F.header || u32(file, 0) !== F.magic) return { why: "not a module file" };
  if (u16(file, 4) !== F.version || u16(file, 6) !== F.header) return { why: "a module file of another format version" };
  const machine = u16(file, 46);
  if (u32(file, 8) !== bytes || bytes > (machine === MACHINE_HOST ? HOST_MAX : F.max)) {
    return { why: "the file is cut short or too big" };
  }
  if (machine > MACHINE_HOST) return { why: "built for a machine this JimOS doesn't know" };
  const crc = u32(file, 12);
  if (crc32(file.subarray(16)) !== crc) return { why: "the file is damaged (its CRC doesn't match)" };
  const f: Info = {
    machine, crc, abi: u32(file, 16), kind: u32(file, 20), stateSize: u32(file, 24), bulkSize: u32(file, 32),
    bulkMin: u32(file, 36), version: u32(file, 48), image: u32(file, 52), imageBytes: u32(file, 56),
    blockBytes: u32(file, 60), blockAlign: u32(file, 64), descriptor: u32(file, 68), relocs: u32(file, 72),
    relocCount: u32(file, 76), imports: u32(file, 80), importCount: u32(file, 84), strings: u32(file, 88),
    stringsBytes: u32(file, 92), codeBytes: u32(file, 104), rodataAt: u32(file, 108), dataAt: u32(file, 112),
    bssAt: u32(file, 116), requests: u32(file, 40), stacks: u32(file, 120),
  };
  if (f.abi !== F.abi) return { why: "built for another JimOS (its module ABI): rebuild it" };
  if (f.kind < KIND_FIRST || f.kind > KIND_LAST) return { why: "a kind of module this JimOS doesn't know" };
  if (machine === MACHINE_HOST) {
    const id = inside(f.strings, f.stringsBytes, bytes) ? stringAt(file, f, u32(file, 96), F.idMax) : null;
    const name = id ? stringAt(file, f, u32(file, 100), F.nameMax) : null;
    const why = !inside(f.image, f.imageBytes, bytes) ? "the file's layout is broken" : !id || !name ? "no id, or no name" : null;
    return { why, info: f, id: id ?? undefined, name: name ?? undefined };
  }
  const align = f.blockAlign;
  if (!inside(f.image, f.imageBytes, bytes) || f.imageBytes > f.blockBytes || !align || (align & (align - 1)) ||
    align > 32 || !inside(f.descriptor, F.descriptor, f.imageBytes) || (f.descriptor & 3) ||
    f.relocCount > Math.floor(bytes / F.reloc) || !inside(f.relocs, f.relocCount * F.reloc, bytes) ||
    f.importCount > Math.floor(bytes / 4) || !inside(f.imports, f.importCount * 4, bytes) ||
    !inside(f.strings, f.stringsBytes, bytes)) {
    return { why: "the file's layout is broken" };
  }
  if (!inside(f.stacks, 2 * F.fields, bytes)) return { why: "the file's layout is broken" };
  if (!stackFits(file, f, (f.requests & F.privileged) !== 0)) return { why: "it needs more stack than a module may have" };
  const id = stringAt(file, f, u32(file, 96), F.idMax);
  const name = stringAt(file, f, u32(file, 100), F.nameMax);
  if (!id || !name) return { why: "no id, or no name" };
  for (let i = 0; i < f.importCount; i++) {
    if (!stringAt(file, f, u32(file, f.imports + 4 * i), F.idMax)) return { why: "an import's name is broken" };
  }
  for (let i = 0; i < f.relocCount; i++) {
    const r = f.relocs + F.reloc * i;
    const where = u32(file, r), type = file[r + 4], target = u16(file, r + 6);
    const width = type === RELOC_ABS32 || type === RELOC_PCREL24 ? 4 : 2;
    if (type < RELOC_ABS32 || type > RELOC_PCREL24 || !inside(where, width, f.imageBytes) || (where & 1) ||
      (target !== RELOC_BASE && target >= f.importCount)) {
      return { why: "a relocation is broken" };
    }
  }
  if ((f.requests & F.dataApart) && (f.dataAt & 31)) return { why: "its data can't be placed apart as its header says" };
  const bad = scan(file, f);
  if (bad) return { why: `its code: ${bad.what} at +0x${bad.at.toString(16)}`, info: f, id, name };
  return { why: null, info: f, id, name };
}

/** jim_modfile_stack_fits */
function stackFits(file: Uint8Array, f: Info, core: boolean): boolean {
  for (let i = 0; i < F.fields; i++) {
    const own = (F.audioFields >> i) & 1 ? F.stackAudio : F.stackMain;
    if (u16(file, f.stacks + 2 * i) > (core ? F.stacks[i] : own - F.callFrame)) return false;
  }
  return true;
}

const LIST: Array<[number, number, string]> = [
  [0xffff, 0x0011, "RTI"], [0xffff, 0x0012, "RTX"], [0xffff, 0x0013, "RTN"], [0xffff, 0x0014, "RTE"],
  [0xffff, 0x0020, "IDLE"], [0xffff, 0x0023, "CSYNC"], [0xffff, 0x0024, "SSYNC"], [0xffff, 0x0025, "EMUEXCPT"],
  [0xffff, 0x002f, "ABORT"], [0xfff8, 0x0030, "CLI"], [0xfff8, 0x0040, "STI"], [0xfff0, 0x0090, "RAISE"],
  [0xfff0, 0x00a0, "EXCPT"], [0xfff8, 0x00b0, "TESTSET"], [0xffd8, 0x0248, "FLUSHINV"], [0xffd8, 0x0250, "FLUSH"],
  [0xffd8, 0x0258, "IFLUSH"],
];

/** forbidden: the instruction's name if a module may not run it (the PRM's Appendix C; modfile.c says where). */
function forbidden(w0: number, w1: number, relocated: boolean): string | null {
  if (w0 < 0xc000) {
    if (w0 < 0x0300) {
      for (const [mask, value, what] of LIST) if ((w0 & mask) === value) return what;
      if ((w0 & 0xff80) === 0x0100 && ((w0 >> 3) & 7) === 7) return "a push or pop of a system register";
    } else if ((w0 & 0xf000) === 0x3000 && (((w0 >> 9) & 7) === 7 || ((w0 >> 6) & 7) === 7)) {
      return "a move of a system register";
    }
    return null;
  }
  if ((w0 & 0xffe0) === 0xe140 && !relocated && w1 >= 0xffc0) {
    const group = (w0 >> 3) & 3, reg = w0 & 7;
    if (group === 1 || (group >= 2 && reg < 4)) return "an address in the processor's registers";
  }
  return null;
}

/** Where a PC-relative jump, call or loop set-up at `pc` goes. */
function targets(pc: number, w0: number, w1: number): number[] {
  if ((w0 & 0xf000) === 0x1000) return [pc + 2 * sext(w0 & 0x3ff, 10)];
  if ((w0 & 0xf000) === 0x2000) return [pc + 2 * sext(w0 & 0xfff, 12)];
  if ((w0 & 0xfe00) === 0xe200) return [pc + 2 * sext(((w0 & 0xff) << 16) | w1, 24)];
  if ((w0 & 0xff80) === 0xe080) return [pc + 2 * (w0 & 0xf), pc + 2 * (w1 & 0x3ff)];
  return [];
}

/** jim_modfile_scan: the code and its relocations (E250). */
function scan(file: Uint8Array, f: Info): { what: string; at: number } | null {
  const code = f.image, end = f.codeBytes;
  const fail = (what: string, at: number) => ({ what, at });
  if ((end & 1) || end > f.rodataAt || f.rodataAt > f.dataAt || f.dataAt > f.imageBytes || f.imageBytes > f.bssAt ||
    f.bssAt > f.blockBytes || f.descriptor < f.rodataAt) {
    return fail("sections that don't fit together", 0);
  }
  const reloc = (i: number) => {
    const r = f.relocs + F.reloc * i;
    return { where: u32(file, r), type: file[r + 4], target: u16(file, r + 6), addend: i32(file, r + 8) };
  };
  let lastEnd = 0;
  for (let i = 0; i < f.relocCount; i++) {
    const r = reloc(i);
    const width = r.type === RELOC_ABS32 || r.type === RELOC_PCREL24 ? 4 : 2;
    if (r.where < lastEnd || (r.where & 1) || r.where > f.imageBytes || width > f.imageBytes - r.where) {
      return fail("a relocation out of order or out of the file", r.where);
    }
    lastEnd = r.where + width;
    if (r.type === RELOC_PCREL24) {
      if (r.target === RELOC_BASE || r.addend !== 0) return fail("a call's relocation that isn't a core function's", r.where);
    } else if (r.target === RELOC_BASE) {
      if (r.addend < 0 || r.addend > f.blockBytes) return fail("a relocation to an address outside the module", r.where);
    } else if (r.addend < 0 || r.addend >= F.importAddend) {
      return fail("a relocation far outside the export it names", r.where);
    }
    if (r.type === RELOC_ABS32) {
      if (r.where < f.rodataAt || (r.where & 3)) return fail("a data relocation in the code", r.where);
    } else if (r.where >= end) {
      return fail("a code relocation in the data", r.where);
    }
  }
  const starts = new Uint8Array((end >> 1) + 1); // 1 where an instruction starts (the C keeps it as bits)
  let next = 0, parallel = 0;
  for (let pc = 0; pc < end;) {
    const w0 = u16(file, code + pc);
    const n = w0 < 0xc000 ? 2 : 4;
    if (n === 4 && pc + 4 > end) return fail("an instruction cut short", pc);
    if (parallel && n !== 2) return fail("a parallel instruction's part that isn't 16 bits", pc);
    const w1 = n === 4 ? u16(file, code + pc + 2) : 0;
    let imm = false;
    while (next < f.relocCount) {
      const r = reloc(next);
      if (r.where >= pc + n) break;
      if (n === 2) return fail("a relocation that isn't on an instruction's field", pc);
      if (r.where === pc) {
        if (r.type !== RELOC_PCREL24 || (w0 & 0xfe00) !== 0xe200) return fail("a relocation that isn't on a call or a jump", pc);
      } else {
        if (!((r.type === RELOC_HI16 && (w0 & 0xffe0) === 0xe140) || (r.type === RELOC_LO16 && (w0 & 0xffe0) === 0xe100))) {
          return fail("a relocation that isn't on a register's half", pc);
        }
        imm = true;
      }
      next++;
    }
    const what = forbidden(w0, w1, imm);
    if (what) return fail(what, pc);
    if (!parallel) starts[pc >> 1] = 1;
    parallel = n === 4 && (w0 & 0xf800) === 0xc800 ? 2 : parallel ? parallel - 1 : 0;
    pc += n;
  }
  if (parallel) return fail("a parallel instruction cut short", end);
  next = 0;
  for (let pc = 0; pc < end;) {
    const w0 = u16(file, code + pc);
    const n = w0 < 0xc000 ? 2 : 4;
    const w1 = n === 4 ? u16(file, code + pc + 2) : 0;
    let relocated = false;
    while (next < f.relocCount && reloc(next).where < pc + n) {
      relocated ||= reloc(next).where === pc;
      next++;
    }
    for (const to of relocated ? [] : targets(pc, w0, w1)) {
      if (to < 0 || to >= end || !starts[to >> 1]) {
        return fail("a jump, call or loop to outside its code or into an instruction", pc);
      }
    }
    pc += n;
  }
  return null;
}

/** The file as the registry takes it: the loader's check, a Blackfin file, every import the core's. Throws Refused. */
export function readJmod(file: Uint8Array): Jmod {
  const { why, info: f, id, name } = check(file);
  if (why || !f || !id || !name) throw new Refused(why ?? "not a module file");
  if (f.machine === MACHINE_HOST) throw new Refused("the simulator's module file (machine 1): a registry serves the unit's files only");
  const imports = Array.from({ length: f.importCount }, (_, i) => stringAt(file, f, u32(file, f.imports + 4 * i), F.idMax)!);
  const unknown = imports.filter((n) => !EXPORTS.has(n));
  if (unknown.length) throw new Refused(`imports what the core doesn't export: ${unknown.join(", ")}`);
  const known = CAPABILITIES.reduce((m, [, c]) => m | c.bit, F.privileged | F.dataApart);
  if ((f.requests & ~known) >>> 0) throw new Refused(`asks for what this JimOS doesn't know (requests 0x${(f.requests >>> 0).toString(16)})`);
  const capabilities = CAPABILITIES.filter(([, c]) => f.requests & c.bit).map(([n]) => n);
  return {
    id, name, kind: (tables.kinds as Record<string, string>)[String(f.kind)], abi: f.abi, bytes: file.length,
    version: `${f.version >>> 16}.${(f.version >>> 8) & 255}.${f.version & 255}`, versionKey: f.version >>> 0,
    crc: f.crc.toString(16).padStart(8, "0"), requests: f.requests >>> 0, privileged: (f.requests & F.privileged) !== 0,
    capabilities, changing: capabilities.filter((c) => tables.capabilities[c as keyof typeof tables.capabilities].changing),
    imports, stateSize: f.stateSize, bulkSize: f.bulkSize, bulkMin: f.bulkMin, block: f.blockBytes, code: f.codeBytes,
  };
}
