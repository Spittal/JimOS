// POST /api/v1/publish: one module file, its manifest and (optionally) its screen, as JSON:
//   { "manifest": {...module.json}, "jmod": "<base64>", "screen": "<base64 PNG, 320 x 160>", "source": "https://..." }
// Bearer token with the publish scope. 201 with where the file is; 422 with the problems when it isn't taken.
import { env } from "cloudflare:workers";
import { authenticate, namespaceFor, need } from "../../../registry/auth.ts";
import { body, handle, json } from "../../../registry/http.ts";
import { publish } from "../../../registry/store.ts";
import { checkUpload, UPLOAD_MAX } from "../../../registry/upload.ts";

export const prerender = false;

export async function POST({ request }: { request: Request }) {
  return handle(async () => {
    const who = await authenticate(request, env);
    need(who, "publish");
    const checked = checkUpload(await body(request, UPLOAD_MAX));
    const namespace = namespaceFor(who, checked.file.id);
    return json(await publish(env, who, { ...checked, namespace }), 201);
  });
}
