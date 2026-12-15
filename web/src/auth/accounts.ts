// Accounts of the registry's own (ADR 0024): a username, an email, a password. Sign-up makes the account and its
// namespace (biz.jimos.<username>) and sends a link to confirm the address; publishing and signing in the CLI wait for
// it. A forgotten password is reset by a link to the confirmed address. TOTP is a second factor anyone may turn on;
// an admin's powers need it.
//
// Every change writes its event in the same batch; no email goes in an event (the log is never deleted).
import { newToken } from "../registry/auth.ts";
import { event, origin, type Actor } from "../registry/events.ts";
import { HttpError, sha256 } from "../registry/http.ts";
import { namespaceOf, normalEmail, usernameProblem } from "./checks.ts";
import { checkPassword, hashPassword, passwordProblem } from "./password.ts";
import { checkCode, newSecret } from "./totp.ts";
import { resetMail, send, verifyMail } from "./mail.ts";
import { endSessionsOf } from "./session.ts";

const iso = (ms: number) => new Date(ms).toISOString().replace(/\.\d+Z$/, "Z");
const now = () => iso(Date.now());
const webActor = (userId: number, request: Request): Actor => ({ userId, tokenId: null, via: "web", ...origin(request) });

export interface Account {
  id: number; login: string; email: string | null; email_verified_at: string | null; is_admin: number;
  suspended_at: string | null; password: string | null; totp_secret: string | null; totp_at: string | null;
  totp_step: number | null;
}
const COLUMNS = "id, login, email, email_verified_at, is_admin, suspended_at, password, totp_secret, totp_at, totp_step";

export const account = (db: D1Database, id: number) =>
  db.prepare(`SELECT ${COLUMNS} FROM users WHERE id = ?`).bind(id).first<Account>();

// ---- Sign-up, and the email's links ----

export async function signUp(db: D1Database, request: Request, f: { username: string; email: string; password: string }) {
  const username = f.username.trim().toLowerCase();
  const bad = usernameProblem(username);
  if (bad) throw new HttpError(400, bad);
  const email = normalEmail(f.email);
  if (!email) throw new HttpError(400, "that doesn't look like an email address");
  const weak = passwordProblem(f.password, username);
  if (weak) throw new HttpError(400, weak);
  const prefix = namespaceOf(username);
  const [byName, byEmail, space] = await Promise.all([
    db.prepare("SELECT 1 FROM users WHERE lower(login) = ?").bind(username).first(),
    db.prepare("SELECT 1 FROM users WHERE email = ?").bind(email).first(),
    db.prepare("SELECT 1 FROM namespaces WHERE prefix = ?").bind(prefix).first(),
  ]);
  if (byName || space) throw new HttpError(409, "that username is taken");
  if (byEmail) throw new HttpError(409, "that email has an account already: sign in, or reset its password");
  const made = await db.prepare(
    "INSERT INTO users (login, email, password, password_changed_at, signed_in_at) VALUES (?, ?, ?, ?, ?) RETURNING id",
  ).bind(username, email, await hashPassword(f.password), now(), now()).first<{ id: number }>();
  const id = made!.id, actor = webActor(id, request);
  await db.batch([
    event(db, actor, "user.create", ["user", id], { login: username }),
    db.prepare("INSERT INTO namespaces (prefix, owner_id, verified_by) VALUES (?, ?, 'account')").bind(prefix, id),
    event(db, actor, "namespace.reserve", ["namespace", prefix], { owner: id, verified_by: "account" }),
  ]);
  await sendVerify(db, { id, login: username, email }, new URL(request.url).origin);
  return { id, login: username, admin: false };
}

async function emailToken(db: D1Database, userId: number, purpose: "verify" | "reset", email: string, hours: number) {
  const token = newToken().slice(6);
  await db.batch([
    // One link of a kind at a time: a new one cancels the last.
    db.prepare("UPDATE email_tokens SET used_at = ? WHERE user_id = ? AND purpose = ? AND used_at IS NULL").bind(now(), userId, purpose),
    db.prepare("INSERT INTO email_tokens (hash, user_id, purpose, email, expires_at) VALUES (?, ?, ?, ?, ?)")
      .bind(await sha256(token), userId, purpose, email, iso(Date.now() + hours * 3600_000)),
  ]);
  return token;
}

export async function sendVerify(db: D1Database, user: { id: number; login: string; email: string }, site: string) {
  const token = await emailToken(db, user.id, "verify", user.email, 24);
  const m = verifyMail(user.login, `${site}/auth/verify?token=${token}`);
  await send(user.email, m.subject, m.text);
}

/** Spend an email link: the account it is for, or null when it is unknown, used or old. */
async function spend(db: D1Database, token: string, purpose: "verify" | "reset") {
  if (!/^[A-Za-z0-9_-]{43}$/.test(token)) return null;
  const hash = await sha256(token);
  const row = await db.prepare(
    "SELECT user_id, email FROM email_tokens WHERE hash = ? AND purpose = ? AND used_at IS NULL AND expires_at > ?",
  ).bind(hash, purpose, now()).first<{ user_id: number; email: string }>();
  if (!row) return null;
  const used = await db.prepare("UPDATE email_tokens SET used_at = ? WHERE hash = ? AND used_at IS NULL").bind(now(), hash).run();
  return used.meta.changes ? row : null;
}

/** Is an email link still good (to show the reset form before it is spent)? */
export async function linkGood(db: D1Database, token: string, purpose: "verify" | "reset") {
  if (!/^[A-Za-z0-9_-]{43}$/.test(token)) return false;
  return Boolean(await db.prepare("SELECT 1 FROM email_tokens WHERE hash = ? AND purpose = ? AND used_at IS NULL AND expires_at > ?")
    .bind(await sha256(token), purpose, now()).first());
}

export async function verifyEmail(db: D1Database, request: Request, token: string): Promise<string | null> {
  const row = await spend(db, token, "verify");
  if (!row) return null;
  const u = await account(db, row.user_id);
  if (!u || u.email !== row.email) return null; // the address has changed since
  if (!u.email_verified_at) {
    await db.batch([
      db.prepare("UPDATE users SET email_verified_at = ? WHERE id = ?").bind(now(), u.id),
      event(db, webActor(u.id, request), "user.email.verify", ["user", u.id]),
    ]);
  }
  return u.login;
}

/** Ask for a reset: a link to the account's confirmed address, if there is one. The answer is the same either way. */
export async function requestReset(db: D1Database, request: Request, email: string) {
  const e = normalEmail(email);
  if (!e) return;
  const u = await db.prepare(`SELECT ${COLUMNS} FROM users WHERE email = ? AND email_verified_at IS NOT NULL`).bind(e).first<Account>();
  if (!u || u.suspended_at) return;
  const token = await emailToken(db, u.id, "reset", e, 1);
  const m = resetMail(u.login, `${new URL(request.url).origin}/auth/reset?token=${token}`);
  await send(e, m.subject, m.text);
}

export async function resetPassword(db: D1Database, request: Request, token: string, password: string) {
  const row = await db.prepare("SELECT u.login FROM email_tokens t JOIN users u ON u.id = t.user_id WHERE t.hash = ?")
    .bind(await sha256(token)).first<{ login: string }>();
  const weak = passwordProblem(password, row?.login ?? "");
  if (weak) throw new HttpError(400, weak);
  const spent = await spend(db, token, "reset");
  if (!spent) throw new HttpError(410, "that link is used or too old: ask for another");
  await db.batch([
    db.prepare("UPDATE users SET password = ?, password_changed_at = ? WHERE id = ?").bind(await hashPassword(password), now(), spent.user_id),
    endSessionsOf(db, spent.user_id),
    event(db, webActor(spent.user_id, request), "user.password.reset", ["user", spent.user_id]),
  ]);
}

// ---- Signing in ----

export type SignIn = { ok: true; account: Account } | { ok: false; why: string };

/** A username (or the account's email) and password. The same answer for an unknown name and a wrong password. */
export async function checkSignIn(db: D1Database, name: string, password: string): Promise<SignIn> {
  const n = name.trim().toLowerCase();
  const u = n.includes("@")
    ? await db.prepare(`SELECT ${COLUMNS} FROM users WHERE email = ?`).bind(n).first<Account>()
    : await db.prepare(`SELECT ${COLUMNS} FROM users WHERE lower(login) = ?`).bind(n).first<Account>();
  const { ok, renew } = await checkPassword(password.slice(0, 200), u?.password ?? null);
  if (!u || !ok) return { ok: false, why: "wrong username or password" };
  if (u.suspended_at) return { ok: false, why: "this account is suspended" };
  if (renew) await db.prepare("UPDATE users SET password = ? WHERE id = ?").bind(await hashPassword(password), u.id).run();
  return { ok: true, account: u };
}

export function signedIn(db: D1Database, request: Request, u: Account) {
  return db.batch([
    db.prepare("UPDATE users SET signed_in_at = ? WHERE id = ?").bind(now(), u.id),
    event(db, webActor(u.id, request), "user.signin", ["user", u.id]),
  ]);
}

/** A second factor's code for an account: true, and the code spent; or false. */
export async function totpOk(db: D1Database, u: Account, code: string): Promise<boolean> {
  if (!u.totp_secret || !u.totp_at) return false;
  const step = await checkCode(u.totp_secret, code, u.totp_step);
  if (step === null) return false;
  const spent = await db.prepare("UPDATE users SET totp_step = ? WHERE id = ? AND (totp_step IS NULL OR totp_step < ?)")
    .bind(step, u.id, step).run();
  return spent.meta.changes > 0;
}

// ---- The account's own changes (/account/) ----

export async function changePassword(db: D1Database, request: Request, userId: number, current: string, next: string, keep: string) {
  const u = await account(db, userId);
  if (!u || !(await checkPassword(current, u.password)).ok) throw new HttpError(403, "the current password is wrong");
  const weak = passwordProblem(next, u.login);
  if (weak) throw new HttpError(400, weak);
  await db.batch([
    db.prepare("UPDATE users SET password = ?, password_changed_at = ? WHERE id = ?").bind(await hashPassword(next), now(), u.id),
    // Every other browser signs in again.
    db.prepare("DELETE FROM sessions WHERE user_id = ? AND hash != ?").bind(u.id, keep),
    event(db, webActor(u.id, request), "user.password.change", ["user", u.id]),
  ]);
}

export async function changeEmail(db: D1Database, request: Request, userId: number, password: string, email: string) {
  const u = await account(db, userId);
  if (!u || !(await checkPassword(password, u.password)).ok) throw new HttpError(403, "the password is wrong");
  const e = normalEmail(email);
  if (!e) throw new HttpError(400, "that doesn't look like an email address");
  if (e === u.email) throw new HttpError(400, "that is the address already");
  if (await db.prepare("SELECT 1 FROM users WHERE email = ?").bind(e).first()) throw new HttpError(409, "that email has an account already");
  await db.batch([
    db.prepare("UPDATE users SET email = ?, email_verified_at = NULL WHERE id = ?").bind(e, u.id),
    event(db, webActor(u.id, request), "user.email.change", ["user", u.id]),
  ]);
  await sendVerify(db, { id: u.id, login: u.login, email: e }, new URL(request.url).origin);
}

/** Start turning the second factor on: a new secret, kept until a code from it confirms it. */
export async function totpBegin(db: D1Database, userId: number): Promise<string> {
  const u = await account(db, userId);
  if (u?.totp_at) throw new HttpError(400, "the second factor is on already");
  const secret = newSecret();
  await db.prepare("UPDATE users SET totp_secret = ?, totp_step = NULL WHERE id = ?").bind(secret, userId).run();
  return secret;
}

export async function totpConfirm(db: D1Database, request: Request, userId: number, code: string) {
  const u = await account(db, userId);
  if (!u?.totp_secret || u.totp_at) throw new HttpError(400, "start setting up the second factor first");
  const step = await checkCode(u.totp_secret, code, null);
  if (step === null) throw new HttpError(400, "that code isn't right: check the app's clock and try the next one");
  await db.batch([
    db.prepare("UPDATE users SET totp_at = ?, totp_step = ? WHERE id = ?").bind(now(), step, u.id),
    event(db, webActor(u.id, request), "user.totp.enable", ["user", u.id]),
  ]);
}

export async function totpOff(db: D1Database, request: Request, userId: number, password: string, code: string) {
  const u = await account(db, userId);
  if (!u?.totp_at) throw new HttpError(400, "the second factor is off already");
  if (!(await checkPassword(password, u.password)).ok) throw new HttpError(403, "the password is wrong");
  if (!(await totpOk(db, u, code))) throw new HttpError(403, "that code isn't right");
  await db.batch([
    db.prepare("UPDATE users SET totp_at = NULL, totp_secret = NULL, totp_step = NULL WHERE id = ?").bind(u.id),
    event(db, webActor(u.id, request), "user.totp.disable", ["user", u.id]),
  ]);
}
