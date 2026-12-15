// Accounts' pure parts (ADR 0024): passwords, TOTP against RFC 6238's own vectors, usernames, CLI codes, and
// migration 0004 on a copy of the tables.
import test from "node:test";
import assert from "node:assert/strict";
import { readFileSync, readdirSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { DatabaseSync } from "node:sqlite";
import { checkPassword, hashPassword, passwordProblem } from "./password.ts";
import { checkCode, codeAt, newSecret } from "./totp.ts";
import { namespaceOf, newUserCode, normalEmail, normalUserCode, tokenName, usernameProblem } from "./checks.ts";

const MIGRATIONS = join(dirname(fileURLToPath(import.meta.url)), "..", "..", "migrations");

test("a password: hashed with a salt of its own, checked, and only by length", async () => {
  const a = await hashPassword("correct horse battery"), b = await hashPassword("correct horse battery");
  assert.match(a, /^pbkdf2-sha256\$100000\$[\w-]{22}\$[\w-]{43}$/);
  assert.notEqual(a, b);
  assert.deepEqual(await checkPassword("correct horse battery", a), { ok: true, renew: false });
  assert.equal((await checkPassword("correct horse batterY", a)).ok, false);
  assert.equal((await checkPassword("anything", null)).ok, false);
  assert.equal(passwordProblem("short"), "a password needs at least 10 characters");
  assert.notEqual(passwordProblem("x".repeat(201)), null);
  assert.equal(passwordProblem("alice-is-great", "alice"), "a password can't contain the username");
  assert.equal(passwordProblem("ten chars!"), null);
});

test("a weaker hash is renewed at the next sign-in", async () => {
  const salt = "AAAAAAAAAAAAAAAAAAAAAA";
  const key = await crypto.subtle.importKey("raw", new TextEncoder().encode("old password"), "PBKDF2", false, ["deriveBits"]);
  const bits = new Uint8Array(await crypto.subtle.deriveBits({ name: "PBKDF2", hash: "SHA-256",
    salt: Uint8Array.from(atob(salt), (c) => c.charCodeAt(0)), iterations: 1000 }, key, 256));
  const hash = btoa(String.fromCharCode(...bits)).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
  assert.deepEqual(await checkPassword("old password", `pbkdf2-sha256$1000$${salt}$${hash}`), { ok: true, renew: true });
});

test("TOTP: RFC 6238's SHA-1 vectors, a step either side, and a code only once", async () => {
  const secret = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"; // "12345678901234567890"
  assert.equal(await codeAt(secret, Math.floor(59 / 30)), "287082");
  assert.equal(await codeAt(secret, Math.floor(1111111109 / 30)), "081804");
  assert.equal(await codeAt(secret, Math.floor(2000000000 / 30)), "279037");
  const now = 1111111109_000, step = Math.floor(now / 30_000);
  assert.equal(await checkCode(secret, "081804", null, now), step);
  assert.equal(await checkCode(secret, "081 804", null, now + 30_000), step); // the clock a step ahead
  assert.equal(await checkCode(secret, "081804", step, now), null); // spent
  assert.equal(await checkCode(secret, "123456", null, now), null);
  assert.equal(await checkCode(secret, "08180", null, now), null);
  assert.match(newSecret(), /^[A-Z2-7]{32}$/);
});

test("usernames: a namespace's last part, and none of the site's own words", () => {
  for (const ok of ["alice", "a-b", "dj9", "x".repeat(32)]) assert.equal(usernameProblem(ok), null, ok);
  for (const bad of ["al", "Alice", "-alice", "alice-", "a--b", "a.b", "a_b", "x".repeat(33), "admin", "jimos-team", "root"]) {
    assert.notEqual(usernameProblem(bad), null, bad);
  }
  assert.equal(namespaceOf("alice"), "biz.jimos.alice");
});

test("emails, CLI codes and token names", () => {
  assert.equal(normalEmail(" Alice@Example.COM "), "alice@example.com");
  for (const bad of ["alice", "a@b", "a b@example.com", "<a>@example.com"]) assert.equal(normalEmail(bad), null, bad);
  for (let i = 0; i < 50; i++) assert.match(newUserCode(), /^[BCDFGHJKLMNPQRSTVWXZ]{4}-[BCDFGHJKLMNPQRSTVWXZ]{4}$/);
  assert.equal(normalUserCode("bcdf ghjk"), "BCDF-GHJK");
  assert.equal(normalUserCode("ABCD-EFGH"), null); // vowels are never in a code
  assert.equal(tokenName("Jamie's MacBook <Pro>"), "cli: Jamies MacBook Pro");
  assert.equal(tokenName("???"), "cli: a computer");
});

test("migration 0004: account namespaces allowed, modules still pointing at theirs", () => {
  const db = new DatabaseSync(":memory:");
  db.exec("PRAGMA foreign_keys = ON");
  const files = readdirSync(MIGRATIONS).filter((f) => f.endsWith(".sql")).sort();
  const upTo = files.findIndex((f) => f.startsWith("0004"));
  for (const f of files.slice(0, upTo)) db.exec(readFileSync(join(MIGRATIONS, f), "utf8"));
  db.exec(`INSERT INTO users (id, login) VALUES (2, 'someone');
    INSERT INTO namespaces (prefix, owner_id, verified_by) VALUES ('io.github.someone', 2, 'github');
    INSERT INTO modules (id, namespace, owner_id, name, kind, description) VALUES ('io.github.someone.hum', 'io.github.someone', 2, 'hum', 'synth', 'a hum')`);
  // D1 runs a migration in a transaction (which the deferred foreign keys need).
  db.exec("BEGIN; " + readFileSync(join(MIGRATIONS, files[upTo]), "utf8") + " COMMIT;");
  db.exec("INSERT INTO namespaces (prefix, owner_id, verified_by) VALUES ('biz.jimos.someone', 2, 'account')");
  assert.throws(() => db.exec("INSERT INTO namespaces (prefix, owner_id, verified_by) VALUES ('x.y', 2, 'whatever')"));
  assert.equal(db.prepare("SELECT count(*) AS n FROM pragma_foreign_key_check").get().n, 0);
  db.exec("UPDATE users SET email = 'a@example.com' WHERE id = 2");
  db.exec("INSERT INTO users (id, login) VALUES (3, 'other')");
  assert.throws(() => db.exec("UPDATE users SET email = 'a@example.com' WHERE id = 3"), /UNIQUE/);
  assert.throws(() => db.exec("INSERT INTO sessions (hash, user_id, expires_at, stage) VALUES ('h', 2, 'x', 'half')"), /CHECK/);
});
