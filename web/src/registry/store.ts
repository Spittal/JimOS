// The registry's records (D1) and files (R2): reads for the pages and the API, and the writes (publish, yank).
//
// A release is immutable. Publishing claims the version first (a 'pending' row: the primary key is the lock, so two
// publishes of one version can't both win), then writes the files to R2 with their SHA-256 for R2 to verify, then
// marks it 'ready' and moves the module's listing to its newest ready release, in one batch. Only ready releases are
// listed or served. A failure between claim and ready removes what it wrote; a claim left by a crash expires.
import tables from "../generated/registry.json" with { type: "json" };
import type { Principal } from "./auth.ts";
import { event } from "./events.ts";
import { HttpError, sha256 } from "./http.ts";
import type { Jmod } from "./jmod.ts";
import type { Manifest } from "./manifest.ts";

const NOW = "strftime('%Y-%m-%dT%H:%M:%SZ', 'now')";
const STALE_CLAIM_MINUTES = 10;

export interface ModuleRow {
  id: string;
  name: string;
  kind: string;
  description: string;
  latest: string;
  privileged: number;
  capabilities: string;
  bytes: number;
  screen: string | null;
  source: string | null;
  updated_at: string;
}

export interface ReleaseRow {
  module_id: string; version: string; version_key: number; abi: number; os: string; name: string; kind: string;
  description: string; license: string; authors: string; privileged: number; privileged_reason: string | null;
  capabilities: string; imports: string; bytes: number; block: number; state_size: number; bulk_size: number;
  sha256: string; crc: string; file_key: string; manifest_key: string; screen_key: string | null; source: string | null;
  yanked: number; yanked_reason: string | null; published_at: string; publisher: string;
}

export const keys = (id: string, version: string, abi: number) => ({
  jmod: `m/${id}/${version}/abi${abi}/${id}.jmod`,
  manifest: `m/${id}/${version}/module.json`,
  screen: `m/${id}/${version}/screen.png`,
});

/** A file's address on the site: R2's key under the site's root. */
export const fileUrl = (key: string) => `/${key}`;

export async function generation(db: D1Database): Promise<number> {
  const row = await db.prepare("SELECT value FROM registry WHERE key = 'generation'").first<{ value: number }>();
  return row?.value ?? 0;
}

/** Every listed module (one with a ready, unyanked release), by kind then name; `kind` and `q` narrow it. */
export async function listModules(db: D1Database, filter: { kind?: string; q?: string } = {}): Promise<ModuleRow[]> {
  const where = ["latest IS NOT NULL", "hidden_at IS NULL"];
  const args: string[] = [];
  if (filter.kind) {
    where.push("kind = ?");
    args.push(filter.kind);
  }
  if (filter.q) {
    // Words, each in the id, name or description; LIKE's own characters escaped.
    for (const word of filter.q.toLowerCase().split(/\s+/).filter(Boolean).slice(0, 6)) {
      where.push("(id LIKE ? ESCAPE '\\' OR name LIKE ? ESCAPE '\\' OR lower(description) LIKE ? ESCAPE '\\')");
      const like = `%${word.replace(/[\\%_]/g, (c) => "\\" + c)}%`;
      args.push(like, like, like);
    }
  }
  const rows = await db.prepare(
    `SELECT id, name, kind, description, latest, privileged, capabilities, bytes, screen, source, updated_at
     FROM modules WHERE ${where.join(" AND ")} ORDER BY name`,
  ).bind(...args).all<ModuleRow>();
  return rows.results;
}

/** A listed module and its ready releases (a hidden one too when `hidden` says so: the admin's view). */
export async function getModule(db: D1Database, id: string, hidden = false): Promise<{ module: ModuleRow; releases: ReleaseRow[] } | null> {
  const [m, r] = await db.batch([
    db.prepare(`SELECT id, name, kind, description, latest, privileged, capabilities, bytes, screen, source, updated_at
                FROM modules WHERE id = ? AND latest IS NOT NULL ${hidden ? "" : "AND hidden_at IS NULL"}`).bind(id),
    db.prepare(`SELECT r.*, u.login AS publisher FROM releases r JOIN users u ON u.id = r.published_by
                WHERE r.module_id = ? AND r.state = 'ready' ORDER BY r.version_key DESC`).bind(id),
  ]);
  const module = (m.results as ModuleRow[])[0];
  return module ? { module, releases: r.results as ReleaseRow[] } : null;
}

/** Every ready release of every shown module, for the static index. */
export async function allReleases(db: D1Database): Promise<ReleaseRow[]> {
  const rows = await db.prepare(
    `SELECT r.*, u.login AS publisher FROM releases r JOIN users u ON u.id = r.published_by
     JOIN modules m ON m.id = r.module_id
     WHERE r.state = 'ready' AND m.hidden_at IS NULL ORDER BY r.module_id, r.version_key DESC`,
  ).all<ReleaseRow>();
  return rows.results;
}

/** Is this release's file one to serve? (Ready: claimed versions in the middle of a publish aren't.) */
export async function isReady(db: D1Database, id: string, version: string): Promise<boolean> {
  const row = await db.prepare("SELECT 1 AS ok FROM releases WHERE module_id = ? AND version = ? AND state = 'ready'")
    .bind(id, version).first();
  return row !== null;
}

/** The statements that move a module's listing to its newest ready, unyanked release (or unlist it). */
export function relist(db: D1Database, id: string): D1PreparedStatement[] {
  return [
    db.prepare("UPDATE modules SET latest = NULL WHERE id = ?").bind(id),
    db.prepare(
      `UPDATE modules SET latest = r.version, name = r.name, kind = r.kind, description = r.description,
         privileged = r.privileged, capabilities = r.capabilities, bytes = r.bytes,
         source = COALESCE(modules.source_override, r.source),
         screen = COALESCE(r.screen_key, (SELECT screen_key FROM releases WHERE module_id = ?1 AND state = 'ready'
                                            AND screen_key IS NOT NULL ORDER BY version_key DESC LIMIT 1)),
         updated_at = ${NOW}
       FROM (SELECT * FROM releases WHERE module_id = ?1 AND state = 'ready' AND yanked = 0
             ORDER BY version_key DESC LIMIT 1) AS r
       WHERE modules.id = ?1`,
    ).bind(id),
    db.prepare("UPDATE registry SET value = value + 1 WHERE key = 'generation'"),
  ];
}

/** May this principal change this module? Those who may publish under its namespace; an admin, signed in. */
export function mayChange(who: Principal, namespace: string): boolean {
  return who.namespaces.includes(namespace) || (who.admin && who.via === "web");
}

export interface Upload {
  manifest: Manifest;
  file: Jmod;
  jmod: Uint8Array;
  screen?: Uint8Array;
  source?: string;
  namespace: string;
}

export async function publish(env: Env, who: Principal, u: Upload) {
  const db = env.DB, r2 = env.FILES;
  const { file, manifest: m } = u;
  // An existing module is published to by whoever may publish under its namespace (its owner and members).
  const existing = await db.prepare("SELECT namespace FROM modules WHERE id = ?").bind(file.id).first<{ namespace: string }>();
  if (existing && !who.namespaces.includes(existing.namespace)) {
    throw new HttpError(403, `${file.id} is in ${existing.namespace}, which this token may not publish under`);
  }

  const k = keys(file.id, file.version, file.abi);
  const digest = await sha256(u.jmod);
  const manifestText = JSON.stringify(m, null, 2) + "\n";
  const caps = JSON.stringify(file.capabilities);

  // Claim the version. A claim left by a publish that died is the same account's to take again after a while.
  await db.prepare(`DELETE FROM releases WHERE module_id = ? AND version = ? AND state = 'pending' AND published_by = ?
                    AND published_at < strftime('%Y-%m-%dT%H:%M:%SZ', 'now', '-${STALE_CLAIM_MINUTES} minutes')`)
    .bind(file.id, file.version, who.userId).run();
  try {
    await db.batch([
      db.prepare(`INSERT INTO modules (id, namespace, owner_id, name, kind, description) VALUES (?, ?, ?, ?, ?, ?)
                  ON CONFLICT(id) DO NOTHING`).bind(file.id, existing?.namespace ?? u.namespace, who.userId, file.name, file.kind, m.description),
      db.prepare(
        `INSERT INTO releases (module_id, version, version_key, abi, os, name, kind, description, license, authors,
           privileged, privileged_reason, capabilities, imports, bytes, block, state_size, bulk_size, sha256, crc,
           file_key, manifest_key, screen_key, source, published_by, token_id)
         VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
      ).bind(file.id, file.version, file.versionKey, file.abi, tables.os, file.name, file.kind, m.description, m.license,
        JSON.stringify(m.authors), file.privileged ? 1 : 0, m.privileged_reason ?? null, caps, JSON.stringify(file.imports),
        file.bytes, file.block, file.stateSize, file.bulkSize, digest, file.crc, k.jmod, k.manifest,
        u.screen ? k.screen : null, u.source ?? null, who.userId, who.tokenId),
    ]);
  } catch (e) {
    if (String(e).includes("UNIQUE") || String(e).includes("PRIMARY KEY")) {
      throw new HttpError(409, `${file.id} ${file.version} is already published (or being published): a version is never ` +
        "replaced; publish a new one");
    }
    throw e;
  }

  const written: string[] = [];
  try {
    const put = async (key: string, data: Uint8Array | string, contentType: string, extra: R2PutOptions = {}) => {
      await r2.put(key, data, { httpMetadata: { contentType }, ...extra });
      written.push(key);
    };
    await put(k.jmod, u.jmod, "application/octet-stream", { sha256: digest, customMetadata: { crc: file.crc } });
    await put(k.manifest, manifestText, "application/json");
    if (u.screen) await put(k.screen, u.screen, "image/png", { sha256: await sha256(u.screen) });
    await db.batch([
      db.prepare("UPDATE releases SET state = 'ready', published_at = " + NOW + " WHERE module_id = ? AND version = ?")
        .bind(file.id, file.version),
      ...relist(db, file.id),
      event(db, who, "release.publish", ["release", `${file.id}@${file.version}`], { sha256: digest, bytes: file.bytes }),
    ]);
  } catch (e) {
    await Promise.allSettled(written.map((key) => r2.delete(key)));
    await db.prepare("DELETE FROM releases WHERE module_id = ? AND version = ? AND state = 'pending'")
      .bind(file.id, file.version).run().catch(() => {});
    await db.prepare("DELETE FROM modules WHERE id = ? AND latest IS NULL AND NOT EXISTS (SELECT 1 FROM releases WHERE module_id = ?)")
      .bind(file.id, file.id).run().catch(() => {});
    throw e;
  }
  return { id: file.id, version: file.version, sha256: digest, bytes: file.bytes, crc: file.crc, file: fileUrl(k.jmod),
    screen: u.screen ? fileUrl(k.screen) : null };
}

export async function yank(env: Env, who: Principal, id: string, version: string, yanked: boolean, reason?: string) {
  const db = env.DB;
  const row = await db.prepare(
    `SELECT m.namespace, r.yanked FROM releases r JOIN modules m ON m.id = r.module_id
     WHERE r.module_id = ? AND r.version = ? AND r.state = 'ready'`,
  ).bind(id, version).first<{ namespace: string; yanked: number }>();
  if (!row) throw new HttpError(404, `no release ${id} ${version}`);
  if (!mayChange(who, row.namespace)) throw new HttpError(403, `${id} is in ${row.namespace}, which this token may not change`);
  if ((row.yanked === 1) === yanked) return; // already so: nothing changed, nothing logged
  await db.batch([
    db.prepare("UPDATE releases SET yanked = ?, yanked_reason = ? WHERE module_id = ? AND version = ?")
      .bind(yanked ? 1 : 0, yanked ? reason ?? null : null, id, version),
    ...relist(db, id),
    event(db, who, yanked ? "release.yank" : "release.unyank", ["release", `${id}@${version}`], reason ? { reason } : undefined),
  ]);
}
