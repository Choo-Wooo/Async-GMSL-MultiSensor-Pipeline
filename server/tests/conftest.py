"""Shared fixtures for the FastAPI contract tests (ST-10 / ST-11 / ST-14).

The tests drive ``server.app.main.create_app`` through ``fastapi.testclient``
with fully injected collaborators, so no broker, network or wall clock is
touched:

``create_app(store=..., mqtt_publisher=..., clock=...)``
    store           ``MemoryStatusStore()`` or ``SqliteStatusStore(<path>)``
                    from ``server.app.store``.
    mqtt_publisher  synchronous ``publish_control(payload: dict) -> bool``;
                    ``False`` means "broker did not acknowledge" (-> 503).
    clock           zero-argument callable returning an aware UTC
                    ``datetime`` (docs/CONTRACTS.md, "server injection").

Payload builders follow docs/CONTRACTS.md "Status body" (which refines
docs/INTEGRATED_DESIGN.md section 2.6).  Schema-required keys that the
contract does not name are filled from the served OpenAPI document, so the
assertions stay on the contract itself.
"""

from __future__ import annotations

import copy
import datetime as _dt
import importlib
import json
import re
import sys
import threading
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable, Dict, Iterator, List, Optional

import pytest

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

testclient_mod = pytest.importorskip("fastapi.testclient")
TestClient = testclient_mod.TestClient

STALE_AFTER_S = 60.0
SAVED_FILES_LIMIT = 50
SERVER_KEYS = ("received_at", "last_http_at", "stale")
SPEC_TOP_KEYS = ("channel_status", "sync_status", "sensor_status")
EXTENSION_TOP_KEYS = (
    "schema_version",
    "collector_id",
    "boot_seq",
    "run_id",
    "status_seq",
    "state",
    "generated_at",
    "saved_files",
    "total_files",
    "incomplete_segments",
    "last_command_id",
    "last_command_result",
    "last_error",
)
CHANNEL_KEYS = ("id", "fps", "queue_length", "encoded_fps", "written_fps", "sync_basis")
SYNC_KEYS = (
    "max_offset_ms",
    "locked",
    "p99_offset_ms",
    "exposure_verified",
    "sync_basis",
    "expected_sets",
    "sync_passed",
    "accepted_sets",
    "written_sets",
    "dropped_sets",
    "dropped",
    "sync_success_rate",
    "min_prefetch_margin_ms",
    "max_lateness_ms",
    "max_source_age_ms",
    "last_valid_time",
)
DROPPED_KEYS = ("offset", "missing", "timeout", "overload")
SENSOR_KEYS = ("temperature", "humidity", "acceleration", "age_ms")
CONTROL_TOPIC = "video/control"


# --------------------------------------------------------------------------
# Fake collaborators
# --------------------------------------------------------------------------
class FakeClock:
    """Deterministic clock. Time is kept as integer nanoseconds to avoid drift."""

    EPOCH_START_NS = 1_765_500_000 * 1_000_000_000  # 2025-12-12T00:40:00Z

    def __init__(self, start_ns: int = EPOCH_START_NS) -> None:
        self._ns = int(start_ns)
        self._lock = threading.Lock()

    def __call__(self) -> _dt.datetime:
        return self.now()

    def time(self) -> float:
        with self._lock:
            return self._ns / 1e9

    def time_ns(self) -> int:
        with self._lock:
            return self._ns

    def monotonic(self) -> float:
        return self.time()

    def now(self, tz: Optional[_dt.tzinfo] = None) -> _dt.datetime:
        with self._lock:
            ns = self._ns
        base = _dt.datetime.fromtimestamp(ns // 1_000_000_000, tz=_dt.timezone.utc)
        value = base + _dt.timedelta(microseconds=(ns % 1_000_000_000) // 1000)
        return value.astimezone(tz) if tz is not None else value

    def utcnow(self) -> _dt.datetime:
        return self.now()

    def advance(self, seconds: float) -> None:
        with self._lock:
            self._ns += int(round(seconds * 1e9))

    def set_offset(self, origin_ns: int, seconds: float) -> None:
        """Set time to ``origin_ns + seconds`` exactly (millisecond-safe)."""
        with self._lock:
            self._ns = int(origin_ns) + int(round(seconds * 1e9))


@dataclass
class PublishedMessage:
    topic: str
    payload: str
    qos: int
    retain: bool

    def json(self) -> Any:
        return json.loads(self.payload)


class FakeMqttPublisher:
    """Records control publishes; simulates a broker outage.

    ``connected = False`` or ``fail_publish = True`` makes ``publish_control``
    return ``False`` (no broker acknowledgment), which the API maps to 503.
    The real publisher is responsible for QoS 1 / retain=False on
    ``video/control``; the fake records those contract values.
    """

    def __init__(self) -> None:
        self._connected = True
        self.fail_publish = False
        self.published: List[PublishedMessage] = []
        self._lock = threading.Lock()

    @property
    def connected(self) -> bool:
        return self._connected

    @connected.setter
    def connected(self, value: bool) -> None:
        self._connected = bool(value)

    def is_connected(self) -> bool:
        return self._connected

    def publish_control(self, payload: Dict[str, Any]) -> bool:
        if not self._connected or self.fail_publish:
            return False
        with self._lock:
            self.published.append(PublishedMessage(CONTROL_TOPIC, json.dumps(payload), 1, False))
        return True

    def publish(self, topic: str, payload: Any, qos: int = 1, retain: bool = False, **_: Any) -> bool:
        if not self._connected or self.fail_publish:
            return False
        if isinstance(payload, (bytes, bytearray)):
            text = bytes(payload).decode("utf-8")
        elif isinstance(payload, str):
            text = payload
        else:
            text = json.dumps(payload)
        with self._lock:
            self.published.append(PublishedMessage(topic, text, int(qos), bool(retain)))
        return True

    # Some implementations prefer start/stop hooks during lifespan.
    def start(self) -> None:  # pragma: no cover - optional hook
        return None

    def stop(self) -> None:  # pragma: no cover - optional hook
        return None

    def close(self) -> None:  # pragma: no cover - optional hook
        return None

    def control_messages(self) -> List[PublishedMessage]:
        with self._lock:
            return [m for m in self.published if m.topic == CONTROL_TOPIC]


# --------------------------------------------------------------------------
# Import helpers
# --------------------------------------------------------------------------
def _import(name: str):
    return importlib.import_module(name)


@pytest.fixture(scope="session")
def server_main():
    return _import("server.app.main")


@pytest.fixture(scope="session")
def server_store():
    return _import("server.app.store")


@pytest.fixture(scope="session")
def committed_openapi() -> Dict[str, Any]:
    path = REPO_ROOT / "server" / "openapi.json"
    assert path.is_file(), f"committed OpenAPI document missing: {path}"
    with path.open("r", encoding="utf-8") as fh:
        return json.load(fh)


@pytest.fixture
def fake_clock() -> FakeClock:
    return FakeClock()


@pytest.fixture
def fake_mqtt() -> FakeMqttPublisher:
    return FakeMqttPublisher()


@pytest.fixture
def make_client(server_main, server_store, fake_clock, fake_mqtt) -> Iterator[Callable[..., Any]]:
    """Factory: ``make_client(store=None)`` -> started ``TestClient``.

    Every client is entered as a context manager so lifespan hooks run, and
    is closed (with its store, if closable) at teardown.
    """
    opened: List[Any] = []
    stores: List[Any] = []

    def _make(store: Any = None) -> Any:
        if store is None:
            store = server_store.MemoryStatusStore()
        stores.append(store)
        app = server_main.create_app(store=store, mqtt_publisher=fake_mqtt, clock=fake_clock)
        client = TestClient(app, raise_server_exceptions=True)
        client.__enter__()
        opened.append(client)
        return client

    yield _make
    for client in reversed(opened):
        client.__exit__(None, None, None)
    for store in stores:
        close = getattr(store, "close", None)
        if callable(close):
            close()


@pytest.fixture
def client(make_client):
    return make_client()


def close_client(client: Any) -> None:
    """Shut a client down early (used by the SQLite restart test)."""
    client.__exit__(None, None, None)


# --------------------------------------------------------------------------
# OpenAPI-aware payload builders
# --------------------------------------------------------------------------
def resolve(schema: Dict[str, Any], doc: Dict[str, Any]) -> Dict[str, Any]:
    seen = 0
    while isinstance(schema, dict) and "$ref" in schema and seen < 32:
        ref = schema["$ref"]
        assert ref.startswith("#/"), f"external $ref not supported: {ref}"
        node: Any = doc
        for part in ref[2:].split("/"):
            node = node[part.replace("~1", "/").replace("~0", "~")]
        schema = node
        seen += 1
    return schema


def _non_null_branch(schema: Dict[str, Any], doc: Dict[str, Any]) -> Dict[str, Any]:
    schema = resolve(schema, doc)
    for key in ("anyOf", "oneOf"):
        if key in schema:
            for branch in schema[key]:
                branch = resolve(branch, doc)
                if branch.get("type") != "null":
                    return _non_null_branch(branch, doc)
    if "allOf" in schema and len(schema["allOf"]) == 1:
        return _non_null_branch(schema["allOf"][0], doc)
    return schema


def request_schema(doc: Dict[str, Any], path: str, method: str = "post") -> Dict[str, Any]:
    op = doc.get("paths", {}).get(path, {}).get(method, {})
    content = op.get("requestBody", {}).get("content", {})
    media = content.get("application/json") or next(iter(content.values()), {})
    return _non_null_branch(media.get("schema", {}), doc) if media else {}


def response_schema(doc: Dict[str, Any], path: str, method: str, code: str) -> Dict[str, Any]:
    op = doc.get("paths", {}).get(path, {}).get(method, {})
    content = op.get("responses", {}).get(code, {}).get("content", {})
    media = content.get("application/json") or next(iter(content.values()), {})
    return _non_null_branch(media.get("schema", {}), doc) if media else {}


ISO_BASE = _dt.datetime(2026, 12, 12, 10, 15, 0, tzinfo=_dt.timezone.utc)


def iso(offset_s: float = 0.0) -> str:
    return (ISO_BASE + _dt.timedelta(seconds=offset_s)).isoformat().replace("+00:00", "Z")


def _example_for(name: str, schema: Dict[str, Any], doc: Dict[str, Any], index: int) -> Any:
    schema = _non_null_branch(schema, doc)
    if "enum" in schema and schema["enum"]:
        return schema["enum"][0]
    if "default" in schema and schema["default"] is not None:
        return copy.deepcopy(schema["default"])
    typ = schema.get("type")
    lname = name.lower()
    if typ == "object" or "properties" in schema:
        return {
            key: _example_for(key, sub, doc, index)
            for key, sub in schema.get("properties", {}).items()
            if key in schema.get("required", [])
        }
    if typ == "array":
        return []
    if typ == "boolean":
        return lname in ("complete", "valid", "ok")
    if typ == "integer":
        if "segment" in lname or lname in ("index", "seq", "id"):
            return index
        if "frame" in lname or "set" in lname:
            return 50
        return 1000 + index
    if typ == "number":
        return float(index)
    if schema.get("format") == "date-time" or lname.endswith("_at") or "time" in lname:
        return iso(index * 2.0)
    if any(token in lname for token in ("path", "dir", "name", "file", "segment", "uri")):
        return f"run_20261212T101500Z/segment_{index:03d}"
    return f"{name}-{index}"


RUN_ID = "20261212T101500Z"


def saved_file_entry(doc: Dict[str, Any], index: int, part: bool = False) -> Dict[str, Any]:
    """One ``saved_files[]`` entry: {path, run_id, segment_id, bytes, channel}."""
    suffix = ".part" if part else ""
    entry: Dict[str, Any] = {
        "path": f"run_{RUN_ID}/segment_{index:03d}{suffix}/channel_0.h264",
        "run_id": RUN_ID,
        "segment_id": index,
        "bytes": 100_000 + index,
        "channel": 0,
    }
    item_schema: Dict[str, Any] = {}
    prop = request_schema(doc, "/status").get("properties", {}).get("saved_files")
    if prop is not None:
        item_schema = _non_null_branch(prop, doc).get("items", {})
    return fill_required(entry, item_schema, doc) if item_schema else entry


SEGMENT_RE = re.compile(r"segment_(\d+)(\.part)?")


def saved_file_index(entry: Any) -> int:
    match = SEGMENT_RE.search(json.dumps(entry, sort_keys=True))
    assert match, f"saved_files entry carries no segment name: {entry!r}"
    return int(match.group(1))


def entry_is_part(entry: Any) -> bool:
    return ".part" in json.dumps(entry, sort_keys=True)


def fill_required(payload: Dict[str, Any], schema: Dict[str, Any], doc: Dict[str, Any]) -> Dict[str, Any]:
    """Add schema-required keys the design document did not name (never removes keys)."""
    schema = _non_null_branch(schema, doc)
    if not isinstance(payload, dict):
        return payload
    props = schema.get("properties", {})
    for key in schema.get("required", []):
        if key not in payload:
            payload[key] = _example_for(key, props.get(key, {}), doc, 0)
    for key, value in payload.items():
        if key in props:
            sub = _non_null_branch(props[key], doc)
            if isinstance(value, dict):
                fill_required(value, sub, doc)
            elif isinstance(value, list) and "items" in sub:
                for item in value:
                    if isinstance(item, dict):
                        fill_required(item, sub["items"], doc)
    return payload


class PayloadFactory:
    """Builds §2.6 status reports and control commands adapted to the live schema."""

    def __init__(self, doc: Dict[str, Any]) -> None:
        self.doc = doc
        self.status_schema = request_schema(doc, "/status")
        self.control_schema = request_schema(doc, "/control")
        self.command_field = "command"

    def status(self, boot_seq: int, status_seq: int, *, files: int = 3, marker: float = 23.5,
               state: str = "running", **overrides: Any) -> Dict[str, Any]:
        saved = [saved_file_entry(self.doc, i) for i in range(files)]
        payload: Dict[str, Any] = {
            "schema_version": 1,
            "collector_id": "sv-contract-test",
            "boot_seq": boot_seq,
            "run_id": RUN_ID,
            "status_seq": status_seq,
            "state": state,
            "generated_at": iso(status_seq),
            "channel_status": [
                {"id": ch, "fps": 30.0, "queue_length": ch % 2, "encoded_fps": 30.0,
                 "written_fps": 29.97, "sync_basis": "simulation", "source_epoch": 0}
                for ch in range(4)
            ],
            "sync_status": {
                "max_offset_ms": 0.41, "locked": True, "p99_offset_ms": 0.22,
                "exposure_verified": False, "sync_basis": "simulation",
                "expected_sets": 1500, "sync_passed": 1498, "accepted_sets": 1498,
                "written_sets": 1450, "dropped_sets": 2,
                "dropped": {"offset": 1, "missing": 1, "timeout": 0, "overload": 0},
                "sync_success_rate": 0.9987, "min_prefetch_margin_ms": 11.5,
                "max_lateness_ms": 0.8, "max_source_age_ms": 0.0, "last_valid_time": iso(status_seq),
            },
            "sensor_status": {"temperature": marker, "humidity": 41.0, "acceleration": 0.12, "age_ms": 40},
            "saved_files": saved,
            "total_files": files,
            "incomplete_segments": 0,
            "last_command_id": None,
            "last_command_result": None,
            "last_error": None,
            "http_failures": 0,
        }
        payload.update(overrides)
        return fill_required(payload, self.status_schema, self.doc)

    def control(self, command_id: str, command: str = "start", **extra: Any) -> Dict[str, Any]:
        body: Dict[str, Any] = {"command_id": command_id, self.command_field: command}
        body.update(extra)
        return fill_required(body, self.control_schema, self.doc)


@pytest.fixture
def payloads(client) -> PayloadFactory:
    return PayloadFactory(client.app.openapi())


def strip_server_keys(body: Dict[str, Any]) -> Dict[str, Any]:
    return {k: v for k, v in body.items() if k not in SERVER_KEYS}


# --------------------------------------------------------------------------
# Minimal OpenAPI 3.x JSON-schema subset validator (no external deps)
# --------------------------------------------------------------------------
_PY_TYPES = {
    "object": dict,
    "array": list,
    "string": str,
    "boolean": bool,
    "integer": int,
    "number": (int, float),
    "null": type(None),
}


def validate_schema(instance: Any, schema: Dict[str, Any], doc: Dict[str, Any], path: str = "$") -> List[str]:
    errors: List[str] = []
    schema = resolve(schema, doc)
    if not schema:
        return errors
    if instance is None and schema.get("nullable"):
        return errors
    for key in ("anyOf", "oneOf"):
        if key in schema:
            if not any(not validate_schema(instance, b, doc, path) for b in schema[key]):
                errors.append(f"{path}: matches no branch of {key}")
            return errors
    for branch in schema.get("allOf", []):
        errors.extend(validate_schema(instance, branch, doc, path))
    typ = schema.get("type")
    if typ:
        types = typ if isinstance(typ, list) else [typ]
        ok = False
        for t in types:
            py = _PY_TYPES.get(t)
            if py is None:
                ok = True
            elif t in ("integer", "number") and isinstance(instance, bool):
                continue
            elif t == "integer" and isinstance(instance, float) and instance.is_integer():
                ok = True
            elif isinstance(instance, py):
                ok = True
        if not ok:
            errors.append(f"{path}: expected {typ}, got {type(instance).__name__}")
            return errors
    if "enum" in schema and instance not in schema["enum"]:
        errors.append(f"{path}: {instance!r} not in enum {schema['enum']}")
    if isinstance(instance, dict):
        for key in schema.get("required", []):
            if key not in instance:
                errors.append(f"{path}: missing required key '{key}'")
        for key, sub in schema.get("properties", {}).items():
            if key in instance:
                errors.extend(validate_schema(instance[key], sub, doc, f"{path}.{key}"))
    if isinstance(instance, list) and "items" in schema:
        for idx, item in enumerate(instance):
            errors.extend(validate_schema(item, schema["items"], doc, f"{path}[{idx}]"))
    return errors


def normalize_openapi(doc: Dict[str, Any]) -> str:
    """Canonical text form: key order and whitespace never count as a diff."""
    return json.dumps(doc, sort_keys=True, indent=2, ensure_ascii=False)
