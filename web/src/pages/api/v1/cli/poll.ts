// POST /api/v1/cli/poll {"device_code"}: has the person answered? The token comes once (src/auth/cli.ts).
import { env } from "cloudflare:workers";
import { pollGrant } from "@/auth/cli.ts";
import { body, handle, json } from "@/registry/http.ts";

export const prerender = false;

export async function POST({ request }: { request: Request }) {
  return handle(async () => {
    const b = (await body(request, 1024)) as { device_code?: unknown };
    const { status, body: out } = await pollGrant(env.DB, request, b?.device_code);
    return json(out, status);
  });
}
