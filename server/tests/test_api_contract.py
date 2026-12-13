"""FastAPI OpenAPI contract tests (ST-10 / ST-10.order = ST-14 / ST-11).

Contract source: docs/CONTRACTS.md ("REST, MQTT and server injection",
"Status body"), refining docs/INTEGRATED_DESIGN.md sections 2.6 and 6.3.  Everything
runs in-process through ``TestClient`` with a fake clock, an in-memory or a
temporary SQLite store and a fake MQTT publisher (see ``conftest.py``).

Run: ``python3 -m pytest -p no:cacheprovider -q server/tests``
"""

from __future__ import annotations

import difflib
import json
from pathlib import Path

import pytest

try:  # package mode (server/tests/__init__.py present)
    from .conftest import (
        CHANNEL_KEYS,
        CONTROL_TOPIC,
        DROPPED_KEYS,
        EXTENSION_TOP_KEYS,
        SAVED_FILES_LIMIT,
        SENSOR_KEYS,
        SPEC_TOP_KEYS,
        STALE_AFTER_S,
        SYNC_KEYS,
        PayloadFactory,
        close_client,
        entry_is_part,
        normalize_openapi,
        response_schema,
        saved_file_entry,
        saved_file_index,
        strip_server_keys,
        validate_schema,
    )
except ImportError:  # rootdir/prepend mode
    from conftest import (
        CHANNEL_KEYS,
        CONTROL_TOPIC,
        DROPPED_KEYS,
        EXTENSION_TOP_KEYS,
        SAVED_FILES_LIMIT,
        SENSOR_KEYS,
        SPEC_TOP_KEYS,
        STALE_AFTER_S,
        SYNC_KEYS,
        PayloadFactory,
        close_client,
        entry_is_part,
        normalize_openapi,
        response_schema,
        saved_file_entry,
        saved_file_index,
        strip_server_keys,
        validate_schema,
    )

OK_STORE = (200, 201)


def post_status(client, body):
    return client.post("/status", json=body)


def get_status(client):
    return client.get("/status")


def get_ok(client):
    resp = get_status(client)
    assert resp.status_code == 200, resp.text
    return resp.json()


# ---------------------------------------------------------------------------
# ST-10: empty DB, OpenAPI conformance, field contract
# ---------------------------------------------------------------------------
def test_st10_first_get_on_empty_store_is_404(client):
    resp = get_status(client)
    assert resp.status_code == 404, resp.text


def test_st10_healthz(client):
    resp = client.get("/healthz")
    assert resp.status_code == 200, resp.text


def test_st10_openapi_matches_committed_document(client, committed_openapi):
    served = client.get("/openapi.json")
    assert served.status_code == 200
    live = normalize_openapi(served.json())
    committed = normalize_openapi(committed_openapi)
    if live != committed:
        diff = "\n".join(
            list(
                difflib.unified_diff(
                    committed.splitlines(), live.splitlines(),
                    "server/openapi.json", "/openapi.json", lineterm="", n=2,
                )
            )[:120]
        )
        pytest.fail("served OpenAPI differs from committed server/openapi.json "
                    "(regenerate and commit it):\n" + diff)


def test_st10_openapi_declares_contract_operations(committed_openapi):
    paths = committed_openapi.get("paths", {})
    assert "post" in paths.get("/status", {}), "POST /status missing"
    assert "get" in paths.get("/status", {}), "GET /status missing"
    assert "post" in paths.get("/control", {}), "POST /control missing"
    assert "get" in paths.get("/healthz", {}), "GET /healthz missing"
    control_codes = set(paths["/control"]["post"].get("responses", {}))
    for code in ("202", "409", "422", "503"):
        assert code in control_codes, f"POST /control must document {code}"
    assert "404" in set(paths["/status"]["get"].get("responses", {})), "GET /status must document 404"


def test_st10_post_then_get_returns_spec_and_extension_keys(client, payloads: PayloadFactory, fake_clock):
    body = payloads.status(1, 1, files=3)
    resp = post_status(client, body)
    assert resp.status_code in OK_STORE, resp.text

    got = get_ok(client)
    for key in SPEC_TOP_KEYS + EXTENSION_TOP_KEYS + ("received_at", "last_http_at", "stale"):
        assert key in got, f"GET /status missing top-level key '{key}'"
    assert got["state"] == "running" and got["state"] == got["state"].lower()
    assert got["boot_seq"] == 1 and got["status_seq"] == 1
    assert got["stale"] is False
    assert isinstance(got["channel_status"], list) and len(got["channel_status"]) == 4
    for ch in got["channel_status"]:
        for key in CHANNEL_KEYS:
            assert key in ch, f"channel_status[] missing '{key}'"
    for key in SYNC_KEYS:
        assert key in got["sync_status"], f"sync_status missing '{key}'"
    for key in DROPPED_KEYS:
        assert key in got["sync_status"]["dropped"], f"sync_status.dropped missing '{key}'"
    for key in SENSOR_KEYS:
        assert key in got["sensor_status"], f"sensor_status missing '{key}'"
    assert got["sensor_status"]["temperature"] == pytest.approx(23.5)
    assert got["total_files"] == 3 and len(got["saved_files"]) == 3

    doc = client.app.openapi()
    schema = response_schema(doc, "/status", "get", "200")
    if schema:
        errors = validate_schema(got, schema, doc)
        assert not errors, "GET /status violates its OpenAPI schema:\n" + "\n".join(errors[:20])


# ---------------------------------------------------------------------------
# ST-10.order (= ST-14): (boot_seq, status_seq) monotonic replacement
# ---------------------------------------------------------------------------
@pytest.mark.parametrize("older", [(8, 10), (8, 9), (7, 999)], ids=["same", "lower-seq", "lower-boot"])
def test_st14_same_or_older_sequence_is_200_and_only_touches_last_http_at(
        client, payloads: PayloadFactory, fake_clock, older):
    assert post_status(client, payloads.status(8, 10, marker=10.0)).status_code in OK_STORE
    before = get_ok(client)

    fake_clock.advance(5.0)
    resp = post_status(client, payloads.status(*older, marker=99.0, state="failed"))
    assert resp.status_code == 200, f"out-of-order {older} must be 200 (no retry storm): {resp.text}"

    after = get_ok(client)
    assert strip_server_keys(after) == strip_server_keys(before), "stored body changed on older sequence"
    assert after["sensor_status"]["temperature"] == pytest.approx(10.0)
    assert after["received_at"] == before["received_at"], "received_at must not move on older sequence"
    assert after["last_http_at"] != before["last_http_at"], "last_http_at must advance on every valid POST"


def test_st14_newer_sequence_and_new_boot_replace_body(client, payloads: PayloadFactory, fake_clock):
    assert post_status(client, payloads.status(8, 10, marker=10.0)).status_code in OK_STORE
    first = get_ok(client)

    fake_clock.advance(1.0)
    assert post_status(client, payloads.status(8, 11, marker=11.0)).status_code in OK_STORE
    second = get_ok(client)
    assert (second["boot_seq"], second["status_seq"]) == (8, 11)
    assert second["sensor_status"]["temperature"] == pytest.approx(11.0)
    assert second["received_at"] != first["received_at"]

    fake_clock.advance(1.0)
    assert post_status(client, payloads.status(9, 1, marker=91.0, state="idle")).status_code in OK_STORE
    third = get_ok(client)
    assert (third["boot_seq"], third["status_seq"]) == (9, 1), "new boot_seq must reset ordering"
    assert third["state"] == "idle"
    assert third["sensor_status"]["temperature"] == pytest.approx(91.0)
    assert third["received_at"] != second["received_at"]


@pytest.mark.parametrize(
    "mutate",
    [
        pytest.param(lambda b: b.pop("boot_seq"), id="missing-boot_seq"),
        pytest.param(lambda b: b.pop("status_seq"), id="missing-status_seq"),
        pytest.param(lambda b: b.__setitem__("status_seq", "not-a-number"), id="status_seq-not-int"),
        pytest.param(lambda b: b.__setitem__("channel_status", "oops"), id="channel_status-not-list"),
        pytest.param(lambda b: b.__setitem__("sync_status", None), id="sync_status-null"),
    ],
)
def test_st14_invalid_payload_is_422_and_liveness_untouched(client, payloads: PayloadFactory, fake_clock, mutate):
    assert post_status(client, payloads.status(2, 5)).status_code in OK_STORE
    before = get_ok(client)

    fake_clock.advance(3.0)
    bad = payloads.status(2, 6, marker=55.0)
    mutate(bad)
    resp = post_status(client, bad)
    assert resp.status_code == 422, resp.text

    after = get_ok(client)
    assert after == before, "a rejected payload must not change body, received_at or last_http_at"


@pytest.mark.parametrize("raw", [b"{not json", b"[1, 2, 3]", b""], ids=["broken-json", "array", "empty"])
def test_st14_non_object_body_is_422(client, payloads: PayloadFactory, raw):
    assert post_status(client, payloads.status(2, 5)).status_code in OK_STORE
    before = get_ok(client)
    resp = client.post("/status", content=raw, headers={"content-type": "application/json"})
    assert resp.status_code == 422, resp.text
    assert get_ok(client) == before


# ---------------------------------------------------------------------------
# ST-10: freshness boundary (stale when age >= 60 s)
# ---------------------------------------------------------------------------
@pytest.mark.parametrize("age_s,expected", [(59.999, False), (60.000, True), (60.001, True)])
def test_st10_stale_boundary(client, payloads: PayloadFactory, fake_clock, age_s, expected):
    origin = fake_clock.time_ns()
    assert post_status(client, payloads.status(1, 1)).status_code in OK_STORE
    fake_clock.set_offset(origin, age_s)
    got = get_ok(client)
    assert got["stale"] is expected, f"age={age_s}s -> stale={got['stale']} (expected {expected})"


def test_st10_older_sequence_never_clears_stale(client, payloads: PayloadFactory, fake_clock):
    origin = fake_clock.time_ns()
    assert post_status(client, payloads.status(1, 5)).status_code in OK_STORE
    fake_clock.set_offset(origin, STALE_AFTER_S + 1.0)
    assert get_ok(client)["stale"] is True

    before = get_ok(client)
    assert post_status(client, payloads.status(1, 4)).status_code == 200
    after = get_ok(client)
    assert after["stale"] is True, "an older-sequence POST must not refresh freshness"
    assert after["last_http_at"] != before["last_http_at"]

    assert post_status(client, payloads.status(1, 6)).status_code in OK_STORE
    assert get_ok(client)["stale"] is False, "a newer report must clear stale"


def test_st10_sqlite_restart_preserves_body_and_reports_stale(make_client, server_store, fake_clock, tmp_path: Path):
    db = tmp_path / "status.db"
    first = make_client(store=server_store.SqliteStatusStore(str(db)))
    factory = PayloadFactory(first.app.openapi())
    assert post_status(first, factory.status(3, 5, marker=33.0)).status_code in OK_STORE
    assert get_ok(first)["stale"] is False
    received_at = get_ok(first)["received_at"]
    close_client(first)

    # Collector went quiet, then the API container restarted: the persisted
    # received_at must drive freshness (no "fresh again" reset on reopen).
    fake_clock.advance(STALE_AFTER_S + 1.0)
    second = make_client(store=server_store.SqliteStatusStore(str(db)))
    got = get_ok(second)
    assert (got["boot_seq"], got["status_seq"]) == (3, 5), "persisted report lost across restart"
    assert got["sensor_status"]["temperature"] == pytest.approx(33.0)
    assert got["received_at"] == received_at, "received_at must persist across reopen"
    assert got["stale"] is True, "restarted server must report stale right away (age >= 60 s)"

    # Ordering survives the restart too.
    assert post_status(second, factory.status(3, 4, marker=1.0)).status_code == 200
    assert get_ok(second)["sensor_status"]["temperature"] == pytest.approx(33.0)


# ---------------------------------------------------------------------------
# ST-10: saved_files window (latest 50 + total_files, never .part)
# ---------------------------------------------------------------------------
def test_st10_saved_files_keeps_latest_50_with_total(client, payloads: PayloadFactory):
    doc = client.app.openapi()
    entries = [saved_file_entry(doc, i) for i in range(51)]
    body = payloads.status(4, 1, files=0, saved_files=entries, total_files=51)
    assert post_status(client, body).status_code in OK_STORE

    got = get_ok(client)
    assert got["total_files"] == 51
    assert len(got["saved_files"]) == SAVED_FILES_LIMIT
    indices = sorted(saved_file_index(e) for e in got["saved_files"])
    assert indices == list(range(1, 51)), f"expected newest 50 (1..50), got {indices[:3]}..{indices[-3:]}"


def test_st10_part_directories_are_never_exposed(client, payloads: PayloadFactory):
    doc = client.app.openapi()
    assert post_status(client, payloads.status(4, 1, files=2)).status_code in OK_STORE
    before = get_ok(client)

    entries = [saved_file_entry(doc, 0), saved_file_entry(doc, 1), saved_file_entry(doc, 2, part=True)]
    resp = post_status(client, payloads.status(4, 2, files=0, saved_files=entries, total_files=3))
    assert resp.status_code == 422, f"'.part' paths must be rejected: {resp.text}"

    got = get_ok(client)
    assert not any(entry_is_part(e) for e in got["saved_files"]), "'.part' entry leaked into saved_files"
    assert got == before, "rejected report must not change state"


# ---------------------------------------------------------------------------
# ST-11: POST /control (202 / 409 / 422 / 503, target_boot_seq)
# ---------------------------------------------------------------------------
def _assert_control_published(fake_mqtt, factory: PayloadFactory, command_id: str, command: str):
    msgs = [m for m in fake_mqtt.control_messages() if command_id in m.payload]
    assert msgs, f"command {command_id} was not published on {CONTROL_TOPIC}"
    data = msgs[-1].json()
    assert data.get("command_id") == command_id
    assert command in json.dumps(data), f"published payload lacks verb '{command}': {data}"


def test_st11_control_accepted_202_and_published(client, payloads: PayloadFactory, fake_mqtt):
    resp = client.post("/control", json=payloads.control("cmd-0001", "start"))
    assert resp.status_code == 202, resp.text
    assert resp.json().get("command_id") == "cmd-0001"
    _assert_control_published(fake_mqtt, payloads, "cmd-0001", "start")


@pytest.mark.parametrize("target", ["", 7, False, None, "a/b", "+", "#", "a\x00b"])
def test_invalid_control_target_is_422(client, fake_mqtt, target):
    response = client.post("/control", json={"command": "stop", "target_collector_id": target})
    assert response.status_code == 422
    assert not fake_mqtt.published


@pytest.mark.parametrize("target,topic", [(None, CONTROL_TOPIC), ("east", "video/east/control")])
def test_control_routes_to_collector(client, monkeypatch, target, topic):
    from unittest.mock import Mock

    from server.app.mqtt_bridge import MqttBridge

    bridge = MqttBridge(client.app.state.store, Mock())
    transport = Mock()
    transport.publish.return_value.rc = 0
    transport.publish.return_value.is_published.return_value = True
    monkeypatch.setattr(bridge, "_client", transport)
    monkeypatch.setattr(client.app.state, "publisher", bridge)
    body = {"command": "stop", "command_id": "stop-east", "target_boot_seq": 7}
    if target is not None:
        body["target_collector_id"] = target
    assert client.post("/control", json=body).status_code == 202
    assert client.post("/control", json=dict(body, target_collector_id="west")).status_code == 409
    transport.publish.assert_called_once()
    args, kwargs = transport.publish.call_args
    assert args[0] == topic
    assert json.loads(args[1]) == body
    assert kwargs == {"qos": 1, "retain": False}


def test_st11_control_target_boot_seq_is_optional_and_forwarded(client, payloads: PayloadFactory, fake_mqtt):
    """target_boot_seq is optional; when present it is forwarded verbatim and
    checked by the collector (the mismatch path is exercised in the E2E run)."""
    assert post_status(client, payloads.status(8, 1, state="idle")).status_code in OK_STORE

    ok_absent = client.post("/control", json=payloads.control("cmd-absent", "start"))
    assert ok_absent.status_code == 202, ok_absent.text
    absent = [m.json() for m in fake_mqtt.control_messages() if "cmd-absent" in m.payload][-1]
    assert absent.get("target_boot_seq") is None

    for cid, boot in (("cmd-match", 8), ("cmd-mismatch", 7)):
        resp = client.post("/control", json=payloads.control(cid, "stop", target_boot_seq=boot))
        assert resp.status_code == 202, resp.text
        sent = [m.json() for m in fake_mqtt.control_messages() if cid in m.payload][-1]
        assert sent.get("target_boot_seq") == boot, "target_boot_seq must reach the collector unchanged"

    bad = client.post("/control", json=payloads.control("cmd-badboot", "start", target_boot_seq="eight"))
    assert bad.status_code == 422, bad.text


def test_st11_missing_command_id_is_generated(client, fake_mqtt):
    resp = client.post("/control", json={"command": "start"})
    assert resp.status_code == 202, resp.text
    generated = resp.json().get("command_id")
    assert isinstance(generated, str) and generated, "server must generate a nonempty command_id"
    assert any(generated in m.payload for m in fake_mqtt.control_messages())


def test_st11_duplicate_id_same_body_is_idempotent(client, payloads: PayloadFactory):
    body = payloads.control("cmd-dup", "start")
    first = client.post("/control", json=body)
    assert first.status_code == 202, first.text
    again = client.post("/control", json=body)
    assert again.status_code in (200, 202), f"identical redelivery must not conflict: {again.text}"
    assert again.json().get("command_id") == "cmd-dup"


def test_st11_duplicate_id_different_body_is_409(client, payloads: PayloadFactory, fake_mqtt):
    assert client.post("/control", json=payloads.control("cmd-A", "start")).status_code == 202
    published = len(fake_mqtt.control_messages())
    conflict = client.post("/control", json=payloads.control("cmd-A", "stop"))
    assert conflict.status_code == 409, conflict.text
    assert len(fake_mqtt.control_messages()) == published, "conflicting command must not be published"


@pytest.mark.parametrize(
    "body",
    [
        pytest.param({"command_id": "cmd-x"}, id="missing-command"),
        pytest.param({"command_id": "cmd-x", "command": "dance"}, id="unknown-verb"),
        pytest.param({"command_id": "", "command": "start"}, id="empty-command_id"),
        pytest.param({"command_id": 17, "command": "start"}, id="command_id-not-string"),
    ],
)
def test_st11_malformed_control_is_422(client, payloads: PayloadFactory, fake_mqtt, body):
    resp = client.post("/control", json=body)
    assert resp.status_code == 422, resp.text
    assert fake_mqtt.control_messages() == []


def test_st11_non_json_control_is_422(client, fake_mqtt):
    resp = client.post("/control", content=b"start please", headers={"content-type": "application/json"})
    assert resp.status_code == 422, resp.text
    assert fake_mqtt.control_messages() == []


def test_st11_broker_disconnected_is_503(client, payloads: PayloadFactory, fake_mqtt):
    fake_mqtt.connected = False
    resp = client.post("/control", json=payloads.control("cmd-down", "start"))
    assert resp.status_code == 503, resp.text
    assert fake_mqtt.control_messages() == []


def test_st11_unacknowledged_publish_is_503(client, payloads: PayloadFactory, fake_mqtt):
    fake_mqtt.fail_publish = True
    resp = client.post("/control", json=payloads.control("cmd-pubfail", "start"))
    assert resp.status_code == 503, resp.text


def test_st11_503_does_not_reserve_command_id(client, payloads: PayloadFactory, fake_mqtt):
    fake_mqtt.connected = False
    assert client.post("/control", json=payloads.control("cmd-retry", "start")).status_code == 503
    fake_mqtt.connected = True
    resp = client.post("/control", json=payloads.control("cmd-retry", "start"))
    assert resp.status_code == 202, f"a command refused with 503 must be retryable: {resp.text}"
    _assert_control_published(fake_mqtt, payloads, "cmd-retry", "start")
