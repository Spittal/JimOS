// The pages behind sign-in (/account/, /admin/): who is asking, and their forms checked before anything changes.
//
// A form posts with the session cookie, so another site could try to post one for a signed-in visitor. Three things
// stop it: the cookie is SameSite=Lax (a browser doesn't send it with another site's POST), Astro's own origin check
// on on-demand pages, and this one: a change is made only when the request says it came from this site's own page.
import type { AstroGlobal } from "astro";
import { env } from "cloudflare:workers";
import { HttpError } from "../registry/http.ts";
import { sameSite } from "./checks.ts";
import { sessionOf, type WebPrincipal } from "./session.ts";

export { sameSite };

type Ctx = Pick<AstroGlobal, "request" | "cookies" | "url" | "redirect" | "response">;

export function signInUrl(url: URL): string {
  return `/auth/signin?next=${encodeURIComponent(url.pathname + url.search)}`;
}

/** The signed-in principal; or a redirect to sign in; or, for an admin page and someone who isn't, a 404 (and an
 * admin without the second factor, to /account/ to turn it on). */
export async function guard(ctx: Ctx, need: "user" | "admin" = "user"): Promise<WebPrincipal | Response> {
  ctx.response.headers.set("Cache-Control", "no-store");
  ctx.response.headers.set("X-Frame-Options", "DENY");
  ctx.response.headers.set("Referrer-Policy", "same-origin");
  const who = await sessionOf(env.DB, ctx.request, ctx.cookies);
  if (!who) return ctx.redirect(signInUrl(ctx.url), 303);
  if (need === "admin" && who.adminWantsTotp) {
    return ctx.redirect(`/account/?error=${encodeURIComponent("Turn on the second factor: an admin's powers need it.")}#security`, 303);
  }
  if (need === "admin" && !who.admin) return new Response("not found\n", { status: 404, headers: { "Content-Type": "text/plain" } });
  return who;
}

export interface Posted { form: FormData; action: string }

/** A form's fields when this request is one of this site's forms; null for a GET. Refuses another site's post. */
export async function posted(ctx: Ctx): Promise<Posted | null> {
  if (ctx.request.method !== "POST") return null;
  if (!sameSite(ctx.request)) throw new HttpError(403, "that form didn't come from this site");
  const form = await ctx.request.formData();
  return { form, action: String(form.get("action") ?? "") };
}

/** A form's text field, trimmed and at most `max` characters; "" when it is missing. */
export function field(form: FormData, name: string, max = 200): string {
  const v = form.get(name);
  return typeof v === "string" ? v.trim().slice(0, max) : "";
}

/** After a change: back to the page (a GET, so a reload doesn't post again), saying what was done. */
export function done(ctx: Ctx, message: string, path = ctx.url.pathname): Response {
  return ctx.redirect(`${path}?done=${encodeURIComponent(message)}`, 303);
}
