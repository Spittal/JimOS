-- Accounts are GitHub's, admins are a flag, and the master key is gone (ADR 0023). The registry's own account (id 1)
-- stays as the owner of org.jimos; nobody signs in as it. Its login becomes one GitHub can't give anyone (a dot), so
-- a GitHub user named jimos can sign in.
UPDATE users SET login = 'jimos.biz' WHERE id = 1 AND github_id IS NULL;

-- An admin may change anything through /admin; the first is made with the Cloudflare account:
--   cf d1 query <database-id> --sql "UPDATE users SET is_admin = 1 WHERE login = '<github login>'"
-- A suspended account can't sign in, and its tokens and sessions stop working.
ALTER TABLE users ADD COLUMN is_admin INTEGER NOT NULL DEFAULT 0 CHECK (is_admin IN (0, 1));
ALTER TABLE users ADD COLUMN suspended_at TEXT;
ALTER TABLE users ADD COLUMN suspended_reason TEXT;
ALTER TABLE users ADD COLUMN name TEXT;            -- GitHub's display name, when it has one
ALTER TABLE users ADD COLUMN signed_in_at TEXT;

-- A signed-in browser. Only the SHA-256 of the cookie's value is kept, so a copy of the database signs nobody in.
CREATE TABLE sessions (
  hash         TEXT PRIMARY KEY,
  user_id      INTEGER NOT NULL REFERENCES users(id),
  created_at   TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
  expires_at   TEXT NOT NULL,
  last_seen_at TEXT
);
CREATE INDEX sessions_user ON sessions(user_id);

-- Who else may publish under a namespace besides its owner: the admins under org.jimos, a team under its domain's.
CREATE TABLE namespace_members (
  prefix     TEXT NOT NULL REFERENCES namespaces(prefix),
  user_id    INTEGER NOT NULL REFERENCES users(id),
  added_at   TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
  PRIMARY KEY (prefix, user_id)
);

-- A hidden module leaves every listing and the index; its files stay at their addresses, so what was installed can
-- be fetched again. Only an admin hides or shows one.
ALTER TABLE modules ADD COLUMN hidden_at TEXT;
ALTER TABLE modules ADD COLUMN hidden_reason TEXT;
-- An admin's source address for the listing, kept over each release's own (null: the newest release's).
ALTER TABLE modules ADD COLUMN source_override TEXT;

-- Downloads of a module file, a count a release a day (UTC).
CREATE TABLE downloads (
  module_id TEXT NOT NULL,
  version   TEXT NOT NULL,
  day       TEXT NOT NULL,
  count     INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (module_id, version, day)
);
CREATE INDEX downloads_day ON downloads(day);

-- What changed, by whom, through what. One row a change, written in the same batch as the change itself; never
-- updated or deleted (the triggers refuse it, admins included).
--   actor_id   the account that did it (null: the registry itself)
--   token_id   the API token it used (null: a signed-in browser, or the registry)
--   via        web (a signed-in browser), api (a token), system (the registry, or the migration)
--   action     noun.verb: release.publish, release.yank, release.unyank, module.hide, module.show, module.edit,
--              user.create, user.signin, user.signout, user.admin.grant, user.admin.revoke, user.suspend, user.restore,
--              token.create, token.revoke, namespace.reserve, namespace.transfer, namespace.member.add,
--              namespace.member.remove; registry.master_key.remove (once, below)
--   target     what it was done to: (release, org.jimos.gears@1.0.0), (module, org.jimos.gears), (user, 7),
--              (token, 12), (namespace, org.jimos)
--   detail     JSON: an edit's {field: [before, after]}, a yank's reason, a publish's sha256 and size
--   ray        Cloudflare's id for the request, to find it in the Worker's logs; country, the visitor's (no address)
CREATE TABLE events_new (
  id          INTEGER PRIMARY KEY,
  at          TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
  actor_id    INTEGER REFERENCES users(id),
  token_id    INTEGER,
  via         TEXT NOT NULL CHECK (via IN ('web', 'api', 'system')),
  action      TEXT NOT NULL,
  target_type TEXT NOT NULL CHECK (target_type IN ('release', 'module', 'user', 'token', 'namespace')),
  target_id   TEXT NOT NULL,
  detail      TEXT,
  ray         TEXT,
  country     TEXT
);
INSERT INTO events_new (id, at, actor_id, token_id, via, action, target_type, target_id, detail)
  SELECT id, at, user_id, token_id, 'api',
    CASE action WHEN 'publish' THEN 'release.publish' WHEN 'yank' THEN 'release.yank' WHEN 'unyank' THEN 'release.unyank'
                WHEN 'token' THEN 'token.create' WHEN 'revoke' THEN 'token.revoke' ELSE 'legacy.' || action END,
    CASE WHEN action IN ('publish', 'yank', 'unyank') THEN 'release' WHEN action IN ('token', 'revoke') THEN 'token'
         ELSE 'module' END,
    subject, detail
  FROM events;
DROP TABLE events;
ALTER TABLE events_new RENAME TO events;
CREATE INDEX events_at ON events(at);
CREATE INDEX events_action ON events(action, at);
CREATE INDEX events_actor ON events(actor_id, at);
CREATE INDEX events_target ON events(target_type, target_id, at);
CREATE TRIGGER events_never_updated BEFORE UPDATE ON events BEGIN SELECT RAISE(ABORT, 'events are never changed'); END;
CREATE TRIGGER events_never_deleted BEFORE DELETE ON events BEGIN SELECT RAISE(ABORT, 'events are never deleted'); END;

-- The log says when the master key went. Releases it published keep token_id null and the registry's account.
INSERT INTO events (actor_id, via, action, target_type, target_id, detail)
  VALUES (NULL, 'system', 'registry.master_key.remove', 'user', '1', '{"why":"accounts are GitHub''s; admins are a flag (ADR 0023)"}');
