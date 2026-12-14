// The account's API tokens (the tokens scope). The master key makes the first; GitHub sign-in will make them too.
//   GET                                       the tokens: name, hint, scopes, dates; never a token itself
//   POST { name, scopes, namespaces?, days? } a new token, shown once in the answer
//   DELETE ?id=N                              revoke one
import { env } from "cloudflare:workers";
import { authenticate, need, newToken, SCOPES } from "../../../registry/auth.ts";
import { body, handle, HttpError, json, sha256 } from "../../../registry/http.ts";

export const prerender = false;

export async function GET({ request }: { request: Request }) {
  return handle(async () => {
    const who = await authenticate(request, env);
    need(who, "tokens");
    const rows = await env.DB.prepare(
      `SELECT id, name, hint, scopes, namespaces, created_at, expires_at, last_used_at, revoked_at FROM tokens
       WHERE user_id = ? ORDER BY id`,
    ).bind(who.userId).all();
    return json({ tokens: rows.results.map((t) => ({ ...t, scopes: JSON.parse(String(t.scopes)),
      namespaces: t.namespaces ? JSON.parse(String(t.namespaces)) : null })) });
  });
}

export async function POST({ request }: { request: Request }) {
  return handle(async () => {
    const who = await authenticate(request, env);
    need(who, "tokens");
    const b = ((await body(request, 4096)) ?? {}) as Record<string, unknown>;
    const name = b.name, scopes = b.scopes, namespaces = b.namespaces, days = b.days;
    if (typeof name !== "string" || !/^[\w .:@-]{1,60}$/.test(name)) throw new HttpError(400, "name: 1 to 60 letters, digits, spaces or . : @ -");
    if (!Array.isArray(scopes) || !scopes.length || !scopes.every((s) => (SCOPES as readonly unknown[]).includes(s))) {
      throw new HttpError(400, `scopes: a list of ${SCOPES.join(", ")}`);
    }
    // A token gets no more than the one that makes it.
    const over = (scopes as string[]).filter((s) => !(who.scopes as string[]).includes(s));
    if (over.length) throw new HttpError(403, `this token can't give what it hasn't: ${over.join(", ")}`);
    if (namespaces !== undefined && !(Array.isArray(namespaces) && namespaces.length &&
      namespaces.every((p) => typeof p === "string" && who.namespaces.includes(p)))) {
      throw new HttpError(400, `namespaces: a list of yours (${who.namespaces.join(", ")})`);
    }
    if (days !== undefined && !(Number.isInteger(days) && (days as number) >= 1 && (days as number) <= 366)) {
      throw new HttpError(400, "days: 1 to 366");
    }
    const token = newToken();
    const expires = days ? new Date(Date.now() + (days as number) * 86400_000).toISOString() : null;
    const made = await env.DB.batch([
      env.DB.prepare(`INSERT INTO tokens (user_id, hash, hint, name, scopes, namespaces, expires_at) VALUES (?, ?, ?, ?, ?, ?, ?)
                      RETURNING id`).bind(who.userId, await sha256(token), token.slice(0, 10), name, JSON.stringify(scopes),
        namespaces ? JSON.stringify(namespaces) : null, expires),
      env.DB.prepare("INSERT INTO events (user_id, token_id, action, subject) VALUES (?, ?, 'token', ?)")
        .bind(who.userId, who.tokenId, name),
    ]);
    const id = (made[0].results[0] as { id: number }).id;
    return json({ id, name, token, scopes, namespaces: namespaces ?? null, expires_at: expires,
      note: "shown once: the registry keeps only its SHA-256" }, 201);
  });
}

export async function DELETE({ request, url }: { request: Request; url: URL }) {
  return handle(async () => {
    const who = await authenticate(request, env);
    need(who, "tokens");
    const id = Number(url.searchParams.get("id"));
    if (!Number.isInteger(id) || id < 1) throw new HttpError(400, "?id=N");
    const done = await env.DB.prepare(
      `UPDATE tokens SET revoked_at = strftime('%Y-%m-%dT%H:%M:%SZ', 'now') WHERE id = ? AND user_id = ? AND revoked_at IS NULL`,
    ).bind(id, who.userId).run();
    if (!done.meta.changes) throw new HttpError(404, "no such token of yours, or it is revoked already");
    await env.DB.prepare("INSERT INTO events (user_id, token_id, action, subject) VALUES (?, ?, 'revoke', ?)")
      .bind(who.userId, who.tokenId, String(id)).run();
    return json({ id, revoked: true });
  });
}
