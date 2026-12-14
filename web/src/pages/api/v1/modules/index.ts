// GET /api/v1/modules[?kind=effect][&q=words]: every listed module, its newest version's listing.
import { env } from "cloudflare:workers";
import { handle, notModified, publicJson } from "../../../../registry/http.ts";
import { generation, listModules } from "../../../../registry/store.ts";
import { moduleView } from "../../../../registry/views.ts";

export const prerender = false;

export async function GET({ request, url }: { request: Request; url: URL }) {
  return handle(async () => {
    const kind = url.searchParams.get("kind")?.slice(0, 32) || undefined;
    const q = url.searchParams.get("q")?.slice(0, 100) || undefined;
    const etag = `W/"g${await generation(env.DB)}-${encodeURIComponent(kind ?? "")}-${encodeURIComponent(q ?? "")}"`;
    if (request.headers.get("If-None-Match") === etag) return notModified(etag);
    const modules = await listModules(env.DB, { kind, q });
    return publicJson({ modules: modules.map(moduleView) }, etag);
  });
}
