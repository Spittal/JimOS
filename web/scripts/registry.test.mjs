// The registry's checks against their references (ADR 0022): the .jmod reader against the unit's loader (jimos-modcheck,
// core/os/src/modfile.c) over every built module file and the deliberately bad ones, and against tools/mkjmod.py's
// reading of the header; the manifest check over every module.json in modules/; the screen check.
// Skips what isn't built (the C check needs build/host, the files build/bfin-sim).
import { execFileSync } from "node:child_process";
import { existsSync, readdirSync, readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import test from "node:test";
import assert from "node:assert/strict";
import { check, readJmod, Refused } from "../src/registry/jmod.ts";
import { disagreements, manifestProblems } from "../src/registry/manifest.ts";
import { screenProblem } from "../src/registry/png.ts";
import { checkUpload } from "../src/registry/upload.ts";

const ROOT = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const JMOD = join(ROOT, "build", "bfin-sim", "jmod");
const BAD = join(ROOT, "build", "bfin-sim", "badjmod");
const MODCHECK = join(ROOT, "build", "host", "tools", "modcheck", "jimos-modcheck");
const files = (dir) => (existsSync(dir) ? readdirSync(dir).filter((f) => f.endsWith(".jmod")).map((f) => join(dir, f)) : []);
const good = files(JMOD), bad = files(BAD);

/** Damaged copies of a good file, each fixed up so its CRC passes: what only the later checks catch. */
function damaged(path) {
  const b = new Uint8Array(readFileSync(path));
  const crc = (x) => { const v = new DataView(x.buffer); v.setUint32(12, crcOf(x.subarray(16)), true); return x; };
  const set32 = (at, v) => { const x = b.slice(); new DataView(x.buffer).setUint32(at, v >>> 0, true); return crc(x); };
  const set16 = (at, v) => { const x = b.slice(); new DataView(x.buffer).setUint16(at, v, true); return crc(x); };
  return {
    short: b.slice(0, b.length - 4), flipped: (() => { const x = b.slice(); x[x.length - 1] ^= 1; return x; })(),
    format: set16(4, 2), machine: set16(46, 7), abi: set32(16, 9), kind: set32(20, 99), layout: set32(56, 0xffffff),
    strings: set32(96, 0xffff), relocs: set32(76, 0x7fffffff), align: set32(64, 3), stack: set32(120, b.length - 2),
  };
}
let crcOf;

test("the reader says what the unit's loader says, word for word", { skip: !existsSync(MODCHECK) || !good.length }, async () => {
  ({ crc32: crcOf } = await import("../src/registry/jmod.ts"));
  const cases = [...good, ...bad];
  const c = (paths) => {
    try { return execFileSync(MODCHECK, paths, { encoding: "utf8" }); } catch (e) { return e.stdout; }
  };
  const lines = c(cases).trim().split("\n");
  cases.forEach((p, i) => {
    const why = check(new Uint8Array(readFileSync(p))).why;
    assert.equal(lines[i], `${p}: ${why ? "refused: " + why : "ok"}`);
  });
  assert.ok(bad.length === 0 || lines.some((l) => l.includes("refused")), "the bad files are refused");
});

test("damaged files: the reader and the loader agree", { skip: !existsSync(MODCHECK) || !good.length }, async (t) => {
  ({ crc32: crcOf } = await import("../src/registry/jmod.ts"));
  const { mkdtempSync, writeFileSync, rmSync } = await import("node:fs");
  const { tmpdir } = await import("node:os");
  const dir = mkdtempSync(join(tmpdir(), "jimos-registry-test-"));
  t.after(() => rmSync(dir, { recursive: true, force: true }));
  for (const [name, bytes] of Object.entries(damaged(good[0]))) {
    const p = join(dir, `${name}.jmod`);
    writeFileSync(p, bytes);
    let c;
    try { c = execFileSync(MODCHECK, [p], { encoding: "utf8" }); } catch (e) { c = e.stdout; }
    const why = check(bytes).why;
    assert.ok(why, `${name}: refused`);
    assert.equal(c.trim(), `${p}: refused: ${why}`, name);
  }
});

test("the header as tools/mkjmod.py reads it", { skip: !good.length }, () => {
  for (const p of good) {
    let ref;
    try {
      ref = JSON.parse(execFileSync("python3", ["-I", join(ROOT, "tools", "mkjmod.py"), "info", p, "--json"], { encoding: "utf8", stdio: ["ignore", "pipe", "ignore"] }));
    } catch { continue; } // a stale file mkjmod can't read (built before a field it reads): the loader's test covers it
    let f;
    try { f = readJmod(new Uint8Array(readFileSync(p))); } catch (e) { assert.ok(e instanceof Refused); continue; }
    for (const k of ["id", "name", "version", "kind", "abi", "bytes", "crc", "privileged", "capabilities", "changing", "imports"]) {
      assert.deepEqual(f[k], ref[k], `${p}: ${k}`);
    }
  }
});

test("the manifest check agrees with check_modules.py on every module.json", () => {
  for (const dir of readdirSync(join(ROOT, "modules"))) {
    const p = join(ROOT, "modules", dir, "module.json");
    if (!existsSync(p)) continue;
    const problems = manifestProblems(JSON.parse(readFileSync(p, "utf8")));
    // The same rules as tools/check_modules.py: a manifest it refuses, this refuses too (and the reverse).
    let py = true;
    try {
      execFileSync("python3", ["-I", "-c", `
import importlib.util,json,sys
s=importlib.util.spec_from_file_location("c",sys.argv[1]);m=importlib.util.module_from_spec(s);s.loader.exec_module(m)
sys.exit(1 if m.check_manifest(json.load(open(sys.argv[2])),None,"x") else 0)`, join(ROOT, "tools", "check_modules.py"), p], { stdio: "ignore" });
    } catch { py = false; }
    assert.equal(problems.length === 0, py, `${dir}: ${problems.join("; ") || "passes here, refused by check_modules.py"}`);
  }
});

test("a manifest that differs from its file is refused", { skip: !good.length }, () => {
  const p = good.find((x) => x.endsWith("org.jimos.delay.jmod")) ?? good[0];
  const f = readJmod(new Uint8Array(readFileSync(p)));
  const m = { schema: 1, id: f.id, version: f.version, kind: f.kind, abi: f.abi, name: f.name, description: "x",
    license: "MIT", authors: ["a"], capabilities: f.capabilities };
  assert.deepEqual(disagreements(m, f), []);
  assert.equal(disagreements({ ...m, capabilities: [] }, f).length, f.capabilities.length ? 1 : 0);
  assert.equal(disagreements({ ...m, privileged: true }, f).length, 1);
  assert.equal(disagreements({ ...m, version: "1.0.0-beta" }, f).length, 1);
  assert.throws(() => checkUpload({ manifest: { ...m, id: "org.other.x" }, jmod: readFileSync(p).toString("base64") }), /disagree/);
  const jmod = readFileSync(p).toString("base64");
  const png = readFileSync(join(ROOT, "modules", "gears", "screen.png")).toString("base64");
  assert.throws(() => checkUpload({ manifest: m, jmod }), /published with its screen/);
  assert.throws(() => checkUpload({ manifest: { ...m, screen: "screen.png" }, jmod }), /no screen/);
  assert.throws(() => checkUpload({ manifest: { ...m, screen: "../x.png" }, jmod, screen: png }),
    (e) => e.problems?.some((p) => p.includes("screen")));
  assert.equal(checkUpload({ manifest: { ...m, screen: "screen.png" }, jmod, screen: png }).screen.length > 0, true);
});

test("screens: a 320 x 160 PNG and nothing else", () => {
  const golden = join(ROOT, "modules", "gears", "tests", "ui", "golden", "gears-playing.png");
  if (!existsSync(golden)) return;
  const png = new Uint8Array(readFileSync(golden));
  assert.equal(screenProblem(png), null);
  assert.match(screenProblem(new TextEncoder().encode("<html><script>alert(1)</script></html>".padEnd(64))), /isn't a PNG/);
  const html = png.slice(); html.set(new TextEncoder().encode("<script>"), 60);
  assert.ok(screenProblem(html));
  assert.match(screenProblem(new Uint8Array([...png, 60, 104])), /after its end/);
});
