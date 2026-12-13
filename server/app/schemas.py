from datetime import datetime
from pathlib import PureWindowsPath
from typing import Annotated, Literal
from uuid import uuid4

from pydantic import AfterValidator, BaseModel, ConfigDict, Field, field_validator
from pydantic.json_schema import SkipJsonSchema


def validate_utc(value: str) -> str:
    datetime.strptime(value.split(".")[0].rstrip("Z"), "%Y-%m-%dT%H:%M:%S")
    return value


UTCString = Annotated[
    str,
    Field(pattern=r"^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}(\.[0-9]+)?Z$"),
    AfterValidator(validate_utc),
]
Count = Annotated[int, Field(ge=0, le=2**64 - 1)]
Identifier = Annotated[str, Field(min_length=1)]
Basis = Literal["simulation", "host_observation", "source_clock", "hardware"]


class Model(BaseModel):
    model_config = ConfigDict(strict=True, extra="forbid", allow_inf_nan=False)


class ChannelStatus(Model):
    id: Count
    fps: float
    queue_length: Count
    encoded_fps: float
    written_fps: float
    sync_basis: Basis
    source_epoch: Count = 0


class Dropped(Model):
    offset: Count
    missing: Count
    timeout: Count
    overload: Count


class SyncStatus(Model):
    max_offset_ms: float
    p99_offset_ms: float
    locked: bool
    exposure_verified: bool
    sync_basis: Basis
    expected_sets: Count
    sync_passed: Count
    accepted_sets: Count
    written_sets: Count
    dropped_sets: Count
    dropped: Dropped
    sync_success_rate: float = Field(ge=0, le=1)
    min_prefetch_margin_ms: float | None
    max_lateness_ms: float
    max_source_age_ms: float | None
    last_valid_time: UTCString | None


class SensorStatus(Model):
    temperature: float | None
    humidity: float | None
    acceleration: float | None
    age_ms: float | None


class SavedFile(Model):
    path: Identifier
    run_id: str
    segment_id: Count
    bytes: Count
    channel: Count | None

    @field_validator("path")
    @classmethod
    def committed_path(cls, value: str) -> str:
        path = PureWindowsPath(value)
        if (path.anchor or not path.name or ".." in path.parts or "\x00" in value
                or ".part" in value):
            raise ValueError("expected a committed file relative to the output root")
        return value


class Status(Model):
    schema_version: int = Field(ge=1, le=1)
    collector_id: Identifier
    boot_seq: Count
    run_id: str
    status_seq: Count
    state: Literal["idle", "starting", "running", "stopping", "failed"]
    generated_at: UTCString
    channel_status: list[ChannelStatus]
    sync_status: SyncStatus
    sensor_status: SensorStatus
    saved_files: list[SavedFile]
    total_files: Count
    incomplete_segments: Count
    last_command_id: str | None
    last_command_result: str | None
    last_error: str | None
    http_failures: Count = 0

    @field_validator("saved_files")
    @classmethod
    def recent_files(cls, files: list[SavedFile]) -> list[SavedFile]:
        return files[-50:]


class StatusResponse(Status):
    received_at: UTCString
    last_http_at: UTCString | None
    stale: bool


class Command(Model):
    command: Literal["start", "stop"]
    command_id: Identifier = Field(default_factory=lambda: uuid4().hex)
    target_boot_seq: Count | None = None
    target_collector_id: Annotated[Identifier, Field(pattern=r"^[^/+#\x00]+$")] | SkipJsonSchema[None] = Field(
        default_factory=lambda: None
    )

    @field_validator("target_collector_id")
    @classmethod
    def validate_target(cls, value: str | None) -> str:
        if value is None:
            raise ValueError("Expected a single MQTT topic level")
        return value


# Keep the v1 OpenAPI component name for existing clients.
ControlRequest = Command


class CommandReceipt(Model):
    command_id: Identifier
