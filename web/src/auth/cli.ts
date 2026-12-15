// `jimos login` (ADR 0024): a computer asks for a token through a browser where the person is signed in, the way TVs
// sign in. The CLI starts a grant and holds its device code (secret; kept here as its SHA-256); the person opens
// /account/cli, compares the user code the CLI printed, and approves or denies; the CLI, polling, collects a token
// once. The token: publish and yank, the account's namespaces, a year. Nothing is typed into the terminal.
import { newToken, namespacesOf, SCOPES, type Principal } from "../registry/auth.ts";
import { event, origin } from "../registry/events.ts";
import { HttpError, sha256 } from "../registry/http.ts";
import { createToken } from "../registry/tokens.ts";
import { newUserCode, tokenName } from "./checks.ts";

const MINUTES = 10, INTERVAL = 2;
const iso = (ms: number) => new Date(ms).toISOString().replace(/\.\d+Z$/, "Z");

export interface Grant { user_code: string; name: string; created_at: string; expires_at: string;
  user_id: number | null; approved_at: string | null; denied_at: string | null; polled_at: string | null }

export async function startGrant(db: D1Database, site: string, name: unknown) {
  const computer = typeof name === "string" ? name.replace(/[^\w .:@-]/g, "").trim().slice(0, 55) : "";
  const device = newToken().slice(6);
  // Old grants go as new ones come: an hour after they expire (long enough to say "expired" to a late poll).
  await db.prepare("DELETE FROM cli_grants WHERE expires_at < ?").bind(iso(Date.now() - 3600_000)).run();
  for (let tries = 0; ; tries++) {
    const code = newUserCode();
    const made = await db.prepare(
      "INSERT INTO cli_grants (device_hash, user_code, name, expires_at) VALUES (?, ?, ?, ?) ON CONFLICT DO NOTHING",
    ).bind(await sha256(device), code, computer || "a computer", iso(Date.now() + MINUTES * 60_000)).run();
    if (made.meta.changes) {
      return { device_code: device, user_code: code, verify_url: `${site}/account/cli?code=${code}`,
        interval: INTERVAL, expires_in: MINUTES * 60 };
    }
    if (tries > 4) throw new HttpError(503, "try again");
  }
}

export const grantByCode = (db: D1Database, code: string) =>
  db.prepare("SELECT * FROM cli_grants WHERE user_code = ?").bind(code).first<Grant>();

/** The person's answer, from /account/cli. Only an open grant, once. */
export async function answerGrant(db: D1Database, who: Principal, code: string, approve: boolean) {
  const g = await grantByCode(db, code);
  if (!g || g.expires_at <= iso(Date.now())) throw new HttpError(410, "that code has expired: run jimos login again");
  if (g.approved_at || g.denied_at) throw new HttpError(409, "that code has been answered already");
  const at = iso(Date.now());
  await db.batch([
    db.prepare(`UPDATE cli_grants SET user_id = ?, ${approve ? "approved_at" : "denied_at"} = ? WHERE user_code = ?`)
      .bind(who.userId, at, code),
    event(db, who, approve ? "cli.approve" : "cli.deny", ["user", who.userId], { computer: g.name, code }),
  ]);
}

/** The CLI asking: pending (202), the token once (200), denied (403), expired (410), too soon (429). */
export async function pollGrant(db: D1Database, request: Request, device: unknown): Promise<{ status: number; body: unknown }> {
  if (typeof device !== "string" || !/^[A-Za-z0-9_-]{43}$/.test(device)) throw new HttpError(400, "device_code: as start gave it");
  const hash = await sha256(device);
  const g = await db.prepare("SELECT * FROM cli_grants WHERE device_hash = ?").bind(hash).first<Grant>();
  const now = Date.now();
  if (!g) return { status: 410, body: { error: "expired" } };
  if (g.denied_at) return { status: 403, body: { error: "denied" } };
  if (!g.approved_at) {
    if (Date.parse(g.expires_at) <= now) return { status: 410, body: { error: "expired" } };
    if (g.polled_at && Date.parse(g.polled_at) > now - (INTERVAL - 0.5) * 1000) return { status: 429, body: { error: "slow down" } };
    await db.prepare("UPDATE cli_grants SET polled_at = ? WHERE device_hash = ?").bind(iso(now), hash).run();
    return { status: 202, body: { status: "pending" } };
  }
  // Approved: spend it (once, even with two polls at the same moment; its cli.approve event stays), then the token.
  const spent = await db.prepare("DELETE FROM cli_grants WHERE device_hash = ?").bind(hash).run();
  if (!spent.meta.changes) return { status: 410, body: { error: "expired" } };
  const u = await db.prepare("SELECT id, login FROM users WHERE id = ? AND suspended_at IS NULL").bind(g.user_id).first<{ id: number; login: string }>();
  if (!u) return { status: 403, body: { error: "denied" } };
  const who: Principal = { userId: u.id, login: u.login, admin: false, tokenId: null, via: "web", scopes: [...SCOPES],
    namespaces: await namespacesOf(db, u.id), ...origin(request) };
  const t = await createToken(db, who, { name: tokenName(g.name), scopes: ["publish", "yank"], days: 365 });
  return { status: 200, body: { token: t.token, login: u.login, scopes: t.scopes, namespaces: who.namespaces, expires_at: t.expires_at } };
}
