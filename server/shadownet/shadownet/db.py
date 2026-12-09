"""Database access: SQLAlchemy Core with portable SQL (PostgreSQL in production, SQLite for the local tests).

Times are UNIX seconds (BIGINT), booleans 0/1 integers. Migrations are the numbered steps in MIGRATIONS.
"""

from __future__ import annotations

import time
from contextlib import contextmanager
from typing import Any, Iterator

from sqlalchemy import create_engine, event, text
from sqlalchemy.engine import Connection, Engine

from . import games


def now() -> int:
    return int(time.time())


MIGRATIONS: list[str] = [
    # 1: the initial schema
    """
    CREATE TABLE accounts (
        id {id},
        thieftag TEXT NOT NULL,
        thieftag_lower TEXT NOT NULL UNIQUE,
        email TEXT NOT NULL,
        email_lower TEXT NOT NULL UNIQUE,
        password_hash TEXT NOT NULL,
        country TEXT NOT NULL,
        role TEXT NOT NULL DEFAULT 'user',
        email_verified INTEGER NOT NULL DEFAULT 0,
        banned INTEGER NOT NULL DEFAULT 0,
        ban_reason TEXT,
        banned_until BIGINT,
        created_at BIGINT NOT NULL,
        updated_at BIGINT NOT NULL,
        last_login_at BIGINT
    );
    CREATE TABLE sessions (
        id {id},
        account_id BIGINT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
        device TEXT,
        created_at BIGINT NOT NULL,
        last_used_at BIGINT NOT NULL,
        expires_at BIGINT NOT NULL
    );
    CREATE INDEX sessions_account ON sessions(account_id);
    CREATE TABLE tokens (
        token_hash TEXT PRIMARY KEY,
        session_id BIGINT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
        kind TEXT NOT NULL,
        used INTEGER NOT NULL DEFAULT 0,
        expires_at BIGINT NOT NULL
    );
    CREATE INDEX tokens_session ON tokens(session_id);
    CREATE TABLE email_tokens (
        id {id},
        account_id BIGINT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
        purpose TEXT NOT NULL,
        link_hash TEXT NOT NULL UNIQUE,
        code_hash TEXT NOT NULL,
        new_email TEXT,
        attempts INTEGER NOT NULL DEFAULT 0,
        created_at BIGINT NOT NULL,
        expires_at BIGINT NOT NULL
    );
    CREATE INDEX email_tokens_account ON email_tokens(account_id, purpose);
    CREATE TABLE saves (
        account_id BIGINT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
        game TEXT NOT NULL,
        revision INTEGER NOT NULL,
        data {blob} NOT NULL,
        size INTEGER NOT NULL,
        sha256 TEXT NOT NULL,
        summary TEXT NOT NULL,
        progress TEXT NOT NULL,
        safehouse_version TEXT NOT NULL,
        platform TEXT NOT NULL,
        client_saved_at BIGINT,
        uploaded_at BIGINT NOT NULL,
        PRIMARY KEY (account_id, game)
    );
    CREATE TABLE boards (
        id TEXT PRIMARY KEY,
        game TEXT NOT NULL,
        kind TEXT NOT NULL,
        title TEXT NOT NULL,
        min_value BIGINT NOT NULL,
        max_value BIGINT NOT NULL,
        active INTEGER NOT NULL DEFAULT 1,
        auto_created INTEGER NOT NULL DEFAULT 0,
        created_at BIGINT NOT NULL
    );
    CREATE TABLE entries (
        id {id},
        board_id TEXT NOT NULL REFERENCES boards(id) ON DELETE CASCADE,
        account_id BIGINT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
        value BIGINT NOT NULL,
        safehouse_version TEXT NOT NULL,
        platform TEXT NOT NULL,
        debug_mode INTEGER NOT NULL,
        mods_active INTEGER NOT NULL,
        client_flags TEXT NOT NULL,
        proof_url TEXT,
        created_at BIGINT NOT NULL
    );
    CREATE INDEX entries_board ON entries(board_id, value);
    CREATE INDEX entries_account ON entries(account_id);
    CREATE TABLE rate_events (
        key TEXT NOT NULL,
        at BIGINT NOT NULL
    );
    CREATE INDEX rate_events_key ON rate_events(key, at);
    CREATE TABLE audit_log (
        id {id},
        at BIGINT NOT NULL,
        actor_id BIGINT,
        action TEXT NOT NULL,
        target TEXT,
        detail TEXT
    );
    """,
    # 2: trophies (Bentley's Hackpack, Sly 4): one row per earned trophy; the set only grows (union, earliest time)
    """
    CREATE TABLE trophies (
        account_id BIGINT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
        game TEXT NOT NULL,
        trophy_id INTEGER NOT NULL,
        unlocked_at BIGINT NOT NULL,
        platform TEXT NOT NULL,
        safehouse_version TEXT NOT NULL,
        synced_at BIGINT NOT NULL,
        PRIMARY KEY (account_id, game, trophy_id)
    );
    """,
]


class Database:
    def __init__(self, url: str):
        self.url = url
        self.sqlite = url.startswith("sqlite")
        kwargs: dict[str, Any] = {"future": True}
        if self.sqlite:
            kwargs["connect_args"] = {"check_same_thread": False}
        else:
            kwargs.update(pool_size=10, max_overflow=5, pool_pre_ping=True)
        self.engine: Engine = create_engine(url, **kwargs)
        if self.sqlite:
            @event.listens_for(self.engine, "connect")
            def _fk(dbapi_conn, _):  # noqa: ANN001
                dbapi_conn.execute("PRAGMA foreign_keys=ON")

    @contextmanager
    def tx(self) -> Iterator[Connection]:
        with self.engine.begin() as conn:
            yield conn

    def migrate(self) -> None:
        idt = "INTEGER PRIMARY KEY AUTOINCREMENT" if self.sqlite else "BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY"
        blob = "BLOB" if self.sqlite else "BYTEA"
        with self.tx() as c:
            c.execute(text("CREATE TABLE IF NOT EXISTS schema_version (version INTEGER NOT NULL)"))
            row = c.execute(text("SELECT MAX(version) FROM schema_version")).scalar()
            have = row or 0
            for i, sql in enumerate(MIGRATIONS, start=1):
                if i <= have:
                    continue
                for stmt in sql.format(id=idt, blob=blob).split(";"):
                    if stmt.strip():
                        c.execute(text(stmt))
                c.execute(text("INSERT INTO schema_version (version) VALUES (:v)"), {"v": i})
        self.seed_boards()

    def seed_boards(self) -> None:
        """Insert the default speedrun boards that do not exist yet (a board an admin deleted stays deleted)."""
        with self.tx() as c:
            seeded = c.execute(text("SELECT 1 FROM audit_log WHERE action = 'seed_boards'")).first()
            if seeded:
                return
            for bid, game, title, lo, hi in games.SPEEDRUN_BOARDS:
                if not c.execute(text("SELECT 1 FROM boards WHERE id = :id"), {"id": bid}).first():
                    c.execute(
                        text(
                            "INSERT INTO boards (id, game, kind, title, min_value, max_value, active, auto_created,"
                            " created_at) VALUES (:id, :g, 'speedrun', :t, :lo, :hi, 1, 0, :n)"
                        ),
                        {"id": bid, "g": game, "t": title, "lo": lo, "hi": hi, "n": now()},
                    )
            c.execute(text("INSERT INTO audit_log (at, action) VALUES (:n, 'seed_boards')"), {"n": now()})
