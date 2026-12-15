// A signed-in browser (ADR 0023, ADR 0024): a random id in a cookie the page's script can't read, sent only over HTTPS and only
// with this site's own requests and top-level visits; D1 keeps its SHA-256. Thirty days, then sign in again. Signing
// out, suspending the account, changing its password, or an admin's revoking ends it. An account with a second factor
// gets a session in stage 'totp' first (five minutes, signing nobody in), and a new one once the code is right.
//
// An admin's powers need the second factor on (ADR 0024): without it, the session is an ordinary account's.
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

interface Row { user_id: number; login: string; is_admin: number; totp_at: string | null; email_verified_at: string | null;
  last_seen_at: string | null }

/** A signed-in browser: a principal, and what the account still lacks. */
export type WebPrincipal = Principal & { verified: boolean; adminWantsTotp: boolean; sessionHash: string };

/** The principal a request's session cookie names, or null. */
export async function sessionOf(db: D1Database, request: Request, cookies: AstroCookies, stage: "in" | "totp" = "in"):
  Promise<WebPrincipal | null> {
  const id = cookies.get(SESSION)?.value ?? "";
  if (!ID.test(id)) return null;
  const hash = await sha256(id);
  const row = await db.prepare(
    `SELECT s.user_id, u.login, u.is_admin, u.totp_at, u.email_verified_at, s.last_seen_at FROM sessions s
     JOIN users u ON u.id = s.user_id WHERE s.hash = ? AND s.stage = ? AND s.expires_at > ? AND u.suspended_at IS NULL`,
  ).bind(hash, stage, iso(Date.now())).first<Row>();
  if (!row) return null;
  if (!row.last_seen_at || Date.parse(row.last_seen_at) < Date.now() - 3600_000) {
    await db.prepare("UPDATE sessions SET last_seen_at = ? WHERE hash = ?").bind(iso(Date.now()), hash).run();
  }
  const admin = row.is_admin === 1 && row.totp_at !== null;
  return { userId: row.user_id, login: row.login, admin, tokenId: null, via: "web",
    scopes: [...SCOPES], namespaces: await namespacesOf(db, row.user_id), ...origin(request),
    verified: row.email_verified_at !== null, adminWantsTotp: row.is_admin === 1 && !admin, sessionHash: hash };
}

/** Start a session: its row, and the cookies (stage 'totp': the session cookie alone, for five minutes). */
export async function startSession(db: D1Database, cookies: AstroCookies, user: { id: number; login: string; admin: boolean },
  stage: "in" | "totp" = "in") {
  const id = newToken();
  const expires = Date.now() + (stage === "in" ? DAYS * 86400_000 : 300_000);
  await db.prepare("INSERT INTO sessions (hash, user_id, expires_at, last_seen_at, stage) VALUES (?, ?, ?, ?, ?)")
    .bind(await sha256(id), user.id, iso(expires), iso(Date.now()), stage).run();
  const common = { path: "/", secure: true, sameSite: "lax" as const, expires: new Date(expires) };
  cookies.set(SESSION, id, { ...common, httpOnly: true });
  if (stage === "in") cookies.set(WHO, whoValue(user), common);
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
