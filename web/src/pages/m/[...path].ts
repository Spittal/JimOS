// GET /m/<id>/<version>/...: a release's files, from R2. Immutable once ready, so cached for a year at the edge and in
// the browser; only a ready release's files are served (a version mid-publish isn't). The addresses:
//   m/<id>/<version>/abi<N>/<id>.jmod   the module file (a download)
//   m/<id>/<version>/module.json        its manifest
//   m/<id>/<version>/screen.png         its screen
import { env } from "cloudflare:workers";
import { isReady } from "../../registry/store.ts";
import { ID, VERSION } from "../../registry/views.ts";

export const prerender = false;

const HEADERS = { "X-Content-Type-Options": "nosniff", "Access-Control-Allow-Origin": "*",
  "Content-Security-Policy": "default-src 'none'; sandbox" };

function parse(path: string): { id: string; version: string } | null {
  const parts = path.split("/");
  if (parts.length < 3 || !ID.test(parts[0]) || !VERSION.test(parts[1])) return null;
  const [id, version, ...rest] = parts;
  const tail = rest.join("/");
  if (tail === "module.json" || tail === "screen.png" || new RegExp(`^abi\\d{1,3}/${id.replace(/\./g, "\\.")}\\.jmod$`).test(tail)) {
    return { id, version };
  }
  return null;
}

const missing = () => new Response("not found\n", { status: 404, headers: { ...HEADERS, "Content-Type": "text/plain" } });

export async function GET({ request, params }: { request: Request; params: { path?: string } }) {
  const path = params.path ?? "";
  const what = parse(path);
  if (!what) return missing();
  const cache = (globalThis as unknown as { caches?: { default?: Cache } }).caches?.default;
  const cacheKey = new Request(new URL(`/m/${path}`, request.url).href);
  const hit = await cache?.match(cacheKey);
  if (hit) {
    const etag = hit.headers.get("ETag");
    if (etag && request.headers.get("If-None-Match") === etag) return new Response(null, { status: 304, headers: { ...HEADERS, ETag: etag } });
    return hit;
  }
  if (!(await isReady(env.DB, what.id, what.version))) return missing();
  const object = await env.FILES.get(`m/${path}`);
  if (!object) return missing();
  const headers = new Headers(HEADERS);
  object.writeHttpMetadata(headers);
  headers.set("ETag", object.httpEtag);
  headers.set("Cache-Control", "public, max-age=31536000, immutable");
  if (path.endsWith(".jmod")) headers.set("Content-Disposition", `attachment; filename="${what.id}-${what.version}.jmod"`);
  if (request.headers.get("If-None-Match") === object.httpEtag) return new Response(null, { status: 304, headers });
  const response = new Response(object.body, { headers });
  if (cache) await cache.put(cacheKey, response.clone());
  return response;
}
