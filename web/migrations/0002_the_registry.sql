-- The registry (ADR 0022): accounts, tokens, namespaces, modules and their releases, and a log of what changed.
-- 0001's draft tables were never deployed and hold nothing: they are replaced here.
DROP TABLE IF EXISTS releases;
DROP TABLE IF EXISTS modules;
DROP TABLE IF EXISTS namespaces;
DROP TABLE IF EXISTS users;

-- A developer: an account exists only to publish. github_id is null for the registry's own account (id 1, `jimos`),
-- the one the master key acts as.
CREATE TABLE users (
  id          INTEGER PRIMARY KEY,
  github_id   INTEGER UNIQUE,
  login       TEXT NOT NULL UNIQUE,
  created_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now'))
);
INSERT INTO users (id, login) VALUES (1, 'jimos');

-- An API token. Only its SHA-256 is kept; `hint` is its first characters, to tell tokens apart in a list. `scopes`
-- is a JSON list ("publish", "yank", "tokens"); `namespaces`, when not null, a JSON list of the prefixes it may
-- publish under (narrower than its user's).
CREATE TABLE tokens (
  id           INTEGER PRIMARY KEY,
  user_id      INTEGER NOT NULL REFERENCES users(id),
  hash         TEXT NOT NULL UNIQUE,
  hint         TEXT NOT NULL,
  name         TEXT NOT NULL,
  scopes       TEXT NOT NULL,
  namespaces   TEXT,
  created_at   TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
  expires_at   TEXT,
  last_used_at TEXT,
  revoked_at   TEXT
);
CREATE INDEX tokens_user ON tokens(user_id);

-- An id prefix a user may publish under: io.github.<login>, a verified domain's, org.jimos for this repository.
CREATE TABLE namespaces (
  prefix      TEXT PRIMARY KEY,
  owner_id    INTEGER NOT NULL REFERENCES users(id),
  verified_by TEXT NOT NULL CHECK (verified_by IN ('github', 'dns', 'reserved')),
  created_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now'))
);
INSERT INTO namespaces (prefix, owner_id, verified_by) VALUES ('org.jimos', 1, 'reserved');

-- A module: its listing is its newest ready, unyanked release's (`latest`), copied here so a list is one read.
CREATE TABLE modules (
  id          TEXT PRIMARY KEY,
  namespace   TEXT NOT NULL REFERENCES namespaces(prefix),
  owner_id    INTEGER NOT NULL REFERENCES users(id),
  latest      TEXT,
  name        TEXT NOT NULL,
  kind        TEXT NOT NULL,
  description TEXT NOT NULL,
  privileged  INTEGER NOT NULL DEFAULT 0,
  capabilities TEXT NOT NULL DEFAULT '[]',
  bytes       INTEGER NOT NULL DEFAULT 0,
  screen      TEXT,
  source      TEXT,
  created_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
  updated_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now'))
);
CREATE INDEX modules_kind ON modules(kind, name);

-- One published file. Immutable: a version is yanked, never replaced or reused. `state` is 'pending' from the moment
-- the version is claimed until its files are in R2, then 'ready'; only ready releases are listed.
CREATE TABLE releases (
  module_id     TEXT NOT NULL REFERENCES modules(id),
  version       TEXT NOT NULL,
  version_key   INTEGER NOT NULL,          -- the header's word, major << 16 | minor << 8 | patch: for ordering
  state         TEXT NOT NULL DEFAULT 'pending' CHECK (state IN ('pending', 'ready')),
  abi           INTEGER NOT NULL,
  os            TEXT NOT NULL,              -- the JimOS it was checked against (its export table): exact, before 1.0.0
  name          TEXT NOT NULL,
  kind          TEXT NOT NULL,
  description   TEXT NOT NULL,
  license       TEXT NOT NULL,
  authors       TEXT NOT NULL,              -- JSON list
  privileged    INTEGER NOT NULL CHECK (privileged IN (0, 1)),
  privileged_reason TEXT,
  capabilities  TEXT NOT NULL,              -- JSON list, as the file's header and the manifest both say
  imports       TEXT NOT NULL,              -- JSON list: the core's exports it calls
  bytes         INTEGER NOT NULL,
  block         INTEGER NOT NULL,           -- the memory its code and data take once loaded
  state_size    INTEGER NOT NULL,
  bulk_size     INTEGER NOT NULL,
  sha256        TEXT NOT NULL,
  crc           TEXT NOT NULL,              -- the .jmod header's, as the unit's module list reports it
  file_key      TEXT NOT NULL,              -- in R2
  manifest_key  TEXT NOT NULL,
  screen_key    TEXT,
  source        TEXT,
  yanked        INTEGER NOT NULL DEFAULT 0,
  yanked_reason TEXT,
  published_by  INTEGER NOT NULL REFERENCES users(id),
  token_id      INTEGER,                    -- null: the master key
  published_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
  PRIMARY KEY (module_id, version)
);
CREATE INDEX releases_ready ON releases(state, yanked);

-- What changed, by whom: publishes, yanks, tokens made and revoked.
CREATE TABLE events (
  id        INTEGER PRIMARY KEY,
  at        TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
  user_id   INTEGER,
  token_id  INTEGER,
  action    TEXT NOT NULL,
  subject   TEXT NOT NULL,
  detail    TEXT
);

-- One row: bumped by every change a listing shows, so a listing's ETag is this number.
CREATE TABLE registry (
  key   TEXT PRIMARY KEY,
  value INTEGER NOT NULL
);
INSERT INTO registry (key, value) VALUES ('generation', 0);
