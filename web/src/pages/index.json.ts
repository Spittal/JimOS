// GET /index.json: the registry as docs/further-reading/plans/module-registry.md's static index, so `jimos module search`, `fetch` and
// `install ID` read jimos.biz as they would any static mirror. Its ETag is the registry's generation.
import { env } from "cloudflare:workers";
import { handle, notModified, publicJson } from "../registry/http.ts";
import { allReleases, generation } from "../registry/store.ts";
import { indexView } from "../registry/views.ts";

export const prerender = false;

export async function GET({ request }: { request: Request }) {
  return handle(async () => {
    const etag = `"g${await generation(env.DB)}"`;
    if (request.headers.get("If-None-Match") === etag) return notModified(etag);
    const releases = await allReleases(env.DB);
    const updated = releases.reduce((a, r) => (r.published_at > a ? r.published_at : a), "");
    return publicJson(indexView(releases, updated), etag);
  });
}
