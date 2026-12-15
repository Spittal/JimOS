// Who is asking (ADR 0022, ADR 0023). Two ways in, one principal:
//   - an API token, `jimos_` and 43 base64url characters (256 random bits), for the CLI: made on /account/ by a
//     signed-in developer (or by another token with the tokens scope), with scopes and optionally narrower namespaces;
//     kept in D1 as its SHA-256 only, shown once when made. Sent as `Authorization: Bearer`, never a cookie.
//   - a signed-in browser (src/auth/): an account's username and password (and its second factor), for /account/ and
//     /admin/. Its forms are checked for their origin (src/auth/guard.ts); the admin's powers are only there, never a
//     token's. The CLI gets its token through one (`jimos login`, src/auth/cli.ts).
// There is no master key: the Cloudflare account is the way back in (migrations/0003).
import { origin } from "./events.ts";
import { HttpError, sha256 } from "./http.ts";

export const SCOPES = ["publish", "yank", "tokens"] as const;

/** The registry's own account: owns org.jimos, and nobody signs in as it. */
export const SYSTEM_ID = 1;
export type Scope = (typeof SCOPES)[number];

export interface Principal {
  userId: number;
  login: string;
  admin: boolean;
  tokenId: number | null; // null: a signed-in browser
  via: "api" | "web";
  scopes: Scope[];
  namespaces: string[]; // the prefixes it may publish under
  ray: string | null;
  country: string | null;
}

const TOKEN = /^jimos_[A-Za-z0-9_-]{43}$/;

export function newToken(): string {
  const bytes = crypto.getRandomValues(new Uint8Array(32));
  return "jimos_" + btoa(String.fromCharCode(...bytes)).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}

interface TokenRow {
  id: number; user_id: number; login: string; is_admin: number; scopes: string; namespaces: string | null;
  last_used_at: string | null;
}

/** The prefixes an account may publish under: those it owns and those it is a member of. */
export async function namespacesOf(db: D1Database, userId: number): Promise<string[]> {
  const rows = await db.prepare(
    `SELECT prefix FROM namespaces WHERE owner_id = ?1 UNION SELECT prefix FROM namespace_members WHERE user_id = ?1
     ORDER BY prefix`,
  ).bind(userId).all<{ prefix: string }>();
  return rows.results.map((r) => r.prefix);
}

/** The principal a request's bearer token names, or an HttpError 401. */
export async function authenticate(request: Request, env: Env): Promise<Principal> {
  const header = request.headers.get("Authorization") ?? "";
  const token = header.startsWith("Bearer ") ? header.slice(7).trim() : "";
  if (!TOKEN.test(token)) throw new HttpError(401, "a registry token is needed (Authorization: Bearer jimos_...)");
  const hash = await sha256(token);
  const db = env.DB;
  const now = new Date().toISOString();
  const row = await db.prepare(
    `SELECT t.id, t.user_id, u.login, u.is_admin, t.scopes, t.namespaces, t.last_used_at FROM tokens t
     JOIN users u ON u.id = t.user_id
     WHERE t.hash = ? AND t.revoked_at IS NULL AND (t.expires_at IS NULL OR t.expires_at > ?) AND u.suspended_at IS NULL`,
  ).bind(hash, now).first<TokenRow>();
  if (!row) throw new HttpError(401, "that token isn't one the registry knows, or it was revoked or has expired");
  const narrowed: string[] | null = row.namespaces ? JSON.parse(row.namespaces) : null;
  const namespaces = (await namespacesOf(db, row.user_id)).filter((p) => !narrowed || narrowed.includes(p));
  // When it was last used, to the hour: one write an hour at most, not one a request.
  if (!row.last_used_at || Date.parse(row.last_used_at) < Date.now() - 3600_000) {
    await db.prepare("UPDATE tokens SET last_used_at = ? WHERE id = ?").bind(now, row.id).run();
  }
  return { userId: row.user_id, login: row.login, admin: row.is_admin === 1, tokenId: row.id, via: "api",
    scopes: JSON.parse(row.scopes), namespaces, ...origin(request) };
}

export function need(who: Principal, scope: Scope): void {
  if (!who.scopes.includes(scope)) throw new HttpError(403, `this token hasn't the ${scope} scope`);
}

/** The namespace an id is published under: the longest prefix the principal owns that it starts with. */
export function namespaceFor(who: Principal, id: string): string {
  const match = who.namespaces.filter((p) => id.startsWith(p + ".")).sort((a, b) => b.length - a.length)[0];
  if (!match) {
    throw new HttpError(403, `${id} isn't in a namespace this token may publish under` +
      (who.namespaces.length ? ` (${who.namespaces.map((p) => p + ".*").join(", ")})` : ""));
  }
  return match;
}
