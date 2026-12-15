// Turnstile (ADR 0024): signing up, signing in and asking for a reset prove a person is there. The site key is in the
// config; the secret is a Worker secret. Locally (astro dev), Cloudflare's test keys, which always pass.
import { env } from "cloudflare:workers";

const TEST_SITE = "1x00000000000000000000AA", TEST_SECRET = "1x0000000000000000000000000000000AA";

export const siteKey = () => (import.meta.env.DEV ? TEST_SITE : env.TURNSTILE_SITE_KEY);

/** Did the form's Turnstile answer pass? */
export async function human(form: FormData, request: Request): Promise<boolean> {
  const answer = form.get("cf-turnstile-response");
  if (typeof answer !== "string" || !answer || answer.length > 2048) return false;
  const secret = import.meta.env.DEV ? TEST_SECRET : env.TURNSTILE_SECRET;
  if (!secret) return false;
  const body = new URLSearchParams({ secret, response: answer });
  const ip = request.headers.get("CF-Connecting-IP");
  if (ip) body.set("remoteip", ip);
  const res = await fetch("https://challenges.cloudflare.com/turnstile/v0/siteverify", { method: "POST", body });
  const out = (await res.json().catch(() => ({}))) as { success?: boolean };
  return out.success === true;
}
