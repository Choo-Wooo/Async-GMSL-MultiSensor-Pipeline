# Async-GMSL-MultiSensor-Pipeline (`sv_recorder`)

![GTest: 243 cases / 0 FAIL](https://img.shields.io/badge/GTest-243%20cases%20%7C%200%20FAIL-brightgreen)
![Smoke E2E: 47/47 PASS](https://img.shields.io/badge/Smoke%20E2E-47%2F47%20PASS-brightgreen)
![Gate: Release+ASan+TSan](https://img.shields.io/badge/Gate-Release%20%2B%20ASan%20%2B%20TSan-blue)
![4ch 4K30 Zero-Copy: 0.31 cores / p99 0.20ms](https://img.shields.io/badge/4ch%204K30%20Zero--Copy-0.31%20cores%20%7C%20p99%200.20ms-brightgreen)

물리적 GMSL 보드 없이 **1–16채널 FHD / 4K (20–30 fps) 영상**과 **센서(온도·습도·가속도) 데이터**를 비동기 멀티스레드 파이프라인(`Lock-Free SPSC` + `50 ms` 배치 집계 + 고정 `BufferPool` / `HwFrameHandle`)으로 수집·동기화(`<= 2 ms`)·인코딩(`GStreamer`/`FFmpeg`/`OpenCV` + `libx264` 및 `CUDA NVDEC→NVENC` GPU Zero-Copy)·정전 내구성 원자적 구간 분할 저장(`fdatasync`/디렉터리 `fsync`)하고, 대상 격리형 HTTP/MQTT 및 Dockerized FastAPI OpenAPI 서버와 연동하는 C++17 시스템입니다.

- **시스템 설계 문서**: [docs/design.md](docs/design.md) (아키텍처 구도도, 스레드·동기화·원자적 저장 설계, 디자인 패턴/RAII, ADR, FMEA, 상용화 로드맵)
- **인터페이스·스키마 계약서**: [docs/CONTRACTS.md](docs/CONTRACTS.md)
- **GTest 자동 생성 테스트 명세서**: [docs/TEST_SPECIFICATION.md](docs/TEST_SPECIFICATION.md) (243건 전체)
- **4채널 코덱 성능 벤치마크 리포트**: [docs/reports/perf_report.md](docs/reports/perf_report.md)
- **4단 Zero-Copy · 16채널/4K 스케일링 비교 리포트**: [docs/reports/zero_copy_bench_report.md](docs/reports/zero_copy_bench_report.md), [docs/reports/spsc_16ch_report.md](docs/reports/spsc_16ch_report.md)

---

## 1. 빌드 및 실행 예시

> 권장 환경: **Ubuntu 22.04 LTS** (또는 Windows WSL2 `Ubuntu-22.04`). CMake 프리셋 기본 빌드 경로는 `$HOME/build/sv-recorder/<preset>`(리눅스 ext4)이며, 소스가 공백이 포함된 경로에 있어도 모든 스크립트가 정상 동작합니다.

### 1.1 의존 패키지 설치 (Ubuntu 22.04)

```bash
sudo apt-get update && sudo apt-get install -y \
  build-essential clang-14 clang-tidy-14 cmake ninja-build pkg-config \
  libopencv-dev libx264-dev libx265-dev libavformat-dev libavcodec-dev libavutil-dev \
  libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-plugins-good gstreamer1.0-libav \
  libcurl4-openssl-dev libmosquitto-dev nlohmann-json3-dev libgtest-dev libgmock-dev \
  ffmpeg mosquitto-clients shellcheck stress-ng python3-venv python3-pip
```

### 1.2 CMake Preset 빌드

```bash
# 1) Release 빌드 (수집기 + 전체 단위/통합 테스트)
cmake --preset release
cmake --build --preset release

# 2) ASan + UBSan 빌드 (메모리·정의되지 않은 동작 검증)
cmake --preset asan-ubsan
cmake --build --preset asan-ubsan

# 3) Clang 14 TSan 빌드 (sv_core 동시성 검증, WSL2에서는 setarch -R 권장)
cmake --preset tsan
setarch "$(uname -m)" -R cmake --build --preset tsan
```

### 1.3 수집기 로컬 단독 실행 (최종 채택 구성별 예시)

```bash
RECORDER="$HOME/build/sv-recorder/release/sv_recorder"

# [예시 1] 빠른 검증 (합성 4채널 바코드 + 시뮬레이션 센서 10Hz, 10초 × 5초 분할)
"$RECORDER" --no-network \
  --out "$HOME/sv-data/quickstart" \
  --channels 4 --width 1920 --height 1080 --fps 30 \
  --segment-sec 5 --max-sets 300 --codec x264

# 독립 검증기로 Annex-B(SPS/PPS+IDR), 바코드, frames/sets/sensors CSV, manifest 일괄 검증
python3 tools/verify_run.py "$HOME/sv-data/quickstart"/run_* --channels 4

# [예시 2] CPU 다채널 최종 채택 구성 (GStreamer I420 + libx264 + Lock-Free SPSC + 50 ms 배치 집계)
"$RECORDER" --no-network \
  --source-mode gstreamer --codec x264 --decoder-threads 1 \
  --queue-mode spsc --status-batch-ms 50 \
  --out "$HOME/sv-data/gst-run" --channels 4 --width 1920 --height 1080 --fps 30 \
  --segment-sec 10 --max-sets 300 --loop \
  --input "$HOME/sv-data/samples/H/channel_0.mp4" \
  --input "$HOME/sv-data/samples/H/channel_1.mp4" \
  --input "$HOME/sv-data/samples/H/channel_2.mp4" \
  --input "$HOME/sv-data/samples/H/channel_3.mp4"

# [예시 3] GPU 4K Zero-Copy 최종 채택 구성 (CUDA NVDEC -> HEVC NVENC, CPU 복사 0회)
# (현장 1채널 단절 시 생존 채널 보존이 필요하면 --drop-policy preserve 추가)
"$RECORDER" --no-network \
  --source-mode cuda --codec hevc_nvenc \
  --queue-mode spsc --status-batch-ms 50 \
  --out "$HOME/sv-data/cuda-4k-run" --channels 4 --width 3840 --height 2160 --fps 30 \
  --segment-sec 10 --max-sets 300 --loop \
  --input "$HOME/sv-data/samples/4K/channel_0.mp4" \
  --input "$HOME/sv-data/samples/4K/channel_0.mp4" \
  --input "$HOME/sv-data/samples/4K/channel_0.mp4" \
  --input "$HOME/sv-data/samples/4K/channel_0.mp4"
```

### 1.4 Docker Compose 전체 관제 스택 실행 (FastAPI OpenAPI + Mosquitto + 수집기)

```bash
# 1) MQTT 브로커 + FastAPI OpenAPI 서버 기동 (고정 포트 지정)
SV_API_HOST_PORT=8000 SV_BROKER_HOST_PORT=1883 docker compose up -d --build

# 2) 수집기를 대기(--idle) + 대상 제어 잠금(--require-target-id) 모드로 기동
#    (원격 제어 자체를 차단하고 상태 보고만 하려면 --disable-remote-control 사용)
"$HOME/build/sv-recorder/release/sv_recorder" \
  --config config/default_config.json --idle --require-target-id \
  --queue-mode spsc --status-batch-ms 50 \
  --out "$HOME/sv-data/live-run" --segment-sec 10 \
  --http-url http://127.0.0.1:8000/status \
  --mqtt-host 127.0.0.1 --mqtt-port 1883 &

# 3) REST API로 특정 수집기(target_collector_id) 지정 시작 / 상태 조회 / 중지 제어
curl -s http://127.0.0.1:8000/status | python3 -m json.tool
curl -s -X POST http://127.0.0.1:8000/control \
  -H 'Content-Type: application/json' \
  -d '{"command":"start","command_id":"demo-start-1","target_collector_id":"sv-01"}'
sleep 12
curl -s -X POST http://127.0.0.1:8000/control \
  -H 'Content-Type: application/json' \
  -d '{"command":"stop","command_id":"demo-stop-1","target_collector_id":"sv-01"}'

# 4) 스택 정리
docker compose down -v
```

---

## 2. 시뮬레이션 입력 동기화 검증 & 스모크 테스트

### 2.1 테스트 재현 방법

```bash
# [1] 테스트 샘플(L/H 1080p30 바코드 영상 + 센서 CSV) 및 Release 빌드 준비
bash tools/smoke_test.sh --prepare

# [2] 빠른 스모크 테스트 (Docker 불필요, 약 60초)
bash tools/smoke_test.sh --fast

# [3] 전체 E2E 스모크 테스트 (Docker Compose + API/Broker 장애 복구 + SIGKILL 포함, 약 3분)
bash tools/smoke_test.sh --full

# [4] 전체 Quality Gate (Release + shellcheck + clang-tidy + ASan+UBSan + Clang TSan 50회/100재시작 + Core-Only, 약 3분)
bash tools/gate.sh

# [5] 독립 검증기 자체의 반례 TDD (SPS 누락·전 채널 1프레임 밀림 등 22건)
python3 -m unittest tests/tools/test_verifiers.py -v
```

### 2.2 시뮬레이션 입력 동기화 검증 원리

단순히 마스터 타이머 시각을 전 채널에 복사하면 오차가 항상 0이 되어 검증이 무의미해집니다. 본 시스템은 다음 3중 검증 체계로 실제 동기화 정합성을 입증합니다.

1. **채널별 독립 게시 시각(`publish_ns`) 측정**: 각 캡처 스레드는 `ready_ns`(선변환 완료)와 분리해 목표 틱 도달 시 `steady_clock::now()`를 독립 샘플링하며, 조립기(`FrameSetAssembler`)는 마감(`target + period/2`) 안에 도착한 전 채널 표본의 `max(publish_ns) - min(publish_ns) <= 2,000,000 ns`를 판정합니다.
2. **바코드·색인·정답표 삼자 대조 (`tools/verify_run.py`)**: 모든 영상 프레임 좌상단 `(0,0)`에 `[0xB2 | ch(1B) | seq(4B BE) | epoch(1B) | CRC-8(1B)]` 64비트 바코드를 삽입합니다. 녹화 종료 후 독립 검증기가 `.h264`를 실제 `ffmpeg`로 엄격 디코딩하여 바코드 디코딩 결과, `frames.csv`, `sets.csv` 승인 열, 원본 정답표를 삼자 대조합니다.
3. **반례(Counterexample) TDD 22/22 PASS**: `ffprobe`가 종료 코드 0으로 통과시켜 버리는 `SPS` 제거 스트림이나, 채널 간 상호 비교만으로는 잡히지 않는 "전 채널 동시 1프레임 밀림" 같은 함정 7종을 실제 `ffmpeg`로 합성해 `verify_run.py`가 모두 `FAIL`로 차단함을 선행 검증했습니다.

### 2.3 스모크 테스트 검증 항목 및 실측 결과

최근 실행 리포트: [docs/reports/smoke/90fd0610000f-20261212T145241Z-198763/smoke_report.md](docs/reports/smoke/90fd0610000f-20261212T145241Z-198763/smoke_report.md) (**총 174초, `47 / 47 PASS`, `0 FAIL`, `0 WARN`**)

| 구분 | 검증 ID | 검증한 기능 및 확인 내용 | 결과 |
|---|---|---|---|
| **빌드·정적·새니타이저** | `gate.sh` | Release `243/243`, `shellcheck` clean, `clang-tidy` 0 경고, ASan+UBSan `243/243`, Clang TSan `195/195` + 동시성 반복·100회 재시작, `SV_CORE_ONLY` PASS | **PASS** |
| **CLI·설정·단위/통합** | `ST-01`–`03` | `--validate-only` 정상/오류 종료 코드(`--channels 17` 및 호환 불가 CUDA 조합 거부), 단위·통합 스위트, `server/tests` API 계약 테스트 `47/47`, 도구 테스트 `40/40` | **PASS** |
| **동기화·분할·단독 디코딩** | `ST-04`–`06` | 3ch·4ch 1080p 합성/파일 입력, 구간 분할(`segment_000~002`), 각 구간 첫 AU `SPS/PPS+IDR`, 오프셋 위반(`>2 ms`)·결손 틱의 세트 단위 드롭(`strict`) 및 생존 채널 보존(`preserve`) 검증 | **PASS** |
| **센서·백프레셔·정전 내구성** | `ST-07`–`09` | CSV malformed 행 복구 및 오프라인 경계 조인(`D-1/D/D+1`), 느린 인코더/디스크 백프레셔 시 채널 정렬 유지, 전 파일 `fdatasync`/디렉터리 `fsync` 및 쓰기·rename 실패 시 `.part` 비공개 보존 | **PASS** |
| **HTTP·MQTT·OpenAPI E2E** | `ST-10`–`14` | 최초 `404` → 기동 첫 `POST(H0)` 및 25초 주기(`H1`–`H3`), `POST /control` `start/stop` `202` + `target_collector_id` 라우팅·거부, 동일 `command_id` 멱등/`409` 충돌/`422` 스키마 거부, 역순 `POST /status` `200` 유지, API 다운(`T_recover 23.681 s`) 및 브로커 재시작(`T_recover 3.966 s`) 자동 복구 | **PASS** |
| **크래시·LWT·정상 종료** | `ST-15`–`16` | `SIGKILL` 직후 브로커 LWT `video/availability` `retained offline` 확인, 재기동 시 잔여 `.part` `incomplete_segments` 집계 보고, `SIGTERM` 정상 드레인 및 종료 코드 0 확인 | **PASS** |

---

## 3. GTest 기반 단위·통합 테스트 & Living Documentation

### 3.1 테스트 재현 방법

```bash
# [1] CTest로 전체 단위·통합 243개 케이스 실행 (Release)
ctest --preset release --output-on-failure

# [2] 특정 GTest 바이너리만 필터 실행 (동기화·LSP·GMock·Pool A/B·Lock-Free SPSC A/B·하드닝 정책)
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_sync_and_assembler" \
  --gtest_filter='FrameSetAssembler.*:SyncMonitor.*'
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_recording_policy"
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_frame_payload_and_pool_bench"
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_spsc_and_batch_bench"
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_lsp_contracts"
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_gmock_interactions"

# [3] Release + ASan+UBSan + Clang TSan 전체 실행 및 Living Documentation 자동 재생성
ASAN_OPTIONS=detect_leaks=0:abort_on_error=1 bash tools/run_gtest_docs.sh --variants release,asan-ubsan,tsan --strict

# [4] 개발 중 빠른 Red-Green-Refactor TDD 루프 실행
bash tools/tdd_loop.sh --preset release --filter 'FrameSetAssembler.*'
```

### 3.2 빌드 변형별 GTest 실행 결과

| 빌드 변형 | 컴파일러 | 테스트 바이너리 | 케이스 | PASS | FAIL | SKIP | 판정 |
|---|---|---:|---:|---:|---:|---:|---|
| **Release** | GCC 11.4.0 | 20 | 243 | **242** *(로컬 브로커 기동 시 243)* | 0 | 1 | **GREEN** |
| **ASan + UBSan** | GCC 11.4.0 | 20 | 243 | **243** *(LSan 230건 활성, GPU/GLib 13건 분리 검증)* | 0 | 0 | **GREEN** |
| **Clang TSan** (`SV_CORE_ONLY`) | Clang 14.0.0 | 14 | 195 | **195** | 0 | 0 | **GREEN** |

- **요구사항 커버리지**: `REQ-3.1`–`REQ-3.7` **7 / 7 COVERED**
- **불변식 커버리지**: `INV-1`–`INV-7` **7 / 7 COVERED**
- **서버 / 도구 테스트**: FastAPI 계약 테스트 **`47 / 47 PASS`**, 검증기·문서 생성기 테스트 **`40 / 40 PASS`**
- 243개 전체 케이스의 Given/When/Then 명세, 요구사항 추적표(RTM), 실측 메트릭은 GoogleTest `--gtest_output=json` + `RecordProperty(SV_SPEC / SV_METRIC)`로부터 자동 생성된 [docs/TEST_SPECIFICATION.md](docs/TEST_SPECIFICATION.md) 및 [docs/reports/gtest/gtest_summary.json](docs/reports/gtest/gtest_summary.json)에서 확인할 수 있습니다.

### 3.3 GTest 네이티브 실행 출력 발췌 (LSP 계약 · GMock · 동기화 경계)

`TYPED_TEST_SUITE`(인터페이스 LSP 계약 14건), `StrictMock`+`InSequence`(상호작용 순서·예외 격리 5건), `TEST_P`(13종 장애 주입 매트릭스·큐 깊이·저장 경계 실패)를 포함한 실제 GTest 실행 출력입니다.

```text
[==========] Running 14 tests from 5 test suites.
[----------] 4 tests from VideoSourceContract/FakeVideoSource
[       OK ] VideoSourceContract/FakeVideoSource.TraitsAreValidAndStable (0 ms)
[       OK ] VideoSourceContract/FakeVideoSource.SuccessfulReadYieldsFullI420FrameForTheRequestedTick (0 ms)
[       OK ] VideoSourceContract/FakeVideoSource.RequestStopIsIdempotentAndReadNeverBlocks (0 ms)
[       OK ] VideoSourceContract/FakeVideoSource.PoolExhaustionYieldsMissingWithoutBlocking (0 ms)
[----------] 4 tests from VideoSourceContract/SyntheticVideoSource
[       OK ] VideoSourceContract/SyntheticVideoSource.TraitsAreValidAndStable (0 ms)
[       OK ] VideoSourceContract/SyntheticVideoSource.SuccessfulReadYieldsFullI420FrameForTheRequestedTick (0 ms)
[       OK ] VideoSourceContract/SyntheticVideoSource.RequestStopIsIdempotentAndReadNeverBlocks (0 ms)
[       OK ] VideoSourceContract/SyntheticVideoSource.PoolExhaustionYieldsMissingWithoutBlocking (0 ms)
[----------] 2 tests from SensorSourceContract/FakeSensorSource
[----------] 2 tests from SensorSourceContract/CsvSensorSource
[----------] 2 tests from SensorSourceContract/SimulatedSensorSource
[==========] 14 tests from 5 test suites ran. (4 ms total)
[  PASSED  ] 14 tests.

[==========] Running 5 tests from 4 test suites.
[       OK ] GMockSessionInteraction.CleanShutdownOrdersEncodeFlushEndOfStreamThenFinish (68 ms)
[       OK ] GMockStatusReporterInteraction.BootReportAbsoluteGridAndFloorSurviveFailures (1 ms)
[       OK ] GMockControllerInteraction.RedeliveredStartIsDeduplicatedAndFactoryRunsOnce (1 ms)
[       OK ] Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/EncoderThrows (4 ms)
[       OK ] Stages/GMockSessionFailure.FailureAbortsSinkAndNeverFinishes/SourceThrows (8 ms)
[==========] 5 tests from 4 test suites ran. (84 ms total)
[  PASSED  ] 5 tests.
```

---

## 4. 4채널 멀티코덱 성능 테스트 및 채택 근거

### 4.1 벤치마크 재현 방법

```bash
# [1] 샘플 및 Release 바이너리 준비 (최초 1회)
bash tools/smoke_test.sh --prepare

# [2] 빠른 멀티코덱·부하·소크 벤치마크 (약 4분, 15개 런 + perf_report.md 자동 생성)
bash tools/bench_suite.sh --profile quick

# [3] 4단 Zero-Copy 백엔드 · 16채널/4K 스케일링 비교 벤치마크 (OpenCV / FFmpeg CPU / GStreamer / CUDA NVDEC→NVENC)
bash tools/zero_copy_bench.sh --profile full --report docs/reports/zero_copy_bench_report.md
bash tools/zero_copy_bench.sh --compare-spsc --backend ffmpeg_x264 --report docs/reports/spsc_16ch_report.md

# [4] (선택) 전체 Must 벤치마크 (3회 반복 중앙값 + 3×20/3×30/4×20/4×30 전 매트릭스 + 30분 소크, 약 2시간 무인 실행)
bash tools/bench_suite.sh --profile must

# [5] (선택) 오프라인 x264 vs x265 화질/속도/레이트 컨트롤 단독 실행
bash tools/offline_codec_bench.sh --out "$HOME/sv-data/bench/offline"
```

### 4.2 수행한 성능 테스트와 실측 결과

전체 원시 데이터 요약 및 위협 요인: [docs/reports/perf_report.md](docs/reports/perf_report.md) (`--profile quick`, **15 / 15 runs `verify_run.py PASS`, `0 INVALID`**)

#### (1) 사전 등록 M4 목표 검증 (4채널 × 1080p × 30 fps, 고엔트로피 H 콘텐츠, `libx264`)
사전 등록 목표: 채널당 `written_fps >= 29.9`, `dropped_overload == 0`, `sync_success_rate >= 0.99`, `p99 <= 1.0 ms`.

| 입력 모드 | `written_fps` (최저 채널) | `dropped_overload` | `sync_success_rate` | `p99` 오프셋 | CPU 사용량 | 목표 달성 |
|---|---:|---:|---:|---:|---:|---|
| **File (`--loop`, 디코딩·`fdatasync` 포함)** | **30.000 fps** | **0** | **1.000000** | **0.2639 ms** | 2.801 cores (`23.34 core ms/f`) | **달성** |
| **Preloaded (순수 파이프라인)** | **30.000 fps** | **0** | **1.000000** | **0.2178 ms** | 1.521 cores (`19.01 core ms/f`) | **달성** |

#### (2) 코덱·포맷·레이트 컨트롤 다면 비교 (BM-A)

| 비교 실험 | 조건 | 주요 실측 결과 |
|---|---|---|
| **실시간 파이프라인 Raw `YUV420p` vs `libx264`** | 4ch 1080p30 L, 2 s 워밍업 + 10 s 측정 (`fdatasync` 포함) | Raw: **`4.12 GB`** (`221.29 MB/s`, `27.100 fps`) vs `libx264`: **`428 KB`** (`30.000 fps`, 용량 **약 9,600× 절감**) |
| **오프라인 4채널 동시 인코딩 `x264` vs `x265`** | `ffmpeg` 순수 코덱, 1080p L/H 콘텐츠 | `x264`: **`4067.8 fps (L)` / `2412.1 fps (H)`** vs `x265`: `661.2 fps (L)` / `184.3 fps (H)` (`x264`가 고엔트로피 기준 **13.1× 빠름**). L 콘텐츠 동일 SSIM-Y 기준 `x265`가 `18.76%` 비트레이트 절감 |
| **레이트 컨트롤 용량 예측성 (`x264` H 콘텐츠)** | `CRF 23` vs `ABR 6M` vs `ABR 6M + VBV (6M/12M)` | `CRF 23`: `24.1 Mbps` (IDR 피크 `183 KB`), `ABR 6M`: `6.6 Mbps` (IDR 피크 `248 KB`), **`VBV 6M/12M`**: `6.98 Mbps` (**IDR 피크 `78 KB`로 3× 억제**, 1초 창 변동계수 CV `0.265 → 0.206`) |

#### (3) vCPU 제한 · 소크 안정성 · 벤치마크 기반 실측 최적화 (`9a3de1f` · `ab14604`)

- **2 vCPU 과부하 스트레스 (`taskset -c 0,2`)**: `22.700 fps`로 저하되나 **`verify_run.py PASS`** — 극한 자원 부족에서도 채널 정합성과 구간 단독 디코딩 무결성이 깨지지 않음을 확인.
- **소크 테스트 중 발견한 루프 병목 최적화 (`FileVideoSource`)**: 최초 60초 소크(`E-soak-mini`)에서 10초 루프 경계마다 `cv::VideoCapture::open()`이 4채널×16스레드(64개 FFmpeg 디코더 스레드)를 재생성하며 2프레임 드롭(`29.800 fps`)과 RSS 상승(`+1236 MiB/10m`)을 유발함을 발견했습니다. `cv::CAP_PROP_POS_FRAMES=0` 시크 우선(비지원 컨테이너 폴백) 및 후속 상용 하드닝(`fs::space()` 캐싱·`SyncMonitor` O(1) 히스토그램)까지 적용한 결과:
  - M4 File 입력: **`29.800 fps → 30.000 fps`**, `sync_rate` `0.9933 → 1.0000`, CPU **`3.179 → 2.801 cores` (-11.9%)** (전 파일 `fdatasync` + 디렉터리 `fsync` 활성 상태)
  - 60초 소크: FD `14` 고정, 스레드 `91` 고정, 전 구간 `verify_run.py PASS`.

### 4.3 4단 Zero-Copy 백엔드 · 16채널/4K 스케일링 & 마이크로벤치마크 비교 평가

상용 하드닝(전 파일 `fdatasync`/디렉터리 `fsync`, `fs::space()` 캐싱, `SyncMonitor` O(1) 고정 히스토그램, 실시간 기상 동기화 보강) 적용 후 **최종 바이너리로 재측정한 20런 실측 리포트**: [docs/reports/zero_copy_bench_report.md](docs/reports/zero_copy_bench_report.md) (RTX 4080 SUPER / WSL2 `Ubuntu-22.04`).

#### (1) OpenCV vs `libavcodec`(Zero-BGR) vs `GStreamer` vs `CUDA NVDEC→NVENC`(GPU Zero-Copy)

| 규모 | 백엔드 | 검증 | FPS/ch | p99 ms | CPU 코어 | Peak RSS | 스레드 수 |
|---|---|---|---:|---:|---:|---:|---:|
| **4ch 1080p30** | `opencv_x264` *(기준선)* | PASS | 30.0 | 0.22 | 2.59 | 855 MiB | 76 |
| | `ffmpeg_x264` *(CPU Zero-BGR)* | PASS | 30.0 | 0.25 | **1.95 (-25%)** | **321 MiB (-63%)** | **12 (-84%)** |
| | `gstreamer_x264` *(I420 appsink)* | PASS | 30.0 | 0.23 | 2.11 (-18%) | 427 MiB (-50%) | 26 |
| | `cuda_h264_nvenc` *(GPU Zero-Copy)* | PASS | 29.5 | 0.22 | **0.26 (-90%)** | **228 MiB (-73%)** | 16 |
| | `cuda_hevc_nvenc` *(GPU Zero-Copy)* | PASS | 29.5 | **0.20** | **0.24 (-91%)** | **230 MiB (-73%)** | 16 |
| **8ch 1080p30** | `opencv_x264` | PASS | 29.9 | 0.36 | 6.12 | 1,639 MiB | 148 |
| | `ffmpeg_x264` | PASS | **30.0** | 0.36 | **4.51 (-26%)** | **573 MiB (-65%)** | **20 (-86%)** |
| | `gstreamer_x264` | PASS | **30.0** | 0.36 | 4.95 (-19%) | 773 MiB (-53%) | 45 |
| | `cuda_hevc_nvenc` | PASS | 28.3 | **0.31** | **0.48 (-92%)** | **282 MiB (-83%)** | 24 |
| **16ch 1080p30** | `opencv_x264` | WARN | **19.7 (붕괴)** | **4.68** | 10.25 | **3,199 MiB** | **292** |
| | `ffmpeg_x264` *(3회 중앙값)* | WARN | 26.9 | **0.74** | 10.37 | **1,076 MiB (-66%)** | **36 (-88%)** |
| | `gstreamer_x264` *(3회 중앙값)* | WARN | **28.3 (+44%)** | 4.53 | **10.34** | 1,462 MiB (-54%) | 86 |
| | `cuda_h264/hevc_nvenc` | FAIL | — | — | — | — | *(RTX 소비자용 동시 NVENC 12세션 하드웨어 상한 도달)* |
| **4ch 4K30** | `opencv_x264` | WARN | **27.5 (드롭)** | 2.03 | 7.44 | **2,611 MiB** | 76 |
| | `ffmpeg_x264` | **PASS** | **30.0** | **0.24 (-88%)** | **3.69 (-50%)** | **931 MiB (-64%)** | **12 (-84%)** |
| | `gstreamer_x264` | **PASS** | **30.0** | **0.24 (-88%)** | 4.97 (-33%) | 1,240 MiB (-53%) | 26 |
| | `cuda_h264_nvenc` | **PASS** | **29.3** | **0.22 (-89%)** | **0.31 (-95.9%)** | **271 MiB (-90%)** | 16 |
| | `cuda_hevc_nvenc` | **PASS** | **29.4** | **0.20 (-90%)** | **0.32 (-95.7%)** | **270 MiB (-90%)** | 16 |

#### (2) 16채널 FHD 3회 반복 중앙값 트레이드오프 (`ffmpeg_x264` vs `gstreamer_x264`)

16채널 CPU 포화 구간에서 1회 측정 편차를 배제하기 위해 3회 반복 실측한 결과, 두 CPU Zero-BGR 백엔드 사이에 명확한 구조적 트레이드오프가 확인되었습니다.

| 백엔드 (16ch FHD, 3회 반복) | 실효 FPS 중앙값 `[raw]` | `missing` 중앙값 `[raw]` | `offset (>2 ms)` 중앙값 `[raw]` | `p99` 중앙값 | CPU 코어 | Peak RSS |
|---|---:|---:|---:|---:|---:|---:|
| **`ffmpeg_x264`** *(동기 디코딩)* | 26.90 `[26.3, 27.3, 26.9]` | **30** `[30, 27, 30]` | **0** `[7, 0, 0]` | **0.741 ms** | 10.37 | **1,076 MiB** |
| **`gstreamer_x264`** *(비동기 `appsink` 4장 버퍼링)* | **28.30** `[28.3, 28.3, 27.1]` | **0** `[0, 1, 0]` | 17 `[17, 16, 29]` | 4.527 ms | **10.34** | 1,462 MiB |

- **트레이드오프 해석**:
  - `ffmpeg_x264`는 메모리(-385 MiB)·스레드(-50개)·`offset` 지터(0건, `p99 0.74 ms`)가 가장 우수하지만, 캡처 스레드 내 동기 디코딩 구조상 16채널 순간 포화 시 **프레임 자체를 제때 준비하지 못하는 `missing`이 매 실행 27–30건** 발생합니다.
  - `gstreamer_x264`는 내부 `appsink(max-buffers=4)` 비동기 프리페치로 메모리(+385 MiB)·스레드(+50개)와 포화 시 `offset` 지터가 늘어나는 대신, **`missing`을 0건(실효 28.3 fps)**으로 억제하고 향후 Jetson/차량 보드에서 `nvarguscamerasrc`/`nvv4l2*` 플러그인 교체만으로 HW Zero-Copy 전환이 가능합니다.
- **채택 결론**: 데이터 수집 시스템에서는 프레임 공급 자체가 끊기는 `missing`이 가장 치명적인 취약점이므로, **CPU 다채널 기본 입력 파이프라인으로 `GStreamer` (`I420 appsink`)를 채택**(위 메모리·스레드·포화 지터 트레이드오프를 인지하고 운영), **GPU 가용 환경(4K·고채널)에서는 `CUDA NVDEC→NVENC` GPU Zero-Copy를 채택**했습니다. *(WSL2 기본 커널에 `/dev/video*`·`/dev/dma_heap`·`vivid` 모듈이 없어 `V4L2 DMABUF` 실측은 네이티브 Linux/Jetson 영역으로 분리하되, 코어 `HwFrameHandle`에 `FrameMemoryKind::DmaBuf` 계약을 동일 구조로 구현·단위 테스트 완료했습니다.)*

#### (3) GTest A/B 마이크로벤치마크 (`BufferPool` · Lock-Free SPSC · 배치 상태 집계)

| 비교 실험 (GTest 실측) | 대조군 (기존) | 개선안 | 실측 개선 효과 |
|---|---|---|---|
| **1080p I420 메모리 할당 (`sv_unit_frame_payload_and_pool_bench`)** | 매 프레임 `std::vector(3.11 MB)` 동적 할당 | 고정 슬롯 **`BufferPool`** 재사용 | 총 시간 **`6.10 → 0.60 ms` (10.1×)**, **p99 `983.5 → 5.3 us` (185×)**, Minor Page Fault **`1,519 → 0`** |
| **16ch 팬아웃 큐 지터 (`sv_unit_spsc_and_batch_bench`, 5회 중앙값)** | 단일 뮤텍스 `EncodeFanout` | 채널별 **`Lock-Free SPSC RingBuffer`** (`alignas(64)`) | `p50` `279.7 → 255.6 us`, **`p99` `373.6 → 331.9 us` (-11.2%)**, 처리량 `3,498 → 3,777 sets/s` (+8.0%), Clang TSan 레이스 0건 |
| **16ch 상태 집계 (`sv_unit_spsc_and_batch_bench`, 5회 중앙값)** | 프레임당 `StatusBoard` 뮤텍스 락 | `std::atomic` 카운터 + **50 ms 배치 플러시** | 총 시간 **`1,703.7 → 365.3 us` (4.76×)**, 보드 락 **`32,000 → 667회` (97.9% 감소)** |

### 4.4 성능 테스트 기반 최종 채택 구성

| 설계 항목 | 채택안 | 채택 근거 (실측 기반) |
|---|---|---|
| **입력 파이프라인 (CPU 다채널 / GPU)** | **CPU 다채널: `GStreamer` (`I420 appsink`) / GPU: `CUDA NVDEC→NVENC`** | 16ch FHD 3회 중앙값 기준 `GStreamer`가 `missing = 0건`(vs `FFmpeg` 30건, `OpenCV` 19.7 fps 붕괴)으로 프레임 공급 단절을 차단하고 Jetson/HW 플러그인 전환성이 뛰어남. GPU 환경(4ch 4K30)에서는 `CUDA NVDEC→NVENC`가 CPU **95.9%(`7.44 → 0.31 cores`)**, RSS **90%(`2,611 → 270 MiB`)** 절감 |
| **실시간 저장 코덱** | **CPU: `libx264` (`ultrafast`, `zerolatency`, Annex-B, `x264_threads=1`/ch) / GPU: `h264_nvenc`·`hevc_nvenc`** | Raw `YUV420p`는 4채널 기준 220+ MB/s 대역폭이 필요해 장시간 녹화 불가, CPU `libx265`는 4코어 포화(184 fps). `libx264`는 정전 내구성 `fdatasync` 포함 2.80코어로 4ch 30fps 달성 |
| **레이트 컨트롤 전략** | **기본 `CRF 23` + 상용 배포 시 `ABR + VBV` 권장** | 검증·품질 기준은 `CRF 23`이 단순하며, 고정 디스크 용량·전송 대역폭 보장이 필요한 차량 배포 환경에서는 `VBV`가 IDR 스파이크를 3배 줄여 가장 예측 가능함 |
| **프레임 버퍼·동기·내구성** | **고정 `BufferPool` + `Lock-Free SPSC` + `atomic` 배치 + 전 파일 `fdatasync`/디렉터리 `fsync`** | `BufferPool`이 p99 할당 지연을 185배(`983.5 → 5.3 us`)·page fault를 0으로 줄이고, `SyncMonitor` O(1) 고정 히스토그램(155 KiB)과 `fs::space()` 캐싱(10× syscall 절감)으로 정전 내구성 `fsync`를 켠 상태에서도 4ch CPU를 5% 추가 절감 |
| **파일 루프 재생** | **`CAP_PROP_POS_FRAMES=0` 시크 우선 + `open()` 폴백** | FFmpeg 디코더 스레드풀 재생성 스톨(약 20 ms → 약 7 ms)과 glibc 아레나 단편화를 제거해 4ch 30fps 무손실 달성 |

---

## 5. 저장소 구조 및 제출 문서 안내

```text
.
├── README.md                          # 빌드/실행, 스모크·GTest·4단 Zero-Copy 성능 테스트 요약 및 재현 가이드
├── docs/
│   ├── design.md                      # 시스템 설계 문서 (아키텍처, 동시성, 패턴/RAII, ADR 1–8, FMEA, 상용화 로드맵)
│   ├── CONTRACTS.md                   # C++ API, CLI, 디스크 스키마, REST/MQTT 권위 계약서
│   ├── TEST_SPECIFICATION.md          # GTest Living Documentation (243건 자동 생성 명세서)
│   └── reports/
│       ├── perf_report.md             # 4채널 멀티코덱·레이트 컨트롤·안정성 벤치마크 리포트
│       ├── zero_copy_bench_report.md  # 4단 Zero-Copy · 4ch/8ch/16ch FHD & 4ch 4K 비교 리포트
│       ├── spsc_16ch_report.md        # 16채널 Lock-Free SPSC vs Mutex 비교 리포트
│       ├── gtest/gtest_summary.json   # GTest 변형별 기계 판독 요약 JSON
│       └── smoke/.../smoke_report.md  # Full E2E Smoke 47/47 PASS 실행 리포트
├── include/sv/                        # C++17 공개 헤더 (25개, HwFrameHandle · SpscRingBuffer 포함)
├── src/
│   ├── core/                          # sv_core (표준 라이브러리 전용 파이프라인·SPSC·O(1) SyncMonitor·fdatasync 저장·제어)
│   ├── media/                         # sv_media (GStreamer, FFmpeg CPU, CUDA NVDEC/NVENC, OpenCV, libx264) + sv_bench
│   ├── net/                           # sv_net (libcurl, libmosquitto 대상 격리 제어, JSON 직렬화)
│   └── app/                           # sv_recorder CLI(1–16ch, 멀티 백엔드, 정책 플래그) 및 Factory 조립
├── server/                            # FastAPI OpenAPI 서버, SQLite 저장소, MQTT 브리지(target 라우팅), 계약 테스트(47건)
├── tests/
│   ├── unit/                          # GTest 단위 테스트 12개 바이너리 (LSP, GMock, Pool/SPSC A/B, 정책·하드닝 포함)
│   ├── integration/                   # GTest 통합 테스트 7개 바이너리 (GStreamer, FFmpeg, CUDA/NVENC, x264, Net, Bench)
│   ├── e2e/                           # Docker Compose E2E 타임라인 테스트
│   └── tools/                         # 독립 검증기 및 Living Docs 생성기 단위 테스트 (40건)
├── tools/                             # gate.sh, smoke_test.sh, bench_suite.sh, zero_copy_bench.sh, verify_run.py 등
├── compose.yaml                       # Mosquitto + FastAPI Docker Compose 정의
└── config/default_config.json         # 기본 수집기 설정
```
