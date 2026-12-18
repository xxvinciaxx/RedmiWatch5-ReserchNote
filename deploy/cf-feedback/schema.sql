CREATE TABLE IF NOT EXISTS feedback_items (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    kind TEXT NOT NULL CHECK (kind IN ('bug', 'feature', 'question')),
    title TEXT NOT NULL,
    body TEXT NOT NULL,
    firmware TEXT NOT NULL DEFAULT '',
    nickname TEXT NOT NULL DEFAULT '匿名手表玩家',
    status TEXT NOT NULL DEFAULT 'open' CHECK (status IN ('open', 'in_progress', 'done', 'wontfix')),
    votes INTEGER NOT NULL DEFAULT 1,
    admin_reply TEXT NOT NULL DEFAULT '',
    client_hash TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now'))
);

CREATE INDEX IF NOT EXISTS idx_feedback_status_created
    ON feedback_items (status, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_feedback_client_created
    ON feedback_items (client_hash, created_at DESC);
