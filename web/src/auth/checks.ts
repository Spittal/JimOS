// Sign-in's small checks, kept apart from the Worker's bindings so the tests run them (src/auth/auth.test.mjs).

/** The cookie holding a sign-in's state, PKCE verifier and where to go after, for ten minutes. */
export const OAUTH = "__Host-jimos_oauth";

/** Where to go after signing in: a path on this site, never another site's address. */
export function safeNext(next: string | null): string {
  if (!next || next.length > 300 || !next.startsWith("/") || next.startsWith("//") || next.includes("\\") ||
    /[\u0000-\u001f]/.test(next)) return "/account/";
  return next;
}

/** Did this request come from a page of this site? (A form's post: guard.ts.) */
export function sameSite(request: Request): boolean {
  const site = request.headers.get("Sec-Fetch-Site");
  if (site && site !== "same-origin") return false;
  return request.headers.get("Origin") === new URL(request.url).origin;
}
