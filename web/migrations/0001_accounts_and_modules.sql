-- The registry's first tables (ADR 0022). A draft: the publishing flow will shape them before anything is deployed.

-- A developer: an account exists only to publish (GitHub OAuth).
CREATE TABLE users (
  id          INTEGER PRIMARY KEY,
  github_id   INTEGER NOT NULL UNIQUE,
  login       TEXT NOT NULL,
  created_at  TEXT NOT NULL DEFAULT (datetime('now'))
);

-- An id prefix a user may publish under: io.github.<login>, a verified domain's, org.jimos for this repository.
CREATE TABLE namespaces (
  prefix      TEXT PRIMARY KEY,
  owner_id    INTEGER NOT NULL REFERENCES users(id),
  verified_by TEXT NOT NULL CHECK (verified_by IN ('github', 'dns', 'reserved'))
);

CREATE TABLE modules (
  id          TEXT PRIMARY KEY,             -- the manifest's id, e.g. io.github.someone.hum
  namespace   TEXT NOT NULL REFERENCES namespaces(prefix),
  name        TEXT NOT NULL,
  kind        TEXT NOT NULL,
  created_at  TEXT NOT NULL DEFAULT (datetime('now'))
);

-- One published file. Immutable: a version is yanked, never replaced.
CREATE TABLE releases (
  module_id    TEXT NOT NULL REFERENCES modules(id),
  version      TEXT NOT NULL,
  abi          INTEGER NOT NULL,
  privileged   INTEGER NOT NULL CHECK (privileged IN (0, 1)),
  capabilities TEXT NOT NULL,               -- JSON array, as the manifest declares
  description  TEXT NOT NULL,
  license      TEXT NOT NULL,
  bytes        INTEGER NOT NULL,
  sha256       TEXT NOT NULL,
  crc          TEXT NOT NULL,               -- the .jmod header's, as the unit's module list reports it
  file_key     TEXT NOT NULL,               -- in R2
  yanked       INTEGER NOT NULL DEFAULT 0,
  published_by INTEGER NOT NULL REFERENCES users(id),
  published_at TEXT NOT NULL DEFAULT (datetime('now')),
  PRIMARY KEY (module_id, version)
);
