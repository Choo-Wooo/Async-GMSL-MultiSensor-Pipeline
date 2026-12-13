import logging
import os
from collections.abc import Callable
from contextlib import ExitStack, asynccontextmanager
from datetime import datetime, timedelta, timezone
from threading import Lock
from typing import Protocol

from fastapi import FastAPI, HTTPException, Request
from fastapi.exceptions import RequestValidationError
from fastapi.responses import JSONResponse

from .mqtt_bridge import MqttBridge
from .schemas import CommandReceipt, ControlRequest, Status, StatusResponse
from .store import MemoryStatusStore, SqliteStatusStore, StatusStore


class Publisher(Protocol):
    def publish_control(self, payload: dict) -> bool: ...


def utc_now() -> datetime:
    return datetime.now(timezone.utc)


def create_app(
    store: StatusStore | None = None,
    mqtt_publisher: Publisher | None = None,
    clock: Callable[[], datetime] | None = None,
) -> FastAPI:
    now = clock or utc_now
    command_lock = Lock()

    @asynccontextmanager
    async def lifespan(api: FastAPI):
        with ExitStack() as resources:
            if store is None:
                db = (MemoryStatusStore() if mqtt_publisher is not None
                      else SqliteStatusStore(os.getenv("SV_DB_PATH", "sv-status.sqlite3")))
                resources.callback(db.close)
                api.state.store = db
            if mqtt_publisher is None and store is None:
                bridge = MqttBridge(api.state.store, now)
                bridge.start(os.getenv("MQTT_HOST", "127.0.0.1"), int(os.getenv("MQTT_PORT", "1883")))
                resources.callback(bridge.stop)
                api.state.publisher = bridge
            yield

    api = FastAPI(title="SV Recorder", version="1.0.0", lifespan=lifespan)
    api.state.store = store
    api.state.publisher = mqtt_publisher

    @api.exception_handler(RequestValidationError)
    async def invalid_request(request: Request, exc: RequestValidationError):
        # Never echo untrusted input, including NaN or Infinity, into JSON.
        return JSONResponse(status_code=422, content={"detail": [
            {key: error[key] for key in ("loc", "msg", "type")} for error in exc.errors()
        ]})

    @api.get("/healthz")
    def health() -> dict[str, str]:
        return {"status": "ok"}

    @api.post("/status")
    def post_status(status: Status) -> dict[str, bool]:
        return {"accepted": api.state.store.put(status.model_dump(), now(), via_http=True)}

    @api.get("/status", responses={404: {"description": "No status received"}})
    def get_status(collector_id: str | None = None) -> StatusResponse:
        body = api.state.store.get(collector_id)
        if body is None:
            raise HTTPException(404, "No status received")
        received = datetime.fromisoformat(body["received_at"].replace("Z", "+00:00"))
        return StatusResponse(**body, stale=now() - received >= timedelta(seconds=60))

    @api.post("/control", status_code=202, responses={
        409: {"description": "Conflicting command ID"},
        503: {"description": "Broker did not acknowledge"},
    })
    def control(command: ControlRequest) -> CommandReceipt:
        payload = command.model_dump(exclude_none=True)
        key = command.command_id
        receipt = CommandReceipt(command_id=key)
        db = api.state.store
        with command_lock:
            # Built-in stores persist only acknowledged commands. Minimal injected
            # stores can provide conflict detection through register_command alone.
            lookup = getattr(db, "get_command", None)
            if lookup is not None:
                previous = lookup(key)
                if previous == payload:
                    return receipt
                if previous is not None:
                    raise HTTPException(409, "Conflicting command ID")
            elif not db.register_command(key, payload):
                raise HTTPException(409, "Conflicting command ID")
            publisher = api.state.publisher
            try:
                acknowledged = publisher is not None and publisher.publish_control(payload)
            except Exception:
                logging.exception("Control publish failed")
                acknowledged = False
            if not acknowledged:
                raise HTTPException(503, "Broker did not acknowledge")
            if lookup is not None and not db.register_command(key, payload):
                raise HTTPException(409, "Conflicting command ID")
            return receipt

    return api


app = create_app()
