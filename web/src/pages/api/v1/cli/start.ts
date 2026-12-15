// POST /api/v1/cli/start {"name"}: `jimos login` begins (src/auth/cli.ts). No token needed; 10 a minute an address.
import { env } from "cloudflare:workers";
import { startGrant } from "@/auth/cli.ts";
import { ipOf, limit } from "@/auth/limits.ts";
import { body, handle, json } from "@/registry/http.ts";

export const prerender = false;

export async function POST({ request, url }: { request: Request; url: URL }) {
  return handle(async () => {
    await limit(`cli:${ipOf(request)}`);
    const b = (await body(request, 1024)) as { name?: unknown };
    return json(await startGrant(env.DB, url.origin, b?.name), 201);
  });
}
