// POST /auth/signout: this browser's session ended. A form on this site's own pages only.
import type { APIContext } from "astro";
import { env } from "cloudflare:workers";
import { sameSite } from "@/auth/guard.ts";
import { endSession, sessionOf } from "@/auth/session.ts";
import { event } from "@/registry/events.ts";

export const prerender = false;

export async function POST({ request, cookies, redirect }: APIContext) {
  if (!sameSite(request)) return new Response("that form didn't come from this site\n", { status: 403 });
  const who = await sessionOf(env.DB, request, cookies);
  await endSession(env.DB, cookies);
  if (who) await event(env.DB, who, "user.signout", ["user", who.userId]).run();
  return redirect("/", 303);
}
