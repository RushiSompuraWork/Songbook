-- Songbook v2 data layer — migration 001: the content-agnostic core.
-- Clean start (no v1 / JSON migration). Identity is by CONTENT, never by path.
-- A "thing" is one `items` row with a durable content_id; its copies (a local file, a
-- stream, a downloaded file, generated read-aloud audio) are `assets`; its other durable
-- identities (byte hash, isbn) are `item_aliases`. Marks/tags/positions hang off content_id,
-- so they follow the thing through rename, move, or download.

CREATE TABLE extensions (
  extension_id    TEXT PRIMARY KEY,
  version         TEXT NOT NULL,
  enabled         INTEGER NOT NULL DEFAULT 1 CHECK (enabled IN (0,1)),
  manifest_json   TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(manifest_json)),
  installed_at_ms INTEGER NOT NULL,
  updated_at_ms   INTEGER NOT NULL,
  last_error      TEXT
);

CREATE TABLE content_types (
  type_id           TEXT PRIMARY KEY,
  extension_id      TEXT REFERENCES extensions(extension_id) ON DELETE SET NULL,
  display_name      TEXT NOT NULL,
  capabilities_json TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(capabilities_json)),
  enabled           INTEGER NOT NULL DEFAULT 1 CHECK (enabled IN (0,1))
);

CREATE TABLE sources (
  source_id     TEXT PRIMARY KEY,
  extension_id  TEXT REFERENCES extensions(extension_id) ON DELETE SET NULL,
  display_name  TEXT NOT NULL,
  manifest_json TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(manifest_json)),
  enabled       INTEGER NOT NULL DEFAULT 1 CHECK (enabled IN (0,1))
);

CREATE TABLE items (
  content_id      TEXT PRIMARY KEY,
  type_id         TEXT NOT NULL REFERENCES content_types(type_id),
  source_id       TEXT REFERENCES sources(source_id),
  source_item_id  TEXT,
  title           TEXT,
  subtitle        TEXT,
  creator         TEXT,
  sort_title      TEXT,
  duration_ms     INTEGER,
  published_at_ms INTEGER,
  language        TEXT,
  metadata_json   TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(metadata_json)),
  created_at_ms   INTEGER NOT NULL,
  updated_at_ms   INTEGER NOT NULL,
  deleted_at_ms   INTEGER,
  UNIQUE (source_id, source_item_id)
);
CREATE INDEX items_type_updated_idx ON items(type_id, updated_at_ms DESC);

CREATE TABLE item_aliases (
  alias_id       TEXT PRIMARY KEY,   -- e.g. sha256:<hex>, isbn13:<n>, edition-key
  content_id     TEXT NOT NULL REFERENCES items(content_id) ON DELETE CASCADE,
  alias_kind     TEXT NOT NULL,      -- byte_hash, isbn, edition_key, ...
  verified_at_ms INTEGER,
  evidence_json  TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(evidence_json))
);
CREATE INDEX item_aliases_content_idx ON item_aliases(content_id);

CREATE TABLE item_links (
  from_content_id TEXT NOT NULL REFERENCES items(content_id) ON DELETE CASCADE,
  to_content_id   TEXT NOT NULL REFERENCES items(content_id) ON DELETE CASCADE,
  relation        TEXT NOT NULL,     -- download_of, episode_of, edition_of, ...
  metadata_json   TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(metadata_json)),
  PRIMARY KEY (from_content_id, to_content_id, relation)
);

CREATE TABLE assets (
  asset_id        TEXT PRIMARY KEY,
  content_id      TEXT NOT NULL REFERENCES items(content_id) ON DELETE CASCADE,
  source_id       TEXT REFERENCES sources(source_id),
  locator         TEXT NOT NULL UNIQUE,   -- file:// URI, stream URL, or opaque extension locator
  locator_kind    TEXT NOT NULL,          -- file, stream, enclosure, generated, remote
  byte_hash       TEXT,                   -- sha256:<hex> for a complete local file
  byte_size       INTEGER,
  mime_type       TEXT,
  format          TEXT,
  mtime_ms        INTEGER,
  availability    TEXT NOT NULL DEFAULT 'available',
  metadata_json   TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(metadata_json)),
  added_at_ms     INTEGER NOT NULL,
  last_seen_at_ms INTEGER
);
CREATE INDEX assets_content_idx ON assets(content_id);
CREATE INDEX assets_hash_idx ON assets(byte_hash);

CREATE TABLE item_marks (
  content_id           TEXT PRIMARY KEY REFERENCES items(content_id) ON DELETE CASCADE,
  liked_at_ms          INTEGER,
  not_interested_at_ms INTEGER,           -- the 👎 "not for me", kept global
  play_count           INTEGER NOT NULL DEFAULT 0,
  last_played_at_ms    INTEGER,
  last_opened_at_ms    INTEGER,
  updated_at_ms        INTEGER NOT NULL
);
CREATE INDEX marks_liked_idx ON item_marks(liked_at_ms DESC) WHERE liked_at_ms IS NOT NULL;

CREATE TABLE tags (
  tag_id        TEXT PRIMARY KEY,
  name          TEXT NOT NULL COLLATE NOCASE UNIQUE,
  color         TEXT,
  created_at_ms INTEGER NOT NULL,
  updated_at_ms INTEGER NOT NULL
);

CREATE TABLE item_tags (
  content_id  TEXT NOT NULL REFERENCES items(content_id) ON DELETE CASCADE,
  tag_id      TEXT NOT NULL REFERENCES tags(tag_id) ON DELETE CASCADE,
  added_at_ms INTEGER NOT NULL,
  PRIMARY KEY (content_id, tag_id)
);
CREATE INDEX item_tags_tag_idx ON item_tags(tag_id, content_id);

-- Exactly one durable place per thing. The payload is type-defined:
--   {"unit":"seconds","value":83.2}                       (audio)
--   {"unit":"text","chapter":"ch-3","char_offset":1642}   (book)
--   {"unit":"page","page":27}                             (manga, later)
CREATE TABLE positions (
  content_id    TEXT PRIMARY KEY REFERENCES items(content_id) ON DELETE CASCADE,
  type_id       TEXT NOT NULL REFERENCES content_types(type_id),
  position_kind TEXT NOT NULL,
  position_json TEXT NOT NULL CHECK (json_valid(position_json)),
  progress      REAL,                     -- optional normalized 0..1
  updated_at_ms INTEGER NOT NULL
);

CREATE TABLE queues (
  queue_id        TEXT PRIMARY KEY,
  name            TEXT NOT NULL,
  queue_kind      TEXT NOT NULL,          -- up_next, saved, extension-defined
  repeat_mode     TEXT NOT NULL DEFAULT 'off',
  shuffle_enabled INTEGER NOT NULL DEFAULT 0 CHECK (shuffle_enabled IN (0,1)),
  metadata_json   TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(metadata_json)),
  updated_at_ms   INTEGER NOT NULL
);

CREATE TABLE queue_entries (
  entry_id      TEXT PRIMARY KEY,
  queue_id      TEXT NOT NULL REFERENCES queues(queue_id) ON DELETE CASCADE,
  content_id    TEXT NOT NULL REFERENCES items(content_id),
  asset_id      TEXT REFERENCES assets(asset_id) ON DELETE SET NULL,
  ordinal       REAL NOT NULL,            -- fractional ordering; compacted occasionally
  added_at_ms   INTEGER NOT NULL,
  metadata_json TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(metadata_json)),
  UNIQUE (queue_id, ordinal)
);
CREATE INDEX queue_entries_queue_idx ON queue_entries(queue_id, ordinal);

-- The one "currently playing / open" object, whatever its content type.
CREATE TABLE active_session (
  singleton      INTEGER PRIMARY KEY CHECK (singleton = 1),
  state          TEXT NOT NULL,           -- playing, paused, open, stopped
  content_id     TEXT REFERENCES items(content_id) ON DELETE SET NULL,
  type_id        TEXT REFERENCES content_types(type_id) ON DELETE SET NULL,
  asset_id       TEXT REFERENCES assets(asset_id) ON DELETE SET NULL,
  queue_id       TEXT REFERENCES queues(queue_id) ON DELETE SET NULL,
  queue_entry_id TEXT REFERENCES queue_entries(entry_id) ON DELETE SET NULL,
  state_json     TEXT NOT NULL DEFAULT '{}' CHECK (json_valid(state_json)),
  updated_at_ms  INTEGER NOT NULL
);

-- Built-in open type system (extensions register more at runtime).
INSERT INTO extensions(extension_id, version, manifest_json, installed_at_ms, updated_at_ms)
  VALUES ('core', '1', '{}', strftime('%s','now')*1000, strftime('%s','now')*1000);
INSERT INTO content_types(type_id, extension_id, display_name) VALUES
  ('audio.track',     'core', 'Song'),
  ('audio.audiobook', 'core', 'Audiobook'),
  ('book.edition',    'core', 'Book'),
  ('radio.station',   'core', 'Radio station'),
  ('podcast.episode', 'core', 'Podcast episode');
INSERT INTO sources(source_id, extension_id, display_name) VALUES
  ('local', 'core', 'Local'),
  ('yt',    'core', 'YouTube'),
  ('sc',    'core', 'SoundCloud'),
  ('rss',   'core', 'Podcast');
INSERT INTO queues(queue_id, name, queue_kind, updated_at_ms)
  VALUES ('up-next', 'Up next', 'up_next', strftime('%s','now')*1000);
