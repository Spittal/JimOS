// The account's API tokens (the tokens scope). Most are made on /account/, signed in with GitHub.
//   GET                                       the tokens: name, hint, scopes, dates; never a token itself
//   POST { name, scopes, namespaces?, days? } a new token, shown once in the answer
//   DELETE ?id=N                              revoke one
import { env } from "cloudflare:workers";
import { authenticate, need } from "@/registry/auth.ts";
import { body, handle, json } from "@/registry/http.ts";
import { createToken, listTokens, revokeToken } from "@/registry/tokens.ts";

export const prerender = false;

export async function GET({ request }: { request: Request }) {
  return handle(async () => {
    const who = await authenticate(request, env);
    need(who, "tokens");
    return json({ tokens: await listTokens(env.DB, who.userId) });
  });
}

export async function POST({ request }: { request: Request }) {
  return handle(async () => {
    const who = await authenticate(request, env);
    need(who, "tokens");
    const b = ((await body(request, 4096)) ?? {}) as Record<string, unknown>;
    const made = await createToken(env.DB, who, b as never);
    return json({ ...made, note: "shown once: the registry keeps only its SHA-256" }, 201);
  });
}

export async function DELETE({ request, url }: { request: Request; url: URL }) {
  return handle(async () => {
    const who = await authenticate(request, env);
    need(who, "tokens");
    const id = Number(url.searchParams.get("id"));
    await revokeToken(env.DB, who, id);
    return json({ id, revoked: true });
  });
}
