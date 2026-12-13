# SV Recorder 시스템 설계 문서 (Software Design Document)

- **문서 버전**: 2.2
- **대상 시스템**: `sv_recorder` (C++17 비동기 다중 채널 GMSL 시뮬레이션 수집기) 및 상태·제어 API 서버 (FastAPI + SQLite + Mosquitto MQTT)
- **권위 계약서**: [docs/CONTRACTS.md](CONTRACTS.md) 및 `include/sv/*.hpp`
- **검증 명세 / 실측 리포트**: [docs/TEST_SPECIFICATION.md](TEST_SPECIFICATION.md), [docs/reports/perf_report.md](reports/perf_report.md)

---

## 1. 문서 개요 및 요구사항 추적성

### 1.1 시스템 목적과 범위

본 시스템은 물리적 GMSL(Gigabit Multimedia Serial Link) 프레임 그래버 보드가 없는 환경에서 **3–4채널 1920×1080 (20–30 fps) 영상**과 **센서(온도·습도·가속도) 데이터**를 비동기 멀티스레드 파이프라인으로 수집·동기화·인코딩·분할 저장하고, HTTP/MQTT 기반 원격 관제 및 OpenAPI 상태 서버와 연동하는 소프트웨어 수집 플랫폼이다.

- **포함 범위 (In Scope)**
  - C++17 비동기 수집·동기화·인코딩·저장 코어 (`sv_core`, `sv_media`, `sv_bench`, `sv_net`, `sv_recorder`)
  - `libx264` Annex-B `.h264` 실시간 인코딩, Raw `I420` `.yuv` 벤치마크 어댑터, 구간별 원자적 파일 커밋
  - 채널 간 타임스탬프 오차 `<= 2 ms` 판정, 세트 단위 드롭 정책, 사이드카 색인(`sets.csv`, `frames.csv`, `sensors.csv`, `manifest.json`)
  - FastAPI OpenAPI 상태·제어 서버 (`POST/GET /status`, `POST /control`), SQLite 영속화, Mosquitto MQTT 브리지 및 Docker Compose 배포 구성
  - GoogleTest/GoogleMock 기반 단위·통합 테스트, 독립 비트스트림/바코드 검증기, Smoke/Gate/4채널 벤치마크 자동화
- **비포함 범위 (Out of Scope)**
  - 실제 GMSL2 SerDes(MAX9295/MAX9296) 커널 드라이버 및 물리 하드웨어 트리거 연동 (`sync_basis=hardware` 확장을 위한 인터페이스는 예약, 11장 참조)
  - 프로덕션 PKI/KMS 인증서 발급 및 클라우드 오브젝트 스토리지 전송 에이전트 (11장 확장 설계 참조)

### 1.2 핵심 시스템 불변식 (System Invariants)

설계와 테스트 전반에서 예외 없이 유지되어야 하는 7가지 불변식이다.

| ID | 불변식 | 보장 계층 |
|---|---|---|
| **INV-1** | **세트 단위 정합성**: 모든 채널은 동일한 `accepted` tick 집합을 인코딩·기록한다. 단일 채널 프레임 누락·지연·백프레셔 시 부분 인코딩 대신 세트 전체를 폐기한다. | `FrameSetAssembler`, `EncodeFanout`, `SegmentWriter` |
| **INV-2** | **구간 단독 디코딩 가능성**: 모든 비어 있지 않은 구간 파일(`channel_i.h264`)은 `SPS/PPS`가 선행하는 `IDR` 슬라이스로 시작하며, 구간 경계에서 첫 프레임이 드롭되어도 실제 투입되는 첫 세트에 IDR을 강제한다. | `X264Encoder`, `SegmentWriter` |
| **INV-3** | **원자적 구간 공개**: 모든 기록은 `segment_NNN.part/` 임시 디렉터리에 작성하고, 전 생산자 워터마크 수신·허용 tick 열 대조·파일 크기 확인을 통과한 경우에만 단일 `rename()`으로 공개한다. 장애·`abort()` 시 `.part`를 절대 공개하지 않는다. | `SegmentWriter`, `OutputProgress` |
| **INV-4** | **동기화 근거의 정직성**: 노출 시각 동기화(`exposure_verified=true`)는 전 채널이 동일한 하드웨어 시계 도메인과 기준 이벤트를 공유할 때만 승격한다. 파일/합성 입력은 `simulation`, OpenCV 실시간 입력은 `host_observation`으로 명시한다. | `common_traits`, `SyncMonitor`, `LatestFrameGrabber` |
| **INV-5** | **회계 항등식**: 모든 실행·구간에서 `expected_sets == missing + timeout + offset + sync_passed`, `sync_passed == accepted_sets + overload`, `dropped_sets == sum(dropped.*)`가 항등 성립한다. | `FrameSetAssembler`, `SyncMonitor`, `SegmentWriter` |
| **INV-6** | **비블로킹 취소 및 누수 방지**: 모든 대기는 `StopState` 또는 유한 마감으로 해제되며, 스레드는 `JoiningThread`로 회수되고, `BufferLease`는 풀이 먼저 파괴되어도 안전하게 슬롯을 반납한다. | `StopState`, `BufferPool`, `BoundedQueue`, `Session` |
| **INV-7** | **세션 격리 및 상태 단조성**: `start`마다 새로운 `Session`·`run_id`·리소스를 생성하며, 서버와 수집기는 `(boot_seq, status_seq)` 단조 비교와 `command_id` 멱등성으로 재시작·역순·중복을 처리한다. | `Controller`, `StatusBoard`, `SqliteStatusStore` |

### 1.3 요구사항 추적 매트릭스 (RTM)

| 요구사항 ID | 핵심 내용 | 담당 컴포넌트 | 주요 검증 수단 |
|---|---|---|---|
| **REQ-3.1** | 다중 영상(`File`/`Webcam`/`Network`/`Synthetic`) 및 센서(`CSV`/`Simulated`) 입력 추상화 | `IVideoSource`, `ISensorSource`, `LatestFrameGrabber`, `FileVideoSource`, `CsvSensorSource` | GTest `sv_unit_lsp_contracts`, `sv_integration_media` |
| **REQ-3.2** | 비동기 Producer–Consumer 파이프라인, `steady_clock`, 채널 간 `<= 2 ms` 동기화 검증·로그·API | `Session`, `TickSchedule`, `FrameSetAssembler`, `SyncMonitor`, `BoundedQueue` | GTest `sv_unit_sync_and_assembler`, `sv_integration_core`, `verify_run.py` |
| **REQ-3.3** | `libx264` 인코딩, 동기화 검증 후 인코딩, 설정 주기 분할 저장(`std::filesystem`) | `X264Encoder`, `EncodeFanout`, `SegmentClock`, `SegmentWriter` | GTest `sv_integration_media`, `h264_inspect.py`, `ST-04/05/07` |
| **REQ-3.4** | 20–30초 주기 HTTP POST 상태 전송(`libcurl`), 네트워크 장애 격리 | `StatusReporter`, `HttpCurlClient`, `status_json` | GTest `sv_unit_session_and_controller`, `sv_integration_net`, `ST-10/14` |
| **REQ-3.5** | MQTT `video/status` 상태 발행, `video/control` `start`/`stop` 수신, LWT | `MqttMosquittoClient`, `Controller`, `server/app/mqtt_bridge.py` | GTest `sv_unit_gmock_interactions`, `ST-11/15` |
| **REQ-3.6** | OpenAPI 서버(`POST/GET /status`, `POST /control`) + Docker Compose 연동 | `server/app/main.py`, `schemas.py`, `store.py`, `compose.yaml` | `pytest server/tests` (37/37), `tests/e2e/run_e2e_timeline.py` |
| **REQ-3.7** | 단위·통합 테스트, 스모크/게이트, 4채널 성능 벤치마크, 문서화 | `tests/`, `tools/gate.sh`, `smoke_test.sh`, `bench_suite.sh`, `gen_gtest_docs.py` | `gate.sh`, `smoke_test.sh --full`, `bench_suite.sh`, `run_gtest_docs.sh` |

---

## 2. 시스템 아키텍처 구도도

### 2.1 전체 시스템 컨텍스트 및 배포 구도

```mermaid
flowchart LR
    subgraph Sources["입력 계층 (3~4ch 영상 + 센서)"]
        V["Video Sources<br/>(File / Preloaded / Synthetic / Webcam / RTSP)"]
        S["Sensor Source<br/>(CSV / Simulated mt19937)"]
    end

    subgraph Collector["sv_recorder 프로세스 (C++17)"]
        CTRL["Controller<br/>(State Machine: idle/running/failed)"]
        SESS["Session Pipeline<br/>(Capture -> Assemble -> Fanout -> Encode -> Writer)"]
        BOARD["StatusBoard<br/>(Process-wide Snapshot & status_seq)"]
        HTTP["StatusReporter<br/>(libcurl POST 25s)"]
        MQTT["MqttMosquittoClient<br/>(video/status, video/control, LWT)"]
    end

    subgraph Storage["로컬 스토리지 (ext4)"]
        DISK["out/run_<id>/segment_NNN/<br/>channel_*.h264 + sets/frames/sensors.csv + manifest.json"]
    end

    subgraph ControlPlane["관제 스택 (Docker Compose)"]
        BROKER["Mosquitto MQTT Broker<br/>(:1883)"]
        API["FastAPI OpenAPI Server<br/>(:8000 /status, /control, /healthz)"]
        DB[("SQLite StatusStore<br/>(status.sqlite3)")]
    end

    OPS["운영자 / 평가 클라이언트"]

    V --> SESS
    S --> SESS
    CTRL --> SESS
    SESS --> DISK
    SESS --> BOARD
    CTRL --> BOARD
    BOARD --> HTTP
    BOARD --> MQTT
    HTTP -- "HTTP POST /status (25s)" --> API
    MQTT -- "PUB video/status (5s & events)<br/>LWT video/availability" --> BROKER
    BROKER -- "SUB video/control (QoS 1)" --> MQTT
    BROKER <--> API
    API <--> DB
    OPS -- "GET /status, POST /control" --> API
```

### 2.2 C++ 4계층 모듈 구조 및 의존성 방향 (DIP)

비즈니스 코어(`sv_core`)가 OpenCV, `libx264`, `libcurl`, `libmosquitto` 같은 외부 SDK에 직접 의존하지 않도록 **의존성 역전 원칙(DIP)** 기반 4개 라이브러리 타깃과 1개 실행 타깃으로 분리했다.

```mermaid
flowchart TB
    APP["sv_recorder (src/app/)<br/>CLI 파싱, JSON 설정 로드, Factory 조립, 시그널/메인 루프"]
    MEDIA["sv_media (src/media/)<br/>OpenCV File/Webcam/Network, LatestFrameGrabber, X264Encoder"]
    BENCH["sv_bench (src/media/)<br/>PreloadedVideoSource, RawFileEncoder, NullSink"]
    NET["sv_net (src/net/)<br/>HttpCurlClient, MqttMosquittoClient, nlohmann::json 직렬화"]
    CORE["sv_core (src/core/, include/sv/)<br/>표준 라이브러리 + Threads 전용<br/>Time, BufferPool, BoundedQueue, Assembler, SyncMonitor,<br/>EncodeFanout, SegmentWriter, Sensors, SyntheticSource, Session, Controller"]

    APP --> CORE
    APP --> MEDIA
    APP --> BENCH
    APP --> NET
    BENCH --> MEDIA
    MEDIA --> CORE
    NET --> CORE
```

- **`SV_CORE_ONLY=ON` 빌드 격리**: Clang 14 TSan 검증은 외부 C 라이브러리(`libopencv`, `libx264`, `libcurl`, `libmosquitto`)의 비계측(uninstrumented) 오탐을 차단하기 위해 `sv_core` + 단위/코어 통합 테스트만 독립 빌드한다.
- **`SegmentWriter`, `CsvSensorSource`, `SimulatedSensorSource`, `SyntheticVideoSource`의 `sv_core` 배치**: 표준 라이브러리만으로 구현해 `SV_CORE_ONLY` 및 TSan 환경에서도 디스크 회전, `.part` 원자성, 센서 경로, 가짜 인코더 종단 파이프라인을 빠짐없이 검증한다.

---

## 3. 스레드 모델 및 동시성 아키텍처

### 3.1 스레드 토폴로지 및 데이터 흐름

4채널 실행 기준 `Session`은 `2N + 3`(=11)개의 작업 스레드를 소유하며, 프로세스 수준에서 메인 루프·HTTP 보고·MQTT 네트워크 스레드가 독립 실행된다.

```mermaid
flowchart LR
    subgraph Cap["Capture Threads (N개: cap0..capN-1)"]
        C0["cap0 (BufferPool 0)"]
        C1["cap1 (BufferPool 1)"]
        C2["cap2 (BufferPool 2)"]
        C3["cap3 (BufferPool 3)"]
    end

    ASM["assembler (1개)<br/>FrameSetAssembler + SyncMonitor"]
    FAN["EncodeFanout<br/>(All-or-Nothing, depth=Q)"]

    subgraph Enc["Encoder Threads (N개: enc0..encN-1)"]
        E0["enc0 (X264)"]
        E1["enc1 (X264)"]
        E2["enc2 (X264)"]
        E3["enc3 (X264)"]
    end

    SEN["sensor (1개)<br/>ISensorSource"]
    SQ["storage BoundedQueue<br/>(WriteEvent, cap=64)"]
    WR["writer (1개)<br/>OutputProgress + SegmentWriter"]

    C0 & C1 & C2 & C3 -- "gate mutex + inputs[i]" --> ASM
    ASM -- "SetRecord / SegmentDone" --> SQ
    ASM -- "try_push(jobs)" --> FAN
    FAN --> E0 & E1 & E2 & E3
    E0 & E1 & E2 & E3 -- "AccessUnit / SegmentDone" --> SQ
    SEN -- "SensorSample / SegmentDone" --> SQ
    SQ --> WR
```

### 3.2 백프레셔 및 세트 단위 승인 규칙

- **캡처 슬롯 고갈 시 비차단 처리**: 캡처 스레드는 `BufferPool::try_acquire()`를 호출한다. 풀이 고갈되면 대기하지 않고 `Missing{"pool_exhausted"}`를 즉시 반환해 다른 채널의 틱 지연을 전파하지 않는다.
- **전 채널 원자적 승인 (`EncodeFanout::try_push`)**: 조립기가 동기화를 통과한 세트를 인코더로 넘길 때, 먼저 `storage.wait_for_space(channels + 1, budget)`로 저장 큐 여유를 짧게(`min(period/8, 2 ms)`) 확인한 뒤 `EncodeFanout::try_push(jobs)`를 단일 뮤텍스 아래에서 검사한다. **단 한 채널이라도 인코딩 큐가 가득 차면 전체 세트를 거부**하고 `DropReason::Overload`로 기록한 뒤 모든 `BufferLease`를 즉시 해제한다.
- **인코딩 이후 비손실 원칙**: 일단 `EncodeFanout`에 승인된 `EncodeJob`에서 생성된 `AccessUnit`은 저장 큐(`storage.push`)에 블로킹 삽입하여 중간 유실로 인한 H.264 참조 체인 파괴를 원천 차단한다.

### 3.3 락 계층(Lock Ordering) 및 데드락 방지

모든 뮤텍스는 중첩 획득을 최소화하고, 불가피한 경우 아래 단방향 계층을 절대 역전하지 않는다.

1. `Controller::Impl::mutex` → 세션 상태·명령 큐 보호. **세션 `join()`·`on_transition` 콜백은 반드시 락 밖에서 호출**한다.
2. `Session::Impl::gate` → `inputs[]`, `current`, `sensor_limit`, `video_done`, `eof` 보호. 내부에서 외부 I/O, `Board`, `Fanout`, `Storage` 락을 절대 잡지 않는다.
3. `EncodeFanout` / `BoundedQueue` / `BufferPool::PoolState` / `SyncMonitor` / `SegmentWriter` / `StatusBoard` → 각각 단일 리프(leaf) 뮤텍스로 동작하며, 콜백이나 외부 락을 보유한 채 상호 호출하지 않는다.

### 3.4 결정적 종료 및 예외 전파 시퀀스

각 워커 스레드는 `std::promise<void>`를 소유하며, 어느 단계에서든 예외가 발생하면 `abort()`를 즉시 호출해 모든 큐와 `StopState`를 해제하고 첫 번째 예외를 `Session::join()` 호출자에게 재전파한다.

```mermaid
sequenceDiagram
    participant Ctrl as Controller (Owner Thread)
    participant Sess as Session
    participant Cap as Capture/Assembler/Sensor
    participant Enc as Encoders (N)
    participant Wrt as Writer (SegmentWriter)

    Note over Ctrl,Wrt: 정상 종료 경로 (stop / max_sets / EOF)
    Ctrl->>Sess: request_stop()
    Sess->>Cap: video_stop + sensor_stop
    Cap->>Enc: fanout.close() (잔여 작업 드레인)
    Enc->>Wrt: encoder.flush() + SegmentDone(UINT64_MAX)
    Note over Sess: remaining == 0 -> storage.close()
    Wrt->>Wrt: drain() + sink.finish() (마지막 짧은 구간 커밋)
    Ctrl->>Sess: join() -> 모든 JoiningThread 회수

    Note over Ctrl,Wrt: 장애 종료 경로 (어느 단계든 예외 발생)
    Enc-->>Sess: exception caught -> abort()
    Sess->>Wrt: storage.abort() + fanout.abort() + stop()
    Wrt->>Wrt: sink.abort() (.part 유지, rename 금지)
    Ctrl->>Sess: join() -> 첫 exception_ptr 재전파 -> Controller Failed 전이
```

---

## 4. 다중 채널 동기화 및 데이터 무결성 설계

### 4.1 무드리프트 틱 스케줄링 (`TickSchedule`)

분수 프레임 레이트(예: NTSC `30000/1001`)에서 부동소수점 누적 오차를 없애기 위해 128비트 정수 연산으로 각 틱의 상대 목표 시각을 직접 계산한다.

$$\text{target\_ns}(k) = \left\lfloor \frac{k \cdot \text{fps\_den} \cdot 10^9}{\text{fps\_num}} \right\rfloor$$

세션 시작 시 `run.t0 = steady_now + prefetch_ms`, `run.t0_utc = utc_now + prefetch_ms`를 고정하여 첫 틱 준비 여유를 확보한다.

### 4.2 독립 측정과 조립기 판정 우선순위 (`FrameSetAssembler`)

마스터 타이머가 모든 채널에 동일한 시각을 복사하면 채널 간 오차가 항상 0이 되어 동기화 검증이 무의미해진다. 본 시스템은 다음 규약을 강제한다.

- **사전 준비 (`ready_ns`)와 독립 게시 (`publish_ns`) 분리**:
  - 비실시간 소스(`file`, `preloaded`, `synthetic`)는 `target` 이전에 프레임을 I420으로 선변환해 `ready_ns`를 기록한다. `ready_ns > target_ns`이면 `Missing{"not_ready"}`로 격하한다.
  - 각 캡처 스레드는 `target (+ configured delay/drift)`까지 대기한 뒤 **독립적으로 `clock.now()`를 샘플링**해 `publish_ns`를 기록한다.
  - 실시간 소스(`webcam`, `network`)는 `LatestFrameGrabber`가 배경 스레드에서 최신 프레임과 `arrival_ns`를 유지하고, 캡처 스레드는 `target` 시점에 슬롯을 1회 소비한다. 동일 프레임 재사용은 금지하며, 연령(`age > 2 * period`) 초과 프레임은 `Missing`으로 만료한다.
- **조립 마감 및 판정 우선순위**:
  - 마감 시각: `deadline_ns = target_ns + period_ns / 2`
  - 판정 순서: **`Timeout`** (미도착 또는 `publish_ns > deadline_ns`) > **`Missing`** (명시적 결손/풀 고갈/준비 지연) > **`Offset`** (`max(publish_ns) - min(publish_ns) > 2,000,000 ns`) > **`Overload`** (조립 후 `storage`/`fanout` 승인 실패).
  - 정오차 `offset_ns == 2,000,000 ns`는 통과(`<= 2 ms`)로 판정한다.

### 4.3 동기화 상태 모니터링 (`SyncMonitor`) 및 근거 승격 (`common_traits`)

- **히스테리시스 잠금 규칙**:
  - `locked = true`: `accepted` 또는 `Overload`(동기화 자체는 통과)가 **30회 연속** 발생 시 잠금.
  - `locked = false`: 동기화 실패(`Timeout`/`Missing`/`Offset`) **3회 연속** 발생 시 해제, 또는 `stop()` / `source_epoch` 변경 / 최신 통과 후 **1초(`freshness`) 경과** 시 즉시 해제.
  - `max_offset_ms`와 `p99_offset_ms`는 `Offset` 위반 표본까지 포함해 왜곡 없이 집계한다(이중 힙 기반 온라인 분위수 추적).
- **`sync_basis` 승격 규칙 (`common_traits`)**:
  - 전 채널이 동일한 하드웨어/소스 시계 도메인(`clock_domain`)과 공통 기준 이벤트(`reference_event`)를 가질 때만 `hardware`(`exposure_verified=true`) 또는 `source_clock`(`exposure_verified=false`)로 승격한다.
  - 일부 채널에만 하드웨어 타임스탬프가 있거나 도메인이 다르면 `host_observation`(`exposure_verified=false`)으로 강등한다.

---

## 5. 인코딩 및 원자적 스토리지 설계

### 5.1 구간 분할 기준 (`SegmentClock`)

영상과 센서 모두 세션 기준 시각 `t0`로부터의 상대 나노초에 대해 단일 반개구간 함수를 공유한다.

$$\text{segment\_id}(t) = \left\lfloor \frac{t}{D} \right\rfloor, \quad t \in [kD, (k+1)D)$$

- 영상은 드리프트 없는 결정적 분할을 위해 `target_ns(tick)`으로 구간을 배정하고, 센서는 `sample_ns`로 배정한다. 음수 상대 시각(`sample_ns < 0`)은 제외한다.

### 5.2 `libx264` Annex-B 인코딩 및 구간 첫 실제 세트 IDR 강제

- `ultrafast` / `zerolatency`, `b_annexb = 1`, `b_repeat_headers = 1`, `b_open_gop = 0`, `i_bframe = 0` 설정으로 저지연·단독 디코딩 가능한 스트림을 생성한다.
- **실제 투입 첫 세트 IDR**: 구간 경계 틱(예: `tick = 300`)이 동기화 실패로 드롭되어도, `X264Encoder`는 직전 인코딩한 `last_segment_`와 현재 `job.segment_id`가 다르면(`last_segment_ != job.segment_id`) `X264_TYPE_IDR`을 강제한다. 따라서 모든 구간 파일은 첫 프레임 드롭 여부와 무관하게 항상 `SPS + PPS + IDR`로 시작한다.
- **NAL 페이로드 소유권 복사**: `x264_encoder_encode()`가 반환하는 `x264_nal_t::p_payload`는 다음 호출 시 무효화되므로, 즉시 `AccessUnit::bytes`(`std::vector<uint8_t>`)에 복사한 뒤 소유권을 `storage` 큐로 이동한다.

### 5.3 원자적 디렉터리 커밋 (`.part` → `rename()`) 및 사이드카 스키마

```text
<out>/run_<run_id>/
  ├── segment_000/               # 커밋 완료 (원자적 rename 후 공개)
  │   ├── channel_0.h264         # SPS/PPS+IDR 시작 Annex-B (video_empty=true 시 생략)
  │   ├── ...
  │   ├── channel_3.h264
  │   ├── sets.csv               # 모든 틱의 도착/준비/게시 시각, 오차, 판정 기록
  │   ├── frames.csv             # 채널별 AU의 byte_offset, byte_size, flags(keyframe), source_seq
  │   ├── sensors.csv            # 해당 [kD, (k+1)D) 구간 내 센서 샘플
  │   └── manifest.json          # 파일 바이트/건수, counts 회계, video_empty, complete:true
  └── segment_001.part/          # 작성 중 (장애/SIGKILL 시 유지, API saved_files 비노출)
```

- **커밋 조건 (`OutputProgress` + `SegmentWriter::drain`)**:
  1. 조립기(`Producer::Assembler`), 센서(`Producer::Sensor`), 모든 인코더(`Producer::Encoder`, 지연 출력 포함)가 구간 `id` 이상까지 `SegmentDone` 워터마크를 도달시켰거나 정상 `finish()`가 호출됨.
  2. 모든 채널의 기록된 `track.ticks` 리스트가 `sets.csv`의 `accepted` 틱 리스트와 정확히 일치함(`INV-1`).
  3. 파일 `fflush` → (`.yuv`의 경우 `fdatasync`) → `fclose` → `fs::file_size() == bytes_` 검증 통과.
  4. `manifest.json` 작성 완료 후 `segment_NNN.part` → `segment_NNN` 단일 `fs::rename()` 수행 후 `CommitHandler` 콜백으로 `StatusBoard` 갱신.
- **크래시 복구 정책**: 재기동 시 잔여 `.part` 디렉터리를 자동 삭제하거나 강제 공개하지 않고, `SegmentWriter::count_incomplete(out)`으로 개수를 집계해 상태 JSON의 `incomplete_segments` 필드로 보고한다.
- **오프라인 센서 조인 (`tools/join_sensors.py`)**: 기록 시점의 락 결합을 피하고, 영상 틱의 `target_ns`와 `sensors.csv`의 `sample_ns`를 사후 조인(구간 경계 lookback 지원)하는 구조를 채택했다.

---

## 6. 외부 인터페이스 및 상태 머신 계약

### 6.1 `Controller` 상태 머신

```mermaid
stateDiagram-v2
    [*] --> idle
    idle --> starting : start 명령
    starting --> running : Session::start() 성공
    starting --> failed : 초기화/자원 예외
    starting --> stopping : 시작 중 stop 요청
    running --> stopping : stop 명령 / SIGINT / SIGTERM
    running --> idle : 정상 EOF / max_sets 도달
    running --> failed : 런타임 단계 예외
    stopping --> idle : 드레인 및 finish() 완료
    stopping --> failed : 드레인 중 오류
    failed --> starting : 신규 start 명령 (새 Session 생성)
    failed --> idle : stop 명령 (에러 상태 정리)
```

- `start`마다 `ResourceFactory`를 새로 호출해 새 `run_id`와 독립된 `Session`을 생성한다(`INV-7`).
- `Controller`는 `command_id` 이력을 세션 간에도 유지하여 브로커 재전달에 의한 중복 `start`/`stop` 실행을 차단한다.

### 6.2 HTTP OpenAPI 및 SQLite 상태 저장소 계약

| 엔드포인트 | 메서드 | 동작 및 상태 코드 |
|---|---|---|
| `/healthz` | `GET` | 프로세스 생존 확인 (`200 OK`) |
| `/status` | `POST` | 수집기 상태 JSON 수신. 유효성 위반 시 `422`. 유효 요청은 `(boot_seq, status_seq)`가 최신일 때만 본문·`received_at` 갱신, 역순/중복 요청도 `last_http_at`만 갱신하고 **`200 OK`** 반환(불필요한 수집기 재시도 방지). `.part` 경로 포함 시 거부. |
| `/status` | `GET` | 최신 상태 조회 (`?collector_id=` 선택). 미수신 시 `404`. 응답에 `received_at`, `last_http_at`, `stale`(`age >= 60 s`) 메타데이터 추가. `saved_files`는 최신 50건 유지, `total_files`는 누적 보존. |
| `/control` | `POST` | `{"command":"start|stop", "command_id":"...", "target_boot_seq":...}` 수신. `command_id` 생략 시 서버가 생성. MQTT `video/control`(QoS 1, `retain=false`) 발행 성공 시 `202 Accepted`, 동일 ID에 다른 본문이면 `409 Conflict`, 스키마 오류 `422`, 브로커 장애 시 `503`. |

- **상태 영속화 (`SqliteStatusStore`)**: `collector_id`별 최신 `(boot_seq, status_seq)`, 본문, `received_at`, `last_http_at` 및 `commands` 멱등성 테이블을 SQLite에 저장해 API 서버 재시작 후에도 단조 순서와 `409` 충돌 검출을 유지한다.
- **수집기 `boot_seq` 영속화 (`next_boot`)**: 출력 디렉터리에 `flock` 잠금 하에 `.sv_boot_seq`를 `write → fsync → rename`으로 갱신하여 시스템 시계가 역행해도 재부팅마다 엄격히 증가하는 `boot_seq`를 보장한다.

### 6.3 MQTT 토픽 및 주기 설계

| 토픽 | QoS | Retain | 발행 주체 / 주기 | 용도 |
|---|---|---|---|---|
| `video/status` | 1 | `false` | 수집기 / 5초 주기 + 상태 전이·명령 결과 즉시 | 실시간 상태 JSON (HTTP `/status`와 동일 스키마) |
| `video/control` | 1 | `false` | API 서버 / 요청 시 | `start` / `stop` 원격 제어 명령 (clean session + 비유지로 이전 부팅 명령 재생 방지) |
| `video/availability` | 1 | `true` | 수집기 접속 시 `online`, 비정상 단절 시 브로커 LWT `offline` | 프로세스 생존 여부 즉시 감지 |

- **HTTP 상태 보고 (`StatusReporter`)**: 프로세스 기동 직후 1회(`H0`) 전송 후 25초 절대 격자(`min_spacing = 20 s`)로 `POST /status`를 실행한다. `libcurl` 타임아웃(연결 2 s / 전체 4 s)과 예외 격리로 API 장애가 녹화 파이프라인에 영향을 주지 않으며, 실패 횟수는 `http_failures`로 집계된다.

---

## 7. C++ 디자인 패턴 및 자원 수명(RAII) 설계

### 7.1 코드베이스에 실제 적용된 디자인 패턴

과도한 추상화를 피하고, 테스트 가능성·모듈 경계·성능에 직접 기여하는 표준 디자인 패턴만 적용했다.

| 패턴 | 적용 위치 | 적용 목적 및 효과 |
|---|---|---|
| **Strategy** | `IVideoSource`, `ISensorSource`, `IEncoder`, `ISegmentSink`, `IHttpClient`, `IMqttClient`, `IClock` ([interfaces.hpp](../include/sv/interfaces.hpp), [time.hpp](../include/sv/time.hpp)) | 입력(File/Preloaded/Synthetic/Webcam/Network), 인코더(x264/Raw), 싱크(SegmentWriter/NullSink), 시계(SystemClock/FakeClock)를 코어 변경 없이 런타임·테스트 시점에 교체 |
| **Factory Method** | `make_resources`, `make_file_source`, `make_preloaded_source`, `make_x264_encoder`, `make_raw_encoder`, `make_null_sink`, `make_http_client`, `make_mqtt_client` ([factory.cpp](../src/app/factory.cpp), [media_adapters.hpp](../include/sv/media_adapters.hpp), [net_adapters.hpp](../include/sv/net_adapters.hpp)) | 구체 구현 클래스를 `.cpp` 내부 익명 네임스페이스에 은닉하고, `Controller`가 `start`마다 새로운 `SessionResources`를 생성할 수 있도록 조립 책임 분리 |
| **Decorator** | `LatestFrameGrabber` ([latest_frame_grabber.cpp](../src/media/latest_frame_grabber.cpp)); 테스트용 `SlowEncoder`, `SlowSegmentSink`, `FailingSegmentSink` ([fault_decorators.hpp](../tests/common/fault_decorators.hpp)) | 블로킹 실시간 `IVideoSource`를 비블로킹 최신 프레임 소비 어댑터로 투명하게 감싸고, 제품 코드에 장애 플래그를 넣지 않고도 테스트에서 단계별 지연·I/O 실패 주입 |
| **Object Pool** | `BufferPool` + `BufferLease` ([buffer_pool.hpp](../include/sv/buffer_pool.hpp)) | 1080p I420 프레임(`3.11 MB/장`)의 반복 힙 할당·해제를 제거하고, 상한 슬롯 수로 메모리 사용량을 결정적으로 제한 |
| **Pimpl** | `Session`, `Controller`, `SegmentWriter`, `SyncMonitor`, `StatusReporter` | 공개 헤더에서 `std::thread`, `pthread`, `std::map`, `std::priority_queue` 등 내부 구현 세부사항과 컴파일 의존성을 은닉 |
| **Producer–Consumer** | `BoundedQueue<T>` ([bounded_queue.hpp](../include/sv/bounded_queue.hpp)), `EncodeFanout` ([encode_fanout.hpp](../include/sv/encode_fanout.hpp)) | 캡처·조립·인코딩·센서·저장의 속도 차이를 유계 큐로 흡수하고, `close()`(드레인)와 `abort()`(즉시 폐기) 종료 시맨틱을 분리 |
| **State** | `Controller` ([controller.cpp](../src/core/controller.cpp)) | `idle` / `starting` / `running` / `stopping` / `failed` 5개 상태 전이와 명령 수락 규칙을 단일 소유자 스레드에 집중 |
| **RAII / Scope Guard** | `BufferLease`, `JoiningThread` ([joining_thread.hpp](../include/sv/joining_thread.hpp)), `ScopeExit` ([scope_exit.hpp](../include/sv/scope_exit.hpp)), `X264Close`, `FileClose`, `NetworkRuntime` | 예외·조기 반환 경로에서도 파일 디스크립터, `x264_t*`, 스레드, 버퍼 슬롯, 전역 네트워크 초기화(`curl_global_init`, `mosquitto_lib_init`)를 누수 없이 결정적 해제 |

### 7.2 소유권 모델과 자원 수명 설계

- **이동 전용 `BufferLease`와 풀 수명 분리**:
  `BufferLease`는 `std::unique_ptr<Slot, ReturnSlot>`로 정의되며, 커스텀 딜리터 `ReturnSlot`이 `std::shared_ptr<PoolState>`를 보유한다. 따라서 (1) 프레임 픽셀 소유권은 복사 불가능하고 이동(`noexcept`)으로만 전달되며(`static_assert`로 컴파일 타임 검증), (2) 예외나 스레드 종료 순서 차이로 `BufferPool` 객체가 먼저 파괴되더라도 살아 있는 `BufferLease`가 소멸할 때까지 `PoolState`가 안전하게 유지된다.
- **C API 경계의 명시적 수명 분리**:
  `x264_t*`, `std::FILE*`, POSIX 파일 디스크립터(`flock` 잠금 디렉터리·임시 파일)는 모두 커스텀 딜리터 또는 `ScopeExit`으로 감싸며, `x264_encoder_encode()`가 반환하는 내부 버퍼 포인터는 반환 직후 `AccessUnit::bytes`로 복사해 인코더 내부 버퍼 수명과 완전히 분리한다.
- **실측 벤치마크를 통한 자원 수명 개선 사례 (`FileVideoSource`)**:
  60초 소크 벤치마크(`E-soak-mini`)에서 10초 루프 경계마다 2프레임 드롭과 RSS 상승(`+1236 MiB / 10 min`)이 관측되었다. 원인 분석 결과, `--loop` 되감기 시 매번 `cv::VideoCapture::open()`을 호출해 채널당 16개(4채널 64개) FFmpeg 디코더 스레드풀을 파괴·재생성하면서 스톨과 glibc 아레나 단편화가 발생하고 있었다. 이를 `capture_.set(cv::CAP_PROP_POS_FRAMES, 0)` 시크 우선(비지원 컨테이너만 `open()` 폴백)으로 개선한 결과, M4 4채널 30fps File 입력이 **`29.800 fps → 30.000 fps`** (`sync_rate 1.000000`)로 향상되고, CPU 사용량이 7% 감소(`3.179 → 2.958 cores`)했으며, 소크 RSS가 최초 시크 이후 `893.5 MiB`에서 평탄하게 수렴(`t=51~60 s` 변동 `+4 KiB`)했다.

---

## 8. 주요 아키텍처 의사결정 기록 (ADR)

| ADR | 결정 사항 | 검토한 대안 | 채택 근거 및 실측 결과 |
|---|---|---|---|
| **ADR-1** | **세트 단위 전 채널 원자적 드롭** (`INV-1`) | 채널별 독립 오래된 프레임 드롭 | 채널별 드롭은 채널 간 프레임 대응이 어긋나고 H.264 참조 체인을 훼손한다. 조립기·`EncodeFanout` 단일 경계에서 세트 전체만 폐기해 2 vCPU 과부하(`taskset 0,2`, `23.2 fps`)에서도 전 채널 `verify_run.py PASS`를 유지했다. |
| **ADR-2** | **캡처 단계 `I420` 선변환 + 고정 `BufferPool`** | `cv::Mat`(BGR) 전달 후 인코더에서 변환 | `I420`(1.5 B/px)은 `BGR24`(3 B/px) 대비 메모리 대역폭과 풀 점유량이 절반이며, `libx264` 입력 포맷과 직접 일치한다. `PreloadedVideoSource` 4채널 30fps 측정 시 `rss_kb`가 전 구간 0 KB 변동으로 완전히 일정함을 확인했다. |
| **ADR-3** | **실시간 기본 코덱 `libx264` 채택 (+ 상용화 시 `VBV` 권장)** | Raw `YUV420p` 직접 저장 / `libx265` 실시간 인코딩 | 실측([perf_report.md](reports/perf_report.md)): Raw `YUV420p`는 12초에 **4.24 GB**(`246.2 MB/s`)로 장시간 녹화 불가. 오프라인 4채널 동시 인코딩에서 `x265`는 고엔트로피 1080p 기준 **189 fps**(약 4코어 포화)로 실시간 여유가 좁은 반면 `x264`는 **2712 fps**로 14배 빠르며, 파이프라인 전체(디코딩+동기화+인코딩+저장)가 **2.96코어로 4ch 30fps**를 달성한다. 스토리지 용량 예측성이 중요할 때는 `ABR 6M + VBV(6M/12M)`가 `CRF 23`(24.1 Mbps) 대비 대역폭을 통제하고 `ABR` 대비 IDR 피크를 3배(`248 KB → 78 KB`) 줄인다. |
| **ADR-4** | **`FileVideoSource` 루프 되감기 `seek` 우선 + `open()` 폴백** | EOF마다 `cv::VideoCapture::open()` 재호출 | 실측 결과 `seek`는 `wrap+grab` 지연이 3배 짧고(`~7 ms` vs `~20 ms`) FFmpeg 디코더 스레드풀 재생성을 없애 4ch 30fps 사전 등록 목표를 2/2 100% 달성했다. |
| **ADR-5** | **API 서버 상태 저장소로 `SQLite` 채택** | 인메모리 딕셔너리 전용 / 별도 PostgreSQL | 단일 파일로 Compose 볼륨 영속화와 원자적 트랜잭션을 제공하며, 서버 재시작 후에도 `(boot_seq, status_seq)` 단조 비교와 `command_id` 409 충돌 검출을 외부 DB 컨테이너 없이 보장한다. |
| **ADR-6** | **4단 백엔드 계층화 (`OpenCV` / `libavcodec` / `GStreamer` / `CUDA NVDEC→NVENC`) + CPU 다채널 기본 `GStreamer` 채택** | OpenCV 단일 입력 / `libavcodec` CPU 기본 고정 | 하드닝 후 20런 + 16ch FHD 3회 반복 중앙값 실측([zero_copy_bench_report.md](reports/zero_copy_bench_report.md)): `OpenCV`는 16ch FHD에서 `19.7 fps`·`3.2 GB`·`292 스레드`로 붕괴. `libavcodec` CPU는 메모리(-385 MiB)·스레드(-50개)·`offset`(0건)은 유리하나 동기 디코딩으로 `missing` 중앙값 **30건**(26.9 fps) 발생. 반면 `GStreamer`는 내부 `appsink(max-buffers=4)` 비동기 프리페치로 **`missing` 중앙값 0건(28.3 fps)**을 달성하고 Jetson/HW 플러그인 전환성이 높아 CPU 다채널 기본으로 채택(포화 시 `offset` 지터·메모리 트레이드오프 명시). GPU 환경(4ch 4K30)에서는 `CUDA NVDEC→NVENC`가 CPU **95.9%(`7.44 → 0.31 cores`)**, RSS **90%(`2,611 → 270 MiB`)** 절감. |
| **ADR-7** | **선택형 `Lock-Free SPSC RingBuffer` + `atomic` 배치 상태 집계** | 단일 뮤텍스 `EncodeFanout` + 프레임당 `StatusBoard` 락 | 16ch 고빈도 GTest 5회 중앙값 실측에서 SPSC는 `p99` 지터를 **11.2%(`373.6 → 331.9 us`)** 줄였고, 50 ms 배치 집계는 `StatusBoard` 락을 **97.9%(`32,000 → 667회`, 4.76× 가속)** 절감했으며 Clang 14 TSan 20회 스트레스에서 레이스 0건을 검증했다. |
| **ADR-8** | **상용 하드닝 4종 (제어 대상 격리 · 전 파일 `fdatasync`/디렉터리 `fsync` · O(1) `SyncMonitor`/배치 `statvfs`/중복 풀 제거 · `DropPolicy` & `hardware_time`)** | v1 공용 제어 / `.yuv` 한정 `fdatasync` / O(N) 힙 / 단일 엄격 드롭 | 다중 차량 오작동(`target_collector_id` + 장치 토픽 + `--disable-remote-control`), 정전 유실(전 파일 `fdatasync` + `.part`/상위 디렉터리 `fsync`), 장기 운전 메모리 누적(10만 표본 `155 KiB` 고정 히스토그램), 초당 480회 `statvfs` 캐싱, 1채널 단절 격리(`--drop-policy preserve`) 및 `SyncBasis::Hardware` `hardware_time` 판정을 기존 v1 계약·47/47 Full Smoke 100% 하위 호환으로 해결. |

---

## 9. 장애 모드 및 복구 분석 (FMEA)

| 장애 모드 | 감지 수단 | 격리 및 시스템 동작 | 복구 절차 및 실측 결과 |
|---|---|---|---|
| **단일 채널 캡처 지연 / 프레임 결손** | 조립기 마감(`target + period/2`) 또는 `Missing` 반환 | 해당 틱 세트 전체 폐기(`Timeout`/`Missing`), 타 채널 버퍼 즉시 반납, `sets.csv` 기록 | 다음 틱부터 자동 정상화. 3회 연속 실패 시 `locked=false`, 30회 연속 통과 시 재잠금. |
| **인코더/디스크 처리량 부족 (과부하)** | `storage.wait_for_space()` 실패 또는 `EncodeFanout::try_push()` 거부 | 세트 단위 `DropReason::Overload` 폐기, `sync_passed`는 유지, 기존 인코딩 중 프레임 무손실 유지 | 부하 해소 시 즉시 복귀. `taskset 0,2` 실측 `verify_run.py PASS`. |
| **디스크 용량 부족 / 쓰기·rename 오류** | `check_space()` (`min_free_bytes`), `fwrite`/`fflush`/`fclose`/`rename` 예외 | `Session::abort()` → `SegmentWriter::abort()`, 열린 `.part` 비공개 유지, `Controller`가 `failed` 전이 및 `last_error` 기록 | 용량 확보 후 MQTT `start` 명령으로 새 `Session` 재기동 (이전 완료 구간은 무손실 보존). |
| **HTTP API 서버 다운 / 타임아웃** | `libcurl` 연결(2 s)/전체(4 s) 타임아웃, 비-2xx 응답 | 예외 삼키고 `http_failures` 증가, 녹화 파이프라인 영향 없음, 25초 절대 격자 유지 | API 복구 후 다음 주기 자동 200 복귀. Full E2E 실측 **`T_recover = 18.841 s`** (outage 49.970 s). |
| **MQTT 브로커 재시작 / 네트워크 단절** | `libmosquitto` 비동기 루프 단절 감지 | 브로커가 LWT `offline` 발행, 수집기 백오프 재연결 후 `online` 재발행 및 `video/control` 재구독 | 브로커 복구 후 자동 재연결·제어 재개. Full E2E 실측 **`T_recover = 4.030 s`** (outage 5.683 s). |
| **수집기 비정상 종료 (`SIGKILL`)** | 브로커 LWT `offline`, 서버 `stale=true` (`>= 60 s`) | 열린 `segment_NNN.part/`만 디스크에 남고 직전 완료 구간은 무손실 유지 | 재기동 시 `boot_seq` 증가, `incomplete_segments` 집계 보고, 정상 `start` 재개 (`ST-15` 검증 완료). |

---

## 10. 품질 보증 및 검증 전략

검증은 속도와 신뢰 범위에 따라 5단계 피라미드로 계층화했으며, 모든 저장물 검증은 제품 코드와 독립된 단일 검증기([tools/verify_run.py](../tools/verify_run.py))로 일원화했다.

1. **GTest 단위 테스트 (9개 바이너리, 153케이스)**: `FakeClock` 기반 결정적 시간·경계 테스트, `TYPED_TEST_SUITE` LSP 계약(14건), `StrictMock`+`InSequence` GMock 상호작용(5건), 13개 장애 주입 매트릭스.
2. **GTest 통합 테스트 (4개 바이너리, 37케이스)**: 실제 `libx264`, OpenCV `FileVideoSource`, `LatestFrameGrabber`, `RawFileEncoder`, `PreloadedVideoSource`, `libcurl`/`status_json` 검증.
3. **독립 검증기 반례 TDD (`tests/tools/test_verifiers.py`, 22케이스)**: `SPS` 제거(ffprobe는 0으로 종료하나 Annex-B 검사에서 차단), 첫 프레임 P-slice, 전 채널 동시 1프레임 밀림(상호 비교는 통과하나 바코드·원본 정답표 대조에서 차단), `byte_offset+1`, `2,000,001 ns` 오차 허용 위조 등 7종 반례를 실제 `ffmpeg`로 생성해 검증기 신뢰도를 먼저 입증.
4. **Quality Gate (`tools/gate.sh`, 180 s)**: Release + `shellcheck` + `clang-tidy` (29 TUs, 0 경고) + `ASan+UBSan` + `Clang 14 TSan` (`setarch -R` + 동시성 50회 반복 + 100회 재시작) + `SV_CORE_ONLY` 빌드 일괄 통과.
5. **Full E2E Smoke (`tools/smoke_test.sh --full`, 174 s, 47/47 PASS) & 4채널 벤치마크 (`tools/bench_suite.sh`)**: 실제 Docker Compose 스택에서 API/Broker 장애 주입·`SIGKILL`·복구 MTTR을 실측하고, 멀티코덱·레이트 컨트롤·vCPU 제한·소크 안정성을 정량 리포트로 자동 생성한다.

---

## 11. 산업화·상업화 확장 아키텍처

현재 구현은 과제 범위의 하드웨어 비의존 시뮬레이션과 로컬 관제를 완결하며, 실제 자율주행 데이터 수집 차량(Edge) 및 플릿 운영 서비스(Cloud)로 확장할 때 기존 인터페이스를 유지한 채 다음 컴포넌트를 플러그인 형태로 추가할 수 있다.

| 영역 | 현재 구현 | 상용화 확장 방안 |
|---|---|---|
| **하드웨어 동기화** | `IVideoSource` + `SourceTraits` (`clock_domain`, `reference_event` 예약) | GMSL2 Deserializer(MAX9296) FSYNC 트리거 + PTP(IEEE 1588, `ptp4l`/`phc2sys`) 연동 어댑터 추가 → `sync_basis=hardware`, `exposure_verified=true` 자동 승격 |
| **하드웨어 가속 인코딩** | `IEncoder` (`X264Encoder` CPU) | Jetson `NvVideoEncoder`(V4L2 M2M) 또는 `NVENC` 구현체 추가. CPU 점유율을 1코어 미만으로 낮추고 4–8채널 `H.265` 4K/60fps 실시간 인코딩 지원 |
| **컨테이너 및 원격 스토리지** | Raw Annex-B `.h264` + 사이드카 CSV + 로컬 ext4 | 구간 완료(`CommitHandler`) 훅에 fMP4/MCAP 패키징 및 비동기 업로더(S3/MinIO, 체크섬 검증·대역폭 제한·로컬 Ring-Buffer 디스크 순환 삭제) 연결 |
| **보안 및 다중 수집기 관제** | `network.tls` 설정 슬롯 예약, `collector_id` 멀티테넌트 저장소 | 공용 `video/control`을 `v2/{tenant}/{device}/control\|status\|availability\|result`로 격리 + mTLS·인증서 신원 대조·MQTT ACL·상태/제어 스위치 분리, 100대+ 규모에서 SQLite 단일 쓰기 락 분리(수신 큐/PostgreSQL) |
| **운영 관측성 및 복원력** | HTTP/MQTT 상태 JSON, `incomplete_segments` 집계 | Prometheus `/metrics`(채널별 드롭 사유·단계별 p99·GPU/NVMe 온도), `SyncMonitor` 고정 크기 히스토그램 전환(장기 운전 O(N) 힙 방지), `fs::space()` 주기/바이트 배치 조회, 라이브 중복 `BufferPool` 제거, `fdatasync`/상위 디렉터리 `fsync` 정전 내구성 강화, 16세션 NVENC T0 사전 예열 검증, 증거 보존 부분 기록 모드, 하드웨어 `/dev/watchdog` + A/B 파티션 OTA |
