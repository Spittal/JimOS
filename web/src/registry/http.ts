// The API's answers: JSON, never cached when they depend on who asks, never sniffed; public reads open to any origin
// (a mirror, a tool, the device page), writes to none (they take a bearer token, never a cookie).

const BASE: Record<string, string> = { "X-Content-Type-Options": "nosniff", "Referrer-Policy": "no-referrer" };

export function json(body: unknown, status = 200, headers: Record<string, string> = {}): Response {
  return new Response(JSON.stringify(body, null, 1) + "\n", {
    status,
    headers: { "Content-Type": "application/json; charset=utf-8", "Cache-Control": "no-store", ...BASE, ...headers },
  });
}

/** A public, cacheable read: open to every origin, revalidated by its ETag. */
export function publicJson(body: unknown, etag: string, maxAge = 60): Response {
  return json(body, 200, { "Cache-Control": `public, max-age=${maxAge}`, ETag: etag, "Access-Control-Allow-Origin": "*" });
}

export function notModified(etag: string): Response {
  return new Response(null, { status: 304, headers: { ETag: etag, "Access-Control-Allow-Origin": "*", ...BASE } });
}

/** An error the caller can act on: what went wrong, and each problem when there are several. */
export function problem(status: number, error: string, problems?: string[]): Response {
  return json(problems?.length ? { error, problems } : { error }, status);
}

export class HttpError extends Error {
  status: number;
  problems?: string[];
  constructor(status: number, message: string, problems?: string[]) {
    super(message);
    this.status = status;
    this.problems = problems;
  }
}

/** Run a handler; an HttpError becomes its answer, anything else a 500 that says nothing of the inside. */
export async function handle(run: () => Promise<Response>): Promise<Response> {
  try {
    return await run();
  } catch (e) {
    if (e instanceof HttpError) return problem(e.status, e.message, e.problems);
    console.error("registry:", e);
    return problem(500, "the registry failed; nothing was changed that you would see");
  }
}

/** The request's JSON body, refused before it is read when it says it is bigger than `max` bytes. */
export async function body(request: Request, max: number): Promise<unknown> {
  if (!(request.headers.get("Content-Type") ?? "").toLowerCase().startsWith("application/json")) {
    throw new HttpError(415, "send JSON (Content-Type: application/json)");
  }
  const length = request.headers.get("Content-Length");
  if (length === null) throw new HttpError(411, "say how long the body is (Content-Length)");
  if (!/^\d+$/.test(length) || Number(length) > max) throw new HttpError(413, `the body is bigger than ${max} bytes`);
  const text = await request.text();
  if (text.length > max) throw new HttpError(413, `the body is bigger than ${max} bytes`);
  try {
    return JSON.parse(text);
  } catch {
    throw new HttpError(400, "the body isn't JSON");
  }
}

export function fromBase64(text: unknown, what: string, max: number): Uint8Array {
  if (typeof text !== "string" || !/^[A-Za-z0-9+/]*={0,2}$/.test(text) || text.length % 4) {
    throw new HttpError(400, `${what} must be base64`);
  }
  if ((text.length / 4) * 3 > max + 2) throw new HttpError(413, `${what} is bigger than ${max} bytes`);
  const raw = atob(text);
  const out = new Uint8Array(raw.length);
  for (let i = 0; i < raw.length; i++) out[i] = raw.charCodeAt(i);
  if (out.length > max) throw new HttpError(413, `${what} is bigger than ${max} bytes`);
  return out;
}

export async function sha256(data: Uint8Array | string): Promise<string> {
  const bytes = typeof data === "string" ? new TextEncoder().encode(data) : data;
  const digest = await crypto.subtle.digest("SHA-256", bytes as Uint8Array<ArrayBuffer>);
  return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, "0")).join("");
}
