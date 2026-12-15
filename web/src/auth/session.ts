// A signed-in browser (ADR 0023): a random id in a cookie the page's script can't read, sent only over HTTPS and only
// with this site's own requests and top-level visits; D1 keeps its SHA-256. Thirty days, then sign in again. Signing
// out, suspending the account, or an admin's revoking ends it.
//
// A second cookie, readable by script and holding nothing secret, says who is signed in, so a page cached for
// everyone (the footer is on every page) can show the account's name: it opens nothing.
import type { AstroCookies } from "astro";
import { namespacesOf, newToken, SCOPES, type Principal } from "../registry/auth.ts";
import { origin } from "../registry/events.ts";
import { sha256 } from "../registry/http.ts";

export const SESSION = "__Host-jimos_session";
export const WHO = "jimos_who";
const DAYS = 30;
const ID = /^jimos_[A-Za-z0-9_-]{43}$/;

const iso = (ms: number) => new Date(ms).toISOString().replace(/\.\d+Z$/, "Z");

interface Row { user_id: number; login: string; is_admin: number; last_seen_at: string | null }

/** The principal a request's session cookie names, or null. */
export async function sessionOf(db: D1Database, request: Request, cookies: AstroCookies): Promise<Principal | null> {
  const id = cookies.get(SESSION)?.value ?? "";
  if (!ID.test(id)) return null;
  const hash = await sha256(id);
  const row = await db.prepare(
    `SELECT s.user_id, u.login, u.is_admin, s.last_seen_at FROM sessions s JOIN users u ON u.id = s.user_id
     WHERE s.hash = ? AND s.expires_at > ? AND u.suspended_at IS NULL`,
  ).bind(hash, iso(Date.now())).first<Row>();
  if (!row) return null;
  if (!row.last_seen_at || Date.parse(row.last_seen_at) < Date.now() - 3600_000) {
    await db.prepare("UPDATE sessions SET last_seen_at = ? WHERE hash = ?").bind(iso(Date.now()), hash).run();
  }
  return { userId: row.user_id, login: row.login, admin: row.is_admin === 1, tokenId: null, via: "web",
    scopes: [...SCOPES], namespaces: await namespacesOf(db, row.user_id), ...origin(request) };
}

/** Start a session: its row, and the two cookies. */
export async function startSession(db: D1Database, cookies: AstroCookies, user: { id: number; login: string; admin: boolean }) {
  const id = newToken();
  const expires = Date.now() + DAYS * 86400_000;
  await db.prepare("INSERT INTO sessions (hash, user_id, expires_at, last_seen_at) VALUES (?, ?, ?, ?)")
    .bind(await sha256(id), user.id, iso(expires), iso(Date.now())).run();
  const common = { path: "/", secure: true, sameSite: "lax" as const, expires: new Date(expires) };
  cookies.set(SESSION, id, { ...common, httpOnly: true });
  cookies.set(WHO, whoValue(user), common);
}

export function whoValue(user: { login: string; admin: boolean }): string {
  return user.login + (user.admin ? ":admin" : "");
}

/** End this browser's session (its row and its cookies). */
export async function endSession(db: D1Database, cookies: AstroCookies) {
  const id = cookies.get(SESSION)?.value ?? "";
  if (ID.test(id)) await db.prepare("DELETE FROM sessions WHERE hash = ?").bind(await sha256(id)).run();
  cookies.delete(SESSION, { path: "/", secure: true, httpOnly: true, sameSite: "lax" });
  cookies.delete(WHO, { path: "/", secure: true, sameSite: "lax" });
}

/** Every session an account has (suspending it, taking its admin away): it signs in again, or can't. */
export function endSessionsOf(db: D1Database, userId: number) {
  return db.prepare("DELETE FROM sessions WHERE user_id = ?").bind(userId);
}
