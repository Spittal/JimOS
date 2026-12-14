#!/usr/bin/env node
// The registry's tables, from the sources that define them (ADR 0022: "tools/mkjmod.py stays the reference"):
//   - the core's export table (core/os/exports.def): every name a module file may import;
//   - the module file's kinds, capabilities and the manifest's keys (tools/mkjmod.py), the manifest's limits and
//     patterns (tools/check_modules.py);
//   - what each capability is (jim/modfile.h's JIM_MODFILE_CAP_* comments) and the file's limits;
//   - JimOS's version (jim/os.h's JIM_OS_VERSION): the image the files built here fit.
// Output: src/generated/registry.json (git-ignored), read by src/registry/ in the Worker and by the tests.
import { execFileSync } from "node:child_process";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const WEB = join(dirname(fileURLToPath(import.meta.url)), "..");
const ROOT = join(WEB, "..");
const OUT = join(WEB, "src", "generated");

export function readExports(def) {
  const names = [...def.matchAll(/^JIM_EXPORT\(([A-Za-z_][A-Za-z0-9_]*)\)\s*$/gm)].map((m) => m[1]);
  if (names.length < 10) throw new Error("exports.def: too few JIM_EXPORT lines; has its format changed?");
  return names.sort();
}

/** A #define's value: a number (decimal or hex, with u), a product of two, a shift, or a { list }. */
export function define(source, name, where) {
  const m = source.replace(/\\\s*\n/g, " ").match(new RegExp(`#define ${name}\\s+(\\{[^}]*\\}|\\([^)]*\\)|\\S+)`));
  if (!m) throw new Error(`${where}: no ${name}`);
  const one = (t) => {
    const v = Number(t.trim().replace(/u$/i, ""));
    if (!Number.isInteger(v)) throw new Error(`${where}: ${name} isn't a number (${t})`);
    return v;
  };
  const text = m[1];
  if (text.startsWith("{")) return text.slice(1, -1).split(",").map(one);
  const inner = text.replace(/^\(|\)$/g, "");
  if (inner.includes("*")) return inner.split("*").map(one).reduce((a, b) => a * b);
  if (inner.includes("<<")) { const [a, b] = inner.split("<<").map(one); return a * 2 ** b; }
  return one(inner);
}

export function readModfile(h) {
  const num = (name) => define(h, name, "modfile.h");
  const what = {};
  for (const m of h.matchAll(/#define JIM_MODFILE_CAP_[A-Z_]+ 0x[0-9A-F]+u\s*\/\*\s*"([a-z-]+)":\s*([^*]+?)\s*\*\//g)) {
    what[m[1]] = m[2].replace(/\s+/g, " ").replace(/\s*\(E\d+\)$/, "");
  }
  return {
    header: num("JIM_MODFILE_HEADER"), max: num("JIM_MODFILE_MAX"), idMax: num("JIM_MODFILE_ID_MAX"),
    descriptor: num("JIM_MODFILE_DESCRIPTOR"), reloc: num("JIM_MODFILE_RELOC"), fields: num("JIM_MODFILE_FIELDS"),
    stacks: num("JIM_MODFILE_STACKS"), stackAudio: num("JIM_MODFILE_STACK_ISOLATED_AUDIO"),
    stackMain: num("JIM_MODFILE_STACK_ISOLATED_MAIN"), callFrame: num("JIM_MODFILE_CALL_FRAME"),
    audioFields: num("JIM_MODFILE_AUDIO_FIELDS"), importAddend: num("JIM_MODCHECK_IMPORT_ADDEND"), what,
  };
}

function fromPython() {
  // mkjmod's tables and check_modules' limits, read by importing them as the checks do.
  const script = `
import importlib.util, json, sys
from pathlib import Path
tools = Path(sys.argv[1])
def load(name):
    spec = importlib.util.spec_from_file_location(name, tools / f"{name}.py")
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); return m
mk, cm = load("mkjmod"), load("check_modules")
print(json.dumps(dict(
    kinds={str(k): v for k, v in mk.KINDS.items()}, capabilities=mk.CAPABILITIES, changing=list(mk.CHANGING),
    privileged=mk.PRIVILEGED, dataApart=mk.DATA_APART, magic=mk.MAGIC, version=mk.VERSION,
    required=list(mk.COMMON_REQUIRED), optional=list(mk.COMMON_OPTIONAL),
    typeKeys={k: list(v["keys"]) for k, v in mk.TYPES.items()},
    nameMax=cm.NAME_MAX, descriptionMax=cm.DESCRIPTION_MAX, schema=int(cm.SCHEMA),
    id=cm.ID.pattern, semver=cm.SEMVER.pattern, spdx=cm.SPDX.pattern)))
`;
  return JSON.parse(execFileSync("python3", ["-I", "-c", script, join(ROOT, "tools")], { encoding: "utf8" }));
}

export function generate() {
  const py = fromPython();
  const modfile = readModfile(readFileSync(join(ROOT, "core/os/include/jim/modfile.h"), "utf8"));
  const moduleH = readFileSync(join(ROOT, "core/engine/include/jim/module.h"), "utf8");
  const os = readFileSync(join(ROOT, "core/os/include/jim/os.h"), "utf8").match(/#define JIM_OS_VERSION "([^"]+)"/);
  if (!os) throw new Error("os.h: no JIM_OS_VERSION");
  const missing = Object.keys(py.capabilities).filter((c) => !modfile.what[c]);
  if (modfile.stacks.length !== modfile.fields) throw new Error("modfile.h: JIM_MODFILE_STACKS isn't FIELDS long");
  if (missing.length) throw new Error(`modfile.h: no comment for the capabilities ${missing.join(", ")}`);
  return {
    os: os[1],
    exports: readExports(readFileSync(join(ROOT, "core/os/exports.def"), "utf8")),
    file: { magic: py.magic, version: py.version, header: modfile.header, max: modfile.max, idMax: modfile.idMax,
      nameMax: define(moduleH, "JIM_NAME_MAX", "module.h"), abi: define(moduleH, "JIM_MODULE_ABI_VERSION", "module.h"),
      descriptor: modfile.descriptor, reloc: modfile.reloc, fields: modfile.fields, stacks: modfile.stacks,
      stackAudio: modfile.stackAudio, stackMain: modfile.stackMain, callFrame: modfile.callFrame,
      audioFields: modfile.audioFields, importAddend: modfile.importAddend,
      privileged: py.privileged, dataApart: py.dataApart },
    kinds: py.kinds,
    capabilities: Object.fromEntries(Object.entries(py.capabilities).map(([name, bit]) =>
      [name, { bit, what: modfile.what[name], changing: py.changing.includes(name) }])),
    manifest: { schema: py.schema, required: py.required, optional: py.optional, typeKeys: py.typeKeys,
      nameMax: py.nameMax, descriptionMax: py.descriptionMax, id: py.id, semver: py.semver, spdx: py.spdx },
  };
}

if (import.meta.url === `file://${process.argv[1]}`) {
  mkdirSync(OUT, { recursive: true });
  const r = generate();
  writeFileSync(join(OUT, "registry.json"), JSON.stringify(r, null, 1) + "\n");
  console.log(`gen-registry: ${r.exports.length} exports, ${Object.keys(r.capabilities).length} capabilities, ` +
    `${Object.keys(r.kinds).length} kinds, JimOS ${r.os}`);
}
