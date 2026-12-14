// GET /api/v1/modules/<id>: a module's listing and every release, yanked ones marked.
import { env } from "cloudflare:workers";
import { handle, HttpError, notModified, publicJson } from "../../../../registry/http.ts";
import { generation, getModule } from "../../../../registry/store.ts";
import { ID, moduleView, releaseView } from "../../../../registry/views.ts";

export const prerender = false;

export async function GET({ request, params }: { request: Request; params: { id?: string } }) {
  return handle(async () => {
    const id = params.id ?? "";
    if (!ID.test(id)) throw new HttpError(404, "no such module");
    const etag = `W/"g${await generation(env.DB)}"`;
    if (request.headers.get("If-None-Match") === etag) return notModified(etag);
    const found = await getModule(env.DB, id);
    if (!found) throw new HttpError(404, "no such module");
    return publicJson({ ...moduleView(found.module), releases: found.releases.map(releaseView) }, etag);
  });
}
