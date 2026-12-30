// A running JimOS on the unit, from the browser (ADR 0022's device page; SAFETY.md S5's developer commands, the same
// ones `jimos` uses: nothing else). Every exchange is a vendor control transfer to the device, at most 64 bytes, so
// WebUSB reaches it with no interface claimed. A port of tools/jimos.py's Store and tools/jimos_module_loader.py's
// push; the numbers are platform/op1/src/store_usb.h's, ramrun.h's and os_main.c's.
//
// Plain TypeScript over any WebUSB USBDevice (Chrome's, or node-usb's WebUSB for the tests against a unit).

export const VENDOR_ID = 0x1209, PRODUCT_ID = 0x0001; // pid.codes' test id, JimOS's until it has its own
export const FILTERS = [{ vendorId: VENDOR_ID, productId: PRODUCT_ID }];

const REPLY = 64, CHUNK = 56;
const STORE_IN = 9, STORE_PATH = 10, STORE_COMMAND = 11, STORE_DATA = 12, STATUS_AT = 0xffffffff;
const LIST = 1, READ = 2, WRITE = 3, END = 4, REMOVE = 5, ABORT = 6;
const CHUNK_REQUEST = 4, MODULE_REQUEST = 15, MODULE_VALUE = 0x7e57;
const SCREEN_REQUEST = 7, SCREEN_SIZE = 0xffffffff;
/** TE-BOOT's two files: the unit never writes or removes them, and the page never offers to. */
export const PROTECTED = ["OP1_vdk.ldr", "samsung.dat"];

export interface Entry { name: string; size: number; dir: boolean }
export interface Status { result: number; view: number; taken: number; flags: number; total: number; free: number; bad: number; reserve: number }
export interface Installed { file: string; size: number; id: string; name: string; version: string; kind: string; crc: string; privileged: boolean; capabilities: string[] }

export class Refused extends Error {}

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));
const SOURCES = "system/sources"; // issue #104: written by installers, read by a module's help on the unit
const SOURCES_HEAD = "# where each module file in modules/ came from, by its installer: id, version, CRC, from (issue #104)\n";
const u32 = (b: Uint8Array, at: number) => (b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (b[at + 3] << 24)) >>> 0;
const le32 = (v: number) => [v & 255, (v >>> 8) & 255, (v >>> 16) & 255, (v >>> 24) & 255];

let table: Uint32Array | undefined;
export function crc32(data: Uint8Array): number {
  if (!table) {
    table = new Uint32Array(256);
    for (let i = 0; i < 256; i++) {
      let c = i;
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
      table[i] = c >>> 0;
    }
  }
  let c = 0xffffffff;
  for (let i = 0; i < data.length; i++) c = table[(c ^ data[i]) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

const KINDS: Record<number, string> = { 1: "synth", 2: "effect", 3: "input", 4: "multitrack", 5: "note", 6: "modulator",
  7: "mixer", 8: "recorder", 9: "clock", 10: "utility", 11: "drum", 12: "synth-expression", 13: "drum-expression", 14: "master" };
const CAPS = ["log", "radio", "power", "time", "input", "output", "transport", "screen", "system", "screen-set", "motion",
  "samples", "storage", "time-set", "tracks", "expression", "album", "midi", "sends", "levels", "usb-out", "history"]; // bit 8 up, mkjmod's order

/** One unit, its transfers one at a time (a page may ask for several things at once). */
export class Unit {
  device: USBDevice;
  private queue: Promise<unknown> = Promise.resolve();

  constructor(device: USBDevice) {
    this.device = device;
  }

  /** Open it (configuration 1). Nothing is claimed: the vendor requests go to the device. */
  async open(): Promise<void> {
    if (!this.device.opened) await this.device.open();
    if (!this.device.configuration) await this.device.selectConfiguration(1);
  }

  async close(): Promise<void> {
    await this.queue.catch(() => {});
    if (this.device.opened) await this.device.close().catch(() => {});
  }

  /** Run `work` when the transfers before it are done. */
  private serial<T>(work: () => Promise<T>): Promise<T> {
    const next = this.queue.then(work, work);
    this.queue = next.catch(() => {});
    return next;
  }

  private async rawRead(request: number, at: number, length = REPLY): Promise<Uint8Array> {
    const r = await this.device.controlTransferIn({ requestType: "vendor", recipient: "device", request,
      value: at & 0xffff, index: at >>> 16 }, length);
    if (r.status !== "ok" || !r.data) throw new Refused(`request ${request}: ${r.status}`);
    return new Uint8Array(r.data.buffer, r.data.byteOffset, r.data.byteLength).slice();
  }

  /** A developer command: true if taken, false if the unit refused it (a stall). */
  private async rawSend(request: number, value: number, index: number, data: Uint8Array = new Uint8Array(0)): Promise<boolean> {
    try {
      const r = await this.device.controlTransferOut({ requestType: "vendor", recipient: "device", request, value, index },
        data as Uint8Array<ArrayBuffer>);
      return r.status === "ok";
    } catch (e) {
      if (/stall|pipe/i.test(String(e))) return false; // node-usb throws where Chrome says "stall"
      throw e;
    }
  }

  read(request: number, at: number): Promise<Uint8Array> {
    return this.serial(() => this.rawRead(request, at));
  }

  // ---- the storage (store_usb.h) ----

  private async status(): Promise<Status> {
    const r = await this.rawRead(STORE_IN, STATUS_AT);
    if (r.length !== 32) throw new Error("an odd storage status: is this JimOS with its storage?");
    const w = Array.from({ length: 8 }, (_, i) => u32(r, i * 4));
    return { result: w[0] | 0, view: w[1], taken: w[2], flags: w[3], total: w[4], free: w[5], bad: w[6], reserve: w[7] };
  }

  storage(): Promise<Status> {
    return this.serial(() => this.status());
  }

  /** The path, then a command on it: 0, or the refusal (-1 none or refused, -2 not ready, -3 busy). */
  private async command(path: string, what: number, data: Uint8Array = new Uint8Array(0)): Promise<number> {
    const raw = new TextEncoder().encode(path.replace(/^\/+|\/+$/g, ""));
    if (raw.length > 255) throw new Refused("a path of at most 255 bytes");
    for (let at = 0; at < Math.max(raw.length, 1); at += CHUNK) {
      if (!(await this.rawSend(STORE_PATH, at & 0xffff, at >>> 16, raw.subarray(at, at + CHUNK)))) return -1;
    }
    if (await this.rawSend(STORE_COMMAND, what, 0, data)) return 0;
    return (await this.status()).result || -1;
  }

  private async view(from: number, length: number): Promise<Uint8Array> {
    const out = new Uint8Array(length);
    let at = 0;
    while (at < length) {
      const part = await this.rawRead(STORE_IN, from + at);
      if (!part.length) break;
      out.set(part.subarray(0, length - at), at);
      at += part.length;
    }
    return out.subarray(0, at);
  }

  /** A directory's entries, folders first, then by name. */
  list(path: string): Promise<Entry[]> {
    return this.serial(async () => {
      let r = -2;
      for (let i = 0; i < 100 && r === -2; i++) {
        r = await this.command(path, LIST);
        if (r === -2) await sleep(200); // the storage mounting
      }
      if (r) throw new Refused(`${path || "/"}: refused (${r})`);
      const data = await this.view(0, (await this.status()).view);
      const entries: Entry[] = [];
      for (let at = 0; at + 6 <= data.length;) {
        const n = data[at + 5];
        entries.push({ dir: data[at] !== 0, size: u32(data, at + 1), name: new TextDecoder().decode(data.subarray(at + 6, at + 6 + n)) });
        at += 6 + n;
      }
      return entries.sort((a, b) => Number(b.dir) - Number(a.dir) || a.name.localeCompare(b.name));
    });
  }

  /** A whole file. */
  pull(path: string, progress?: (done: number, of: number) => void): Promise<Uint8Array> {
    return this.serial(async () => {
      if (await this.command(path, READ)) throw new Refused(`${path}: no such file`);
      const size = (await this.status()).view;
      const out = new Uint8Array(size);
      for (let at = 0; at < size;) {
        const part = await this.rawRead(STORE_IN, at);
        if (!part.length) throw new Error(`${path}: cut short at ${at} of ${size} bytes`);
        out.set(part.subarray(0, size - at), at);
        at += part.length;
        if (progress && (at % 4096 < REPLY || at >= size)) progress(Math.min(at, size), size);
      }
      return out;
    });
  }

  /** A file written whole: the old one stays unless all of it arrived with its CRC. */
  push(path: string, body: Uint8Array, progress?: (done: number, of: number) => void): Promise<void> {
    return this.serial(async () => {
      if (await this.command(path, WRITE, new Uint8Array([...le32(body.length), ...le32(crc32(body))]))) {
        throw new Refused(`${path}: refused (a protected file, a bad name, no room, or busy)`);
      }
      let at = 0, waits = 0;
      while (at < body.length) {
        if (await this.rawSend(STORE_DATA, at & 0xffff, at >>> 16, body.subarray(at, at + CHUNK))) {
          at = Math.min(at + CHUNK, body.length);
          if (progress && (at % 2048 < CHUNK || at >= body.length)) progress(at, body.length);
          continue;
        }
        const now = await this.status(); // its queue full: it says what it took; on from there
        if (now.result !== -3 || !(now.flags & 4) || waits > 3000) {
          await this.rawSend(STORE_COMMAND, ABORT, 0);
          throw new Refused(`${path}: refused at byte ${at} (no room?)`);
        }
        at = now.taken;
        waits++;
        await sleep(10);
      }
      if (!(await this.rawSend(STORE_COMMAND, END, 0))) throw new Refused(`${path}: refused at its end (the CRC)`);
      const deadline = Date.now() + 600_000;
      while (Date.now() < deadline) {
        const now = await this.status();
        if (!(now.flags & 2)) {
          if (now.result) throw new Refused(`${path}: not written (${now.result})`);
          return;
        }
        await sleep(50);
      }
      throw new Error(`${path}: not written within 10 minutes`);
    });
  }

  /** A file, or an empty folder. */
  remove(path: string): Promise<void> {
    return this.serial(async () => {
      if (await this.command(path, REMOVE)) throw new Refused(`${path}: refused (protected, or a folder not empty)`);
    });
  }

  // ---- modules ----

  /** The module files in modules/, each read only as far as its header and names (a few transfers each). */
  modules(): Promise<Installed[]> {
    return this.list("modules").then((entries) => this.serial(async () => {
      const out: Installed[] = [];
      for (const e of entries) {
        if (e.dir || !e.name.endsWith(".jmod")) continue;
        const file = `modules/${e.name}`;
        if (await this.command(file, READ)) continue;
        const head = await this.view(0, 128);
        if (head.length < 128 || u32(head, 0) !== 0x444f4d4a) continue;
        const strings = u32(head, 88);
        const text = async (at: number) => {
          const b = await this.view(strings + at, 64);
          const end = b.indexOf(0);
          return new TextDecoder().decode(b.subarray(0, end < 0 ? b.length : end));
        };
        const requests = u32(head, 40), version = u32(head, 48);
        out.push({ file, size: e.size, id: await text(u32(head, 96)), name: await text(u32(head, 100)),
          version: `${version >>> 16}.${(version >>> 8) & 255}.${version & 255}`, kind: KINDS[u32(head, 20)] ?? "unknown",
          crc: u32(head, 12).toString(16).padStart(8, "0"), privileged: (requests & 1) !== 0,
          capabilities: CAPS.filter((_, i) => requests & (0x100 << i)) });
      }
      return out;
    }));
  }

  /** Into the modules folder: it loads now, and at every start. `from`: where it came from, as the module's help on
   * the unit says it (system/sources, issue #104): this registry's name. */
  async install(id: string, jmod: Uint8Array, progress?: (done: number, of: number) => void,
                from = location.hostname): Promise<void> {
    if (!/^[a-z0-9][a-z0-9._-]*$/.test(id)) throw new Refused("an odd id");
    await this.push(`modules/${id}.jmod`, jmod, progress);
    const version = u32(jmod, 48);
    await this.noteSource(id, `${id} ${version >>> 16}.${(version >>> 8) & 255}.${version & 255} ` +
      `${u32(jmod, 12).toString(16).padStart(8, "0")} ${from.replace(/[^ -~]/g, "")}`);
  }

  /** system/sources (issue #104) with `id`'s line replaced by `line` (null: taken out), every other kept: what a
   * module's help on the unit says of where its file came from, checked there against the file's CRC. A failure is
   * passed over: the module is installed (or removed) all the same; its help just doesn't say. */
  async noteSource(id: string, line: string | null): Promise<void> {
    try {
      let old = "";
      try {
        old = new TextDecoder().decode(await this.pull(SOURCES));
      } catch {
        // none yet
      }
      const kept = old.split("\n").filter((l) => l.trim() && !l.startsWith("#") && l.split(" ", 1)[0] !== id);
      const text = SOURCES_HEAD + [...kept, ...(line ? [line] : [])].map((l) => `${l}\n`).join("");
      await this.push(SOURCES, new TextEncoder().encode(text));
    } catch {
      // the help won't say where it came from; nothing else depends on it
    }
  }

  /** Into RAM only, now (gone at power-off): the file staged in request 4's chunks, then request 15; what the unit said. */
  tryOut(jmod: Uint8Array, progress?: (done: number, of: number) => void): Promise<string> {
    return this.serial(async () => {
      const before = await this.rawRead(MODULE_REQUEST, 0);
      if (before.length < 2) throw new Refused("this JimOS doesn't load module files over USB");
      for (let at = 0; at < jmod.length; at += CHUNK) {
        if (!(await this.rawSend(CHUNK_REQUEST, at & 0xffff, at >>> 16, jmod.subarray(at, at + CHUNK)))) {
          throw new Refused(`refused at byte ${at}`);
        }
        if (progress && (at % 2048 < CHUNK)) progress(Math.min(at + CHUNK, jmod.length), jmod.length);
      }
      if (!(await this.rawSend(MODULE_REQUEST, MODULE_VALUE, 0, new Uint8Array([...le32(jmod.length), ...le32(crc32(jmod))])))) {
        throw new Refused("the unit's copy doesn't match, or a load is still waiting");
      }
      const want = (before[1] + 1) & 255, deadline = Date.now() + 10_000;
      while (Date.now() < deadline) {
        const reply = await this.rawRead(MODULE_REQUEST, 0);
        if (reply.length >= 2 && reply[1] === want && reply[0] === 0) {
          let text = reply.subarray(2), piece = reply;
          while (piece.length === REPLY && text.length < 1024) { // a full reply: there may be more
            piece = await this.rawRead(MODULE_REQUEST, text.length);
            if (piece.length < 2) break;
            text = new Uint8Array([...text, ...piece.subarray(2)]);
          }
          const said = new TextDecoder().decode(text);
          if (/refused|can't/.test(said)) throw new Refused(said);
          return said;
        }
        await sleep(50);
      }
      throw new Error("sent, but the unit didn't say it loaded it within 10 s");
    });
  }

  // ---- the screen ----

  /** The screen now, as RGBA (column by column on the wire, RGB565). */
  screen(): Promise<{ width: number; height: number; rgba: Uint8ClampedArray }> {
    return this.serial(async () => {
      const size = await this.rawRead(SCREEN_REQUEST, SCREEN_SIZE);
      if (size.length !== 4) throw new Error("no screen from this JimOS");
      const width = size[0] | (size[1] << 8), height = size[2] | (size[3] << 8);
      const total = width * height * 2, data = new Uint8Array(total);
      for (let at = 0; at < total;) {
        const part = await this.rawRead(SCREEN_REQUEST, at);
        if (!part.length) throw new Error(`the screen cut short at ${at}`);
        data.set(part.subarray(0, total - at), at);
        at += part.length;
      }
      const rgba = new Uint8ClampedArray(width * height * 4);
      for (let x = 0; x < width; x++) {
        for (let y = 0; y < height; y++) {
          const i = (x * height + y) * 2, v = data[i] | (data[i + 1] << 8), o = (y * width + x) * 4;
          const r = v >> 11, g = (v >> 5) & 63, b = v & 31;
          rgba[o] = (r << 3) | (r >> 2); rgba[o + 1] = (g << 2) | (g >> 4); rgba[o + 2] = (b << 3) | (b >> 2); rgba[o + 3] = 255;
        }
      }
      return { width, height, rgba };
    });
  }
}
