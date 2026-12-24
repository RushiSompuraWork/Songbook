-- Listening apart from reading (Songbook, C++): a book read aloud (its
-- audiobook, or a voice) is time listened, with its own words, so the user's
-- reading pace is the user's reading alone.
ALTER TABLE reading_days ADD COLUMN listen_seconds INTEGER NOT NULL DEFAULT 0;
ALTER TABLE reading_days ADD COLUMN listen_words INTEGER NOT NULL DEFAULT 0;
