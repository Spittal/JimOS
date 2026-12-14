// Who is asking (ADR 0022). For now two kinds of key, both bearer tokens of the same form, `jimos_` and 43 base64url
// characters (256 random bits):
//   - the master key: the registry's own account (`jimos`, which owns org.jimos). Only its SHA-256 is anywhere the
//     registry can read: the Worker secret REGISTRY_ROOT_KEY_SHA256 (locally, web/.dev.vars). Rotated by changing the
//     secret; made by `npm run registry -- key`.
//   - an API token: made with the master key (or a token allowed to make tokens), for one user, with scopes and
//     optionally narrower namespaces; kept in D1 as its SHA-256 only, shown once when made.
// GitHub sign-in (OAuth, the device flow for the CLI) will make users and their io.github.<login> namespaces; tokens
// then belong to them. Nothing here uses a cookie, so no request can be forged from another site.
import { HttpError, sha256 } from "./http.ts";

export const SCOPES = ["publish", "yank", "tokens"] as const;
export type Scope = (typeof SCOPES)[number];

export interface Principal {
  userId: number;
  login: string;
  tokenId: number | null; // null: the master key
  scopes: Scope[];
  namespaces: string[]; // the prefixes it may publish under
}

const TOKEN = /^jimos_[A-Za-z0-9_-]{43}$/;

export function newToken(): string {
  const bytes = crypto.getRandomValues(new Uint8Array(32));
  return "jimos_" + btoa(String.fromCharCode(...bytes)).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}

function equal(a: string, b: string): boolean {
  if (a.length !== b.length) return false;
  let d = 0;
  for (let i = 0; i < a.length; i++) d |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return d === 0;
}

interface TokenRow { id: number; user_id: number; login: string; scopes: string; namespaces: string | null; last_used_at: string | null }

/** The principal a request's bearer token names, or an HttpError 401. */
export async function authenticate(request: Request, env: Env): Promise<Principal> {
  const header = request.headers.get("Authorization") ?? "";
  const token = header.startsWith("Bearer ") ? header.slice(7).trim() : "";
  if (!TOKEN.test(token)) throw new HttpError(401, "a registry token is needed (Authorization: Bearer jimos_...)");
  const hash = await sha256(token);
  const db = env.DB;
  const root = (env as unknown as { REGISTRY_ROOT_KEY_SHA256?: string }).REGISTRY_ROOT_KEY_SHA256?.trim().toLowerCase();
  if (root && /^[0-9a-f]{64}$/.test(root) && equal(hash, root)) {
    const owned = await db.prepare("SELECT prefix FROM namespaces WHERE owner_id = 1").all<{ prefix: string }>();
    return { userId: 1, login: "jimos", tokenId: null, scopes: [...SCOPES], namespaces: owned.results.map((r) => r.prefix) };
  }
  const now = new Date().toISOString();
  const row = await db.prepare(
    `SELECT t.id, t.user_id, u.login, t.scopes, t.namespaces, t.last_used_at FROM tokens t JOIN users u ON u.id = t.user_id
     WHERE t.hash = ? AND t.revoked_at IS NULL AND (t.expires_at IS NULL OR t.expires_at > ?)`,
  ).bind(hash, now).first<TokenRow>();
  if (!row) throw new HttpError(401, "that token isn't one the registry knows, or it was revoked or has expired");
  const owned = await db.prepare("SELECT prefix FROM namespaces WHERE owner_id = ?").bind(row.user_id).all<{ prefix: string }>();
  const narrowed: string[] | null = row.namespaces ? JSON.parse(row.namespaces) : null;
  const namespaces = owned.results.map((r) => r.prefix).filter((p) => !narrowed || narrowed.includes(p));
  // When it was last used, to the hour: one write an hour at most, not one a request.
  if (!row.last_used_at || Date.parse(row.last_used_at) < Date.now() - 3600_000) {
    await db.prepare("UPDATE tokens SET last_used_at = ? WHERE id = ?").bind(now, row.id).run();
  }
  return { userId: row.user_id, login: row.login, tokenId: row.id, scopes: JSON.parse(row.scopes), namespaces };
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
