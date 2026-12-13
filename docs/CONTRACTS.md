# SV Recorder contracts for design v2.3

The public C++17 declarations live in [include/sv](../include/sv) under namespace `sv`. See the [system design](design.md) for object lifetimes, sequences and evidence. Host timestamps in the pipeline are signed nanoseconds relative to the session's steady-clock T0. UTC strings use RFC 3339 with a Z suffix. Hardware timestamps have their own clock domain. Channel indices, source epochs, source sequences, ticks and segment IDs start at zero.

## Build and tests

Run `cmake --preset release`, `cmake --build --preset release` and `ctest --preset release`. The other presets are `asan-ubsan`, `tsan` (Clang, core only) and `coverage`. The default build directory is `$HOME/build/sv-recorder/<preset>`. To override it, configure with `-B "$SV_BUILD_ROOT/release"` and use that same directory with `cmake --build` and `ctest --test-dir`. If TSan reports an unexpected memory mapping on WSL, try `setarch "$(uname -m)" -R ctest --preset tsan`. Unit test discovery runs at test time.

[Build targets](../CMakeLists.txt) use these dependency boundaries.

- `sv_core` links Threads and uses C++17 and Linux/POSIX facilities, including `fdatasync` and directory `fsync`. It owns the pipeline, state, storage, sensors and synthetic video. It has no external media or network SDK dependency.
- `sv_media` links `sv_core`, OpenCV and x264. CMake uses `pkg-config` to detect optional FFmpeg (`SV_HAS_FFMPEG` for libavformat, libavcodec and libavutil) and GStreamer (`SV_HAS_GSTREAMER` for core, app and video). FFmpeg also gates the CUDA decoder and NVENC encoders. Runtime codecs, plugins and devices still have to be available.
- `sv_bench` links media and OpenCV for raw encoding, preloading and the null sink. `sv_net` links core, libcurl, libmosquitto and nlohmann_json. `sv_recorder` assembles the application. `SV_CORE_ONLY=ON` omits media, bench, net and the executable.
- `BUILD_TESTING` enables the [unit](../tests/unit/CMakeLists.txt) and [integration](../tests/integration/CMakeLists.txt) suites. The full set needs GMock and the optional media targets. Set `SV_TEST_MQTT_PORT` to the port of an isolated loopback broker for the live MQTT integration test, e.g. `SV_TEST_MQTT_PORT=1883 ctest --preset release`. The test sends start and stop on both control routes and observes status and availability. It skips when the variable is absent.

## C++ entry points

| Header | Entry points and semantics |
| --- | --- |
| `time.hpp` | `Clock`, `TimePoint`, `Nanoseconds`, `UtcTime`, `SystemClock`. `IClock::now()`, `utc_now()` and `wait_until(TimePoint, StopState&)`. The wait returns true on deadline. `StopState::request_stop()` interrupts waits on that state. |
| `buffer_pool.hpp` | `BufferPool(slots, slot_bytes)`. `try_acquire()` returns a move-only `BufferLease` or null on exhaustion. `available()`, `capacity()`, `Slot::data()` and `size()`. `ReturnSlot` keeps `PoolState` alive. Never call `release()` on a lease. |
| `bounded_queue.hpp` | `BoundedQueue<T>(capacity)`. `push(T)` and `try_push(T)` return bool. `pop()`, `try_pop()` and `pop_until(TimePoint)` return `optional<T>`. `wait_for_space(count,budget)` observes capacity without reserving it. `close()` drains and `abort()` discards. Both wake waiters. |
| `spsc_ring_buffer.hpp` | `SpscRingBuffer<T>` rounds positive requests up to a power-of-two capacity (minimum 2). Separately cache-line aligned (64-byte) head and tail use acquire/release. `try_push(T&&)` moves only on success, `try_pop()` returns `optional<T>`. Supports move-only, nothrow-movable payloads. `size_approx()`, `capacity()` and `empty()` expose occupancy and physical capacity. |
| `joining_thread.hpp`, `scope_exit.hpp` | `JoiningThread(callable,args...)` joins on scope exit. `ScopeExit(callable)` runs cleanup unless dismissed. |
| `config.hpp` | `Config`, `VideoConfig::i420_bytes()`, `VideoSourceConfig` and `SensorConfig` variants. `FileBackend { OpenCV, FfmpegCpu, GStreamer, FfmpegCuda }`, `QueueMode { Mutex, LockFreeSpsc }`, `DropPolicy { StrictAllChannels, PreserveAvailable }`, `Codec { X264, Raw, Null, H264Nvenc, HevcNvenc }`. `Config::status_batch_ms` and `NetworkConfig` flags `remote_control_enabled` and `require_target_collector_id`. `validate_config(const Config&)` throws `invalid_argument` for invalid settings. |
| `frame.hpp` | `FrameInfo` holds metadata. `FrameMemoryKind { CpuI420, CudaHwFrame, DmaBuf }` identifies memory kinds. `PreparedFrame::has_payload()` tests the CPU `BufferLease` or the type-erased `HwFrameHandle` owner in `PreparedFrame::hw`. `SourceTraits::owns_pool` signals a private source pool. `ReadVideo` carries `PreparedFrame`, `Missing`, `Eof` or `SourceError`. `ReadSensor` carries `SensorSample`, `Eof` or `SourceError`. `EncodeJob` owns one frame. `WriteEvent` carries `SetRecord`, `AccessUnit` with owned bytes, `SensorSample` or `SegmentDone`. |
| `interfaces.hpp` | `IVideoSource::traits()`, `read(const VideoRequest&)`, `request_stop()`. `ISensorSource::read(sample_id,target_ns)`. `IEncoder::encode(EncodeJob)` and `flush()` return `vector<AccessUnit>`. `ISegmentSink::write(WriteEvent)`, `finish()`, `abort() noexcept`. `ISyncStatusProvider::sync_status(TimePoint)`. `IHttpClient::post(snapshot)`, `IMqttClient::start(CommandHandler)`, `publish(snapshot)` and `stop()`. |
| `tick_schedule.hpp`, `segment_clock.hpp` | `TickSchedule(num, den=1).target_ns(tick)` floors tick × den × 10⁹ / num using 64-bit quotient/remainder arithmetic. `SegmentClock(t0, Nanoseconds)` or `SegmentClock(duration_ns)`. `segment_for_ns`, `video_segment` and `sensor_segment` use `[kD,(k+1)D)`. Exclude negative relative samples. |
| `frame_set_assembler.hpp` | `FrameSetAssembler(channels, max_offset_ns=2000000, basis=SyncBasis::Simulation, policy=DropPolicy::StrictAllChannels)`. `assemble(tick, segment_id, target_ns, deadline_ns, inputs)` takes one optional `ReadVideo` per channel and returns `AssembledSet{record,jobs}`. The limit is inclusive. `common_traits(sources)` determines the shared basis. |
| `sync_monitor.hpp` | `SyncMonitor(freshness=1s, traits={})`. `observe(record,now)`, `generation_changed()`, `stop()`, `sync_status(now)` and `offset_storage_bytes()`. Lock after 30 sync passes, unlock after 3 failures or on stop, expiry or epoch change. Max and p99 include measured violations. Max stays exact. After 4,096 exact offsets, 19,901 buckets give p99 lower bounds at 1 µs resolution below 10 ms, 100 µs below 1 s and 1 s for overflow. |
| `encode_fanout.hpp` | `EncodeFanout(channels,capacity,mode,policy)`. `try_push(vector<EncodeJob>)` checks all destinations before publishing in ascending channel order. Only preserve mode permits gaps. `pop(channel)` returns `optional<EncodeJob>`. `queue_length(channel)`, `close()`, `abort()`. |
| `status.hpp` | `StatusBoard(initial={})`. `snapshot()` returns a copy. `update(callback)` holds the board lock during mutation. `next_report(utc)` increments process-wide `status_seq` for each report attempt. `record_segment(manifest)` retains the latest 50 listed files. |
| `sensor_sources.hpp` | `CsvSensorSource(path)` skips malformed rows with line diagnostics, `error_count()` and `last_error()`. `SimulatedSensorSource(seed=42)` uses `mt19937`. |
| `synthetic_source.hpp` | `SyntheticVideoSource(VideoConfig={}, SyntheticSourceConfig={})`, `draw_barcode(I420Span, channel, seq, epoch=0)`. |
| `segment_writer.hpp` | `SegmentWriter(config, RunInfo{run_id,t0,t0_utc}, CommitHandler={})`. `write(event)`, `finish()`, `abort()` and static `count_incomplete(out)`. IDs omit the `run_` prefix. The commit callback runs under the writer lock and must avoid re-entry. |
| `session.hpp` | `Session(config, run_id, SessionResources, clock, board)`. `start()`, `request_stop()`, `finished()`, `join()` and `abort_all_noexcept()`. `join()` rethrows the first failed future in launch order. `SessionResources` owns N sources, N encoders, one sensor and an optional `sink_factory(config,run,on_commit)`. |
| `controller.hpp` | `Controller(config, ResourceFactory, clock, board)`. Owner thread handles `start()`, `stop()`, `poll()` and `state()`. `on_transition(callback)` runs after board updates. `submit(Command)` tries the command queue without waiting for space. `poll()` handles session completion and commands. Each new run gets fresh resources. |
| `status_reporter.hpp` | `StatusReporter(board, http, clock, interval=25s)`. `start()` and `stop()`. One H0 at startup, absolute scheduling across sessions, skip missed deadlines. |
| `media_adapters.hpp` | `has_ffmpeg_backend()`, `has_gstreamer_backend()`, `has_cuda_nvenc_backend()`. `make_file_source`, `make_ffmpeg_source`, `make_gstreamer_source` and `make_cuda_source` take `(VideoConfig, FileSourceConfig)`. `make_webcam_source` and `make_network_source` wrap a live source in `LatestFrameGrabber` with `overwritten()`. `make_x264_encoder(VideoConfig)`, `make_nvenc_encoder(VideoConfig, Codec)` and `set_opencv_threads(int)`. |
| `bench_adapters.hpp` | `make_preloaded_source(VideoConfig,FileSourceConfig)`, `make_raw_encoder(VideoConfig)`, `make_null_sink()`. |
| `net_adapters.hpp` | `NetworkRuntime` initializes both libraries before threads. `make_http_client(network)`, `make_mqtt_client(network,collector_id)`, `status_json(status)` and `parse_command(payload)`. |
| `app.hpp` | The application implements `load_config(path)`, `parse_drop_policy(value)` and `make_resources(config)`. |

### Stage boundaries

1. **Capture.** A `VideoRequest` borrows references for one read. File and synthetic inputs prepare pixels or a hardware frame before the target. A late `ready_ns` becomes `Missing`. CPU file readers advance even on pool exhaustion. A loop increments `source_epoch` and resets `source_seq`. Each capture thread samples its own `publish_ns` after waiting for the target plus any synthetic delay and drift. Live capture waits for the target first. Its background grabber copies the origin, owns a clock, stop state and pool, and offers each frame once. An absent arrival time or age over two periods makes a frame stale.
2. **Termination.** Video `Eof` ends the session even in preserve mode. Sensor `Eof` ends only the sensor stream. The sensor follows CSV `sample_ns` or simulation targets within the video horizon. A `SourceError` from either path raises a session failure.
3. **Assembly.** The deadline is target + half a period. Strict mode rejects the whole tick in priority order `timeout` (absent input or late publication), `missing`, then `offset`. Preserve mode masks absent, missing and late channels. No survivors means timeout or missing. A single survivor has zero spread. The limit is 2,000,000 ns inclusive. A violation rejects the entire selected group.
4. **Time basis.** `common_traits` requires a matching basis, nonempty clock domain and reference event for source-clock or hardware promotion. Exposure verification also requires every source to attest it. With `SyncBasis::Hardware` and a `hardware_time` on every participating frame, offset is the largest minus smallest hardware timestamp in ns. Otherwise the entire group uses `publish_ns`. Deadline and lateness checks always use host time. CSV omits raw hardware times, so the offline publication check cannot reconstruct a hardware offset.
5. **Admission.** The sole producer checks storage space for `min(storage_capacity, jobs.size()+1)` events for up to `min(period/8, 2 ms)` and calls `EncodeFanout::try_push`. Failure of either check drops the group as `overload`. The default mutex protects all rings. SPSC mode checks each selected ring against the configured depth before moving any job. Each channel has a mutex and condition variable for wakeup. Accepted output uses blocking storage pushes until drain or abort.
6. **Accounting.** Send one final `SetRecord` per adjudicated tick, including drops. `SyncMonitor` counts overload as a sync pass. `expected_sets = missing + timeout + offset + sync_passed`, `sync_passed = accepted_sets + overload` and `dropped_sets = missing + timeout + offset + overload`. A partial acceptance counts once with `DropReason::None`. Per-channel written rates count only that track's committed frames.
7. **Completion.** `SegmentDone` is an inclusive watermark. The assembler and sensor advance at boundaries. Writer-side `OutputProgress` reconciles accepted track counts with actual output and can advance encoder watermarks even on empty tracks. Encoders send `UINT64_MAX` after flushing, marking end of stream. Active segments commit in order after all producers pass the segment or on `finish()` after clean drain. Abort discards queued work and skips normal finalization.
8. **Status.** The process owns `StatusBoard`. New runs reset per-run fields while retaining process identity, report sequence, HTTP failure count and command results. Batch refreshes sample cumulative atomic capture and encode counts. Segment commits update `written_sets` and file history. HTTP and MQTT each obtain a separate `next_report` copy.

## Recorder CLI and configuration

`sv_recorder` starts automatically with three synthetic 1920×1080 channels at 25/1 fps, x264 CRF 23, 180-second segments under `out`, a simulated 10 Hz sensor with seed 42 and networking enabled. It loads [JSON](../config/default_config.json) before applying [CLI overrides](../src/app/main.cpp). Invalid arguments or configuration exit with code 2. Initialization errors and automatic-mode recording failures exit with code 1. Normal video EOF, a tick limit, SIGINT and SIGTERM drain and exit with code 0 on success. In `--idle` mode the process waits for commands, stays alive after a session stops or fails, and can start another run.

| CLI option | Values and JSON mapping |
| --- | --- |
| `--config FILE`, `--validate-only`, `--help` | Load JSON, validate settings without opening devices or probing runtime backend availability, or print usage. |
| `--max-sets N`, `--out DIR`, `--segment-sec S` | `max_sets` limits attempted ticks including drops (positive, unlimited if absent). `out` sets the output root. `segment_sec` is a positive integer. |
| `--channels 1..16` (default 3) | JSON uses the length of `sources`. With no explicit count, repeated `--input` arguments determine the count if supplied. |
| `--width W`, `--height H`, `--fps NUM[/DEN]` | `video.width` and `video.height` are positive and even. The assignment validation range is 20–30 fps. `validate_config` accepts positive rational `fps_num/fps_den` with a period of at least 1 ns and a representable schedule. |
| `--codec x264\|raw\|null\|h264_nvenc\|hevc_nvenc` | `codec` selects H.264 via x264 (default), raw I420, x264 with `NullSink`, or NVENC H.264/HEVC respectively. |
| `--source-mode synthetic\|file\|opencv\|ffmpeg\|gstreamer\|cuda\|preloaded\|webcam\|network` | `file` and `opencv` both select OpenCV. The three optional file backends select FFmpeg CPU, GStreamer or FFmpeg CUDA. `preloaded` decodes with OpenCV before the session. `--source` is an alias. |
| `--input PATH_OR_URL`, `--loop` | Repeat `--input` (alias `--uri`) once per channel in order for file paths, stream URLs or webcam indices. A new webcam defaults to its channel index. `--loop` enables file looping. |
| `--decoder-threads N` | File `decoder_threads` defaults to 1, accepts 0 or more and applies to FFmpeg/CUDA and supported GStreamer decoders. OpenCV ignores this field. |
| `--x264-threads N`, `--opencv-threads N` | `video.x264_threads` is positive (default 1). `video.opencv_threads` is nonnegative (default 0 leaves library settings unchanged). |
| `--queue-depth N`, `--pool-slots N` | Positive per-channel `queue_depth` (default 3) and `pool_slots` (default 8). |
| `--queue-mode mutex\|spsc` | Root `queue_mode` defaults to `mutex`. `spsc` selects per-channel rings. |
| `--status-batch-ms N` | Root `status_batch_ms` defaults to 50. Zero refreshes rates each tick. HTTP and MQTT schedules are separate. |
| `--drop-policy strict\|preserve` | Root `drop_policy` defaults to `strict`. `preserve` keeps eligible survivors of recoverable input loss. |
| `--sensor-csv FILE`, `--seed N` | Select CSV input or the simulated sensor with an unsigned 32-bit seed. |
| `--idle`, `--no-network` | Set `idle=true` or `network.enabled=false`. The latter disables reporting and control, independently of video inputs. |
| `--http-url URL`, `--mqtt-host HOST`, `--mqtt-port PORT` | Override `network.http_url` (include `/status`), `mqtt_host` and `mqtt_port` (1–65535). |
| `--disable-remote-control` | Set `network.remote_control_enabled=false` (default true). With networking on, HTTP status, MQTT status and availability continue. |
| `--require-target-id` | Set `network.require_target_collector_id=true` (default false). Require a matching ID in the payload even on the scoped topic. |

[JSON parsing](../src/app/factory.cpp) rejects unknown keys. Relative paths resolve against the working directory. This short run includes the defaults for queueing, status batching, drops and control.

```json
{
  "collector_id":"sv-01", "out":"out", "idle":false, "max_sets":150,
  "segment_sec":2, "codec":"x264", "queue_depth":3, "pool_slots":8,
  "queue_mode":"mutex", "status_batch_ms":50, "drop_policy":"strict",
  "storage_capacity":64, "min_free_bytes":67108864, "prefetch_ms":250,
  "video":{"width":1920,"height":1080,"fps_num":25,"fps_den":1,"x264_threads":1,"opencv_threads":0,"crf":23},
  "sources":[{"type":"synthetic"},{"type":"synthetic"},{"type":"synthetic"}],
  "sensor":{"type":"simulated","seed":42}, "sensor_hz":10,
  "network":{"enabled":true,"http_url":"http://127.0.0.1:8000/status",
             "mqtt_host":"127.0.0.1","mqtt_port":1883,
             "remote_control_enabled":true,"require_target_collector_id":false}
}
```

- A file entry looks like `{"type":"file","path":"clip.mp4","loop":true,"backend":"ffmpeg","decoder_threads":1}`. `backend` accepts `opencv` (default), `ffmpeg`, `gstreamer` or `cuda`. `"type":"preloaded"` sets the initial `preloaded` flag. An explicit boolean overrides it. Preloading takes precedence over the CPU backend choice.
- CUDA decoding requires `h264_nvenc` or `hevc_nvenc` and disallows preloading. NVENC can also accept CPU I420. `has_cuda_nvenc_backend()` probes the H.264 encoder and CUDA device. Actual codec and session creation can still fail. Direct CUDA and sources with `SourceTraits::owns_pool` receive a single 64-byte session placeholder slot. `DmaBuf` is a handle type with lifetime tests, pending device integration.
- Other source types are `webcam` (`device`), `network` (`url`, `open_timeout_ms`, `read_timeout_ms`, `reconnect_ms`) and `synthetic` (`delay_ns`, `drift_ns_per_tick`, `missing_every`, `missing_ticks` array, `seed`, `high_motion`). A CSV sensor uses `{"type":"csv","path":"samples/sensor_sample.csv"}`. `network.tls` accepts `ca_file`, `cert_file` and `key_file`. Supply the client certificate and key together.

## Disk schema

[SegmentWriter](../src/core/segment_writer.cpp) stages output under `<out>/run_<id>/segment_<NNN>.part/` (minimum three digits). Compare accepted and actual tick lists per track. For every video, CSV and manifest file, flush, `fdatasync`, close and verify byte size. Then `fsync` the staging directory, `rename()` it once and `fsync` the run directory before notifying the board. A failure after rename may leave a visible final path without a commit notification. Existing runs and incomplete directories remain intact. `.sv_boot_seq` uses a locked output directory, a temporary file with `fsync`, rename and parent directory `fsync`. Physical power-loss behavior requires separate testing.

CSVs use a header, commas, LF, decimal integers and empty cells for absent measurements.

- `frames.csv` has `channel,set_id,source_epoch,source_seq,source_pts,timebase,publish_ns,output_pts,flags,byte_offset,byte_size`. Output PTS equals tick. Keyframes use `keyframe`, otherwise empty. Byte ranges exactly cover each channel file. A missing `source_pts` leaves its cell empty. The writer uses the source timebase when supplied and falls back to `fps_den/fps_num` otherwise.
- `sets.csv` begins `set_id,target_ns`, then repeats `ch0_arrival_ns,ch0_ready_ns,ch0_publish_ns,ch0_age_us` for each channel with its index, and ends `missing_mask,offset_ns,lateness_ns,verdict,drop_reason`. Mask bit i represents channel i. Verdict is `accepted` with empty reason or `dropped` with `timeout|missing|offset|overload`. Preserve runs add `"drop_policy":"preserve"` to the manifest. Each track must contain exactly the accepted ticks with its bit clear. A channel with no such ticks has no video file.
- `sensors.csv` has `sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid` with valid 1/0. CSV input accepts this schema and the four measurement columns starting at sample_ns. Use one format per file. The header or first valid row determines the column count.
- `channel_<i>.h264` (x264 or H.264 NVENC) uses Annex B with SPS/PPS before the first IDR. `hevc_nvenc` writes `channel_<i>.h265` and `raw` writes `channel_<i>.yuv`. Each encoder starts a new compressed segment on its first actual input, even if earlier ticks dropped. `null` discards output without publishing segments.
- `manifest.json` contains `schema_version` (1), `run_id`, `T0_utc`, `segment_id`, `segment_duration_ns` (configured duration), `segment_range` (half-open `start_ns` and `end_ns`), `fps_ratio` (`num` and `den`), `width`, `height`, `channels` (count), `counts` (`expected_sets`, `accepted_sets`, `written_sets`, `dropped_sets`, `sensor_samples`), `files` (array of basename `path`, `bytes` and record `count`, excluding the manifest), `video_empty` and `complete` (true). Only preserve mode adds `drop_policy`.
- Synthetic video and generated barcode fixtures use 64 Y cells at (0,0) in row-major order, MSB first, Y=16/235. Cell size is 32 for width ≥1280, otherwise 16. Wrap at floor(width/cell) columns. The preamble is 0xB2, followed by channel u8, source_seq u32 big-endian, original epoch u8 (0 for fixed files) and CRC-8 of the six payload bytes (polynomial 0x07, init 0, no reflection or final XOR). Small fixtures may omit it. Ordinary files and live inputs need no barcode.
- [verify_run.py](../tools/verify_run.py) checks one H.264 run or raw I420 with `--raw-mode`. Add `--no-barcode` for ordinary inputs or `--ground-truth` for an independent fixture comparison. [zero_copy_bench.sh](../tools/zero_copy_bench.sh) checks HEVC with `ffprobe` decoded counts, manifest sizes and set IDs.

## REST, MQTT and server injection

Run `uvicorn server.app.main:app` from the repository root. Compose starts `api` (container port 8000) and `broker` (1883). Use `docker compose port` for host port mappings. `GET /healthz` returns HTTP 200. See [OpenAPI](../server/openapi.json), served at `/openapi.json` with Swagger UI at `/docs`.

- [create_app](../server/app/main.py) accepts `store=None, mqtt_publisher=None, clock=None`. The publisher exposes synchronous `publish_control(payload: dict) -> bool` and the clock returns an aware UTC datetime. By default the server uses SQLite and MQTT with `SV_DB_PATH`, `MQTT_HOST` and `MQTT_PORT`. Injecting a publisher alone selects an in-memory store. Injecting a store alone leaves the publisher unset.
- [StatusStore](../server/app/store.py) provides `put(payload, now, *, via_http)`, `get(collector_id=None)`, `register_command(command_id, payload)` and `close()`. Both built-in stores support `get_command`. `SqliteStatusStore(path)` preserves order, timestamps and command receipts across reopen.
- `POST /status` and non-retained QoS 1 MQTT `video/status` share the status schema. A newer `(boot_seq,status_seq)` per collector replaces the body and `received_at`. All valid HTTP posts update `last_http_at` and return 200 with `accepted` true only for a newer report. Invalid requests return 422. `GET /status` selects the most recently received collector or a specific `?collector_id=`. It returns 404 when absent. Otherwise the response adds `received_at`, nullable `last_http_at` and `stale` (age ≥60 s).
- `POST /control` accepts e.g. `{"command":"start","command_id":"abc","target_collector_id":"sv-01","target_boot_seq":7}`. `command` is `start` or `stop`. Omit `command_id` for a generated ID. The MQTT payload requires a nonempty ID. The collector checks optional `target_boot_seq` and deduplicates across runs in the same process.
- With `target_collector_id` the [bridge](../server/app/mqtt_bridge.py) publishes to `video/<collector_id>/control`. Supply a nonempty topic level without slash, wildcards or NUL. Omit the field for v1 broadcast on `video/control`. The default collector subscribes to both routes and ignores retained messages. Mismatches yield `ignored_target_collector`. With `--require-target-id`, a missing payload ID yields `rejected_missing_target_collector` on either route. `--disable-remote-control` suppresses both subscriptions. Topic routing provides no cryptographic authentication.
- Control uses QoS 1 without retain. A broker acknowledgment gives 202 with `command_id`. Identical acknowledged retries reuse the built-in store's receipt. Conflicting IDs give 409, invalid input 422 and publish failure 503. Confirm application through `last_command_id`, `last_command_result` and `state`. A 202 alone cannot prove delivery to the collector.
- MQTT status is scheduled every 5 s and on transitions or command results. Retained QoS 1 `video/availability` carries plain `online` or `offline` with an offline last will. All publishers on that broker share one retained value. HTTP posts at startup and on a 25 s grid with 2/4 s connect/total timeouts, skipping missed slots.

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

The `sync_basis` values are simulation, host_observation, source_clock and hardware. File and synthetic sources report simulation. OpenCV live inputs report host_observation and exposure_verified=false.
