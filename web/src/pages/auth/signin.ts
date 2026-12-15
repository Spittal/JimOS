// GET /auth/signin[?next=/path]: off to GitHub to sign in, a state and a PKCE verifier kept in a short-lived cookie so
// the answer is known to be this browser's own. Without the OAuth app's secrets, a page that says so.
import type { APIContext } from "astro";
import { env } from "cloudflare:workers";
import { authorizeUrl, challenge, configured, randomString } from "@/auth/github.ts";
import { OAUTH, safeNext } from "@/auth/checks.ts";

export const prerender = false;

export async function GET({ url, cookies, redirect }: APIContext) {
  if (!configured(env)) {
    return new Response("Signing in isn't set up on this site (no GitHub OAuth app).\n",
      { status: 503, headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "no-store" } });
  }
  const state = randomString(), verifier = randomString();
  const next = safeNext(url.searchParams.get("next"));
  cookies.set(OAUTH, `${state}.${verifier}.${encodeURIComponent(next)}`,
    { path: "/", secure: true, httpOnly: true, sameSite: "lax", maxAge: 600 });
  return redirect(authorizeUrl(env, `${url.origin}/auth/callback`, state, await challenge(verifier)), 302);
}
