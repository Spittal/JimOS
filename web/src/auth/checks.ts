// Sign-in's small checks, kept apart from the Worker's bindings so the tests run them (src/auth/auth.test.mjs).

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

// Names nobody gets: the site's own words, and ones that would pass for the registry speaking.
const RESERVED = new Set(["admin", "administrator", "root", "system", "jimos", "registry", "api", "www", "mail",
  "support", "help", "security", "account", "accounts", "auth", "login", "signin", "signup", "official", "staff",
  "moderator", "mod", "null", "undefined", "anonymous", "everyone", "modules", "docs", "device", "install"]);

/** A username: 3 to 32 of a-z, 0-9 and inner hyphens, so it is also a namespace's last part (biz.jimos.<name>). */
export function usernameProblem(name: string): string | null {
  if (!/^[a-z0-9](?:[a-z0-9-]{1,30})[a-z0-9]$/.test(name) || name.includes("--")) {
    return "a username is 3 to 32 lower-case letters, digits and single hyphens, starting and ending with a letter or digit";
  }
  if (RESERVED.has(name) || name.startsWith("jimos")) return "that username is reserved";
  return null;
}

export const namespaceOf = (username: string) => `biz.jimos.${username}`;

export function normalEmail(email: string): string | null {
  const e = email.trim().toLowerCase();
  return e.length <= 254 && /^[^\s@<>()",;:]+@[a-z0-9-]+(\.[a-z0-9-]+)+$/.test(e) ? e : null;
}

// A CLI's user code: eight letters a person compares and may type, no vowels (no words) and nothing that looks alike.
const CODE = "BCDFGHJKLMNPQRSTVWXZ";
export function newUserCode(): string {
  const r = crypto.getRandomValues(new Uint8Array(8));
  const s = [...r].map((b) => CODE[b % CODE.length]).join("");
  return `${s.slice(0, 4)}-${s.slice(4)}`;
}
export function normalUserCode(code: string): string | null {
  const c = code.toUpperCase().replace(/[^A-Z]/g, "");
  return c.length === 8 && [...c].every((ch) => CODE.includes(ch)) ? `${c.slice(0, 4)}-${c.slice(4)}` : null;
}

/** A computer's name as a token's name allows it (src/registry/tokens.ts). */
export const tokenName = (computer: string) =>
  `cli: ${computer.replace(/[^\w .:@-]/g, "").trim().slice(0, 55) || "a computer"}`;
