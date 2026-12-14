// The site's own check: the Worker runs and D1 answers (the registry's tables, once migrated).
import { env } from "cloudflare:workers";

export const prerender = false;

export async function GET() {
  const tables = await env.DB.prepare("SELECT name FROM sqlite_schema WHERE type = 'table' AND name NOT LIKE '\\_%' ESCAPE '\\' AND name NOT LIKE 'sqlite%' ORDER BY name").all<{ name: string }>();
  // the tables' names, the migrations' own bookkeeping included
  return Response.json({ ok: true, tables: tables.results.map((t) => t.name) });
}
