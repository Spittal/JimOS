// Passwords (ADR 0024): PBKDF2-SHA256 with a salt of each account's own, at 100,000 iterations (the most Workers'
// WebCrypto allows). The stored text names its algorithm and iterations, so a stronger one can come later: an
// account's hash is renewed the next time it signs in. No rules but length (NIST SP 800-63B): 10 to 200 characters.
const ITERATIONS = 100_000;
const enc = new TextEncoder();

export const b64url = (bytes: Uint8Array) =>
  btoa(String.fromCharCode(...bytes)).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
const unb64url = (s: string) => Uint8Array.from(atob(s.replace(/-/g, "+").replace(/_/g, "/")), (c) => c.charCodeAt(0));

async function derive(password: string, salt: Uint8Array, iterations: number): Promise<Uint8Array> {
  const key = await crypto.subtle.importKey("raw", enc.encode(password.normalize("NFKC")), "PBKDF2", false, ["deriveBits"]);
  return new Uint8Array(await crypto.subtle.deriveBits({ name: "PBKDF2", hash: "SHA-256", salt: salt as BufferSource, iterations }, key, 256));
}

/** Why a new password won't do, or null. */
export function passwordProblem(password: string, username = ""): string | null {
  if (password.length < 10) return "a password needs at least 10 characters";
  if (password.length > 200) return "a password can be at most 200 characters";
  if (username && password.toLowerCase().includes(username.toLowerCase())) return "a password can't contain the username";
  return null;
}

export async function hashPassword(password: string): Promise<string> {
  const salt = crypto.getRandomValues(new Uint8Array(16));
  return `pbkdf2-sha256$${ITERATIONS}$${b64url(salt)}$${b64url(await derive(password, salt, ITERATIONS))}`;
}

/** Does the password match the stored hash? With no hash (no such account), the same work is done, and it doesn't. */
export async function checkPassword(password: string, stored: string | null): Promise<{ ok: boolean; renew: boolean }> {
  const m = stored?.match(/^pbkdf2-sha256\$(\d+)\$([\w-]+)\$([\w-]+)$/);
  const iterations = m ? Number(m[1]) : ITERATIONS;
  const got = await derive(password, m ? unb64url(m[2]) : new Uint8Array(16), iterations);
  if (!m) return { ok: false, renew: false };
  const want = unb64url(m[3]);
  let diff = got.length ^ want.length;
  for (let i = 0; i < Math.min(got.length, want.length); i++) diff |= got[i] ^ want[i];
  return { ok: diff === 0, renew: diff === 0 && iterations < ITERATIONS };
}
