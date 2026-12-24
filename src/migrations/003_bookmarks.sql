-- Bookmarks in a book (Songbook, C++): a place (chapter and paragraph) with
-- the words found there and the user's note, if the user wrote one.
CREATE TABLE bookmarks (
  bookmark_id   TEXT PRIMARY KEY,
  content_id    TEXT NOT NULL REFERENCES items(content_id) ON DELETE CASCADE,
  chapter       INTEGER NOT NULL,
  block         INTEGER NOT NULL,
  excerpt       TEXT NOT NULL DEFAULT '',
  note          TEXT NOT NULL DEFAULT '',
  created_at_ms INTEGER NOT NULL
);
CREATE INDEX bookmarks_book_idx ON bookmarks(content_id, chapter, block);
