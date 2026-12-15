// API tokens, made and revoked: by the API (a token with the tokens scope), by /account/ (a signed-in developer, for
// themself), and revoked by /admin/ (an admin, anyone's). Each change writes its event in the same batch.
import { newToken, SCOPES, type Principal, type Scope } from "./auth.ts";
import { event } from "./events.ts";
import { HttpError, sha256 } from "./http.ts";

export interface TokenRequest { name: unknown; scopes: unknown; namespaces?: unknown; days?: unknown }

export interface TokenListing {
  id: number; name: string; hint: string; scopes: Scope[]; namespaces: string[] | null;
  created_at: string; expires_at: string | null; last_used_at: string | null; revoked_at: string | null;
}

export async function listTokens(db: D1Database, userId: number): Promise<TokenListing[]> {
  const rows = await db.prepare(
    `SELECT id, name, hint, scopes, namespaces, created_at, expires_at, last_used_at, revoked_at FROM tokens
     WHERE user_id = ? ORDER BY revoked_at IS NOT NULL, id DESC`,
  ).bind(userId).all<Record<string, unknown>>();
  return rows.results.map((t) => ({ ...t, scopes: JSON.parse(String(t.scopes)),
    namespaces: t.namespaces ? JSON.parse(String(t.namespaces)) : null }) as TokenListing);
}

/** A new token for the principal's own account: never more than the principal has. Its value is in the answer, once. */
export async function createToken(db: D1Database, who: Principal, b: TokenRequest) {
  const { name, scopes, namespaces, days } = b;
  if (typeof name !== "string" || !/^[\w .:@-]{1,60}$/.test(name)) throw new HttpError(400, "name: 1 to 60 letters, digits, spaces or . : @ -");
  if (!Array.isArray(scopes) || !scopes.length || !scopes.every((s) => (SCOPES as readonly unknown[]).includes(s))) {
    throw new HttpError(400, `scopes: a list of ${SCOPES.join(", ")}`);
  }
  const over = (scopes as string[]).filter((s) => !(who.scopes as string[]).includes(s));
  if (over.length) throw new HttpError(403, `this token can't give what it hasn't: ${over.join(", ")}`);
  if (namespaces !== undefined && namespaces !== null && !(Array.isArray(namespaces) && namespaces.length &&
    namespaces.every((p) => typeof p === "string" && who.namespaces.includes(p)))) {
    throw new HttpError(400, `namespaces: a list of yours (${who.namespaces.join(", ") || "you have none"})`);
  }
  if (days !== undefined && days !== null && !(Number.isInteger(days) && (days as number) >= 1 && (days as number) <= 366)) {
    throw new HttpError(400, "days: 1 to 366");
  }
  const token = newToken();
  const expires = days ? new Date(Date.now() + (days as number) * 86400_000).toISOString().replace(/\.\d+Z$/, "Z") : null;
  const narrowed = Array.isArray(namespaces) ? (namespaces as string[]) : null;
  const made = await db.prepare(
    `INSERT INTO tokens (user_id, hash, hint, name, scopes, namespaces, expires_at) VALUES (?, ?, ?, ?, ?, ?, ?) RETURNING id`,
  ).bind(who.userId, await sha256(token), token.slice(0, 10), name, JSON.stringify(scopes),
    narrowed ? JSON.stringify(narrowed) : null, expires).first<{ id: number }>();
  const id = made!.id;
  await event(db, who, "token.create", ["token", id], { name, scopes, namespaces: narrowed, expires_at: expires }).run();
  return { id, name, token, scopes: scopes as Scope[], namespaces: narrowed, expires_at: expires };
}

/** Revoke a token: the principal's own, or anyone's for an admin signed in. */
export async function revokeToken(db: D1Database, who: Principal, id: number) {
  if (!Number.isInteger(id) || id < 1) throw new HttpError(400, "?id=N");
  const anyone = who.admin && who.via === "web";
  const row = await db.prepare("SELECT user_id, name FROM tokens WHERE id = ? AND revoked_at IS NULL")
    .bind(id).first<{ user_id: number; name: string }>();
  if (!row || (row.user_id !== who.userId && !anyone)) throw new HttpError(404, "no such token of yours, or it is revoked already");
  await db.batch([
    db.prepare("UPDATE tokens SET revoked_at = strftime('%Y-%m-%dT%H:%M:%SZ', 'now') WHERE id = ?").bind(id),
    event(db, who, "token.revoke", ["token", id], { name: row.name, ...(row.user_id !== who.userId ? { of: row.user_id } : {}) }),
  ]);
}
