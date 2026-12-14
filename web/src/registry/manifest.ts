// A module's manifest (module.json, ADR 0016) as the registry takes it: tools/check_modules.py's check_manifest and
// tools/mkjmod.py's type and capability rules (their tables and patterns, through src/generated/registry.json), then
// the manifest against the file it came with: what the file's header says must be what the manifest declares.
import tables from "../generated/registry.json" with { type: "json" };
import type { Jmod } from "./jmod.ts";

const M = tables.manifest;
const ID = new RegExp(M.id);
const SEMVER = new RegExp(M.semver);
const SPDX = new RegExp(M.spdx);
const SCREEN = /^[a-z0-9][a-z0-9_-]*\.png$/; // tools/check_modules.py's: a file in the module's folder
const PLAIN_VERSION = /^(0|[1-9]\d{0,2})\.(0|[1-9]\d{0,2})\.(0|[1-9]\d{0,2})$/; // a byte each, as the header keeps it
const KINDS = Object.values(tables.kinds) as string[];
const CAPABILITIES = Object.keys(tables.capabilities);

export interface Manifest {
  schema: number;
  id: string;
  version: string;
  kind: string;
  abi: number;
  name: string;
  description: string;
  license: string;
  authors: string[];
  capabilities?: string[];
  privileged?: boolean;
  privileged_reason?: string;
  screen?: string;
  [key: string]: unknown;
}

const isText = (v: unknown): v is string => typeof v === "string";
const isInt = (v: unknown): v is number => typeof v === "number" && Number.isInteger(v);

/** What is wrong with a manifest, as check_modules.py words it (no descriptor here: the file's header stands in). */
export function manifestProblems(m: unknown): string[] {
  if (typeof m !== "object" || m === null || Array.isArray(m)) return ["not a JSON object"];
  const o = m as Record<string, unknown>;
  const problems: string[] = [];
  for (const key of M.required) if (!(key in o)) problems.push(`'${key}' is missing`);
  const mine: string[] = isText(o.kind) ? ((M.typeKeys as Record<string, string[]>)[o.kind] ?? []) : [];
  for (const key of Object.keys(o)) {
    if (M.required.includes(key) || M.optional.includes(key) || key === "computed") continue;
    if (mine.includes(key)) {
      if (typeof o[key] !== "boolean") problems.push(`'${key}' is ${JSON.stringify(o[key])}: true or false`);
    } else {
      problems.push(`unknown field '${key}'`);
    }
  }
  if ("schema" in o && o.schema !== M.schema) problems.push(`schema is ${JSON.stringify(o.schema)}, must be ${M.schema}`);
  if ("id" in o && !(isText(o.id) && ID.test(o.id) && o.id.length < tables.file.idMax)) {
    problems.push(`id ${JSON.stringify(o.id)} is not reverse-DNS in lower case (org.example.name)`);
  }
  if ("version" in o && !(isText(o.version) && SEMVER.test(o.version))) problems.push(`version ${JSON.stringify(o.version)} is not semver (1.2.0)`);
  if ("kind" in o && !(isText(o.kind) && KINDS.includes(o.kind))) problems.push(`kind ${JSON.stringify(o.kind)} is not one of ${KINDS.join(", ")}`);
  if ("abi" in o && !isInt(o.abi)) problems.push(`abi ${JSON.stringify(o.abi)} is not a number`);
  if ("name" in o && !(isText(o.name) && o.name.length > 0 && o.name.length <= M.nameMax)) {
    problems.push(`name ${JSON.stringify(o.name)} must be 1 to ${M.nameMax} characters (JIM_NAME_MAX)`);
  }
  if ("description" in o) {
    const d = o.description;
    if (!(isText(d) && d.trim() && !d.includes("\n"))) problems.push("description must be one line of text");
    else if (d.length > M.descriptionMax) problems.push(`description is ${d.length} characters, at most ${M.descriptionMax}`);
  }
  if ("license" in o && !(isText(o.license) && SPDX.test(o.license))) problems.push(`license ${JSON.stringify(o.license)} is not an SPDX identifier (MIT)`);
  if ("authors" in o) {
    const a = o.authors;
    if (!(Array.isArray(a) && a.length && a.every((x) => isText(x) && x.trim() && x.length <= 80)) || a.length > 32) {
      problems.push("authors must be a list of names, at least one");
    }
  }
  if ("capabilities" in o) {
    const c = o.capabilities;
    if (!Array.isArray(c) || !c.every(isText)) problems.push(`capabilities must be a list of names (${CAPABILITIES.join(", ")})`);
    else {
      for (const name of c) if (!CAPABILITIES.includes(name)) problems.push(`capability ${JSON.stringify(name)} is unknown`);
      if (new Set(c).size !== c.length) problems.push("capabilities lists a name twice");
    }
  }
  if ("privileged" in o && o.privileged !== true) problems.push(`privileged ${JSON.stringify(o.privileged)}: true, or leave it out`);
  if ("privileged_reason" in o) {
    const r = o.privileged_reason;
    if (!isText(r) || !r.trim() || r.length > M.descriptionMax) problems.push(`privileged_reason must be 1 to ${M.descriptionMax} characters of text`);
    else if (o.privileged !== true) problems.push('privileged_reason without "privileged": true');
  }
  if ("screen" in o && !(isText(o.screen) && SCREEN.test(o.screen))) {
    problems.push(`screen ${JSON.stringify(o.screen)} must name a PNG in the module's folder (screen.png)`);
  }
  if ("bulk_min" in o && !(isInt(o.bulk_min) && o.bulk_min > 0)) problems.push("bulk_min must be a positive number of bytes");
  if ("cpu" in o) {
    const c = o.cpu as Record<string, unknown> | null;
    if (!(c && typeof c === "object" && typeof c.average === "object" && typeof c.worst === "object")) {
      problems.push("cpu must hold an 'average' and a 'worst' block");
    }
  }
  return problems;
}

/** Where the manifest and the file disagree: the file is what the unit runs, so the listing must say what it does. */
export function disagreements(m: Manifest, f: Jmod): string[] {
  const out: string[] = [];
  const same = (what: string, a: unknown, b: unknown) => {
    if (a !== b) out.push(`${what}: the manifest says ${JSON.stringify(a)}, the file ${JSON.stringify(b)}`);
  };
  same("id", m.id, f.id);
  same("name", m.name, f.name);
  same("kind", m.kind, f.kind);
  same("abi", m.abi, f.abi);
  if (!PLAIN_VERSION.test(m.version) || m.version.split(".").some((n) => Number(n) > 255)) {
    out.push(`version ${m.version}: a published version is major.minor.patch, each 0 to 255 (the file keeps a byte each)`);
  } else {
    same("version", m.version, f.version);
  }
  same("privileged", m.privileged === true, f.privileged);
  const declared = [...(m.capabilities ?? [])].sort().join(", ");
  same("capabilities", declared, [...f.capabilities].sort().join(", "));
  return out;
}

/** Only what the registry keeps of a manifest (its own fields, nothing else), in a fixed order. */
export function keep(m: Manifest): Manifest {
  const out: Record<string, unknown> = {};
  const own = (M.typeKeys as Record<string, string[]>)[m.kind] ?? [];
  for (const key of [...M.required, ...M.optional, ...own]) if (key in m) out[key] = m[key];
  return out as Manifest;
}
