// GET /install: the CLI's installer (web/install.sh): `curl -fsSL https://jimos.biz/install | sh`. Plain text, so a
// browser shows it to be read before it is run.
import script from "../../install.sh?raw";

export const prerender = false;

export function GET() {
  return new Response(script, { headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "public, max-age=300",
    "X-Content-Type-Options": "nosniff" } });
}
