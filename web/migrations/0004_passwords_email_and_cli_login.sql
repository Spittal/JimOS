-- Accounts of the registry's own (ADR 0024): a username, an email and a password, in place of GitHub's. Each account
-- gets a namespace, biz.jimos.<username>, at sign-up. Admins need a second factor (TOTP) before their powers work.
-- The CLI signs in through a browser: `jimos login` starts a grant, the signed-in account approves it on
-- /account/cli, and the CLI collects an API token for it, once (the grant is deleted then; its cli.approve event stays).
--
-- New events: user.email.verify, user.email.change, user.password.change, user.password.reset, user.totp.enable,
-- user.totp.disable, user.totp.clear (an admin's, for a lost app), cli.approve, cli.deny.
-- No email ever goes in the events (they are never deleted); a password is kept only as a PBKDF2 hash.

ALTER TABLE users ADD COLUMN email TEXT;                 -- lower case; unique among accounts
ALTER TABLE users ADD COLUMN email_verified_at TEXT;
ALTER TABLE users ADD COLUMN password TEXT;              -- pbkdf2-sha256$<iterations>$<salt>$<hash>, base64url
ALTER TABLE users ADD COLUMN password_changed_at TEXT;
ALTER TABLE users ADD COLUMN totp_secret TEXT;           -- base32; set while being enrolled, kept once confirmed
ALTER TABLE users ADD COLUMN totp_at TEXT;               -- when the second factor was turned on (null: off)
ALTER TABLE users ADD COLUMN totp_step INTEGER;          -- the last code's time step used: a code works once
CREATE UNIQUE INDEX users_email ON users(email) WHERE email IS NOT NULL;

-- A session waiting for its second factor (stage 'totp', five minutes) signs nobody in.
ALTER TABLE sessions ADD COLUMN stage TEXT NOT NULL DEFAULT 'in' CHECK (stage IN ('in', 'totp'));

-- A link sent by email: confirm the address, or set a new password. Only its SHA-256 is kept; it works once.
CREATE TABLE email_tokens (
  hash        TEXT PRIMARY KEY,
  user_id     INTEGER NOT NULL REFERENCES users(id),
  purpose     TEXT NOT NULL CHECK (purpose IN ('verify', 'reset')),
  email       TEXT NOT NULL,                            -- the address it was sent to (verify: the one it confirms)
  created_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
  expires_at  TEXT NOT NULL,
  used_at     TEXT
);
CREATE INDEX email_tokens_user ON email_tokens(user_id, purpose);

-- A computer asking for a token (`jimos login`): the CLI holds the device code (kept as its SHA-256), the person
-- compares the user code on /account/cli and approves or denies it. Ten minutes; the token is made when the CLI
-- collects it, and the grant is deleted.
CREATE TABLE cli_grants (
  device_hash TEXT PRIMARY KEY,
  user_code   TEXT NOT NULL UNIQUE,
  name        TEXT NOT NULL,                            -- the computer's, as the CLI said it
  created_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
  expires_at  TEXT NOT NULL,
  user_id     INTEGER REFERENCES users(id),             -- who approved or denied it
  approved_at TEXT,
  denied_at   TEXT,
  polled_at   TEXT
);

-- Namespaces made at sign-up are verified by the account itself: 'account'. (SQLite can't change a CHECK in place.)
PRAGMA defer_foreign_keys = on;
CREATE TABLE namespaces_new (
  prefix      TEXT PRIMARY KEY,
  owner_id    INTEGER NOT NULL REFERENCES users(id),
  verified_by TEXT NOT NULL CHECK (verified_by IN ('github', 'dns', 'reserved', 'account')),
  created_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now'))
);
INSERT INTO namespaces_new (prefix, owner_id, verified_by, created_at)
  SELECT prefix, owner_id, verified_by, created_at FROM namespaces;
DROP TABLE namespaces;
ALTER TABLE namespaces_new RENAME TO namespaces;
PRAGMA defer_foreign_keys = off;
