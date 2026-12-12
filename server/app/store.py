import json
import sqlite3
from datetime import datetime, timezone
from pathlib import Path
from threading import Lock
from typing import Protocol


class StatusStore(Protocol):
    def put(self, payload: dict, now: datetime, *, via_http: bool) -> bool: ...
    def get(self, collector_id: str | None = None) -> dict | None: ...
    def register_command(self, command_id: str, payload: dict) -> bool: ...
    def close(self) -> None: ...


def order(body: dict) -> tuple[int, int]:
    return body["boot_seq"], body["status_seq"]


class SqliteStatusStore:
    def __init__(self, path: str | Path):
        self._lock = Lock()
        self._db = sqlite3.connect(path, check_same_thread=False)
        try:
            self._db.executescript("""
                PRAGMA journal_mode=WAL;
                CREATE TABLE IF NOT EXISTS reports (
                    arrival INTEGER PRIMARY KEY AUTOINCREMENT,
                    collector TEXT UNIQUE NOT NULL,
                    body TEXT NOT NULL,
                    received_at TEXT NOT NULL,
                    last_http_at TEXT
                );
                CREATE TABLE IF NOT EXISTS commands (
                    id TEXT PRIMARY KEY,
                    body TEXT NOT NULL
                );
            """)
        except Exception:
            self._db.close()
            raise

    def put(self, payload: dict, now: datetime, *, via_http: bool) -> bool:
        stamp = now.astimezone(timezone.utc).isoformat().replace("+00:00", "Z")
        collector = payload["collector_id"]
        with self._lock, self._db:
            # Serialize the comparison even across independent database connections.
            self._db.execute("BEGIN IMMEDIATE")
            row = self._db.execute(
                "SELECT body, last_http_at FROM reports WHERE collector=?", (collector,)
            ).fetchone()
            if row and order(payload) <= order(json.loads(row[0])):
                if via_http:
                    self._db.execute(
                        "UPDATE reports SET last_http_at=? WHERE collector=?", (stamp, collector)
                    )
                return False
            last_http = stamp if via_http else (row[1] if row else None)
            # Replace assigns a fresh arrival index, including when timestamps tie.
            self._db.execute(
                "INSERT OR REPLACE INTO reports(collector,body,received_at,last_http_at) "
                "VALUES (?,?,?,?)",
                (collector, json.dumps(payload, allow_nan=False), stamp, last_http),
            )
            return True

    def get(self, collector_id: str | None = None) -> dict | None:
        query = "SELECT body, received_at, last_http_at FROM reports "
        with self._lock:
            if collector_id is None:
                row = self._db.execute(query + "ORDER BY arrival DESC LIMIT 1").fetchone()
            else:
                row = self._db.execute(query + "WHERE collector=?", (collector_id,)).fetchone()
        if row is None:
            return None
        return dict(json.loads(row[0]), received_at=row[1], last_http_at=row[2])

    def get_command(self, command_id: str) -> dict | None:
        with self._lock:
            row = self._db.execute("SELECT body FROM commands WHERE id=?", (command_id,)).fetchone()
            return json.loads(row[0]) if row else None

    def register_command(self, command_id: str, payload: dict) -> bool:
        body = json.dumps(payload, sort_keys=True, allow_nan=False)
        with self._lock, self._db:
            self._db.execute("INSERT OR IGNORE INTO commands VALUES (?,?)", (command_id, body))
            row = self._db.execute("SELECT body FROM commands WHERE id=?", (command_id,)).fetchone()
            return row[0] == body

    def close(self) -> None:
        with self._lock:
            self._db.close()


class MemoryStatusStore(SqliteStatusStore):
    """Use the same transactions and copy semantics without filesystem storage."""

    def __init__(self):
        super().__init__(":memory:")
