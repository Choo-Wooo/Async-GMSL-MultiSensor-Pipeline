import json
import logging
from collections.abc import Callable
from datetime import datetime

import paho.mqtt.client as mqtt
from pydantic import ValidationError

from .schemas import Status
from .store import StatusStore

logger = logging.getLogger(__name__)


class MqttBridge:
    def __init__(self, store: StatusStore, clock: Callable[[], datetime]):
        self._store = store
        self._clock = clock
        self._client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, clean_session=True)
        self._client.on_connect = self._connected
        self._client.on_message = self._message
        self._client.reconnect_delay_set(min_delay=1, max_delay=5)
        self._client.max_queued_messages_set(16)

    def start(self, host: str, port: int) -> None:
        self._client.connect_async(host, port, keepalive=15)
        self._client.loop_start()

    def stop(self) -> None:
        self._client.disconnect()
        self._client.loop_stop()

    @staticmethod
    def _connected(client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            logger.warning("MQTT connection refused: %s", reason_code)
            return
        client.subscribe("video/status", qos=1)

    def _message(self, client, userdata, message):
        if message.retain or message.topic != "video/status":
            return
        try:
            status = Status.model_validate_json(message.payload)
            self._store.put(status.model_dump(), self._clock(), via_http=False)
        except ValidationError:
            logger.warning("Ignored invalid MQTT status")
        except Exception:
            logger.exception("Failed to store MQTT status")

    def publish_control(self, payload: dict) -> bool:
        if not self._client.is_connected():
            return False
        target = payload.get("target_collector_id")
        topic = f"video/{target}/control" if target is not None else "video/control"
        info = self._client.publish(topic, json.dumps(payload), qos=1, retain=False)
        if info.rc != mqtt.MQTT_ERR_SUCCESS:
            return False
        info.wait_for_publish(timeout=1.5)
        return info.is_published()
