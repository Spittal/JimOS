// GET /auth/callback?code&state: GitHub's answer. The state must be the one this browser was sent with; then the
// code is exchanged for who the person is, their account found or made, and a session started.
import type { APIContext } from "astro";
import { env } from "cloudflare:workers";
import { exchange, signIn } from "@/auth/github.ts";
import { OAUTH, safeNext } from "@/auth/checks.ts";
import { startSession } from "@/auth/session.ts";

export const prerender = false;

const refuse = (why: string, status = 400) => new Response(`Signing in didn't work: ${why}.\n\nTry again: /auth/signin\n`,
  { status, headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "no-store" } });

export async function GET({ request, url, cookies, redirect }: APIContext) {
  const kept = cookies.get(OAUTH)?.value ?? "";
  cookies.delete(OAUTH, { path: "/", secure: true, httpOnly: true, sameSite: "lax" });
  const [state, verifier, next] = kept.split(".");
  const code = url.searchParams.get("code") ?? "";
  if (url.searchParams.get("error")) return refuse(`GitHub said ${url.searchParams.get("error")}`);
  if (!state || !verifier || state !== url.searchParams.get("state") || !/^[\w-]{1,100}$/.test(code)) {
    return refuse("the answer from GitHub wasn't for this browser, or took more than ten minutes");
  }
  let gh;
  try {
    gh = await exchange(env, code, `${url.origin}/auth/callback`, verifier);
  } catch (e) {
    console.error("signin:", e);
    return refuse("GitHub didn't confirm it", 502);
  }
  const result = await signIn(env.DB, request, gh);
  if (!result.ok) return refuse(result.why, 403);
  await startSession(env.DB, cookies, result);
  let to = "/account/";
  try {
    to = safeNext(decodeURIComponent(next ?? ""));
  } catch { /* a mangled cookie: the account page */ }
  return redirect(to, 303);
}
