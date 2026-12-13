# SV Recorder contracts for design v2.2

The C++17 declarations under `include/sv` are authoritative. All names are in namespace `sv`. All time differences are signed integer nanoseconds from the session's steady T0. Absolute UTC strings use RFC 3339 with a Z suffix. Channel indices, source epochs, source sequences, ticks and segment IDs start at zero.

## Build and tests

The TSan preset selects Clang. Ubuntu 22.04's GCC 11 runtime lacks a pthread_cond_clockwait interceptor. On WSL kernels where TSan reports an unexpected memory mapping, run `setarch "$(uname -m)" -R ctest --preset tsan`. This only changes the address layout for that command and its children. For tests discovered at build time, use the same prefix with `cmake --build --preset tsan`.

Use `cmake --preset release`, `cmake --build --preset release`, `ctest --preset release`. The other presets are `asan-ubsan`, `tsan` (core only) and `coverage`. For a custom directory supply `-B "$SV_BUILD_ROOT/release"` and use that same path for build and CTest. The default is `$HOME/build/sv-recorder/<preset>`.

- `sv_core` links only the standard library and Threads. It owns time, configuration validation, capture policies, pipeline, controllers, sensors, synthetic source, writer and reporting.
- `sv_media` links core, OpenCV and x264. `sv_bench` links media and provides raw encoding, preloading and the null sink. `sv_net` links core, libcurl, libmosquitto and nlohmann_json. `sv_recorder` is the executable. These four targets are absent with `SV_CORE_ONLY=ON`.
- Set `SV_TEST_MQTT_PORT` to the port of an isolated loopback broker for the MQTT integration test. The test sends start and stop commands and publishes availability.
- `tests/unit/CMakeLists.txt` and `tests/integration/CMakeLists.txt` are loaded when present and BUILD_TESTING is on. Each file declares its own tests, finds GTest if needed and links `sv_core` and optionally `sv_warnings`. Guard external tests with `if(TARGET sv_media)` or the relevant target. Include headers as `#include "sv/time.hpp"`.

## C++ entry points

| Header | Entry points and semantics |
| --- | --- |
| time.hpp | Clock, TimePoint, Nanoseconds, UtcTime, SystemClock. IClock::now() const noexcept, utc_now() const, wait_until(TimePoint, StopState&) returns true on deadline. StopState::request_stop() interrupts all waits. |
| buffer_pool.hpp | BufferPool(slots, slot_bytes). try_acquire() returns a move-only BufferLease or null immediately on exhaustion. available(), capacity(). Slot::data(), size(). PoolState survives via ReturnSlot. Never call release on a lease. |
| bounded_queue.hpp | BoundedQueue<T>(capacity). push(T), try_push(T) return bool. pop(), try_pop(), pop_until(TimePoint) return optional<T>. wait_for_space(count,budget) observes capacity without reserving it. close drains, abort discards. Both wake producers and consumers. |
| joining_thread.hpp, scope_exit.hpp | JoiningThread(callable,args...) joins on scope exit. ScopeExit(callable) runs cleanup unless dismissed. |
| config.hpp | Config, VideoConfig::i420_bytes(), VideoSourceConfig and SensorConfig variants, validate_config(const Config&) throws invalid_argument. |
| frame.hpp | FrameInfo holds source and timing data. PreparedFrame owns a lease. ReadVideo is PreparedFrame, Missing, Eof or SourceError. ReadSensor is SensorSample, Eof or SourceError. EncodeJob owns one frame. AccessUnit owns all output bytes. WriteEvent is SetRecord, AccessUnit, SensorSample or SegmentDone. |
| interfaces.hpp | IVideoSource::traits() const, read(const VideoRequest&), request_stop(). ISensorSource::read(sample_id,target_ns). IEncoder::encode(EncodeJob), flush() each return vector<AccessUnit>. ISegmentSink::write(WriteEvent), finish(), abort() noexcept. ISyncStatusProvider::sync_status(TimePoint) const. IHttpClient::post(const StatusSnapshot&), IMqttClient::start(CommandHandler), publish(const StatusSnapshot&), stop(). |
| tick_schedule.hpp, segment_clock.hpp | TickSchedule(num, den=1).target_ns(tick) floors tick × den × 1e9 / num without drift. SegmentClock(t0, Nanoseconds) or SegmentClock(duration_ns). segment_for_ns(relative_ns), video_segment(tick,schedule), sensor_segment(timepoint) use [kD,(k+1)D). Negative relative samples are excluded. |
| frame_set_assembler.hpp | FrameSetAssembler(channels, max_offset_ns=2000000, basis=SyncBasis::Simulation, policy=DropPolicy::StrictAllChannels).assemble(tick, segment_id, target_ns, deadline_ns, vector<optional<ReadVideo>>) returns AssembledSet{record,jobs}. Inputs are indexed by channel. The offset limit is inclusive. common_traits(sources) requires a shared clock domain and reference event for clock promotion. |
| sync_monitor.hpp | SyncMonitor(freshness=1s, traits={}).observe(record,now), generation_changed(), stop(), sync_status(now). Lock after 30 sync passes, unlock after 3 failures or immediately on stop, expiry or epoch change. Max and p99 include offset violations. Max stays exact. After 4,096 exact samples, p99 uses bucket lower bounds at 1 µs resolution below 10 ms and 100 µs up to 1 s, with a 1 s overflow bucket. |
| encode_fanout.hpp | EncodeFanout(channels,capacity,mode,policy).try_push(vector<EncodeJob>) admits all selected jobs atomically in ascending channel order. Only preserve mode permits gaps. pop(channel) returns optional<EncodeJob>. queue_length(channel), close(), abort(). |
| status.hpp | StatusBoard(initial={}).snapshot() returns a value. update(callback) locks for mutation. next_report(utc) assigns one process-wide monotone status_seq per outgoing message. record_segment(manifest) retains the latest 50 completed files. to_string covers state, basis and drop reason. |
| sensor_sources.hpp | CsvSensorSource(path) skips malformed rows with line diagnostics, error_count(), last_error(). SimulatedSensorSource(seed=42) uses mt19937. |
| synthetic_source.hpp | SyntheticVideoSource(VideoConfig={}, SyntheticSourceConfig={}). draw_barcode(I420Span, channel, seq, epoch=0). |
| segment_writer.hpp | SegmentWriter(config, RunInfo{run_id,t0,t0_utc}, CommitHandler={}). write(event), finish(), abort(), static count_incomplete(out). IDs omit the run_ prefix. |
| session.hpp | Session(config, run_id, SessionResources, clock, board). start(), request_stop(), finished(), join() rethrows failures, abort_all_noexcept(). SessionResources owns N sources, N encoders, one sensor and an optional sink_factory(config,run,on_commit). |
| controller.hpp | Controller(config, ResourceFactory, clock, board). start(), stop(), poll(), state() on the owner thread. Optional on_transition(callback) reports intermediate states outside the lock. submit(Command) is nonblocking for other threads. Poll handles EOF/errors and commands. Each start calls the resource factory anew. |
| status_reporter.hpp | StatusReporter(board, http, clock, interval=25s). start(), stop(). One H0 on process boot, absolute scheduling across sessions, skip missed deadlines. |
| media_adapters.hpp | make_file_source, make_webcam_source, make_network_source take (VideoConfig, source config). Live factories return a LatestFrameGrabber wrapping the blocking source. LatestFrameGrabber(unique_ptr<IVideoSource>, VideoConfig) exposes overwritten(). make_x264_encoder(VideoConfig), set_opencv_threads(int). |
| bench_adapters.hpp | make_preloaded_source(VideoConfig,FileSourceConfig), make_raw_encoder(VideoConfig), make_null_sink(). |
| net_adapters.hpp | NetworkRuntime initializes both libraries before threads. make_http_client(network), make_mqtt_client(network,collector_id), status_json(status), parse_command(payload). |
| app.hpp | load_config(path) and make_resources(config) belong to the application. |

### Stage boundaries

- Each video read serves exactly one requested tick. Prepare file/synthetic pixels before the target, stamp ready_ns after conversion and leave publish_ns unset. Session waits until target, or target plus the configured synthetic delay and drift, then independently samples clock.now(). Late preparation yields Missing. Always advance file position on pool exhaustion. Live reads consume the latest slot at target, reject age > 2 periods and never repeat a frame. VideoRequest references are borrowed for the call. A background grabber copies the origin and uses its own stop state, clock and pool.
- Sensor read returns a sample at its CSV time or the supplied simulation target. Session waits until that sample time. EOF ends the sensor stream independently. For files, shortest EOF stops the session. A loop increments source_epoch and resets source_seq.
- The assembler deadline is target + half a period. Strict mode applies timeout, missing, offset and overload in that order. Preserve mode excludes absent, missing and late channels, marks their bits in `missing_mask` and evaluates the remaining group. No survivors means a timeout or missing drop. One survivor has zero spread. An offset violation or overload drops the entire surviving group. An accepted partial tick has `DropReason::None` and counts once in accepted and written sets. Per-channel written rates count only the frames committed for that channel.
- The assembler uses the maximum minus the minimum `hardware_time` in nanoseconds when the common basis is Hardware and every participating frame carries a hardware timestamp. Otherwise it uses `publish_ns` for the whole group. Deadlines and lateness always use host publication time.
- The assembler is the sole fanout producer. Record a SetRecord for every attempted tick, including failures. Pass the final verdict to SyncMonitor. Overload counts as a sync pass. Maintain expected_sets = missing + timeout + offset + sync_passed, sync_passed = accepted_sets + overload, dropped_sets = sum(dropped).
- Each producer sends inclusive SegmentDone watermarks after its last output through a segment. Encoder markers follow actual output, including delayed frames. A marker through UINT64_MAX means end of stream. finish() after clean queue drain is the final all-producer barrier. Active segments can commit once the assembler, sensor and all encoders have advanced beyond them. Never finalize on abort. Check accepted tick lists against every channel before rename.
- StatusBoard is process-owned. Session and Controller reset per-run fields at start while preserving process identity, counters and command results. Update written_sets only on successful commits. The board owns copies. HTTP and MQTT obtain separate next_report values.

## Recorder CLI and configuration

`sv_recorder` uses built-in Config defaults (three synthetic channels, 1920×1080, 25/1, 180 s, simulated 10 Hz sensor, x264, out, automatic start). Load optional JSON first, then apply CLI overrides independent of argument order. Invalid arguments or configuration exit nonzero. Normal EOF, a tick limit, SIGINT and SIGTERM drain and exit zero. Runtime failure in automatic mode exits nonzero. Idle mode waits for MQTT, stays alive after stop and accepts new starts.

| Option | Value |
| --- | --- |
| --config FILE, --validate-only, --help | Load JSON, check settings without starting threads or opening devices, print usage |
| --max-sets N, --out DIR, --segment-sec S | Positive planned tick count including drops, output root, positive integer segment seconds |
| --drop-policy strict\|preserve | JSON `drop_policy` defaults to `strict`. Use `preserve` to retain available channels during a dropout. |
| --disable-remote-control | Sets `network.remote_control_enabled` to false. HTTP status, MQTT status and availability continue when networking is enabled. |
| --require-target-id | Sets `network.require_target_collector_id` to true. Every command must carry the collector ID, including commands on the scoped topic. |
| --codec x264\|raw\|null | Annex-B, I420 .yuv with fdatasync, or x264 with NullSink |
| --source-mode synthetic\|file\|preloaded\|webcam\|network | Select mode. Repeat --input PATH_OR_URL for file/preloaded/network in channel order. Webcam devices default to indices. --loop enables file looping. |
| --channels N, --width W, --height H, --fps NUM[/DEN] | 3 or 4 channels for the app, positive even dimensions, positive rational rate. Core fixtures may use fewer channels. |
| --x264-threads N, --opencv-threads N, --queue-depth N, --pool-slots N | Encoder threads, OpenCV threads (0 leaves default), per-channel queue and pool capacities |
| --sensor-csv FILE, --seed N | CSV input or simulated sensor seed |
| --idle, --no-network, --http-url URL, --mqtt-host HOST, --mqtt-port PORT | Wait for control, disable telemetry/control, or override endpoints. HTTP URL includes /status. |

JSON keys are optional and match defaults. Paths are relative to the working directory. Example for a short run:

```json
{
  "collector_id":"sv-01", "out":"out", "idle":false, "max_sets":150,
  "segment_sec":2, "codec":"x264", "queue_depth":3, "pool_slots":8,
  "storage_capacity":64, "min_free_bytes":67108864, "prefetch_ms":250,
  "video":{"width":1920,"height":1080,"fps_num":25,"fps_den":1,"x264_threads":1,"opencv_threads":0,"crf":23},
  "sources":[{"type":"synthetic"},{"type":"synthetic"},{"type":"synthetic"}],
  "sensor":{"type":"simulated","seed":42}, "sensor_hz":10,
  "network":{"enabled":true,"http_url":"http://127.0.0.1:8000/status","mqtt_host":"127.0.0.1","mqtt_port":1883}
}
```

Source type selects file (path, loop, preloaded), webcam (device), network (url, open_timeout_ms, read_timeout_ms, reconnect_ms) or synthetic (delay_ns, drift_ns_per_tick, missing_every, missing_ticks array, seed, high_motion). CSV sensor uses type csv and path. Network TLS settings are under network.tls (ca_file, cert_file, key_file).

The CUDA file backend requires `h264_nvenc` or `hevc_nvenc` and disallows preloading. A source that owns its own frame pool sets `SourceTraits::owns_pool`. Such sources and direct CUDA decoders receive a single 64-byte placeholder slot in the session.

## Disk schema

Write under `<out>/run_<id>/segment_<NNN>.part/` (minimum three digits). Flush and sync every file, sync the staging directory, rename it once and sync the run directory before reporting the commit. A failure after rename can leave the final path visible without a commit notification. Preserve existing runs and incomplete directories. All CSVs have a header, comma separators, LF and empty cells for absent measurements. Emit integers in decimal.

- `frames.csv` has `channel,set_id,source_epoch,source_seq,source_pts,timebase,publish_ns,output_pts,flags,byte_offset,byte_size`. Output PTS equals tick. Keyframes use `keyframe`, otherwise empty. Byte ranges exactly cover each channel file. Timebase is a ratio string. If the source supplies no PTS or timebase, source_pts remains empty and timebase describes the output tick.
- `sets.csv` begins `set_id,target_ns`, then repeats `ch0_arrival_ns,ch0_ready_ns,ch0_publish_ns,ch0_age_us` for each channel with its index, and ends `missing_mask,offset_ns,lateness_ns,verdict,drop_reason`. Mask bit i represents channel i. Verdict is `accepted` with empty reason or `dropped` with `timeout|missing|offset|overload`. Preserve runs add `"drop_policy":"preserve"` to the manifest. Each track must contain exactly the accepted ticks with its bit clear. A channel with no such ticks has no video file.
- `sensors.csv` has `sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid` with valid 1/0. CSV input accepts this schema and the four measurement columns starting at sample_ns. Use one format per file. The header or first valid row determines the column count.
- `channel_0.h264` etc. start with SPS/PPS followed by first VCL IDR. Raw files use `.yuv`. Omit channel files for empty video. Barcode at (0,0) uses 64 Y cells in row-major order, MSB first, Y=16/235. Cell size is 32 for width ≥1280, otherwise 16. Wrap at floor(width/cell) columns. Use preamble 0xB2 then payload channel u8, source_seq u32 big-endian, original epoch u8 (0 for fixed source files), CRC-8 polynomial 0x07 init 0, no reflection or final XOR. Fixtures too small for 64 cells may omit it.
- `manifest.json` fields are schema_version (1), run_id (string), T0_utc (string), segment_id (integer), segment_range ({start_ns,end_ns} half-open), fps_ratio ({num,den}), width, height, channels (integer count), counts ({expected_sets,accepted_sets,written_sets,dropped_sets,sensor_samples}, integers), files (array of {path,bytes,count}, relative basename and integer size and record count, excludes manifest itself), video_empty (boolean), complete (true).

## REST, MQTT and server injection

Remote control defaults to enabled and accepts untargeted commands on `video/control` for v1 compatibility. On shared brokers, set `--require-target-id` on each collector and include `"target_collector_id":"sv-01"` in the request. The server publishes that payload on `video/sv-01/control`. A collector listens to both topics when enabled. It ignores mismatched targets (`ignored_target_collector`) and reports `rejected_missing_target_collector` for missing required IDs. A target must be a nonempty MQTT topic level without wildcards. Omit the field for a broadcast.

Run `uvicorn server.app.main:app` from the repository root. Compose services are `api` (8000) and `broker` (1883). Use `docker compose port` for the host ports. `GET /healthz` returns HTTP 200. The committed schema is `server/openapi.json`.

- `server.app.main.create_app(store=None, mqtt_publisher=None, clock=None)` accepts a store, a synchronous publisher with `publish_control(payload: dict) -> bool` and a zero-argument callable returning an aware UTC datetime. Injected publishers and stores require no broker. Default app uses SQLite and MQTT. Use env SV_DB_PATH, MQTT_HOST and MQTT_PORT.
- `server.app.store.StatusStore` has `put(payload: dict, now: datetime, *, via_http: bool) -> bool` (newer payload accepted), `get(collector_id: str | None = None) -> dict | None` (copy including received_at and last_http_at as ISO strings), `register_command(command_id: str, payload: dict) -> bool` (false on conflicting body) and `close()`. Implement MemoryStatusStore() and SqliteStatusStore(path). Compare (boot_seq,status_seq) per collector atomically. Default GET selects most recently received collector. Persist timestamps and order across reopen.
- POST /status and non-retained MQTT video/status share one JSON body. Valid POST returns 200 even for duplicate/older order. Only HTTP updates last_http_at. Only a newer order updates the body and received_at. Reject malformed input with 422 before changing state. GET /status returns 404 when empty, otherwise the body plus received_at (UTC string), last_http_at (UTC string or null), stale (boolean, true when age ≥60 s). Optional collector_id query selects one collector.
- POST /control and MQTT video/control use `{"command":"start","command_id":"abc","target_boot_seq":7}`. Command is start or stop. command_id is a nonempty string, generated by the server when absent. target_boot_seq is optional, checked by the collector if present. Publish QoS 1 without retain. Return 202 with command_id on broker acknowledgment, 409 on same ID with a different body, 422 for invalid input, 503 on broker failure. Identical retries are idempotent. Collector deduplicates across sessions. video/availability uses retained plain online/offline and offline LWT. Status is non-retained every 5 s and on transitions or command results. HTTP posts at boot and every 25 s with connect/total timeouts 2/4 s.

### Status body

All numbers are finite. Counts and IDs marked integer are nonnegative. Nullable fields are present with null when unavailable. The server trims saved_files to the newest 50 entries and retains total_files. Reject any .part paths.

| Object | JSON fields and types |
| --- | --- |
| root | schema_version integer 1, collector_id string, boot_seq integer, run_id string (empty before first start), status_seq integer, state string idle/starting/running/stopping/failed, generated_at UTC string, channel_status array, sync_status object, sensor_status object, saved_files array, total_files integer, incomplete_segments integer, last_command_id, last_command_result and last_error nullable strings, http_failures integer (default 0) |
| channel_status[] | id integer, fps number, queue_length integer, encoded_fps number, written_fps number, sync_basis string, source_epoch integer (default 0) |
| sync_status | max_offset_ms number, p99_offset_ms number, locked boolean, exposure_verified boolean, sync_basis string, expected_sets, sync_passed, accepted_sets, written_sets and dropped_sets integers, dropped object, sync_success_rate number in [0,1], min_prefetch_margin_ms nullable number, max_lateness_ms number, max_source_age_ms nullable number, last_valid_time nullable UTC string |
| dropped | offset, missing, timeout, overload integers |
| sensor_status | temperature, humidity, acceleration, age_ms nullable numbers |
| saved_files[] | path string relative to output root, run_id string, segment_id integer, bytes integer, channel nullable integer |

The sync_basis values are simulation, host_observation, source_clock and hardware. File and synthetic sources report simulation. OpenCV live inputs report host_observation and exposure_verified=false.
