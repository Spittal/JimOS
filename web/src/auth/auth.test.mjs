// Sign-in's checks, and migration 0003 on a copy of the registry's tables: the old log carried over in the new shape,
// and the log refusing to be changed.
import test from "node:test";
import assert from "node:assert/strict";
import { readFileSync, readdirSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { DatabaseSync } from "node:sqlite";
import { safeNext, sameSite } from "./checks.ts";

const MIGRATIONS = join(dirname(fileURLToPath(import.meta.url)), "..", "..", "migrations");

test("after signing in: a path on this site, never another site", () => {
  for (const ok of ["/admin/", "/modules/?kind=synth", "/account/"]) assert.equal(safeNext(ok), ok);
  for (const bad of [null, "", "https://evil.example/", "//evil.example/", "/\\evil.example", "evil", "/a\nb", "/" + "x".repeat(400)]) {
    assert.equal(safeNext(bad), "/account/", String(bad));
  }
});

test("a form is taken only from this site's own pages", () => {
  const req = (headers) => new Request("https://jimos.biz/admin/users/2/", { method: "POST", headers });
  assert.equal(sameSite(req({ Origin: "https://jimos.biz", "Sec-Fetch-Site": "same-origin" })), true);
  assert.equal(sameSite(req({ Origin: "https://jimos.biz" })), true);
  assert.equal(sameSite(req({ Origin: "https://evil.example" })), false);
  assert.equal(sameSite(req({ Origin: "https://jimos.biz", "Sec-Fetch-Site": "same-site" })), false);
  assert.equal(sameSite(req({ "Sec-Fetch-Site": "same-origin" })), false); // no Origin: refused
  assert.equal(sameSite(req({ Origin: "null" })), false);
});

test("migration 0003: the log in its new shape, and never changed", () => {
  const db = new DatabaseSync(":memory:");
  const files = readdirSync(MIGRATIONS).filter((f) => f.endsWith(".sql")).sort();
  for (const f of files.slice(0, 2)) db.exec(readFileSync(join(MIGRATIONS, f), "utf8"));
  db.exec(`INSERT INTO events (user_id, token_id, action, subject, detail) VALUES
    (1, NULL, 'publish', 'org.jimos.gears@1.0.0', '{"bytes":1}'), (1, 3, 'yank', 'org.jimos.gears@1.0.0', NULL),
    (1, 3, 'token', 'laptop', NULL), (1, 3, 'revoke', '4', NULL)`);
  for (const f of files.slice(2)) db.exec(readFileSync(join(MIGRATIONS, f), "utf8"));
  const rows = db.prepare("SELECT action, target_type, target_id, via FROM events ORDER BY id").all().map((r) => ({ ...r }));
  assert.deepEqual(rows.slice(0, 4), [
    { action: "release.publish", target_type: "release", target_id: "org.jimos.gears@1.0.0", via: "api" },
    { action: "release.yank", target_type: "release", target_id: "org.jimos.gears@1.0.0", via: "api" },
    { action: "token.create", target_type: "token", target_id: "laptop", via: "api" },
    { action: "token.revoke", target_type: "token", target_id: "4", via: "api" },
  ]);
  assert.equal(rows[4].action, "registry.master_key.remove");
  assert.throws(() => db.exec("UPDATE events SET action = 'x'"), /never changed/);
  assert.throws(() => db.exec("DELETE FROM events"), /never deleted/);
  assert.equal(db.prepare("SELECT login FROM users WHERE id = 1").get().login, "jimos.biz");
  assert.throws(() => db.exec("INSERT INTO events (via, action, target_type, target_id) VALUES ('cookie', 'x', 'user', '1')"), /CHECK/);
});
