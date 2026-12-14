// An upload checked before anything is written (ADR 0022: "checked as `jimos module build` checks them"): the
// manifest, the file as the unit's loader checks it, the two against each other, the screen, the source's address.
// Pure: no D1, no R2, so the tests run it as it runs in the Worker.
import { HttpError, fromBase64 } from "./http.ts";
import { readJmod, Refused, type Jmod } from "./jmod.ts";
import { disagreements, keep, manifestProblems, type Manifest } from "./manifest.ts";
import { SCREEN_MAX, screenProblem } from "./png.ts";
import tables from "../generated/registry.json" with { type: "json" };

/** The publish request's body at most: the biggest file and screen, in base64, and a manifest. */
export const UPLOAD_MAX = Math.ceil(((tables.file.max + SCREEN_MAX) * 4) / 3) + 64 * 1024;

export interface Checked {
  manifest: Manifest;
  file: Jmod;
  jmod: Uint8Array;
  screen: Uint8Array;
  source?: string;
}

export function checkUpload(body: unknown): Checked {
  if (typeof body !== "object" || body === null || Array.isArray(body)) throw new HttpError(400, "send a JSON object");
  const b = body as Record<string, unknown>;
  const unknown = Object.keys(b).filter((k) => !["manifest", "jmod", "screen", "source"].includes(k));
  if (unknown.length) throw new HttpError(400, `unknown fields: ${unknown.join(", ")}`);

  const problems = manifestProblems(b.manifest).map((p) => `module.json: ${p}`);
  if (problems.length) throw new HttpError(422, "the manifest isn't one the registry takes", problems);
  const manifest = keep(b.manifest as Manifest);

  const jmod = fromBase64(b.jmod, "jmod", tables.file.max);
  let file: Jmod;
  try {
    file = readJmod(jmod);
  } catch (e) {
    if (e instanceof Refused) throw new HttpError(422, `the module file is refused: ${e.message}`);
    throw e;
  }
  const differ = disagreements(manifest, file);
  if (differ.length) throw new HttpError(422, "the manifest and the module file disagree", differ);

  // Every listed module shows its page: the manifest names its screen, and the upload carries it.
  if (!manifest.screen) {
    throw new HttpError(422, 'a module is published with its screen: "screen": "screen.png" in module.json, a 320 x 160 PNG of its page');
  }
  if (b.screen === undefined || b.screen === null) throw new HttpError(422, `the upload has no screen (${manifest.screen})`);
  const screen = fromBase64(b.screen, "screen", SCREEN_MAX);
  const bad = screenProblem(screen);
  if (bad) throw new HttpError(422, bad);

  let source: string | undefined;
  if (b.source !== undefined && b.source !== null) {
    let url: URL | null = null;
    try {
      url = typeof b.source === "string" && b.source.length <= 300 ? new URL(b.source) : null;
    } catch {
      url = null;
    }
    if (!url || url.protocol !== "https:" || url.username || url.password) {
      throw new HttpError(422, "source must be an https address of at most 300 characters");
    }
    source = url.href;
  }
  return { manifest, file, jmod, screen, source };
}
