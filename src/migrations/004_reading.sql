-- Time spent reading (Songbook, C++): seconds a day in each book, and how
-- many words were read in that time (for the user's pace, and the time a book has
-- left at it).
CREATE TABLE reading_days (
  day        TEXT NOT NULL,           -- local date, YYYY-MM-DD
  content_id TEXT NOT NULL REFERENCES items(content_id) ON DELETE CASCADE,
  seconds    INTEGER NOT NULL DEFAULT 0,
  words      INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (day, content_id)
);
