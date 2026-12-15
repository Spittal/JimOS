// How often the doors may be knocked on (ADR 0024): 10 a minute for each key, by Cloudflare's rate limiter. A sign-in
// counts against both the address and the username, so neither one address nor many guess one password for long.
import { env } from "cloudflare:workers";
import { HttpError } from "../registry/http.ts";

export const ipOf = (request: Request) => request.headers.get("CF-Connecting-IP") ?? "local";

/** Throws a 429 when any of the keys is over its limit. */
export async function limit(...keys: string[]) {
  for (const key of keys) {
    const { success } = await env.RATE_AUTH.limit({ key });
    if (!success) throw new HttpError(429, "too many tries: wait a minute and try again");
  }
}
