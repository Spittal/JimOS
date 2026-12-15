// What /admin/ reads and changes (ADR 0023). Every change is the admin's, signed in, and writes its event in the same
// batch; the log itself is never changed. Nothing here deletes a module, a release or an account.
import { SYSTEM_ID, type Principal } from "../registry/auth.ts";
import { event, type Action } from "../registry/events.ts";
import { HttpError } from "../registry/http.ts";
import { ID } from "../registry/views.ts";
import { endSessionsOf } from "../auth/session.ts";

const NOW = "strftime('%Y-%m-%dT%H:%M:%SZ', 'now')";
const day = (offset: number) => new Date(Date.now() - offset * 86400_000).toISOString().slice(0, 10);

// ---- the overview ----

export interface Stats {
  users: number; admins: number; suspended: number; signedIn30: number;
  modules: number; hidden: number; byKind: { kind: string; n: number }[];
  releases: number; yanked: number; privileged: number; tokens: number; namespaces: number;
  publishes7: number; publishes30: number; downloads7: number; downloads30: number; downloadsAll: number;
  perDay: { day: string; publishes: number; downloads: number }[];
  topDownloads: { module_id: string; n: number }[];
}

export async function stats(db: D1Database): Promise<Stats> {
  const d7 = day(7), d30 = day(29);
  const one = (sql: string, ...args: unknown[]) => db.prepare(sql).bind(...args);
  const r = await db.batch([
    one(`SELECT count(*) AS users, sum(is_admin) AS admins, sum(suspended_at IS NOT NULL) AS suspended,
           sum(signed_in_at >= ?) AS signedIn30 FROM users WHERE id != ${SYSTEM_ID}`, d30),
    one(`SELECT count(*) AS modules, sum(hidden_at IS NOT NULL) AS hidden FROM modules WHERE latest IS NOT NULL`),
    one(`SELECT kind, count(*) AS n FROM modules WHERE latest IS NOT NULL AND hidden_at IS NULL GROUP BY kind ORDER BY n DESC, kind`),
    one(`SELECT count(*) AS releases, sum(yanked) AS yanked, sum(privileged) AS privileged FROM releases WHERE state = 'ready'`),
    one(`SELECT count(*) AS n FROM tokens WHERE revoked_at IS NULL AND (expires_at IS NULL OR expires_at > ${NOW})`),
    one(`SELECT count(*) AS n FROM namespaces`),
    one(`SELECT sum(at >= ?) AS p7, sum(at >= ?) AS p30 FROM events WHERE action = 'release.publish'`, d7, d30),
    one(`SELECT sum(CASE WHEN day >= ? THEN count END) AS d7, sum(CASE WHEN day >= ? THEN count END) AS d30,
           sum(count) AS dall FROM downloads`, d7, d30),
    one(`SELECT substr(at, 1, 10) AS day, count(*) AS n FROM events WHERE action = 'release.publish' AND at >= ? GROUP BY 1`, d30),
    one(`SELECT day, sum(count) AS n FROM downloads WHERE day >= ? GROUP BY day`, d30),
    one(`SELECT module_id, sum(count) AS n FROM downloads WHERE day >= ? GROUP BY module_id ORDER BY n DESC LIMIT 10`, d30),
  ]);
  const row = (i: number) => (r[i].results[0] ?? {}) as Record<string, number | null>;
  const n = (v: number | null | undefined) => v ?? 0;
  const pub = new Map((r[8].results as { day: string; n: number }[]).map((x) => [x.day, x.n]));
  const dl = new Map((r[9].results as { day: string; n: number }[]).map((x) => [x.day, x.n]));
  const perDay = Array.from({ length: 30 }, (_, i) => day(29 - i)).map((d) => ({ day: d, publishes: pub.get(d) ?? 0, downloads: dl.get(d) ?? 0 }));
  return {
    users: n(row(0).users), admins: n(row(0).admins), suspended: n(row(0).suspended), signedIn30: n(row(0).signedIn30),
    modules: n(row(1).modules), hidden: n(row(1).hidden), byKind: r[2].results as { kind: string; n: number }[],
    releases: n(row(3).releases), yanked: n(row(3).yanked), privileged: n(row(3).privileged),
    tokens: n(row(4).n), namespaces: n(row(5).n), publishes7: n(row(6).p7), publishes30: n(row(6).p30),
    downloads7: n(row(7).d7), downloads30: n(row(7).d30), downloadsAll: n(row(7).dall), perDay,
    topDownloads: r[10].results as { module_id: string; n: number }[],
  };
}

// ---- the log ----

export interface EventRow {
  id: number; at: string; actor_id: number | null; actor: string | null; token_id: number | null; via: string;
  action: string; target_type: string; target_id: string; detail: string | null; ray: string | null; country: string | null;
}

export interface EventFilter { action?: string; actor?: string; target?: string; before?: number }
export const EVENTS_PAGE = 50;

/** Newest first, a page at a time (`before`: the id to go below). `action` may be a prefix ("release."). */
export async function events(db: D1Database, f: EventFilter = {}, limit = EVENTS_PAGE): Promise<EventRow[]> {
  const where: string[] = [], args: unknown[] = [];
  if (f.action) {
    if (f.action.endsWith(".")) { where.push("e.action LIKE ? ESCAPE '\\'"); args.push(f.action.replace(/[\\%_]/g, (c) => "\\" + c) + "%"); }
    else { where.push("e.action = ?"); args.push(f.action); }
  }
  if (f.actor) { where.push("u.login = ?"); args.push(f.actor); }
  if (f.target) {
    // a module's id finds its releases too
    where.push("(e.target_id = ? OR (e.target_type = 'release' AND e.target_id LIKE ? ESCAPE '\\'))");
    args.push(f.target, f.target.replace(/[\\%_]/g, (c) => "\\" + c) + "@%");
  }
  if (f.before) { where.push("e.id < ?"); args.push(f.before); }
  const rows = await db.prepare(
    `SELECT e.*, u.login AS actor FROM events e LEFT JOIN users u ON u.id = e.actor_id
     ${where.length ? "WHERE " + where.join(" AND ") : ""} ORDER BY e.id DESC LIMIT ?`,
  ).bind(...args, limit).all<EventRow>();
  return rows.results;
}

export async function actionsSeen(db: D1Database): Promise<string[]> {
  const rows = await db.prepare("SELECT DISTINCT action FROM events ORDER BY action").all<{ action: string }>();
  return rows.results.map((r) => r.action);
}

// ---- accounts ----

export interface UserRow {
  id: number; login: string; name: string | null; email: string | null; email_verified_at: string | null;
  totp_at: string | null; is_admin: number; created_at: string;
  signed_in_at: string | null; suspended_at: string | null; suspended_reason: string | null;
  modules: number; tokens: number;
}

export async function users(db: D1Database, q = ""): Promise<UserRow[]> {
  const like = `%${q.replace(/[\\%_]/g, (c) => "\\" + c)}%`;
  const rows = await db.prepare(
    `SELECT u.id, u.login, u.name, u.email, u.email_verified_at, u.totp_at, u.is_admin, u.created_at, u.signed_in_at,
       u.suspended_at, u.suspended_reason, (SELECT count(*) FROM modules m WHERE m.namespace IN
        (SELECT prefix FROM namespaces WHERE owner_id = u.id UNION SELECT prefix FROM namespace_members WHERE user_id = u.id))
        AS modules,
       (SELECT count(*) FROM tokens t WHERE t.user_id = u.id AND t.revoked_at IS NULL) AS tokens
     FROM users u WHERE u.login LIKE ?1 ESCAPE '\\' OR u.name LIKE ?1 ESCAPE '\\' OR u.email LIKE ?1 ESCAPE '\\' ORDER BY u.is_admin DESC, u.login`,
  ).bind(like).all<UserRow>();
  return rows.results;
}

export async function user(db: D1Database, login: string): Promise<UserRow | null> {
  return (await users(db, "")).find((u) => u.login === login) ?? null;
}

async function target(db: D1Database, userId: number) {
  const u = await db.prepare("SELECT id, login, is_admin, suspended_at, totp_at FROM users WHERE id = ?").bind(userId)
    .first<{ id: number; login: string; is_admin: number; suspended_at: string | null; totp_at: string | null }>();
  if (!u) throw new HttpError(404, "no such account");
  if (u.id === SYSTEM_ID) throw new HttpError(400, "the registry's own account isn't one anyone signs in as");
  return u;
}

export async function setAdmin(db: D1Database, who: Principal, userId: number, admin: boolean) {
  const u = await target(db, userId);
  if ((u.is_admin === 1) === admin) return;
  if (!admin && u.id === who.userId) throw new HttpError(400, "another admin takes yours away: you can't lock yourself out here");
  await db.batch([
    db.prepare("UPDATE users SET is_admin = ? WHERE id = ?").bind(admin ? 1 : 0, u.id),
    // Their browsers sign in again, so the footer's ADMIN follows the change.
    endSessionsOf(db, u.id),
    event(db, who, admin ? "user.admin.grant" : "user.admin.revoke", ["user", u.id], { login: u.login }),
  ]);
}

export async function suspend(db: D1Database, who: Principal, userId: number, reason: string, suspended: boolean) {
  const u = await target(db, userId);
  if ((u.suspended_at !== null) === suspended) return;
  if (suspended && u.id === who.userId) throw new HttpError(400, "you can't suspend yourself");
  if (suspended && !reason) throw new HttpError(400, "say why: the reason is kept in the log");
  await db.batch([
    db.prepare(`UPDATE users SET suspended_at = ${suspended ? NOW : "NULL"}, suspended_reason = ? WHERE id = ?`)
      .bind(suspended ? reason : null, u.id),
    endSessionsOf(db, u.id),
    event(db, who, suspended ? "user.suspend" : "user.restore", ["user", u.id], { login: u.login, ...(reason ? { reason } : {}) }),
  ]);
}

/** Turn off someone's second factor: they lost the app. They sign in with the password alone, then turn it on again. */
export async function clearTotp(db: D1Database, who: Principal, userId: number, reason: string) {
  const u = await target(db, userId);
  if (!u.totp_at) return;
  if (u.id === who.userId) throw new HttpError(400, "another admin turns yours off: you can't lock yourself out here");
  if (!reason) throw new HttpError(400, "say why: the reason is kept in the log");
  await db.batch([
    db.prepare("UPDATE users SET totp_at = NULL, totp_secret = NULL, totp_step = NULL WHERE id = ?").bind(u.id),
    endSessionsOf(db, u.id),
    event(db, who, "user.totp.clear", ["user", u.id], { login: u.login, reason }),
  ]);
}

// ---- modules ----

export interface AdminModuleRow {
  id: string; namespace: string; name: string; kind: string; latest: string; privileged: number; source: string | null;
  hidden_at: string | null; hidden_reason: string | null; created_at: string; updated_at: string;
  releases: number; yanked: number; downloads30: number; downloads: number;
}

export async function modules(db: D1Database, q = ""): Promise<AdminModuleRow[]> {
  const like = `%${q.toLowerCase().replace(/[\\%_]/g, (c) => "\\" + c)}%`;
  const rows = await db.prepare(
    `SELECT m.id, m.namespace, m.name, m.kind, m.latest, m.privileged, m.source, m.hidden_at, m.hidden_reason,
       m.created_at, m.updated_at,
       (SELECT count(*) FROM releases r WHERE r.module_id = m.id AND r.state = 'ready') AS releases,
       (SELECT count(*) FROM releases r WHERE r.module_id = m.id AND r.yanked = 1) AS yanked,
       (SELECT coalesce(sum(count), 0) FROM downloads d WHERE d.module_id = m.id AND d.day >= ?2) AS downloads30,
       (SELECT coalesce(sum(count), 0) FROM downloads d WHERE d.module_id = m.id) AS downloads
     FROM modules m WHERE m.id LIKE ?1 ESCAPE '\\' OR lower(m.name) LIKE ?1 ESCAPE '\\'
     ORDER BY m.hidden_at IS NULL, m.latest IS NULL, m.name`,
  ).bind(like, day(29)).all<AdminModuleRow>();
  return rows.results;
}

export async function moduleRow(db: D1Database, id: string): Promise<AdminModuleRow | null> {
  return (await modules(db, "")).find((m) => m.id === id) ?? null;
}

export async function releaseDownloads(db: D1Database, id: string): Promise<Map<string, number>> {
  const rows = await db.prepare("SELECT version, sum(count) AS n FROM downloads WHERE module_id = ? GROUP BY version")
    .bind(id).all<{ version: string; n: number }>();
  return new Map(rows.results.map((r) => [r.version, r.n]));
}

async function moduleExists(db: D1Database, id: string) {
  const m = await db.prepare("SELECT id, hidden_at, source FROM modules WHERE id = ?").bind(id)
    .first<{ id: string; hidden_at: string | null; source: string | null }>();
  if (!m) throw new HttpError(404, "no such module");
  return m;
}

const bump = (db: D1Database) => db.prepare("UPDATE registry SET value = value + 1 WHERE key = 'generation'");

/** Hide a module from every listing and the index, or show it again. Its files stay where they are. */
export async function hide(db: D1Database, who: Principal, id: string, hidden: boolean, reason: string) {
  const m = await moduleExists(db, id);
  if ((m.hidden_at !== null) === hidden) return;
  if (hidden && !reason) throw new HttpError(400, "say why: the reason is kept in the log");
  await db.batch([
    db.prepare(`UPDATE modules SET hidden_at = ${hidden ? NOW : "NULL"}, hidden_reason = ? WHERE id = ?`)
      .bind(hidden ? reason : null, id),
    bump(db),
    event(db, who, hidden ? "module.hide" : "module.show", ["module", id], reason ? { reason } : undefined),
  ]);
}

/** The listing's source address, an admin's over each release's own; empty: the newest release's again. */
export async function editSource(db: D1Database, who: Principal, id: string, source: string) {
  const m = await moduleExists(db, id);
  let next: string | null = null;
  if (source) {
    let url: URL | null = null;
    try { url = new URL(source); } catch { url = null; }
    if (!url || url.protocol !== "https:" || url.username || url.password || source.length > 300) {
      throw new HttpError(400, "source: an https address of at most 300 characters, or nothing (the release's own)");
    }
    next = url.href;
  }
  await db.batch([
    db.prepare(`UPDATE modules SET source_override = ?1, updated_at = ${NOW},
                  source = COALESCE(?1, (SELECT source FROM releases WHERE module_id = ?2 AND version = modules.latest))
                WHERE id = ?2`).bind(next, id),
    bump(db),
    event(db, who, "module.edit", ["module", id], { source: [m.source, next ?? "(the release's own)"] }),
  ]);
}

// ---- namespaces ----

export interface NamespaceRow {
  prefix: string; owner_id: number; owner: string; verified_by: string; created_at: string; modules: number;
  members: string; // JSON list of logins
}

export async function namespaces(db: D1Database): Promise<NamespaceRow[]> {
  const rows = await db.prepare(
    `SELECT n.prefix, n.owner_id, u.login AS owner, n.verified_by, n.created_at,
       (SELECT count(*) FROM modules m WHERE m.namespace = n.prefix) AS modules,
       (SELECT json_group_array(mu.login) FROM namespace_members nm JOIN users mu ON mu.id = nm.user_id
          WHERE nm.prefix = n.prefix) AS members
     FROM namespaces n JOIN users u ON u.id = n.owner_id ORDER BY n.verified_by = 'reserved' DESC, n.prefix`,
  ).all<NamespaceRow>();
  return rows.results;
}

async function userByLogin(db: D1Database, login: string) {
  const u = await db.prepare("SELECT id, login FROM users WHERE login = ?").bind(login).first<{ id: number; login: string }>();
  if (!u) throw new HttpError(404, `no account ${login}: they sign in once first`);
  return u;
}

async function namespaceExists(db: D1Database, prefix: string) {
  const n = await db.prepare("SELECT prefix, owner_id FROM namespaces WHERE prefix = ?").bind(prefix)
    .first<{ prefix: string; owner_id: number }>();
  if (!n) throw new HttpError(404, "no such namespace");
  return n;
}

/** A namespace for an account, reserved by an admin (a project's, an organisation's). */
export async function reserve(db: D1Database, who: Principal, prefix: string, ownerLogin: string) {
  if (!ID.test(`${prefix}.x`) || prefix.length > 100) throw new HttpError(400, "a namespace is an id's start: lowercase words joined by dots, as org.example");
  const owner = await userByLogin(db, ownerLogin);
  if (await db.prepare("SELECT 1 FROM namespaces WHERE prefix = ?").bind(prefix).first()) throw new HttpError(409, `${prefix} is taken`);
  await db.batch([
    db.prepare("INSERT INTO namespaces (prefix, owner_id, verified_by) VALUES (?, ?, 'reserved')").bind(prefix, owner.id),
    event(db, who, "namespace.reserve", ["namespace", prefix], { owner: owner.login, verified_by: "reserved" }),
  ]);
}

export async function transfer(db: D1Database, who: Principal, prefix: string, ownerLogin: string) {
  const n = await namespaceExists(db, prefix);
  const owner = await userByLogin(db, ownerLogin);
  if (n.owner_id === owner.id) return;
  const before = await db.prepare("SELECT login FROM users WHERE id = ?").bind(n.owner_id).first<{ login: string }>();
  await db.batch([
    db.prepare("UPDATE namespaces SET owner_id = ? WHERE prefix = ?").bind(owner.id, prefix),
    db.prepare("DELETE FROM namespace_members WHERE prefix = ? AND user_id = ?").bind(prefix, owner.id),
    event(db, who, "namespace.transfer", ["namespace", prefix], { owner: [before?.login ?? null, owner.login] }),
  ]);
}

export async function member(db: D1Database, who: Principal, prefix: string, login: string, add: boolean) {
  const n = await namespaceExists(db, prefix);
  const u = await userByLogin(db, login);
  if (add && n.owner_id === u.id) throw new HttpError(400, `${login} owns ${prefix} already`);
  const is = await db.prepare("SELECT 1 FROM namespace_members WHERE prefix = ? AND user_id = ?").bind(prefix, u.id).first();
  if (Boolean(is) === add) return;
  const action: Action = add ? "namespace.member.add" : "namespace.member.remove";
  await db.batch([
    add ? db.prepare("INSERT INTO namespace_members (prefix, user_id) VALUES (?, ?)").bind(prefix, u.id)
      : db.prepare("DELETE FROM namespace_members WHERE prefix = ? AND user_id = ?").bind(prefix, u.id),
    event(db, who, action, ["namespace", prefix], { member: u.login }),
  ]);
}
