// GET /api/v1/whoami: what the bearer token is: its account, scopes and namespaces. Checks a token works.
import { env } from "cloudflare:workers";
import { authenticate } from "../../../registry/auth.ts";
import { handle, json } from "../../../registry/http.ts";

export const prerender = false;

export async function GET({ request }: { request: Request }) {
  return handle(async () => {
    const who = await authenticate(request, env);
    return json({ login: who.login, master: who.tokenId === null, scopes: who.scopes, namespaces: who.namespaces });
  });
}
