-- Import (Phase B, slice 1): a playlist brought in from outside, kept as a list
-- of rows that are matched — the user's local folders first, then YouTube. An import is
-- a list the engine can play; a row points at the item it matched, once found.

CREATE TABLE imports (
  import_id    TEXT PRIMARY KEY,
  name         TEXT NOT NULL,
  source_kind  TEXT NOT NULL CHECK (source_kind IN ('file','text','link')),
  source_label TEXT NOT NULL DEFAULT '',
  created_at_ms INTEGER NOT NULL
);

CREATE TABLE import_rows (
  import_id          TEXT NOT NULL REFERENCES imports(import_id) ON DELETE CASCADE,
  ordinal            INTEGER NOT NULL,
  title              TEXT NOT NULL,
  artist             TEXT,
  album              TEXT,
  duration_ms        INTEGER,
  link               TEXT,
  status             TEXT NOT NULL DEFAULT 'pending'
                       CHECK (status IN ('pending','found','unsure','none')),
  matched_content_id TEXT,
  others_json        TEXT NOT NULL DEFAULT '[]' CHECK (json_valid(others_json)),
  PRIMARY KEY (import_id, ordinal)
);

CREATE INDEX import_rows_by_status ON import_rows (import_id, status);
