// POST /api/v1/yank: { "id", "version", "yanked": true|false, "reason"? }. A yanked release stays downloadable by its
// address (what was installed can be fetched again) but leaves the listings and the index.
import { env } from "cloudflare:workers";
import { authenticate, need } from "../../../registry/auth.ts";
import { body, handle, HttpError, json } from "../../../registry/http.ts";
import { yank } from "../../../registry/store.ts";

export const prerender = false;

export async function POST({ request }: { request: Request }) {
  return handle(async () => {
    const who = await authenticate(request, env);
    need(who, "yank");
    const b = (await body(request, 4096)) as Record<string, unknown>;
    const { id, version, yanked = true, reason } = b ?? {};
    if (typeof id !== "string" || typeof version !== "string" || typeof yanked !== "boolean" ||
      (reason !== undefined && (typeof reason !== "string" || reason.length > 200))) {
      throw new HttpError(400, "send { id, version, yanked: true|false, reason? (at most 200 characters) }");
    }
    await yank(env, who, id, version, yanked, reason as string | undefined);
    return json({ id, version, yanked });
  });
}
