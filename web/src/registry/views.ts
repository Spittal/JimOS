// The registry's records as the world sees them: the API's JSON and the static index's
// (docs/further-reading/plans/module-registry.md's index.json, so the CLI's search, fetch and install read jimos.biz or any mirror).
import tables from "../generated/registry.json" with { type: "json" };
import { fileUrl, type ModuleRow, type ReleaseRow } from "./store.ts";

export const ID = new RegExp(tables.manifest.id);
export const VERSION = /^(0|[1-9]\d{0,2})\.(0|[1-9]\d{0,2})\.(0|[1-9]\d{0,2})$/;

export function moduleView(m: ModuleRow) {
  return {
    id: m.id, name: m.name, kind: m.kind, description: m.description, version: m.latest,
    privileged: m.privileged === 1, capabilities: JSON.parse(m.capabilities) as string[], bytes: m.bytes,
    screen: m.screen ? fileUrl(m.screen) : null, source: m.source, updated: m.updated_at,
  };
}

export function releaseView(r: ReleaseRow) {
  return {
    version: r.version, abi: r.abi, os: r.os, capabilities: JSON.parse(r.capabilities) as string[],
    privileged: r.privileged === 1, ...(r.privileged_reason ? { privileged_reason: r.privileged_reason } : {}),
    file: fileUrl(r.file_key), manifest: fileUrl(r.manifest_key), ...(r.screen_key ? { screen: fileUrl(r.screen_key) } : {}),
    bytes: r.bytes, sha256: r.sha256, crc: r.crc, imports: JSON.parse(r.imports) as string[],
    published: r.published_at, publisher: r.publisher, ...(r.yanked ? { yanked: true, yanked_reason: r.yanked_reason } : {}),
  };
}

/** index.json: every module and its unyanked versions, newest first; file addresses relative to the index. */
export function indexView(releases: ReleaseRow[], updated: string) {
  const modules: Record<string, Record<string, unknown> & { versions: unknown[] }> = {};
  for (const r of releases) {
    if (r.yanked) continue;
    const m = (modules[r.module_id] ??= {
      name: r.name, kind: r.kind, license: r.license, authors: JSON.parse(r.authors), description: r.description,
      ...(r.source ? { source: r.source } : {}), versions: [],
    });
    const v = releaseView(r);
    m.versions.push({ version: v.version, abi: v.abi, os: `=${v.os}`, capabilities: v.capabilities,
      privileged: v.privileged, ...(r.privileged_reason ? { privileged_reason: r.privileged_reason } : {}),
      file: r.file_key, ...(r.screen_key ? { screen: r.screen_key } : {}), bytes: v.bytes, sha256: v.sha256, crc: v.crc });
  }
  return { schema: 1, name: "JimOS modules", updated, modules };
}
