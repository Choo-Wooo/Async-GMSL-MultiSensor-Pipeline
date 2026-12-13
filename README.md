# Async-GMSL-MultiSensor-Pipeline (`sv_recorder`)

![GTest: 242/243 PASS (1 SKIP, 0 FAIL)](https://img.shields.io/badge/GTest-242%2F243%20PASS%20%7C%200%20FAIL-brightgreen)
![Smoke E2E: 47/47 PASS](https://img.shields.io/badge/Smoke%20E2E-47%2F47%20PASS-brightgreen)
![4ch FHD30 M4: 29.9 fps | max 0.265ms | 869 MiB](https://img.shields.io/badge/4ch%20FHD30%20M4-29.9%20fps%20%7C%20max%200.265ms%20%7C%20869%20MiB-blue)
![4ch 4K30 CUDA HEVC: 0.32 cores | p99 0.23ms](https://img.shields.io/badge/4ch%204K30%20CUDA%20HEVC-0.32%20cores%20%7C%20p99%200.23ms-brightgreen)

물리적 GMSL 보드 없이 **과제 검증 범위인 3–4채널 1920×1080 (20–30 fps) 영상**과 **센서(온도·습도·가속도) 데이터**를 비동기 멀티스레드 파이프라인으로 수집·동기화(`<= 2 ms`)·인코딩(`libx264`)·원자적 구간 분할 저장하고, HTTP/MQTT 및 Dockerized FastAPI OpenAPI 서버와 연동하는 C++17 시스템입니다. 상용화 확장성 검증을 위해 구현은 **1–16채널 FHD/4K**, 4단 입력 백엔드(`OpenCV` / `FFmpeg CPU` / `GStreamer` / `CUDA NVDEC→NVENC`), 선택형 `Lock-Free SPSC` 팬아웃, `preserve` 부분 보존 정책, 대상 격리 원격 제어(`target_collector_id`), 전 파일 `fdatasync`·디렉터리 `fsync`까지 확장했습니다 *(16채널 FHD는 CPU 포화로 전 CPU 백엔드 `WARN`)*.

> [!TIP]
> **평가자 빠른 경로 (원클릭 전체 검증)**
> ```bash
> bash tools/smoke_test.sh
> ```
> 준비가 안 되어 있으면 Release 빌드·샘플 생성·Docker 이미지를 자동 준비한 뒤 Fast + Full Compose E2E(47개 항목, 약 3분)를 실행합니다. 완료 후 `docs/reports/smoke/<commit>-<run>/smoke_report.md`에서 결과를 확인하고, 관제 API 스펙은 [server/openapi.json](server/openapi.json) 또는 Compose 기동 후 `http://127.0.0.1:8000/docs`에서 확인할 수 있습니다.

### 주요 제출 문서 및 실측 리포트

- **시스템 설계 문서**: [docs/design.md](docs/design.md) *(클래스 다이어그램, 데이터·제어·종료 시퀀스 3종, 아키텍처, 스레드·동기화·저장 설계, C++17·RAII, ADR 1–8, FMEA, 상용화 로드맵)*
- **인터페이스·스키마 계약서**: [docs/CONTRACTS.md](docs/CONTRACTS.md)
- **GTest Living Documentation (243건 자동 생성 명세서)**: [docs/TEST_SPECIFICATION.md](docs/TEST_SPECIFICATION.md) · [gtest_summary.json](docs/reports/gtest/gtest_summary.json) *(clean HEAD `f5468e1`)*
- **Full E2E 스모크 리포트 (47/47 PASS)**: [docs/reports/smoke/88a56280d44c-20261213T142807Z-933/smoke_report.md](docs/reports/smoke/88a56280d44c-20261213T142807Z-933/smoke_report.md) *(clean HEAD `88a5628`, 증거 41건 해시 검증 완료)*
- **4채널 멀티코덱 성능 리포트**: [docs/reports/perf_report.md](docs/reports/perf_report.md) *(clean HEAD `88a5628`)*
- **4단 Zero-Copy · 16채널/4K 스케일링 및 큐 비교 리포트**: [zero_copy_bench_report.md](docs/reports/zero_copy_bench_report.md) · [gst_vs_ffmpeg_16ch_3run.md](docs/reports/gst_vs_ffmpeg_16ch_3run.md) · [spsc_16ch_report.md](docs/reports/spsc_16ch_report.md) *(clean HEAD `88a5628`)*

---

## 목차

1. [빌드 및 실행 예시](#1-빌드-및-실행-예시)
2. [시뮬레이션 입력 동기화 검증 & 스모크 테스트](#2-시뮬레이션-입력-동기화-검증--스모크-테스트)
3. [GTest 기반 단위·통합 테스트 & Living Documentation](#3-gtest-기반-단위통합-테스트--living-documentation)
4. [성능 테스트, 백엔드 스케일링 및 채택 근거](#4-성능-테스트-백엔드-스케일링-및-채택-근거)
5. [저장소 구조 및 제출 문서 안내](#5-저장소-구조-및-제출-문서-안내)

---

## 1. 빌드 및 실행 예시

권장 환경은 네이티브 **Ubuntu 22.04 LTS**이며, 본 저장소의 모든 기준 측정은 Windows 11 위 **WSL2 `Ubuntu-22.04`**에서 수행했습니다. CMake 프리셋 기본 빌드 경로는 `$HOME/build/sv-recorder/<preset>`(Linux ext4), 데이터 경로는 `${SV_DATA_ROOT:-$HOME/sv-data}`(Linux ext4)입니다. 스모크·게이트·벤치마크 스크립트는 9P/DrvFS 경로를 차단하고 Linux ext4를 요구합니다.

| 측정 환경 항목 | 기준 머신 사양 |
|---|---|
| OS / 커널 | Ubuntu 22.04.4 LTS on WSL2 (`Linux 6.18.58.1-microsoft-standard-WSL2 x86_64`) |
| CPU / 메모리 | AMD Ryzen 7 9800X3D (8코어 / 16 vCPU, L3 96 MiB) · WSL 게스트 RAM 15.2 GiB |
| GPU / 드라이버 *(선택)* | NVIDIA GeForce RTX 4080 SUPER (16 GiB) · Driver `610.88` (CUDA on WSL) |
| 컴파일러 / 미디어 | GCC 11.4.0, Clang 14.0.0, CMake 3.22.1, FFmpeg 4.4.2 |

> [!NOTE]
> 기준 머신은 고성능 CPU이므로 평가 장비가 더 느리면 4채널 30 fps 여유가 줄어들 수 있습니다. 저자원 환경 동작은 §4.2의 `BM-D 2 vCPU 제한` 결과를 참조하세요. GPU가 없는 CPU 전용 환경에서도 예제 1–2, 스모크 테스트, GTest 전체(CUDA 5건은 자동 `SKIP`)를 그대로 실행할 수 있습니다.

### 1.1 의존 패키지 및 Python 가상환경 준비 (Ubuntu 22.04)

```bash
# 1) C++17 빌드·미디어·네트워크·검증 도구 설치
#    (FFmpeg·GStreamer 개발 패키지는 선택 백엔드용, 미설치 시 OpenCV+x264로 빌드 가능)
sudo apt-get update && sudo apt-get install -y \
  build-essential clang-14 clang-tidy-14 cmake ninja-build pkg-config curl \
  libopencv-dev libx264-dev libx265-dev libavformat-dev libavcodec-dev libavutil-dev \
  libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-plugins-good gstreamer1.0-libav \
  libcurl4-openssl-dev libmosquitto-dev nlohmann-json3-dev libgtest-dev libgmock-dev \
  ffmpeg mosquitto-clients shellcheck stress-ng python3-venv python3-pip

# 2) clang++ / clang-tidy 기본 명령 확인 (TSan 프리셋·gate.sh가 버전 접미사 없는 이름을 사용)
command -v clang++ clang-tidy || echo "필요 시 clang-14/clang-tidy-14 심볼릭 링크를 구성하세요."

# 3) FastAPI 서버·계약 테스트용 Python 가상환경 생성 (smoke_test.sh가 자동 인식)
python3 -m venv "$HOME/.venvs/sv-recorder"
"$HOME/.venvs/sv-recorder/bin/python" -m pip install -r server/requirements.txt

# 4) Docker Engine + Compose v2 플러그인 확인 (Full E2E·§1.5 관제 시연에 필요)
docker compose version
```

### 1.2 CMake Preset 빌드

```bash
# 1) Release 빌드 (수집기 + 단위 13개 + 통합 7개 테스트 바이너리)
cmake --preset release
cmake --build --preset release --parallel 8

# 2) ASan + UBSan 빌드 (메모리·UB 검증)
cmake --preset asan-ubsan
cmake --build --preset asan-ubsan --parallel 8

# 3) Clang 14 TSan 빌드 (SV_CORE_ONLY 동시성 검증; WSL2에서는 ASLR 회피를 위해 setarch -R 권장)
cmake --preset tsan
setarch "$(uname -m)" -R cmake --build --preset tsan --parallel 8
```

### 1.3 테스트 샘플 준비 (예제 2–3 실행 전 1회)

저장소에는 경량 CSV 샘플([samples/sensor_sample.csv](samples/sensor_sample.csv), [samples/sensor_malformed.csv](samples/sensor_malformed.csv))만 포함하며, 대용량 바코드 영상은 아래 명령으로 재현 생성합니다.

```bash
DATA="${SV_DATA_ROOT:-$HOME/sv-data}"

# [A] 1080p30 4채널 L/H 바코드 샘플(MP4/AVI) + ground_truth.csv 생성 (예제 2 및 벤치마크용)
bash tools/gen_samples.sh

# [B] (선택, GPU 예제 3용) 4K30 테스트 패턴 입력 1개 생성 (기존 파일은 덮어쓰지 않음)
mkdir -p "$DATA/samples/4K"
ffmpeg -n -v error -f lavfi -i 'testsrc2=size=3840x2160:rate=30' \
  -frames:v 300 -c:v libx264 -threads 1 -preset ultrafast -pix_fmt yuv420p \
  "$DATA/samples/4K/channel_0.mp4"
```

### 1.4 수집기 로컬 단독 실행 (Docker·GPU 불필요 기본 경로 + 백엔드 확장 예시)

```bash
RECORDER="$HOME/build/sv-recorder/release/sv_recorder"
DATA="${SV_DATA_ROOT:-$HOME/sv-data}"

# [예제 1] CPU 기본 빠른 검증 (합성 4채널 바코드 + CSV 센서, 10초 × 5초 분할)
#          반복 실행해도 충돌하지 않도록 매번 고유 출력 디렉터리 생성
mkdir -p "$DATA/quickstart"
OUT="$(mktemp -d "$DATA/quickstart/check.XXXXXX")"
"$RECORDER" --no-network --out "$OUT" \
  --channels 4 --width 1920 --height 1080 --fps 30 \
  --segment-sec 5 --max-sets 300 --codec x264 \
  --sensor-csv samples/sensor_sample.csv

# 독립 검증기로 Annex-B(SPS/PPS+IDR), 바코드, frames/sets/sensors CSV, manifest 일괄 검증
python3 tools/verify_run.py "$OUT"/run_* --segment-sec 5 --json-out "$OUT/verify.json"

# [예제 2] CPU Zero-BGR 다채널 입력 (FFmpeg CPU 또는 GStreamer + 원본 정답표 삼자 대조)
#          기본 큐는 mutex + 50 ms 배치 집계. 결손 억제가 필요하면 --source-mode gstreamer로 전환
OUT2="$(mktemp -d "$DATA/quickstart/cpu-zero-bgr.XXXXXX")"
"$RECORDER" --no-network \
  --source-mode ffmpeg --codec x264 --decoder-threads 1 \
  --out "$OUT2" --channels 4 --width 1920 --height 1080 --fps 30 \
  --segment-sec 10 --max-sets 300 --loop \
  --input "$DATA/samples/H/channel_0.mp4" \
  --input "$DATA/samples/H/channel_1.mp4" \
  --input "$DATA/samples/H/channel_2.mp4" \
  --input "$DATA/samples/H/channel_3.mp4"

python3 tools/verify_run.py "$OUT2"/run_* --segment-sec 10 \
  --ground-truth "$DATA/samples/H/ground_truth.csv" --gt-wrap

# [예제 3] (선택, NVIDIA GPU + CUDA on WSL/Linux 필수) GPU 4K30 Zero-Copy (NVDEC -> HEVC NVENC)
#          4K testsrc2 단일 파일을 4채널이 공유하는 부하 시연. 1채널 단절 시 생존 채널 보존은 --drop-policy preserve
OUT3="$(mktemp -d "$DATA/quickstart/cuda-4k.XXXXXX")"
"$RECORDER" --no-network \
  --source-mode cuda --codec hevc_nvenc \
  --out "$OUT3" --channels 4 --width 3840 --height 2160 --fps 30 \
  --segment-sec 10 --max-sets 300 --loop \
  --input "$DATA/samples/4K/channel_0.mp4" \
  --input "$DATA/samples/4K/channel_0.mp4" \
  --input "$DATA/samples/4K/channel_0.mp4" \
  --input "$DATA/samples/4K/channel_0.mp4"
```

### 1.5 Compose(API + Broker) + 호스트 수집기 관제 시연

[compose.yaml](compose.yaml)은 Mosquitto 브로커(`broker`)와 FastAPI OpenAPI 서버(`api`) 두 컨테이너를 기동하며, 수집기(`sv_recorder`)는 호스트에서 실행합니다. *(수집기 단독 컨테이너 정의는 [deploy/Dockerfile.recorder](deploy/Dockerfile.recorder)에 별도 제공되며, OpenCV+x264 기본 빌드로 구성되어 있습니다.)*

```bash
PROJECT="sv-demo-$$"
DATA="${SV_DATA_ROOT:-$HOME/sv-data}"

# 1) MQTT 브로커 + FastAPI OpenAPI 서버 기동 및 /healthz 준비 대기
SV_API_HOST_PORT=8000 SV_BROKER_HOST_PORT=1883 \
  docker compose -p "$PROJECT" up -d --build
until curl -sf http://127.0.0.1:8000/healthz >/dev/null; do sleep 0.5; done

#    Swagger UI: http://127.0.0.1:8000/docs  |  OpenAPI JSON: http://127.0.0.1:8000/openapi.json
curl -sS http://127.0.0.1:8000/openapi.json | head -c 240; echo

# 2) 호스트 수집기를 대기(--idle) + 대상 제어 잠금(--require-target-id) 모드로 기동
#    (원격 제어를 완전히 차단하고 상태 보고만 하려면 --disable-remote-control 사용)
"$HOME/build/sv-recorder/release/sv_recorder" \
  --config config/default_config.json --idle --require-target-id \
  --out "$DATA/live-run" --segment-sec 5 \
  --http-url http://127.0.0.1:8000/status \
  --mqtt-host 127.0.0.1 --mqtt-port 1883 &
rec_pid=$!

#    첫 상태(H0) 수신 대기 (수신 전 404는 정상)
until curl -sf 'http://127.0.0.1:8000/status?collector_id=sv-01' >/dev/null; do sleep 0.5; done

# 3) 매 시연 고유 command_id(생략 시 서버 자동 생성)로 시작 / 상태·동기화·파일 조회 / 중지
curl -sS -i -X POST http://127.0.0.1:8000/control \
  -H 'Content-Type: application/json' \
  -d "{\"command\":\"start\",\"command_id\":\"demo-start-$$\",\"target_collector_id\":\"sv-01\"}"
sleep 7
curl -sS 'http://127.0.0.1:8000/status?collector_id=sv-01' | python3 -m json.tool
# -> state="running", sync_status(locked, p99_offset_ms, sync_success_rate), saved_files 확인

curl -sS -i -X POST http://127.0.0.1:8000/control \
  -H 'Content-Type: application/json' \
  -d "{\"command\":\"stop\",\"command_id\":\"demo-stop-$$\",\"target_collector_id\":\"sv-01\"}"
sleep 1

# 4) 호스트 수집기 정상 종료(--idle은 원격 stop 후에도 대기 유지) 및 Compose 정리
kill -TERM "$rec_pid" && wait "$rec_pid"
docker compose -p "$PROJECT" down       # SQLite 상태 볼륨까지 초기화하려면 down -v
```

---

## 2. 시뮬레이션 입력 동기화 검증 & 스모크 테스트

### 2.1 테스트 재현 방법

```bash
# [1] 원클릭 전체 실행 (미준비 시 --prepare 자동 수행 후 --full 실행)
bash tools/smoke_test.sh

# [2] 단계별 실행: 준비 / 빠른 스모크(Docker 불필요, 약 60초) / 전체 E2E(약 3분)
bash tools/smoke_test.sh --prepare
bash tools/smoke_test.sh --fast
bash tools/smoke_test.sh --full

# [3] (선택) RTSP/HLS 네트워크 스트림(ST-08) 및 물리 웹캠(ST-09) 확장 검증
bash tools/smoke_test.sh --full --with-network
bash tools/smoke_test.sh --fast --with-webcam

# [4] 전체 Quality Gate (Release + shellcheck + clang-tidy + ASan+UBSan + Clang TSan + Core-Only)
bash tools/gate.sh

# [5] 도구·독립 검증기 자체 단위 테스트 40건 (검증기 반례 TDD 23건 + 문서 생성기 17건)
python3 -m unittest discover -s tests/tools -v
```

### 2.2 시뮬레이션 입력 동기화 검증 원리

단순히 마스터 타이머 시각을 전 채널에 복사하면 오차가 항상 0이 되어 검증이 무의미해집니다. 본 시스템은 다음 3중 검증 체계로 실제 동기화 정합성과 회계 일관성을 입증합니다.

1. **채널별 독립 게시 시각(`publish_ns`) 측정 및 API 노출**: 각 캡처 스레드는 선변환 완료(`ready_ns`)와 분리해 목표 틱 도달 시 `steady_clock::now()`를 독립 샘플링합니다. 조립기(`FrameSetAssembler`)는 마감(`target + period/2`, 경곗값 포함) 안에 도착한 참여 채널의 `max(publish_ns) - min(publish_ns) <= 2,000,000 ns`를 판정하며, 실시간 동기화 상태는 `GET /status`의 `sync_status`(`locked`, `max_offset_ms`, `p99_offset_ms`, `sync_success_rate`, `written_sets`)로 조회할 수 있습니다.
2. **바코드·색인·정답표 삼자 대조 (`tools/verify_run.py`)**: 합성 소스와 전용 샘플 생성기(`gen_barcode_samples.py`)는 프레임 좌상단 `(0,0)`에 `[0xB2 | ch(1B) | seq(4B BE) | epoch(1B) | CRC-8(1B)]` 64비트 바코드를 삽입합니다. 녹화 종료 후 `verify_run.py`가 `.h264`를 실제 `ffmpeg`로 엄격 디코딩해 바코드 디코딩 결과, `frames.csv`, `sets.csv` 승인 열(재계산), 원본 정답표(`--ground-truth`)를 대조합니다. *(일반 영상은 `--no-barcode`, Raw I420은 `--raw-mode`를 사용하며, 동기화율 또는 기록 비율 `< 0.95`이면 `WARN`을 보고하되 종료 코드는 0입니다.)*
3. **반례(Counterexample) TDD 23건 (거부형 함정 8종)**: `ffprobe`가 종료 코드 0으로 통과시켜 버리는 `SPS` 제거 스트림이나, 채널 간 상호 비교만으로는 잡히지 않는 "전 채널 동시 1프레임 밀림", `2,000,001 ns` 위조 승인 행 등 거부형 반례 8종과 `preserve` 마스크 대조를 실제 `ffmpeg`로 합성해 `verify_run.py`가 모두 `FAIL`로 차단함을 선행 검증했습니다.

### 2.3 스모크 테스트 검증 항목 및 실측 결과 (clean HEAD `88a5628`)

최신 실행 리포트: [docs/reports/smoke/88a56280d44c-20261213T142807Z-933/smoke_report.md](docs/reports/smoke/88a56280d44c-20261213T142807Z-933/smoke_report.md) (**clean HEAD `88a5628`, `git_dirty=false`, 총 `179.5초`(목표 `< 180초`), `47 / 47 PASS`, `0 FAIL`, `0 WARN`, 마스킹 증거 41건 `checksums.sha256` 100% 일치**)

| 검증 ID | 검증한 기능 및 실제 확인 내용 (`sv-smoke-933`) | 결과 |
|---|---|---|
| `ST-01`–`03` | 도구·LF·ext4·디스크 여유(906 GiB)·샘플 해시·Docker·소스 해시(`d273a983ab9d`), CTest 단위 스위트 **`185 / 185 PASS`** | **PASS** |
| `ST-04`–`06`, `ST-13` | 3ch 25fps 합성 분할(`segment_000..002`), 각 구간 첫 AU `SPS/PPS+IDR` 및 바이트 범위(`h264_inspect`+`ffmpeg -xerror`), 4ch 30fps 바코드 480개 검증(합성 소스라 정답표는 `SKIP`), 짧은 마지막 구간(`50/50/25`), 경계 첫 프레임 드롭·빈 구간 CTest 5건 | **PASS** |
| `ST-07` | MP4/AVI 컨테이너 입력 + `ground_truth.csv` 정답표 대조, CSV malformed 행(12행) 복구, 무효 설정 4종 거부 | **PASS** |
| `ST-08` | RTSP/HLS 네트워크 스트림 입력·단절 복구 (`NetworkStreamVideoSource`) | **NOT RUN** *(`--with-network` 선택 실행)* |
| `ST-09` | 웹캠 `LatestFrameGrabber` 결정론 통합 테스트 6건 PASS *(물리 `/dev/video*` 장치는 `--with-webcam` 선택 실행)* | **PASS** *(물리 장치 NOT RUN)* |
| `ST-10`–`11`, `ST-14` | FastAPI 계약 테스트 **`47 / 47 PASS`**, 최초 `404`, `openapi.json` 정규화 diff `0`, 기동 첫 `POST(H0)` 및 25초 주기(`H1` `25.02 s`), `saved_files` 50건 상한(`total_files=72`, `.part=0`), `POST /control` `202`·`409` 충돌·`422` 3종 거부·재전달 멱등·`target_boot_seq`·3회 재시작 고유 `run_id`, 역순 `POST /status` `200` 유지 | **PASS** |
| `ST-12`, `ST-15`–`16` | 느린 싱크/쓰기·rename 실패 23건, API 다운(`H2` 실패 카운터 `0→1`, 녹화 `600→1200`세트 무중단, `H3` 복구 `T_recover=23.678 s`), 브로커 재시작(`503`→재구독→`stop 202`, `T_recover=4.096 s`), E2E 5개 녹화 `verify_run.py` 5/5 PASS, `SIGKILL` 후 LWT `retained offline` 및 재기동 `incomplete_segments=1`, `SIGTERM` `0.06 s` 정상 종료 | **PASS** |

- **스모크 외 전용 테스트로 검증된 확장 기능**: `--drop-policy preserve` 생존 채널 마스크 검증([test_recording_policy.cpp](tests/unit/test_recording_policy.cpp), [test_x264_and_media.cpp](tests/integration/test_x264_and_media.cpp)), `target_collector_id` 라우팅·거부([test_api_contract.py](server/tests/test_api_contract.py), [test_session_and_controller.cpp](tests/unit/test_session_and_controller.cpp)), `--channels 17` 및 호환 불가 CUDA 조합 거부(`--validate-only` exit 2, [test_session_and_controller.cpp](tests/unit/test_session_and_controller.cpp)), 전 파일 `fdatasync`/디렉터리 `fsync`([test_segment_writer_and_sensors.cpp](tests/unit/test_segment_writer_and_sensors.cpp)).

---

## 3. GTest 기반 단위·통합 테스트 & Living Documentation

### 3.1 테스트 재현 방법

```bash
# [1] CTest로 전체 단위·통합 실행 (Release: CTest 194항목 = 단위 185건 + 통합 필터 9그룹 -> 총 243 GTest 케이스)
ctest --preset release --output-on-failure

# [2] (선택) 로컬 MQTT 브로커를 지정해 스킵된 1건까지 243/243 전부 실행
SV_TEST_MQTT_PORT=1883 ctest --preset release -R sv_integration_net --output-on-failure

# [3] 특정 GTest 바이너리 직접 실행 (동기화·정책·LSP·GMock·Pool/SPSC 마이크로벤치)
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_sync_and_assembler" \
  --gtest_filter='FrameSetAssembler.*:SyncMonitor.*'
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_recording_policy"
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_frame_payload_and_pool_bench"
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_spsc_and_batch_bench"
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_lsp_contracts"
"$HOME/build/sv-recorder/release/tests/unit/sv_unit_gmock_interactions"

# [4] Release + ASan+UBSan + Clang TSan 전체 실행 및 Living Documentation 자동 재생성
ASAN_OPTIONS=detect_leaks=0:abort_on_error=1 \
  bash tools/run_gtest_docs.sh --variants release,asan-ubsan,tsan --strict

# [5] 개발 중 빠른 Red-Green-Refactor TDD 루프 실행 (위치 인자: <preset> <gtest_filter>)
bash tools/tdd_loop.sh release 'FrameSetAssembler.*'
```

### 3.2 빌드 변형별 GTest 실행 결과 (clean HEAD `f5468e1`)

자동 생성 명세서: [docs/TEST_SPECIFICATION.md](docs/TEST_SPECIFICATION.md) · [docs/reports/gtest/gtest_summary.json](docs/reports/gtest/gtest_summary.json) (`dirty=false`, `sv_recorder` 바이너리는 `88a5628`과 동일)

| 빌드 변형 | 컴파일러 | 테스트 바이너리 | CTest 항목 | GTest 케이스 | PASS | FAIL | SKIP | 판정 |
|---|---|---:|---:|---:|---:|---:|---:|---|
| **Release** | GCC 11.4.0 | 20 | 194 | 243 | **242** | 0 | 1 *(MQTT 브로커 `SV_TEST_MQTT_PORT`)* | **GREEN** |
| **ASan + UBSan** *(`detect_leaks=0`)* | GCC 11.4.0 | 20 | 194 | 243 | **237** | 0 | 6 *(CUDA 5건 ASan 스킵 + MQTT 1건)* | **GREEN** |
| **Clang TSan** (`SV_CORE_ONLY`) | Clang 14.0.0 | 14 | 187 | 195 | **195** | 0 | 0 | **GREEN** |

- **요구사항·불변식 태그 커버리지**: `REQ-3.1`–`REQ-3.7` **7 / 7 COVERED**, `INV-1`–`INV-7` **7 / 7 COVERED** *(각 ID에 연결된 통과 GTest 기준이며 코드 라인 커버리지와는 별개입니다. `REQ-3.5`는 31 PASS + 1 SKIP으로 `COVERED` 표시됩니다.)*
- **서버 / 도구 Python 테스트**: FastAPI 계약 테스트 **`47 / 47 PASS`**(`smoke_report.md` ST-10.pytest), 검증기·문서 생성기 테스트 **`40 / 40 PASS`**(`test_verifiers.py` 23건 + `test_gtest_docs.py` 17건).

### 3.3 GTest 네이티브 실행 출력 발췌 (LSP 계약 · GMock 상호작용)

`TYPED_TEST_SUITE`(인터페이스 LSP 계약 14건), `StrictMock`+`InSequence`(상호작용 순서·예외 격리 5건), `TEST_P`(장애 주입 매트릭스·큐 깊이·저장 경계 실패)를 포함한 실제 GTest 실행 출력입니다.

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

## 4. 성능 테스트, 백엔드 스케일링 및 채택 근거

### 4.1 벤치마크 재현 방법

```bash
# [1] 샘플 및 Release 바이너리 준비 (최초 1회)
bash tools/smoke_test.sh --prepare

# [2] 4채널 멀티코덱·vCPU 제한·소크 벤치마크 (--profile quick, 약 4분 -> perf_report.md)
#     (복구 시간 표 §6까지 채우려면 직전 스모크의 e2e/events.csv를 --e2e-events로 전달)
bash tools/bench_suite.sh --profile quick \
  --e2e-events docs/reports/smoke/88a56280d44c-20261213T142807Z-933/evidence/e2e__events.csv \
  --report docs/reports/perf_report.md

# [3] 4단 Zero-Copy · 4ch/8ch/16ch FHD & 4ch 4K 스케일링 비교 (20런 -> zero_copy_bench_report.md)
bash tools/zero_copy_bench.sh --profile full --report docs/reports/zero_copy_bench_report.md

# [4] 16채널 FHD FFmpeg vs GStreamer 3회 반복 중앙값 비교 (-> gst_vs_ffmpeg_16ch_3run.md)
bash tools/zero_copy_bench.sh --scale 16ch_1080p30 \
  --backend ffmpeg_x264 --backend gstreamer_x264 --repeat 3 \
  --report docs/reports/gst_vs_ffmpeg_16ch_3run.md

# [5] 16채널 2×2 (mutex/spsc × 0/50 ms) 3회 반복 비교 (-> spsc_16ch_report.md)
bash tools/zero_copy_bench.sh --compare-spsc --backend ffmpeg_x264 --repeat 3 \
  --report docs/reports/spsc_16ch_report.md

# [6] (선택) 전체 Must 벤치마크 (3×20/3×30/4×20/4×30 × 3회 + 30분 소크, 약 2시간)
bash tools/bench_suite.sh --profile must --report "$HOME/sv-data/bench/must_perf_report.md"

# [7] (선택) 오프라인 1080p x264 vs x265 단독 비교
bash tools/offline_codec_bench.sh --size 1920x1080 --seconds 10 --out "$HOME/sv-data/bench/offline-1080p"
```

### 4.2 4채널 멀티코덱·부하·소크 벤치마크 실측 결과 (clean HEAD `88a5628`)

전체 리포트 및 위협 요인: [docs/reports/perf_report.md](docs/reports/perf_report.md) (`--profile quick`, `git_dirty=false`, **총 15런 = 온라인 `verify_run.py` 6 PASS + 1 WARN(`2 vCPU`) + 오프라인 `ffmpeg` 8건 `exit 0`, `0 INVALID`**)

#### (1) 사전 등록 M4 목표 검증 (4채널 × 1080p × 30 fps, 고엔트로피 H 콘텐츠, `libx264`, 2초 워밍업 + 10초 측정 1회)

사전 등록 목표: 채널당 `written_fps >= 29.9`, `dropped_overload == 0`, `sync_success_rate >= 0.99`, 완전 표본 `p99 <= 1.0 ms` *(단일 위반은 중앙값으로 상쇄하지 않음; 3×20/3×30/4×20 조합은 `--profile must`에서 측정)*.

| 입력 모드 (OpenCV `file` / `preloaded`) | `written_fps` (최저 채널) | `dropped_overload` | `sync_success_rate` | `p99` 오프셋 | 승인행 최대 오프셋 | CPU 사용량 | Peak RSS | 목표 달성 |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| **File (`--loop`, 디코딩·`fdatasync` 포함)** | **29.900 fps** | **0** | **0.996667** | **0.2382 ms** | **0.2646 ms** | 2.953 cores (`24.69 core ms/f`) | **889,676 KiB** *(868.8 MiB)* | **4/4 달성** |
| **Preloaded (사전 디코딩 메모리 입력)** | 29.800 fps | 2 | **1.000000** | **0.2371 ms** | 0.2905 ms | 1.604 cores (`20.19 core ms/f`) | 4,071,472 KiB *(3,976.0 MiB)* | 미달 *(`written_fps`, `overload`; `verify PASS`)* |

> `preloaded`는 프로세스 CPU 표본 창에 초기 사전 디코딩 구간이 일부 혼입될 수 있어 정상 구간 순수 파이프라인 비용으로 직접 해석하지 않습니다.

#### (2) 코덱·포맷·레이트 컨트롤 다면 비교 (BM-A)

| 비교 실험 | 측정 조건 | 주요 실측 결과 |
|---|---|---|
| **실시간 파이프라인 Raw `YUV420p` vs `libx264`** | 4ch 1080p30 L, 2초 워밍업 + 10초 측정 (`fdatasync` 포함) | Raw: **`4,478,976,000 B`** (`254.05 MB/s`, `30.000 fps` PASS, 페이지 캐시 포함; 순수 픽셀 요구량 `373.248 MB/s`) vs `libx264`: **`428,127 B`** (`30.000 fps`, 용량 **약 10,462× 절감**) |
| **오프라인 4채널 동시 인코딩 `x264` vs `x265`** | `ffmpeg` 순수 코덱, **`640×360, 4초` (`--quick`)**, L/H | `x264`: **`3,966.94 fps (L)` / `2,330.10 fps (H)`** vs `x265`: `591.86 fps (L)` / `168.48 fps (H)` (`x264`가 H 기준 **약 13.8× 빠름**). L 동일 SSIM-Y(`|dSSIM|<=0.002`) 기준 `x265` `18.76%` 비트레이트 절감(H는 비단조 유보) |
| **레이트 컨트롤 용량 예측성 (`x264`)** | **`640×360, 4초`**, `CRF 23` vs `ABR 6M` vs `ABR 6M + VBV (6M/12M)` | H(고엔트로피 노이즈): `CRF 23` `24.12 Mbps` (IDR `183,721 B`), `ABR 6M` `6.62 Mbps` (IDR `248,632 B`), **`VBV 6M/12M`**: `6.98 Mbps` (**IDR 피크 `78,844 B`로 약 3.15× 완화**, CV `0.2653 → 0.2061`). 단, L(저엔트로피)에서는 ABR·VBV IDR이 **`39,634 B`로 동일**하므로 노이즈 극단 조건 한정 효과임 |

#### (3) vCPU 제한 · 루프 병목 최적화 · 하드닝 트레이드오프

- **2 vCPU 극한 부하 (`taskset -c 0,2`)**: `19.100 fps`, `sync_success_rate 0.63667`, `p99 10.3502 ms`(**WARN** — 성능 경고는 발생하나 `verify_run.py`의 트랙 정합성·구간 단독 디코딩 구조 무결성은 통과).
- **`FileVideoSource` 루프 시크 최적화 및 하드닝 전후 추이**: 최초 60초 소크(`f043ce0` 로컬)에서 10초 루프 경계마다 `cv::VideoCapture::open()` 재초기화가 드롭과 급격한 RSS 증가(`+1,236.4 MiB/10분`)를 유발함을 발견해 `CAP_PROP_POS_FRAMES=0` 시크 우선(+ `open()` 폴백)을 적용했습니다. 이후 전 파일 `fdatasync`/디렉터리 `fsync` 하드닝까지 반영한 시점별 변화는 아래와 같습니다.

| 시점 / 근거 | M4 `file` fps | M4 CPU 코어 | M4 `p99` 오프셋 | 60초 소크 RSS 선형 추정 | 비고 |
|---|---:|---:|---:|---:|---|
| 시크 전 (`f043ce0` 로컬 측정) | 29.800 | 3.179 | 0.0733 ms | +1,236.351 MiB/10분 | 루프마다 디코더 재오픈 |
| 시크 적용 (`9a3de1f`, `git show 9161de6`) | 30.000 | 2.958 | 0.1583 ms | +126.936 MiB/10분 (WARN) | 시크 우선 + 폴백 적용 |
| 하드닝 후 (`88a5628`, [perf_report.md](docs/reports/perf_report.md)) | **29.900** | **2.953** | **0.2382 ms** | **+177.057 MiB/10분 (WARN)** | 전 파일 `fdatasync`·디렉터리 `fsync` 활성; FD `14`·스레드 `91` 전 구간 고정, 5개 경계 주변 총 14세트 탈락(`verify PASS`) |

> [!NOTE]
> `fdatasync`·디렉터리 `fsync` 도입 후 M4 `p99`는 `0.158 → 0.238 ms`로 늘었으나 사전 목표(`<= 1.0 ms`) 안에 유지됩니다. 60초 소크의 RSS 기울기 `WARN`은 짧은 55개 표본(6–60초)의 10분 선형 외삽 결과이므로 메모리 누수 여부(Gate ASan/LSan으로 별도 검증)나 장기 수렴은 30분 소크(`--profile must`)에서 확정해야 합니다.

### 4.3 4단 Zero-Copy · 16채널/4K 스케일링 및 마이크로벤치마크 비교 (clean HEAD `88a5628` / `f5468e1`)

#### (1) 4개 규모 × 5개 백엔드 전체 비교 (20런: **13 PASS · 5 WARN · 2 FAIL**)

전체 리포트: [docs/reports/zero_copy_bench_report.md](docs/reports/zero_copy_bench_report.md) (`88a5628`, `dirty=false`, 기본 `mutex` + `50 ms` 배치, `30 fps × 300세트 = 10초`)

| 규모 | 백엔드 | 검증 | FPS/ch | Sync rate | p99 ms | Overload | Missing | Offset | CPU 코어 | Peak RSS | 스레드 |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **4ch 1080p30** | `opencv_x264` *(기준선)* | PASS | 30.0 | 1.0000 | 0.238 | 0 | 0 | 0 | 2.96 | 856.0 MiB | 76 |
| | `ffmpeg_x264` *(CPU Zero-BGR)* | PASS | **30.0** | **1.0000** | **0.233** | **0** | 0 | 0 | **2.00 (-32%)** | **321.0 MiB (-63%)** | **12 (-84%)** |
| | `gstreamer_x264` *(I420 appsink)* | PASS | **30.0** | **1.0000** | 0.235 | **0** | 0 | 0 | 2.29 (-23%) | 426.8 MiB (-50%) | 25 |
| | `cuda_h264_nvenc` *(GPU Zero-Copy)* | PASS | 29.5 | 1.0000 | 0.225 | 5 | 0 | 0 | **0.26 (-91%)** | **228.4 MiB (-73%)** | 16 |
| | `cuda_hevc_nvenc` *(GPU Zero-Copy)* | PASS | 29.6 | 1.0000 | 0.233 | 4 | 0 | 0 | **0.24 (-92%)** | **229.6 MiB (-73%)** | 16 |
| **8ch 1080p30** | `opencv_x264` | PASS | 29.9 | 0.9967 | 0.388 | 0 | 0 | 0 | 6.53 | 1,637.0 MiB | 148 |
| | `ffmpeg_x264` | PASS | **30.0** | **1.0000** | 0.368 | **0** | 0 | 0 | **4.85 (-26%)** | **572.7 MiB (-65%)** | **20 (-86%)** |
| | `gstreamer_x264` | PASS | **30.0** | **1.0000** | 0.358 | **0** | 0 | 0 | 5.22 (-20%) | 771.5 MiB (-53%) | 45 |
| | `cuda_h264_nvenc` | WARN | 28.4 | 0.9933 | 0.363 | 14 | 2 | 0 | **0.51 (-92%)** | **276.9 MiB (-83%)** | 24 |
| | `cuda_hevc_nvenc` | PASS* | 28.5 | 0.9900 | **0.338** | 12 | 3 | 0 | **0.48 (-93%)** | **283.5 MiB (-83%)** | 24 |
| **16ch 1080p30** | `opencv_x264` | WARN | 16.0 *(붕괴)* | 0.5333 | 11.076 | 0 | 55 | 71 | 10.05 | 3,201.8 MiB | 292 |
| | `ffmpeg_x264` *(단일 실행)* | WARN | **23.4** | **0.7800** | **2.546** | 0 | 54 | 11 | 10.06 | **1,075.8 MiB (-66%)** | **36 (-88%)** |
| | `gstreamer_x264` *(단일 실행)* | WARN | 22.3 | 0.7433 | 6.888 | 0 | **19** | 57 | 10.05 | 1,459.7 MiB (-54%) | 86 |
| | `cuda_h264_nvenc` | FAIL | — | — | — | — | — | — | 0.66 | 379.0 MiB | 40 |
| | `cuda_hevc_nvenc` | FAIL | — | — | — | — | — | — | 0.60 | 386.8 MiB | 40 |
| **4ch 4K30** | `opencv_x264` | WARN | 23.5 *(드롭)* | 0.7833 | 3.694 | 0 | 33 | 8 | 7.08 | 2,635.9 MiB | 76 |
| | `ffmpeg_x264` | **PASS** | **30.0** | **1.0000** | **0.231** | **0** | 0 | 0 | **3.84 (-46%)** | **931.2 MiB (-65%)** | **12 (-84%)** |
| | `gstreamer_x264` | **PASS** | **30.0** | **1.0000** | 0.242 | **0** | 0 | 0 | 5.08 (-28%) | 1,239.4 MiB (-53%) | 25 |
| | `cuda_h264_nvenc` | **PASS** | 29.4 | 1.0000 | 0.234 | 6 | 0 | 0 | **0.31 (-95.7%)** | **270.2 MiB (-90%)** | 16 |
| | `cuda_hevc_nvenc` | **PASS** | 29.4 | 1.0000 | **0.232** | 6 | 0 | 0 | **0.32 (-95.5%)** | **269.7 MiB (-90%)** | 16 |

> **검증 범위 및 한계 주석**:
> - `WARN`: `verify_run.py` 소프트 임계(`sync_success_rate < 0.95` 또는 기록 비율 `< 0.95`) 초과를 뜻하며 구조 무결성은 통과합니다. H.264 벤치마크는 `--no-barcode`로, HEVC(`PASS*`)는 `ffprobe` 디코딩 프레임 수·매니페스트·`set_id`로 검증하므로 8ch `cuda_hevc_nvenc`(28.5 fps)에는 95% 소프트 경고가 적용되지 않았습니다.
> - **GPU 한계**: CUDA 경로는 CPU를 최대 `95.7%`, 호스트 RSS를 `90%` 절감하지만, 4ch FHD(`4–5`건)·4ch 4K(`6`건)에서 `overload` 드롭이 발생해 M4 무과부하(`overload == 0`) 기준에는 미달합니다. 16ch FHD 두 CUDA 조합은 RTX 4080 SUPER(드라이버 `610.88`)에서 `OpenEncodeSessionEx failed: incompatible client key (21)` 오류로 세션 초기화에 실패했습니다(8ch 성공·16ch 실패 관측).
> - **4K 입력 특성**: 4K 벤치마크는 `testsrc2` 단일 파일을 4채널이 공유하므로 1080p H(고엔트로피 노이즈)와 CPU 절대값을 직접 비교하지 않으며 페이지 캐시 공유 효과가 포함됩니다. CUDA 경로는 디코드 표면을 GPU에서 공유하고 압축 NAL 패킷만 CPU로 복사합니다. `V4L2 DMABUF`는 `HwFrameHandle(FrameMemoryKind::DmaBuf)` 수명 계약·단위 테스트까지 구현했으며 실장치 검증은 네이티브 Linux/Jetson 영역으로 분리했습니다.

#### (2) 16채널 FHD 3회 반복 중앙값 트레이드오프 (`ffmpeg_x264` vs `gstreamer_x264`)

원본 리포트: [docs/reports/gst_vs_ffmpeg_16ch_3run.md](docs/reports/gst_vs_ffmpeg_16ch_3run.md) (`88a5628`, `dirty=false`, 각 300틱 × 3회 = 900틱)

| 백엔드 (16ch FHD, 3회 반복) | 총 기록 / 900틱 | 실효 FPS 중앙값 `[raw]` | `missing` 중앙값 `[raw]` | `offset (>2 ms)` 중앙값 `[raw]` | `timeout` 중앙값 | `p99` 중앙값 | CPU 코어 | Peak RSS | 스레드 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **`ffmpeg_x264`** *(동기 디코딩)* | **698 / 900** | **23.3** `[22.3, 24.2, 23.3]` | 61 `[70, 54, 61]` *(합 185)* | **4** `[5, 4, 1]` *(합 10)* | 2 *(합 7)* | **2.570 ms** | **9.28** | **1,075.3 MiB** | **36** |
| **`gstreamer_x264`** *(비동기 `appsink=4`)* | **698 / 900** | 23.1 `[23.1, 22.8, 23.9]` | **11** `[11, 17, 3]` *(합 31)* | 58 `[58, 55, 58]` *(합 171)* | **0** *(합 0)* | 4.919 ms | 10.63 | 1,448.2 MiB | 88 |

- **트레이드오프 해석**: 16채널 CPU 포화 조건(두 백엔드 모두 30 fps 목표 미달, 3회 WARN)에서 900틱 총 기록 세트 수는 **`698` 대 `698`로 동률**이었지만 손실 성격이 명확히 갈렸습니다. `ffmpeg_x264`는 CPU(-1.35코어)·RSS(-373 MiB)·스레드(-52개)·`p99`(`2.570 ms`)가 우세하지만 동기 디코딩 지연으로 `missing`이 `185건` 발생합니다. `gstreamer_x264`는 내부 비동기 버퍼링으로 `missing`을 약 6분의 1(`31건`), `timeout`을 `0건`으로 억제하는 대신 `offset` 초과(`171건`, `p99 4.919 ms`)와 메모리·스레드 비용이 늘어납니다.

#### (3) GTest A/B 마이크로벤치마크 (`f5468e1`) & 16채널 2×2 큐/배치 E2E 비교 (`88a5628`)

| 마이크로벤치마크 ([TEST_SPECIFICATION.md](docs/TEST_SPECIFICATION.md), `f5468e1`) | 대조군 | 개선안 | 실측 결과 |
|---|---|---|---|
| **1080p I420 할당 (`sv_unit_frame_payload_and_pool_bench`, 120회)** | `std::vector` 동적 할당 | 고정 **`BufferPool`** | 총 **`7.065 → 0.845 ms` (8.36×)**, `p99` **`1,030.9 → 53.1 us` (19.4×)**, Minor Page Fault **`1,519 → 0`** |
| **16ch 팬아웃 (`sv_unit_spsc_and_batch_bench`, 2,000세트)** | 단일 뮤텍스 `EncodeFanout` | 채널별 **`SpscRingBuffer`** | `p50` `294.5 → 291.0 us`, `p99` `526.9 → 520.2 us`, 처리량 `3,130 → 3,376 sets/s` (+7.9%). 반면 **`p99.9` `577.7 → 727.5 us`, `max` `615.8 → 994.1 us` 꼬리 증가** |
| **16ch 상태 갱신 (`sv_unit_spsc_and_batch_bench`, 모의 60 fps)** | 프레임당 `StatusBoard` 락 | `std::atomic` + 배치 | 총 **`1,524.1 → 384.2 us` (3.97×)**, 보드 락 **`32,000 → 667회` (-97.9%)** |

실제 16채널 파이프라인에서 큐 모드(`mutex`/`spsc`)와 배치 간격(`0`/`50 ms`) 두 요인을 분리해 3회 반복 측정한 [spsc_16ch_report.md](docs/reports/spsc_16ch_report.md)(`88a5628`, `dirty=false`, `ffmpeg_x264`) 결과는 다음과 같습니다.

| 16ch FHD 2×2 (3회 중앙값) | 기록 FPS/ch | Sync rate | `p99` 오프셋 | `missing` | `offset` | CPU 코어 |
|---|---:|---:|---:|---:|---:|---:|
| **`mutex / 0 ms`** | **24.7** `[25.1, 24.3, 24.7]` | **0.8233** | **2.392 ms** | **47** | **3** | 9.88 |
| `mutex / 50 ms` | 23.5 `[23.5, 23.5, 22.1]` | 0.7833 | 3.269 ms | 60 | 5 | **8.78** |
| `spsc / 0 ms` | 23.7 `[23.4, 24.3, 23.7]` | 0.7900 | 3.126 ms | 53 | 3 | 9.89 |
| `spsc / 50 ms` | 24.0 `[24.0, 24.2, 24.0]` | 0.8000 | 2.829 ms | 53 | 4 | 9.17 |

- **해석**: 16채널 CPU x264 포화 구간에서는 인코딩(약 9–10코어)이 지배적 병목이어서 큐 모드만으로 실효 FPS가 올라가지 않으며(`mutex/0 ms`가 중앙값 24.7 fps·p99 2.392 ms로 가장 우세, 동일 50 ms 배치 조건에서는 `spsc/50 ms`가 `mutex/50 ms`를 0.5 fps 상회), 따라서 **`QueueMode::Mutex` + `50 ms` 배치를 기본값으로 유지**하고 `--queue-mode spsc`는 인코딩이 오프로드된 환경용 선택 옵션으로 제공합니다.

### 4.4 규모·환경별 최종 채택 구성

| 설계 항목 | 채택안 | 실측 기반 채택 근거 |
|---|---|---|
| **입력 파이프라인 (조건부 선정)** | **3–4ch/저자원 CPU: `FFmpeg CPU` · 결손 억제/HW 이식: `GStreamer` · 4K/GPU: `CUDA NVDEC→NVENC`** *(CLI 기본 파일 백엔드: `OpenCV`)* | 4ch FHD/4K에서 `FFmpeg CPU`와 `GStreamer` 모두 `30.0 fps / 드롭 0` 달성, 자원 효율은 `FFmpeg CPU` 최고(4ch FHD `2.00코어·321 MiB·12스레드`, 4ch 4K `3.84코어·931 MiB`). 16ch 포화 시 `GStreamer`는 `missing`을 6분의 1(`185→31`)로 억제. GPU 가용 4ch 4K에서는 `CUDA NVDEC→NVENC`가 CPU **`95.5–95.7%`**, RSS **`90%`** 절감(단 `overload 4–6건` 한계 명시) |
| **실시간 저장 코덱** | **CPU: `libx264` (`ultrafast`, `zerolatency`, Annex-B, `x264_threads=1`/ch) / GPU: `h264_nvenc`·`hevc_nvenc`** | 과제 H.264 요구와 M4 목표(`29.9 fps / overload 0 / p99 0.238 ms`) 달성. Raw I420은 이론 `373.25 MB/s`(실측 10,462× 용량), CPU `x265`는 360p H 기준 `x264` 대비 `13.8×` 느림 |
| **레이트 컨트롤 전략** | **기본 `CRF 23` + 노이즈 대역폭 제한 배포 시 `ABR + VBV` 선택지** | 실시간 수집기 구현 기본값은 `CRF 23`. 오프라인 H 노이즈 콘텐츠에서 `VBV`가 ABR 대비 IDR 피크를 3.15× 완화했으나 L 콘텐츠에서는 차이가 없어 대역폭 상한이 필요한 환경에 한정 적용 |
| **큐·버퍼·내구성** | **고정 `BufferPool` + 기본 `QueueMode::Mutex`(`--queue-mode spsc` 선택) + `50 ms` 배치 + 전 파일 `fdatasync`/디렉터리 `fsync`** | `BufferPool`이 페이지 폴트를 0으로 제거하고, `SyncMonitor` O(1) 고정 히스토그램(155.5 KiB)과 `SpaceBudget` 캐싱으로 정전 내구성 `fsync` 활성 상태에서도 M4 `p99 0.238 ms` 유지. E2E 2×2 실측 근거로 `mutex` 기본 유지 |
| **파일 루프 재생** | **`CAP_PROP_POS_FRAMES=0` 시크 우선 + `open()` 폴백** | 루프 경계 디코더 재초기화를 피해 M4 `29.8 → 29.9–30.0 fps` 및 60초 소크 RSS 급증(`+1,236 → +177 MiB/10분`) 완화 |

---

## 5. 저장소 구조 및 제출 문서 안내

```text
.
├── README.md                                  # 빌드/실행, 스모크·GTest·성능 테스트 요약 및 재현 가이드
├── CMakeLists.txt                             # C++17 타깃(sv_core, sv_media, sv_bench, sv_net, sv_recorder)
├── CMakePresets.json                          # release / asan-ubsan / tsan / core-only 프리셋 정의
├── compose.yaml                               # Mosquitto + FastAPI Docker Compose 정의
├── broker/mosquitto.conf                      # 로컬 MQTT 브로커 설정
├── config/default_config.json                 # 기본 수집기 설정 (3ch 합성 25fps, mutex, 50ms)
├── deploy/Dockerfile.recorder                 # 수집기 단독 컨테이너 이미지 정의 (OpenCV+x264)
├── samples/                                   # 센서 CSV 샘플(정상·malformed) 및 기대 오류 JSON
├── docs/
│   ├── design.md                              # 시스템 설계 문서 v2.3 (클래스도·시퀀스도 3종·ADR 1–8·FMEA·로드맵)
│   ├── CONTRACTS.md                           # C++ API, CLI, 디스크 스키마, REST/MQTT 권위 계약서
│   ├── TEST_SPECIFICATION.md                  # GTest Living Documentation (243건 자동 생성 명세서, f5468e1)
│   └── reports/
│       ├── perf_report.md                     # 4채널 멀티코덱·레이트 컨트롤·안정성 벤치마크 리포트 (88a5628)
│       ├── zero_copy_bench_report.md          # 4단 Zero-Copy · 4ch/8ch/16ch FHD & 4ch 4K 20런 리포트 (88a5628)
│       ├── gst_vs_ffmpeg_16ch_3run.md         # 16채널 FFmpeg vs GStreamer 3회 반복 중앙값 리포트 (88a5628)
│       ├── spsc_16ch_report.md                # 16채널 2×2 mutex/spsc × 0/50ms 3회 반복 리포트 (88a5628)
│       ├── gtest/gtest_summary.json           # GTest 변형별 기계 판독 요약 JSON (f5468e1)
│       └── smoke/88a56280d44c-20261213T142807Z-933/
│           ├── smoke_report.md                # Full E2E Smoke 47/47 PASS 실행 리포트 (88a5628)
│           └── evidence/checksums.sha256      # 마스킹 증거 41건(.log.txt 포함) SHA-256 무결성 목록
├── include/sv/                                # C++17 공개 헤더 25개 (HwFrameHandle · SpscRingBuffer 포함)
├── src/
│   ├── core/                                  # sv_core (16 TU: 파이프라인·SPSC·O(1) SyncMonitor·fdatasync 저장·제어)
│   ├── media/                                 # sv_media (12 TU: GStreamer, FFmpeg CPU, CUDA/NVENC, OpenCV, x264) + sv_bench
│   ├── net/                                   # sv_net (3 TU: libcurl, libmosquitto 대상 격리 제어, JSON 직렬화)
│   └── app/                                   # sv_recorder CLI(1–16ch, 멀티 백엔드, 정책 플래그) 및 Factory 조립
├── server/                                    # FastAPI 서버, Dockerfile, openapi.json, SQLite 저장소, 계약 테스트 47건
├── tests/
│   ├── unit/                                  # GTest 단위 테스트 13개 바이너리 / 185케이스 (LSP, GMock, Pool/SPSC A/B, 정책)
│   ├── integration/                           # GTest 통합 테스트 7개 바이너리 / 58케이스 (Core, Media, FFmpeg, GStreamer, CUDA, Bench, Net)
│   ├── e2e/                                   # Docker Compose E2E 타임라인 테스트
│   └── tools/                                 # 독립 검증기(23건) 및 Living Docs 생성기(17건) 단위 테스트 총 40건
└── tools/                                     # gate.sh, smoke_test.sh, bench_suite.sh, zero_copy_bench.sh, verify_run.py 등
```
