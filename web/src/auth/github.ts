// Sign in with GitHub (ADR 0023): the OAuth web flow with PKCE, asking for nothing but who the person is (no scope:
// GitHub's public profile). The registry keeps the account's id and login, never GitHub's token, which it gives back
// at once. The first sign-in makes the account and its namespace, io.github.<login>.
import { event, origin } from "../registry/events.ts";
import { ID } from "../registry/views.ts";

export interface GithubUser { id: number; login: string; name: string | null }

export const configured = (env: Env) => Boolean(env.GITHUB_CLIENT_ID && env.GITHUB_CLIENT_SECRET);

const b64url = (bytes: Uint8Array) =>
  btoa(String.fromCharCode(...bytes)).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");

export function randomString(): string {
  return b64url(crypto.getRandomValues(new Uint8Array(32)));
}

export async function challenge(verifier: string): Promise<string> {
  return b64url(new Uint8Array(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(verifier))));
}

export function authorizeUrl(env: Env, redirect: string, state: string, codeChallenge: string): string {
  const u = new URL("https://github.com/login/oauth/authorize");
  u.search = new URLSearchParams({ client_id: env.GITHUB_CLIENT_ID, redirect_uri: redirect, state,
    code_challenge: codeChallenge, code_challenge_method: "S256", allow_signup: "true" }).toString();
  return u.href;
}

/** The person a code from GitHub's redirect stands for. Throws when GitHub says no. */
export async function exchange(env: Env, code: string, redirect: string, verifier: string): Promise<GithubUser> {
  const res = await fetch("https://github.com/login/oauth/access_token", {
    method: "POST",
    headers: { Accept: "application/json", "Content-Type": "application/x-www-form-urlencoded", "User-Agent": "jimos.biz" },
    body: new URLSearchParams({ client_id: env.GITHUB_CLIENT_ID, client_secret: env.GITHUB_CLIENT_SECRET, code,
      redirect_uri: redirect, code_verifier: verifier }),
  });
  const answer = (await res.json().catch(() => ({}))) as { access_token?: string; error?: string };
  if (!answer.access_token) throw new Error(`GitHub refused the sign-in: ${answer.error ?? res.status}`);
  const token = answer.access_token;
  try {
    const me = await fetch("https://api.github.com/user", {
      headers: { Authorization: `Bearer ${token}`, Accept: "application/vnd.github+json", "User-Agent": "jimos.biz" },
    });
    const user = (await me.json()) as { id?: unknown; login?: unknown; name?: unknown };
    if (!me.ok || !Number.isSafeInteger(user.id) || typeof user.login !== "string" || !/^[A-Za-z0-9-]{1,39}$/.test(user.login)) {
      throw new Error(`GitHub didn't say who this is (${me.status})`);
    }
    return { id: user.id as number, login: user.login,
      name: typeof user.name === "string" && user.name ? user.name.slice(0, 100) : null };
  } finally {
    // The token was for this one question: give it back.
    await fetch(`https://api.github.com/applications/${env.GITHUB_CLIENT_ID}/token`, {
      method: "DELETE",
      headers: { Authorization: `Basic ${btoa(`${env.GITHUB_CLIENT_ID}:${env.GITHUB_CLIENT_SECRET}`)}`,
        Accept: "application/vnd.github+json", "User-Agent": "jimos.biz", "Content-Type": "application/json" },
      body: JSON.stringify({ access_token: token }),
    }).catch(() => {});
  }
}

export type SignIn = { ok: true; id: number; login: string; admin: boolean } | { ok: false; why: string };

/** The account for a GitHub user: made on the first sign-in, its login kept up to date; a suspended one refused. */
export async function signIn(db: D1Database, request: Request, gh: GithubUser): Promise<SignIn> {
  const where = origin(request);
  let user = await db.prepare("SELECT id, login, is_admin, suspended_at FROM users WHERE github_id = ?")
    .bind(gh.id).first<{ id: number; login: string; is_admin: number; suspended_at: string | null }>();
  if (user?.suspended_at) return { ok: false, why: "this account is suspended" };
  // Logins move on GitHub: one now held by someone else here is set aside until its holder signs in again.
  await db.prepare("UPDATE users SET login = login || '~' || github_id WHERE login = ? AND github_id IS NOT NULL AND github_id != ?")
    .bind(gh.login, gh.id).run();
  if (!user) {
    const made = await db.prepare("INSERT INTO users (github_id, login, name) VALUES (?, ?, ?) RETURNING id")
      .bind(gh.id, gh.login, gh.name).first<{ id: number }>();
    user = { id: made!.id, login: gh.login, is_admin: 0, suspended_at: null };
    const actor = { userId: user.id, tokenId: null, via: "web" as const, ...where };
    const writes = [event(db, actor, "user.create", ["user", user.id], { github_id: gh.id, login: gh.login })];
    const prefix = `io.github.${gh.login.toLowerCase()}`;
    const free = ID.test(`${prefix}.x`) &&
      !(await db.prepare("SELECT 1 FROM namespaces WHERE prefix = ?").bind(prefix).first());
    if (free) {
      writes.push(db.prepare("INSERT INTO namespaces (prefix, owner_id, verified_by) VALUES (?, ?, 'github')").bind(prefix, user.id),
        event(db, actor, "namespace.reserve", ["namespace", prefix], { owner: user.id, verified_by: "github" }));
    }
    await db.batch(writes);
  }
  const actor = { userId: user.id, tokenId: null, via: "web" as const, ...where };
  await db.batch([
    db.prepare("UPDATE users SET login = ?, name = ?, signed_in_at = strftime('%Y-%m-%dT%H:%M:%SZ', 'now') WHERE id = ?")
      .bind(gh.login, gh.name, user.id),
    event(db, actor, "user.signin", ["user", user.id], user.login !== gh.login ? { login: [user.login, gh.login] } : undefined),
  ]);
  return { ok: true, id: user.id, login: gh.login, admin: user.is_admin === 1 };
}
