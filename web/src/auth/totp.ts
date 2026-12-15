// The second factor (ADR 0024): TOTP, RFC 6238, as every authenticator app does it: HMAC-SHA1, 30 s, 6 digits, a
// step either side for a slow clock. A code works once (the last step used is kept).
const ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

export function newSecret(): string {
  const bytes = crypto.getRandomValues(new Uint8Array(20));
  let bits = "", out = "";
  for (const b of bytes) bits += b.toString(2).padStart(8, "0");
  for (let i = 0; i + 5 <= bits.length; i += 5) out += ALPHABET[parseInt(bits.slice(i, i + 5), 2)];
  return out;
}

function unbase32(s: string): Uint8Array {
  let bits = "";
  for (const c of s.replace(/=+$/, "").toUpperCase()) bits += ALPHABET.indexOf(c).toString(2).padStart(5, "0");
  return Uint8Array.from({ length: Math.floor(bits.length / 8) }, (_, i) => parseInt(bits.slice(i * 8, i * 8 + 8), 2));
}

export async function codeAt(secret: string, step: number): Promise<string> {
  const key = await crypto.subtle.importKey("raw", unbase32(secret) as BufferSource, { name: "HMAC", hash: "SHA-1" }, false, ["sign"]);
  const msg = new DataView(new ArrayBuffer(8));
  msg.setUint32(0, Math.floor(step / 2 ** 32));
  msg.setUint32(4, step >>> 0);
  const mac = new Uint8Array(await crypto.subtle.sign("HMAC", key, msg.buffer));
  const o = mac[19] & 15;
  const n = ((mac[o] & 127) << 24) | (mac[o + 1] << 16) | (mac[o + 2] << 8) | mac[o + 3];
  return String(n % 1_000_000).padStart(6, "0");
}

/** The step a code matches, after `last` (a code works once), or null. */
export async function checkCode(secret: string, code: string, last: number | null, now = Date.now()): Promise<number | null> {
  const c = code.replace(/\s/g, "");
  if (!/^\d{6}$/.test(c)) return null;
  const step = Math.floor(now / 30_000);
  for (const s of [step, step - 1, step + 1]) {
    if (last !== null && s <= last) continue;
    if ((await codeAt(secret, s)) === c) return s;
  }
  return null;
}

export const otpauthUrl = (secret: string, login: string) =>
  `otpauth://totp/${encodeURIComponent(`jimos.biz:${login}`)}?secret=${secret}&issuer=jimos.biz&algorithm=SHA1&digits=6&period=30`;
