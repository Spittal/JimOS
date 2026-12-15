#!/usr/bin/env node
// The registry from this computer (ADR 0022, ADR 0023). Sign in on the site with GitHub, make a token on /account/,
// then:
//
//   npm run registry -- login                    save that token (asked for, not typed on the command line) in
//                                                ~/.config/jimos/registry.json (0600), checked with the registry first
//   npm run registry -- whoami                   what the saved token is to the registry
//   npm run registry -- publish DIR [--source URL]
//                                                one module: its module.json, its newest .jmod (build/modules/, by
//                                                `jimos module build`, or the firmware build's build/bfin-sim/jmod/)
//                                                and the screen its module.json names (required)
//   npm run registry -- official                 JimOS's own set (registry/official.json), skipping what's published:
//                                                a token of an org.jimos member (an admin adds members on /admin/)
//
//   --registry URL   default http://localhost:4321 (the dev server); plain http only for localhost
//   JIMOS_REGISTRY_TOKEN  a token to use instead of the saved one
//
// Nothing here writes anywhere but this computer and the registry's API.
import { execFileSync } from "node:child_process";
import { chmodSync, existsSync, mkdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { homedir } from "node:os";
import { basename, dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const WEB = join(dirname(fileURLToPath(import.meta.url)), "..");
const ROOT = join(WEB, "..");
const CREDENTIALS = join(homedir(), ".config", "jimos", "registry.json");

const args = process.argv.slice(2);
const option = (name, fallback) => {
  const i = args.indexOf(name);
  if (i < 0) return fallback;
  const v = args[i + 1];
  args.splice(i, 2);
  return v;
};
const registry = new URL(option("--registry", "http://localhost:4321"));
if (registry.protocol !== "https:" && !["localhost", "127.0.0.1", "[::1]"].includes(registry.hostname)) {
  fail(`${registry.origin}: plain http only to this computer`);
}
const origin = registry.origin;

function fail(message) {
  console.error(`registry: ${message}`);
  process.exit(1);
}

function readCredentials() {
  try {
    return JSON.parse(readFileSync(CREDENTIALS, "utf8"));
  } catch {
    return {};
  }
}

function token() {
  const t = process.env.JIMOS_REGISTRY_TOKEN || readCredentials()[origin];
  if (!t) fail(`no token for ${origin}: sign in at ${origin}/account/, make a token, run \`npm run registry -- login\`; or set JIMOS_REGISTRY_TOKEN`);
  return t;
}

async function api(method, path, body) {
  const text = body === undefined ? undefined : JSON.stringify(body);
  const res = await fetch(origin + path, {
    method,
    headers: { Authorization: `Bearer ${token()}`, "User-Agent": "jimos-registry",
      ...(text ? { "Content-Type": "application/json", "Content-Length": String(Buffer.byteLength(text)) } : {}) },
    body: text,
  });
  const answer = await res.json().catch(() => ({ error: `${res.status} ${res.statusText}` }));
  return { status: res.status, answer };
}

// ---- login ----

/** A line from the terminal, not echoed (a token is a password). */
async function secretLine(prompt) {
  if (!process.stdin.isTTY) {
    let text = "";
    for await (const chunk of process.stdin) text += chunk;
    return text.trim();
  }
  process.stdout.write(prompt);
  process.stdin.setRawMode(true);
  process.stdin.resume();
  return new Promise((done) => {
    let text = "";
    process.stdin.on("data", (b) => {
      for (const c of b.toString("utf8")) {
        if (c === "\r" || c === "\n") {
          process.stdin.setRawMode(false);
          process.stdin.pause();
          process.stdout.write("\n");
          return done(text.trim());
        }
        if (c === "\u0003") process.exit(130);
        text = c === "\u007f" ? text.slice(0, -1) : text + c;
      }
    });
  });
}

async function login() {
  const t = await secretLine(`a token from ${origin}/account/: `);
  if (!/^jimos_[A-Za-z0-9_-]{43}$/.test(t)) fail("that isn't a registry token (jimos_ and 43 characters)");
  process.env.JIMOS_REGISTRY_TOKEN = t;
  const { status, answer } = await api("GET", "/api/v1/whoami");
  if (status !== 200) fail(`${origin} doesn't take it: ${answer.error}`);
  mkdirSync(dirname(CREDENTIALS), { recursive: true, mode: 0o700 });
  writeFileSync(CREDENTIALS, JSON.stringify({ ...readCredentials(), [origin]: t }, null, 2) + "\n", { mode: 0o600 });
  chmodSync(CREDENTIALS, 0o600);
  console.log(`registry: saved for ${origin} in ${CREDENTIALS}: ${answer.login}, may ${answer.scopes.join(", ")}` +
    ` under ${answer.namespaces.join(", ") || "no namespace yet"}`);
}

// ---- publish ----

function newest(paths) {
  return paths.filter((p) => existsSync(p)).sort((a, b) => statSync(b).mtimeMs - statSync(a).mtimeMs)[0];
}

function sourceUrl(dir) {
  try {
    const remote = execFileSync("git", ["-C", ROOT, "remote", "get-url", "origin"], { encoding: "utf8" }).trim();
    const m = remote.match(/github\.com[:/]([\w.-]+)\/([\w.-]+?)(?:\.git)?$/);
    const rel = resolve(dir).slice(ROOT.length + 1);
    return m && resolve(dir).startsWith(ROOT + "/") ? `https://github.com/${m[1]}/${m[2]}/tree/main/${rel}` : undefined;
  } catch {
    return undefined;
  }
}

/** The files of one module folder: its manifest, its newest module file, its screen (the manifest's "screen"). */
function gather(dir) {
  const manifest = JSON.parse(readFileSync(join(dir, "module.json"), "utf8"));
  const jmod = newest([join(ROOT, "build", "modules", `${manifest.id}-${manifest.version}.jmod`),
    join(ROOT, "build", "bfin-sim", "jmod", `${manifest.id}.jmod`)]);
  if (!jmod) fail(`${dir}: no module file: run \`./jimos module build ${dir}\``);
  if (typeof manifest.screen !== "string" || !/^[a-z0-9][a-z0-9_-]*\.png$/.test(manifest.screen)) {
    fail(`${dir}: module.json names no screen ("screen": "screen.png", a 320 x 160 PNG of its page): a registry needs one`);
  }
  const screen = join(dir, manifest.screen);
  if (!existsSync(screen)) fail(`${dir}: no ${manifest.screen}`);
  return { manifest, jmod, screen };
}

async function publishOne(dir, source) {
  const { manifest, jmod, screen } = gather(dir);
  const body = {
    manifest,
    jmod: readFileSync(jmod).toString("base64"),
    screen: readFileSync(screen).toString("base64"),
    ...((source ?? sourceUrl(dir)) ? { source: source ?? sourceUrl(dir) } : {}),
  };
  const { status, answer } = await api("POST", "/api/v1/publish", body);
  const from = jmod.slice(ROOT.length + 1);
  if (status === 201) {
    console.log(`published ${answer.id} ${answer.version}: ${answer.bytes} bytes, crc ${answer.crc} (${from}, ${basename(screen)})`);
    return "published";
  }
  if (status === 409) {
    console.log(`already   ${manifest.id} ${manifest.version}`);
    return "already";
  }
  console.error(`refused   ${manifest.id} ${manifest.version} (${from}): ${status} ${answer.error}`);
  for (const p of answer.problems ?? []) console.error(`            ${p}`);
  return "refused";
}

// ---- the verbs ----

const verb = args.shift();
if (verb === "login") {
  await login();
} else if (verb === "whoami") {
  const { status, answer } = await api("GET", "/api/v1/whoami");
  console.log(status, JSON.stringify(answer, null, 1));
} else if (verb === "publish" && args.length) {
  const source = option("--source", undefined);
  let bad = 0;
  for (const dir of args) bad += (await publishOne(resolve(dir), source)) === "refused" ? 1 : 0;
  process.exit(bad ? 1 : 0);
} else if (verb === "official") {
  const { modules } = JSON.parse(readFileSync(join(WEB, "registry", "official.json"), "utf8"));
  const counts = { published: 0, already: 0, refused: 0 };
  for (const dir of modules) counts[await publishOne(join(ROOT, "modules", dir))]++;
  console.log(`registry: ${counts.published} published, ${counts.already} already there, ${counts.refused} refused`);
  process.exit(counts.refused ? 1 : 0);
} else {
  console.error(readFileSync(fileURLToPath(import.meta.url), "utf8").split("\n").slice(1, 18).map((l) => l.replace(/^\/\/ ?/, "")).join("\n"));
  process.exit(2);
}
