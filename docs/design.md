# SV Recorder 시스템 설계 문서

**문서 버전 2.3** · C++17 수집기 `sv_recorder`와 FastAPI 관제 서버

[인터페이스·설정 계약](CONTRACTS.md) · [TEST_SPECIFICATION.md](TEST_SPECIFICATION.md) · [스모크 보고서](reports/smoke/88a56280d44c-20261213T142807Z-933/smoke_report.md) · [perf_report.md](reports/perf_report.md) · [zero_copy_bench_report.md](reports/zero_copy_bench_report.md) · [gst_vs_ffmpeg_16ch_3run.md](reports/gst_vs_ffmpeg_16ch_3run.md) · [spsc_16ch_report.md](reports/spsc_16ch_report.md)

## 1. 요구사항과 검증 범위

### 1.1 시스템 목적과 범위

과제의 검증 대상은 **3–4채널 1920×1080, 20–30 fps** 영상과 온도·습도·가속도 데이터다. 수집기는 실제 GMSL 보드 없이 파일, 웹캠, 네트워크 스트림으로 카메라를 대체한다. 매 틱마다 채널 간 시각 차이를 검사한 뒤 승인한 영상만 libx264로 인코딩한다. 영상과 센서의 저장 구간은 같은 시계를 따른다.

| 구분 | 범위 |
|---|---|
| 기본 실행 | 합성 영상 3채널, FHD 25/1 fps, x264 CRF 23, 180초 구간, 모의 센서 10 Hz와 시드 42. `strict`, `mutex`, 상태 집계 50 ms. 네트워크와 원격 제어를 켜고 대상 ID는 선택 사항으로 둔다. |
| 구현 범위 | [설정 검사](../src/core/config.cpp)는 1–16채널, 짝수 양의 해상도, 표현 가능한 양의 유리수 프레임률을 허용한다. FHD와 4K에서 비교한 파일 입력 백엔드는 OpenCV(기본), FFmpeg CPU, GStreamer, CUDA NVDEC 네 가지다. NVENC는 선택형 출력이다. |
| 실측 범위 | §8의 M4는 4채널 FHD 30 fps 시험이다. 16채널 부하와 4K 가속은 별도 확장 시험이다. 설정 가능 범위 전체에서 같은 처리율을 보장하지 않는다. |
| 동기화 근거 | 2 ms는 승인에 참여한 채널의 시각 차이 상한이다. 시뮬레이션과 호스트 관측 결과만으로 물리 센서의 동시 노출을 입증할 수 없다. 실제 하드웨어 검증 범위는 §11에 정리했다. |

### 1.2 시스템 불변식

번호는 [테스트 명세 §3](TEST_SPECIFICATION.md)와 [명세 생성기](../tools/gen_gtest_docs.py)를 따른다. `tick`은 시도한 영상 세트의 번호이며 저장한 프레임의 연속 순번과 다를 수 있다.

| ID | 불변식 | 구현과 판정 기준 |
|---|---|---|
| **INV-1** | 세트 단위 정합성 | `strict`에서는 모든 트랙의 틱 열이 승인 틱 열과 같다. `preserve`에서는 채널 i의 `missing_mask` 비트가 0인 승인 틱만 해당 트랙에 기록한다. `SegmentWriter`가 순서까지 대조한다. |
| **INV-2** | 구간 단독 디코딩 | 각 채널에서 구간의 첫 실제 입력에 IDR을 요청한다. 비어 있지 않은 H.264 구간은 첫 VCL이 IDR이고 앞에 SPS/PPS가 있어야 한다. |
| **INV-3** | 손실·폐기 회계 보존 | `expected_sets = missing + timeout + offset + sync_passed`, `sync_passed = accepted_sets + overload`, `dropped_sets = missing + timeout + offset + overload`. 부분 승인도 한 세트다. |
| **INV-4** | 정직한 2 ms 오차 검증과 노출 근거 분리 | 승인 오차는 2,000,000 ns 이하다. 측정 가능한 초과 표본도 max와 p99에 넣고 모든 판정의 성공률을 보고한다. `sync_basis`와 `exposure_verified`로 근거를 구별한다. |
| **INV-5** | 완결 구간만 원자적 공개 | 생산자 완료, 틱 대조, 파일 동기화와 크기 확인을 거쳐 디렉터리 하나를 `rename()`으로 공개한다. 부모 디렉터리 동기화 후에만 `saved_files`를 갱신한다. |
| **INV-6** | 비블로킹 취소와 누수 방지 | 취소 요청과 스레드 회수를 분리한다. `StopState`와 큐의 `close/abort`가 대기자를 깨우고 `JoiningThread`와 RAII가 스레드·버퍼를 회수한다. 외부 장치 호출의 반환 시간은 드라이버에 달려 있다. |
| **INV-7** | 세션 무오염 재시작과 단조 순서 | 새 녹화마다 `run_id`, 큐, 풀, 프라미스와 세션 통계를 새로 만든다. 프로세스에는 명령 이력과 보고 순번을 유지한다. 서버는 수집기별 `(boot_seq, status_seq)`가 증가할 때만 상태 본문을 교체한다. |

### 1.3 요구사항 추적표

| 과제 | 구현 경계 | 확인 방법 |
|---|---|---|
| REQ-3.1 입력 추상화 | `IVideoSource`, `ISensorSource`, `LatestFrameGrabber` | §2.3 대응표, `sv_unit_lsp_contracts`, 미디어·센서 통합 시험 |
| REQ-3.2 비동기 처리·동기화 | `Session`, `FrameSetAssembler`, `SyncMonitor` | `sets.csv` 재계산, `GET /status`의 `sync_status`, `sv_unit_sync_and_assembler` |
| REQ-3.3 인코딩·분할 저장 | `X264Encoder`, `SegmentClock`, `SegmentWriter` | `sv_integration_media`, [H.264 검사](../tools/h264_inspect.py), §10 저장물 검증 |
| REQ-3.4 HTTP 상태 전송 | `StatusReporter`, `CurlClient` | `sv_integration_net`, 서버의 `last_http_at` |
| REQ-3.5 MQTT 제어·상태 | `MqttClient`, `Controller`, `MqttBridge` | 양쪽 제어 토픽과 비활성화 시험, 명령 결과 조회 |
| REQ-3.6 OpenAPI 서버 | FastAPI, SQLite, Compose | [OpenAPI 명세](../server/openapi.json), [서버 계약 시험](../server/tests/test_api_contract.py), [장애 시나리오](../tests/e2e/run_e2e_timeline.py) |
| REQ-3.7 테스트·문서 | 단위·통합·저장물·종단 시험 | §10, [테스트 명세](TEST_SPECIFICATION.md), [실행 안내](../README.md) |

## 2. 시스템 구조

### 2.1 배포와 데이터 흐름

[Compose](../compose.yaml)는 API와 브로커를 실행한다. 호스트의 수집기는 관제 연결이 끊겨도 로컬 디스크에 기록을 계속한다. HTTP와 MQTT는 같은 상태 스키마를 사용한다.

```mermaid
flowchart LR
    V["파일·합성·웹캠·네트워크 영상"]
    S["센서 (CSV 또는 mt19937)"]
    subgraph Recorder["sv_recorder (호스트)"]
        C["Controller"]
        P["Session<br/>OpenCV · FFmpeg CPU · GStreamer · CUDA NVDEC<br/>x264 · Raw · NVENC"]
        B["StatusBoard"]
        H["StatusReporter"]
        M["MqttClient"]
        C --> P
        P --> B
        C --> B
        B --> H
        B --> M
        M -->|"명령 큐"| C
    end
    subgraph Stack["Docker Compose"]
        Q["Mosquitto (1883)"]
        A["FastAPI (8000)"]
        DB[("SQLite")]
        A -->|"공용 또는 대상별 제어"| Q
        Q -->|"video/status"| A
        A <--> DB
    end
    V --> P
    S --> P
    P --> D["구간 디렉터리<br/>영상 · CSV · manifest.json"]
    H -->|"POST /status"| A
    M -->|"video/status · video/availability"| Q
    Q -->|"video/control · video/{id}/control"| M
    U["운영자"] -->|"POST /control · GET /status"| A
```

### 2.2 C++ 모듈 의존성

화살표는 [CMake 타깃](../CMakeLists.txt)이 링크하는 방향이다. 실행 파일이 구체적인 어댑터를 골라 인터페이스로 전달한다.

```mermaid
flowchart TB
    APP["sv_recorder (CLI · JSON · 팩토리 · 메인 루프)"]
    MEDIA["sv_media<br/>OpenCV · x264<br/>선택형 FFmpeg CPU · GStreamer · CUDA NVDEC/NVENC"]
    BENCH["sv_bench<br/>PreloadedVideoSource · RawFileEncoder · NullSink"]
    NET["sv_net<br/>libcurl · libmosquitto · nlohmann_json"]
    CORE["sv_core<br/>시계 · 센서 · 합성 영상 · 조립 · 저장 · 제어<br/>C++17 · Threads · POSIX"]
    APP --> MEDIA
    APP --> BENCH
    APP --> NET
    APP --> CORE
    BENCH --> MEDIA
    MEDIA --> CORE
    NET --> CORE
```

`sv_core`는 외부 미디어·네트워크 SDK 없이 빌드된다. 저장에는 POSIX `fdatasync`와 디렉터리 `fsync`를 쓴다. `SV_CORE_ONLY=ON`이면 코어와 해당 시험만 빌드할 수 있다. Clang TSan 프리셋이 이 구성을 사용한다.

`sv_media`는 OpenCV와 x264를 요구한다. `pkg-config`로 FFmpeg와 GStreamer를 찾으면 각각 `SV_HAS_FFMPEG`와 `SV_HAS_GSTREAMER`를 정의한다. FFmpeg 빌드에서 CUDA 디코드와 NVENC 경로도 컴파일한다. 실행 시 디코더, 플러그인, GPU와 인코더 세션을 사용할 수 있는지는 별도 조건이다.

### 2.3 클래스 관계와 과제 명칭 대응

`Controller`는 동시에 최대 한 세션을 관리한다. `Session`은 소스와 인코더를 담은 `SessionResources`를 소유하고 싱크를 만든다. 그림에서 채운 마름모는 소유 관계, 점선 삼각형은 인터페이스 구현을 뜻한다. `FrameSetAssembler`는 세션의 조립 스레드 안에서 생성한다.

```mermaid
classDiagram
    direction LR
    class IVideoSource {
        <<interface>>
        +traits()
        +read()
        +request_stop()
    }
    class ISensorSource {
        <<interface>>
        +read()
    }
    class IEncoder {
        <<interface>>
        +encode()
        +flush()
    }
    class ISegmentSink {
        <<interface>>
        +write()
        +finish()
        +abort()
    }
    class IHttpClient {
        <<interface>>
        +post()
    }
    class IMqttClient {
        <<interface>>
        +start()
        +publish()
        +stop()
    }
    class IClock {
        <<interface>>
        +now()
        +utc_now()
        +wait_until()
    }
    Controller o-- "0..1" Session
    Controller --> StatusBoard
    Session --> StatusBoard
    Session --> IClock
    StatusReporter --> StatusBoard
    StatusReporter --> IClock
    StatusReporter --> IHttpClient
    IHttpClient <|.. CurlClient
    IClock <|.. SystemClock
    IMqttClient <|.. MqttClient
    MqttClient ..> Controller : command queue
    Session *-- SessionResources
    Session *-- "1..16" BufferPool
    Session *-- FrameSetAssembler
    Session *-- SyncMonitor
    Session *-- EncodeFanout
    Session *-- BoundedQueue : storage
    Session *-- ISegmentSink
    EncodeFanout *-- "0..16" SpscRingBuffer : spsc
    SessionResources *-- "1..16" IVideoSource
    SessionResources *-- ISensorSource
    SessionResources *-- "1..16" IEncoder
    IVideoSource <|.. FileVideoSource
    IVideoSource <|.. FfmpegSource : FfmpegVideoSource
    IVideoSource <|.. GStreamerSource : GStreamerVideoSource
    IVideoSource <|.. CudaSource : CudaVideoSource
    IVideoSource <|.. SyntheticVideoSource
    IVideoSource <|.. PreloadedVideoSource
    IVideoSource <|.. LiveVideoSource
    note for LiveVideoSource "WebcamVideoSource / NetworkStreamVideoSource"
    IVideoSource <|.. LatestFrameGrabber
    LatestFrameGrabber *-- IVideoSource : wrapped
    IVideoSource ..> PreparedFrame : read
    PreparedFrame *-- BufferLease : lease
    PreparedFrame *-- HwFrameHandle : hw
    ISensorSource <|.. CsvSensorSource
    ISensorSource <|.. SimulatedSensorSource
    IEncoder <|.. X264Encoder
    IEncoder <|.. NvencEncoder
    IEncoder <|.. RawFileEncoder
    ISegmentSink <|.. SegmentWriter
    ISegmentSink <|.. NullSink
```

그림의 상자에는 실제 C++ 이름을, 구현선과 메모에는 입력 역할을 적었다. [인터페이스](../include/sv/interfaces.hpp)와 [팩토리](../src/app/factory.cpp)를 기준으로 보면 웹캠과 네트워크는 장치를 여는 방식만 다르고 같은 클래스를 쓴다.

| 과제 명칭 또는 확장 역할 | 실제 C++ 구현 | 생성 경로 |
|---|---|---|
| `IVideoSource` → `FileVideoSource` | OpenCV `FileVideoSource` | `make_file_source` |
| `WebcamVideoSource` | `LatestFrameGrabber`가 감싼 `LiveVideoSource` | `make_webcam_source` → `make_live_source` |
| `NetworkStreamVideoSource` | 같은 구현에 URL과 열기·읽기 제한 시간 적용 | `make_network_source` → `make_live_source` |
| `ISensorSource` → `CsvSensorSource`, `SimulatedSensorSource` | CSV 또는 `std::mt19937` | `make_resources`가 직접 생성 |
| FFmpeg CPU, GStreamer, CUDA 파일 입력 | `FfmpegSource`, `GStreamerSource`, `CudaSource` | `make_ffmpeg_source`, `make_gstreamer_source`, `make_cuda_source` |
| 합성·사전 디코딩 입력 | `SyntheticVideoSource`, `PreloadedVideoSource` | `make_source`에서 직접 생성 또는 `make_preloaded_source` |
| H.264, HEVC, Raw 인코딩 | `IEncoder` → `X264Encoder`, `NvencEncoder`, `RawFileEncoder` | `make_x264_encoder`, `make_nvenc_encoder`, `make_raw_encoder` |
| 구간 저장·무저장 | `ISegmentSink` → `SegmentWriter`, `NullSink` | 세션 기본 생성 또는 `make_null_sink` |

## 3. 스레드와 실행 순서

### 3.1 작업 스레드와 상태 집계

[Session](../src/core/session.cpp)은 캡처 N개, 인코더 N개, 조립기·센서·저장 각 1개로 총 `2N + 3`개 스레드를 시작한다. 4채널이면 11개다. 메인 루프, HTTP 보고, MQTT 루프, 라이브 입력별 백그라운드 읽기와 코덱 내부 스레드는 이 수에서 제외한다.

```mermaid
flowchart LR
    C["캡처 × N"] -->|"gate · 채널별 입력 슬롯"| A["조립기<br/>FrameSetAssembler · SyncMonitor"]
    A -->|"일괄 승인"| F["EncodeFanout<br/>mutex 또는 채널별 SPSC"]
    F --> E["인코더 × N"]
    A -->|"SetRecord · SegmentDone"| Q["BoundedQueue (WriteEvent)"]
    E -->|"AccessUnit · SegmentDone"| Q
    S["센서"] -->|"SensorSample · SegmentDone"| Q
    Q --> W["저장<br/>OutputProgress · SegmentWriter"]
    A -.-> B["StatusBoard"]
    E -.->|"인코딩 누적값"| B
    W -.->|"커밋 통지"| B
```

조립기는 게시 시각이 있는 채널의 프레임 수와 세대, 인코더는 출력한 프레임 수를 채널별 `atomic`에 누적한다. `SyncMonitor`는 매 틱 판정을 반영한다. `refresh_status`는 기본 **50 ms** 간격으로 누적값을 읽어 보드에 반영한다. 별도 타이머 스레드 없이 틱 처리와 메인 루프의 완료 조회 때 갱신 시점을 검사한다. `--status-batch-ms 0`은 틱마다 갱신한다. 구간 경계, 커밋, 종료와 잠금 만료 때도 상태를 갱신한다.

채널별 `fps`, `encoded_fps`, `written_fps`는 각각 게시·인코딩·커밋 누적 건수를 경과 시간과 다음 예정 틱 시각 중 큰 값으로 나눈다. `preserve`의 기록률은 해당 채널의 실제 커밋 건수로 계산한다. HTTP와 MQTT 송신 주기는 §6.3을 따른다.

### 3.2 백프레셔와 승인 단위

[EncodeFanout](../src/core/encode_fanout.cpp)의 생산자는 조립기 하나다. `FrameSetAssembler`가 동기화를 통과시킨 채널만 번호순으로 한 번씩 전달한다. 동일 채널 중복, 역순, 빈 작업 목록을 거부한다.

| 단계 | 동작 |
|---|---|
| 캡처 | CPU 슬롯이 없으면 `try_acquire()`가 즉시 빈 리스를 반환한다. 파일은 해당 프레임을 지나가고 `Missing`을 보고한다. |
| 저장 큐 확인 | `storage.wait_for_space`로 `min(storage_capacity, jobs.size() + 1)`칸을 최대 `min(period/8, 2 ms)` 동안 확인한다. 다른 생산자도 쓸 수 있어 이 단계에서 공간을 예약하지 않는다. |
| `QueueMode::Mutex` (기본) | 한 뮤텍스 아래 모든 대상 큐에 자리가 있는지 확인하고 전부 삽입한 뒤 대기자를 깨운다. 기본 깊이는 채널당 3이다. |
| `QueueMode::LockFreeSpsc` (선택) | 채널마다 생산자 1개와 소비자 1개가 [SpscRingBuffer](../include/sv/spsc_ring_buffer.hpp)를 쓴다. 물리 용량은 최소 2부터 2의 거듭제곱으로 올리되 승인 한도는 설정 깊이다. 모든 대상의 여유를 먼저 확인하고 차례로 게시한다. 빈 큐의 대기와 깨우기는 채널별 뮤텍스와 `condition_variable`을 쓴다. |
| 최종 판정 | 저장 여유가 부족하거나 `try_push`가 실패하면 대상 전체를 `overload`로 폐기한다. 성공하면 각 인코더가 독립적으로 꺼낸다. 인코딩한 `AccessUnit`은 저장 큐에 자리가 날 때까지 기다려 넣는다. |

두 모드 모두 승인 단위는 선택한 채널 전체다. SPSC에서 소비자들이 새 항목을 관측하는 순간은 서로 다를 수 있다. 기본 64칸인 저장 큐는 두 모드에서 모두 [BoundedQueue](../include/sv/bounded_queue.hpp)를 사용한다.

### 3.3 잠금 순서와 소유자

- [Controller](../src/core/controller.cpp)는 소유 스레드에서만 상태 전이와 `join`을 수행한다. 전용 상태 뮤텍스는 없다. MQTT 콜백은 [메인 루프](../src/app/main.cpp)의 256칸 명령 큐에 넣고, 메인 루프가 `submit`으로 컨트롤러 내부의 256칸 큐에 전달한다. 둘 다 `try_push`이므로 포화 시 명령이 들어가지 않을 수 있다. `poll`이 명령을 처리한다.
- `Session::Impl::gate`는 현재 틱, 입력 슬롯과 수신 수, EOF, 영상 종료 여부, 센서 진행 한도를 보호한다. 조립기는 입력 벡터를 교환하고 다음 틱을 연 뒤 잠금을 풀고 판정·팬아웃·저장을 수행한다.
- [StatusBoard::update](../src/core/status.cpp)는 보드 잠금을 잡고 콜백을 실행한다. `refresh_status`는 그 안에서 `monitor->sync_status`와 `fanout.queue_length`를 차례로 조회한다. `observe`와 `try_push`는 각각 내부 잠금을 해제한 뒤 보드 갱신 단계로 넘어간다.
- [SegmentWriter](../src/core/segment_writer.cpp)는 `write` 또는 `finish`의 잠금을 유지한 채 커밋을 마치고 활성 목록에서 구간을 꺼낸 다음 `on_commit`을 실행한다. 이 콜백은 `board.record_segment`와 `refresh_status`를 순서대로 호출한다. 잠금 방향은 **저장기 → 보드 → 모니터 또는 팬아웃**이다. 보드 콜백에서 저장기를 다시 호출하면 안 된다. 상태 전이 알림과 HTTP·MQTT 송신은 보드 잠금을 놓은 뒤 수행한다.

### 3.4 정상 종료와 예외 전파

```mermaid
sequenceDiagram
    participant C as Controller
    participant S as Session
    participant A as 캡처·조립·센서
    participant E as 인코더 × N
    participant W as 저장 스레드
    alt 정상 종료
        opt 명시적 stop 또는 종료 신호
            C->>S: request_stop
            S->>A: 영상과 센서 취소 요청
        end
        Note over A,E: 영상 EOF 또는 틱 한도에서도 조립 종료
        A->>E: fanout.close 후 잔여 작업 처리
        A->>W: 조립기와 센서의 종료 표지
        E->>W: flush 출력과 채널별 종료 표지
        S->>W: 마지막 생산자가 storage.close 호출
        W->>W: 큐 소진 후 sink.finish
        C->>S: join으로 스레드와 future 회수
        S-->>C: 정상 반환
    else 작업 중 예외
        E-->>S: 예외 포착 예시
        S->>W: storage.abort
        S->>E: fanout.abort
        S->>A: stop과 대기 해제
        W->>W: 중단 시 sink.abort
        C->>S: join
        S-->>C: 회수 순서상 첫 예외 재전파
        C->>C: failed로 전이
    end
```

명시적 중지에서는 `join`이 남은 작업을 기다린다. 자연 종료에서는 저장 스레드가 종료를 표시하면 `poll`이 `stop`을 호출해 회수한다. 각 스레드는 `std::promise<void>`에 결과를 남긴다. `Session::Impl::drain`은 모든 스레드를 조인하고 `future.get()`을 등록 순서대로 호출한다. 실행 중 실패가 여러 개라면 **저장 → 인코더 채널순 → 센서 → 캡처 채널순 → 조립기** 순서에서 첫 예외를 골라 `join`이 재전파한다. 기동 자체가 실패하면 부분 기동한 스레드를 회수한 뒤 원래 기동 예외를 보고한다.

### 3.5 정상 1틱 데이터 파이프라인

아래 그림은 한 틱의 판정과 그 틱이 속한 구간의 커밋을 이어서 보여준다. 구간은 여러 틱을 포함한다. 조립 스레드가 `FrameSetAssembler`의 판정을 받아 큐 여유와 과부하 여부를 최종 결정한다.

```mermaid
sequenceDiagram
    participant C as Capture × N
    participant A as 조립 스레드
    participant D as FrameSetAssembler
    participant F as EncodeFanout
    participant E as Encoder × N
    participant Q as 저장 큐
    participant W as SegmentWriter
    C->>A: 채널별 PreparedFrame 또는 Missing
    A->>D: 마감 시각과 입력 벡터로 assemble
    alt timeout 또는 missing 또는 offset
        D-->>A: 폐기 사유와 빈 작업 목록
    else 동기화 통과
        D-->>A: 승인 후보와 선택 채널의 작업
        A->>Q: wait_for_space
        alt 저장 공간 부족
            A->>A: overload
        else 저장 공간 확인
            A->>F: try_push
            alt 대상 큐 포화
                F-->>A: 거부 후 overload
            else 일괄 승인
                F-->>A: accepted
                F-->>E: 채널별 pop으로 EncodeJob 전달
                E->>Q: encode 출력 AccessUnit
            end
        end
    end
    A->>A: SyncMonitor에 최종 판정 반영
    A->>Q: 승인과 폐기 모두 SetRecord
    Q->>W: OutputProgress를 거쳐 이벤트 전달
    opt 구간 경계 또는 종료
        A->>Q: 조립기 SegmentDone
        Note over Q,W: 센서 완료와 채널별 실제 출력 수 대조
        Q->>W: 생산자별 SegmentDone
        W->>W: 트랙별 틱 대조와 모든 파일 fdatasync
        W->>W: .part 디렉터리 fsync
        W->>W: rename 후 부모 디렉터리 fsync
        W->>W: 커밋 콜백으로 StatusBoard 갱신
    end
```

`SetRecord`와 `AccessUnit`의 저장 큐 도착 순서는 바뀔 수 있다. 저장 스레드의 `OutputProgress`가 두 흐름을 대조하고, 커밋 콜백이 직접 공유 `StatusBoard`를 갱신한다. 조립기는 이 통지를 기다리지 않는다.

### 3.6 원격 제어와 상태 보고

다음은 `--idle`로 대기 중인 수집기에 새 시작 명령을 보내는 예다. `video/[<id>/]control`은 공용 또는 수집기별 토픽을 줄여 쓴 표기다. HTTP 보고 스레드는 세션 시작 전부터 동작한다.

```mermaid
sequenceDiagram
    participant U as 운영자
    participant A as FastAPI · MQTT 브리지
    participant B as Mosquitto
    participant M as MqttClient · 메인 루프
    participant C as Controller
    participant S as Session
    participant R as StatusReporter
    U->>A: POST /control 요청
    alt target_collector_id 지정
        A->>B: video/sv-01/control
    else 대상 생략
        A->>B: video/control
    end
    B-->>A: QoS 1 PUBACK
    A-->>U: 202와 command_id
    B->>M: 제어 메시지
    M->>C: Controller.submit 후 poll
    C->>C: 대상과 중복 및 부팅 번호 확인
    alt 새로 시작할 수 있는 명령
        C->>S: Session.start
        S-->>C: 세션 기동
        C-->>M: 상태 전이 알림
    else 대상 불일치 또는 중복
        C->>C: 결과만 기록
    end
    par 상태 전이와 명령 결과 또는 5초 주기
        M->>B: video/status
        B->>A: 상태 저장
    and 프로세스 시작과 25초 주기
        R->>A: POST /status
        A-->>R: 200과 accepted
    end
    U->>A: GET /status?collector_id=sv-01
    A-->>U: state · last_command_result · sync_status · saved_files
```

브로커의 발행 확인과 수집기 처리 순서는 독립적이다. `202`를 받은 뒤 `GET /status`로 같은 `last_command_id`의 결과와 `state`를 확인한다. 첫 구간이 커밋되어야 `saved_files`에 경로가 나타난다.

## 4. 동기화와 손실 판정

### 4.1 틱 스케줄

세션은 `steady_clock`과 UTC를 읽고 각각에 `prefetch_ms`(기본 250 ms)를 더해 `T0`와 `T0_utc`를 정한다. 틱 k의 목표 시각은 `floor(k × fps_den × 10⁹ / fps_num)` ns다. [TickSchedule](../src/core/tick_schedule.cpp)은 이전 목표에 반올림한 주기를 더하지 않고 매 틱을 독립적으로 계산한다.

**64비트 몫·나머지 분해**에서 `n = fps_num`, `s = fps_den × 10⁹`로 놓는다. `k = qn + r`, `s = an + b`이면 결과는 `q × s + r × a + floor(r × b / n)`이다. `r`과 `b`는 32비트에 들어간다. 마지막 합이 부호 있는 64비트 범위를 넘는지 검사한다. 이 방식은 `30000/1001` fps에서도 틱 수에 따른 누적 오차를 피한다.

### 4.2 게시 시각, 마감과 드롭 정책

파일·합성 영상은 먼저 I420 또는 CUDA 프레임을 준비한다. `ready_ns > target_ns`이면 `Missing`으로 바꾼다. 각 캡처 스레드는 목표 시각까지 기다렸다가 **직접 시계를 읽어** `publish_ns`를 남긴다. 합성 소스는 지연과 틱별 드리프트를 주입할 수 있다. 이미 판정이 끝난 틱의 픽셀은 다음 틱에 넘기지 않는다.

라이브 입력은 `LiveVideoSource`가 `grab` 직후에 도착 시각을 기록한다. [LatestFrameGrabber](../src/media/latest_frame_grabber.cpp)는 백그라운드에서 읽은 프레임 중 최신 한 장만 보관한다. 캡처 스레드는 목표 시각에 슬롯을 한 번 소비한다. 새 프레임이 없거나 도착 시각이 없거나 프레임이 두 주기보다 오래됐으면 결손으로 처리한다.

[FrameSetAssembler](../src/core/frame_set_assembler.cpp)의 마감은 `target_ns + period_ns/2`다. 경곗값은 허용한다. 두 정책 모두 **영상 EOF에서 세션을 끝내고 `SourceError`를 예외로 전파**한다. 복구 가능한 결손의 처리만 달라진다.

| 상황 | `DropPolicy::StrictAllChannels` (기본) | `DropPolicy::PreserveAvailable` |
|---|---|---|
| 미도착, 게시 시각 없는 준비 프레임, 마감 초과 | `timeout`으로 전체 폐기 | 해당 채널을 마스킹 |
| 명시적 `Missing`, 풀 고갈, 준비 지연 | 앞선 시간 초과가 없으면 `missing`으로 전체 폐기 | 해당 채널을 마스킹 |
| 비교 대상 | 모든 채널 | `missing_mask`에서 해당 비트가 0인 생존 채널. 하나면 오차 0, 없으면 `timeout` 우선, 그다음 `missing` |
| 최대 시각 차이 > 2,000,000 ns | `offset`으로 전체 폐기 | 생존 그룹 전체를 `offset`으로 폐기 |
| 동기화 통과 후 큐 승인 실패 | `overload`로 전체 폐기 | 생존 그룹 전체를 `overload`로 폐기 |

예를 들어 3채널 중 채널 1만 늦고 나머지의 차이가 1 ms라면 `strict`는 그 틱을 버린다. `preserve`는 큐가 허용할 때 `missing_mask = 2`, `verdict = accepted`로 한 세트를 세고 채널 0과 2만 기록한다. 한 채널만 살아남은 틱의 오차 0은 다채널 동기화의 증거가 될 수 없다.

### 4.3 측정 근거와 상태 조회

`common_traits`는 모든 입력이 비실시간 시뮬레이션이면 `simulation`을 유지한다. 웹캠·스트림과 기준이 섞인 입력은 `host_observation`으로 처리한다. `source_clock` 또는 `hardware`를 유지하려면 모든 입력의 기준 종류, 비어 있지 않은 `clock_domain`과 `reference_event`가 같아야 한다. `exposure_verified`도 모든 소스가 참으로 선언해야 유지된다. 파일과 합성·OpenCV 라이브 입력은 모두 거짓이다.

세트의 오차는 참여 채널의 최댓값에서 최솟값을 뺀 값이다. `SyncBasis::Hardware`이고 참여 프레임 **전부**에 `hardware_time`이 있으면 그 시각을 비교한다. 하나라도 빠지면 그룹 전체를 `publish_ns`로 비교한다. 다른 기준도 게시 시각을 쓴다. 마감과 지각 시간은 항상 호스트 시각 기준이다. 세션의 `sync_basis`는 각 틱의 대체 여부를 나타내지 않는다. `sets.csv`에는 원시 하드웨어 시각이 없어 하드웨어 오차 재현에는 별도 계측이 필요하다.

[SyncMonitor](../src/core/sync_monitor.cpp)의 결과는 녹화 중 `GET /status`의 `sync_status`에서 확인할 수 있다.

- `accepted`와 `overload`는 동기화 통과다. 30회 연속 통과하면 `locked=true`가 된다. 3회 연속 실패, 관측한 `source_epoch` 변경, 마지막 통과 이후 1초 이상 경과 또는 정지 시 잠금이 풀린다.
- `sync_success_rate`는 `sync_passed / expected_sets`다. `written_sets`는 커밋 뒤에 증가한다. 동기화가 성공해도 저장 큐가 밀리면 기록률이 떨어진다.
- `max_offset_ms`와 `p99_offset_ms`에는 오차 초과로 탈락한 표본도 들어간다. 측정할 수 없는 틱은 분포에서 빼고 실패 건수에 반영한다. 최대값은 항상 정확하다. p99는 **4,096개**까지 정렬한 원본 표본에서 구한다. 4,097번째에 기존 표본을 **19,901개 버킷**으로 옮기고 원본 배열을 해제한다. 고정 카운터 배열은 159,208 B(약 155.5 KiB)다. 10 ms 미만은 1 µs, 10 ms 이상 1초 미만은 100 µs 단위이고 마지막 버킷은 1초 이상이다. p99는 해당 버킷의 하한을 반환한다.

## 5. 인코딩과 구간 저장

### 5.1 영상과 센서의 공통 구간

[SegmentClock](../src/core/segment_clock.cpp)은 T0 이후 시각 t를 길이 D의 반개구간 `[kD, (k+1)D)`에 배정한다. 영상에는 `target_ns`, 센서에는 `sample_ns`를 쓴다. 경계 시각은 다음 구간에 속한다. 음수 시각은 제외한다.

센서 스레드는 조립기가 다음 틱으로 열어 둔 시각보다 이른 표본만 기록한다. CSV는 원본 시각을 따르고 모의 센서는 `sensor_hz`로 일정을 만든다. 센서 EOF는 센서 스트림만 끝낸다. `valid=0`인 표본도 파일에는 남기지만 최신 센서 상태는 유효한 표본으로만 바꾼다. [join_sensors.py](../tools/join_sensors.py)로 저장 후 영상 목표 시각과 센서 표본을 연결할 수 있다.

### 5.2 구간 첫 프레임과 페이로드

- [X264Encoder](../src/media/x264_encoder.cpp)는 `ultrafast`, `zerolatency`, CRF, Annex B, 반복 헤더, 닫힌 GOP와 B 프레임 0개를 사용한다. 채널별 `last_segment_`가 바뀌면 `X264_TYPE_IDR`을 강제한다. 경계 틱이 빠져도 각 파일의 첫 실제 프레임 앞에 SPS/PPS가 온다.
- [NvencEncoder](../src/media/nvenc_encoder.cpp)는 CPU I420 또는 CUDA `AVFrame` 참조를 받고 첫 입력에서 인코더를 연다. VBR과 `cq`, `forced-idr`를 설정하고 구간 첫 입력을 I 프레임으로 지정한다. [CudaSource](../src/media/cuda_video_source.cpp)와 결합하면 디코딩한 픽셀을 CPU로 내려받지 않는다. 압축 패킷은 CPU의 `AccessUnit::bytes`로 복사한다.
- 두 인코더 모두 `set_id`를 출력 PTS와 대응시켜 지연 출력의 메타데이터를 찾고 종료 시 `flush`한다. x264도 다음 호출에서 무효화될 수 있는 NAL을 곧바로 복사한다. `raw`는 I420을 그대로 기록한다. `null`은 x264 인코딩을 수행하고 `NullSink`에서 출력을 버린다.

### 5.3 구간 공개와 장애 경계

```text
<out>/
  .sv_boot_seq
  run_<run_id>/
    segment_000/
      channel_0.h264        # 채널별 .h264, .h265 또는 .yuv
      sets.csv              # 틱별 시각, 마스크, 오차, 승인 또는 폐기 사유
      frames.csv            # 채널별 소스 번호, PTS, 플래그, 바이트 범위
      sensors.csv           # 표본 시각, 측정값, 유효 여부
      manifest.json         # segment_duration_ns, 범위, 회계, 파일 크기
    segment_001.part/       # 아직 공개하지 않은 구간
```

1. [SegmentWriter](../src/core/segment_writer.cpp)는 새 실행 디렉터리를 만들고 출력 루트를 `fsync`한다. 구간에 첫 이벤트가 들어오면 `.part`를 만든다. 트랙은 첫 출력이 있을 때만 생성한다. 승인 세트가 전혀 없으면 `video_empty=true`이고 CSV와 매니페스트만 남는다.
2. `SegmentDone`은 해당 생산자가 표시한 구간까지 출력을 마쳤다는 뜻이다. 다음 구간의 데이터도 이전 구간의 완료를 뜻한다. `OutputProgress`는 조립기가 닫은 구간의 채널별 기대 수와 실제 출력 수를 대조해 빈 트랙까지 완료 처리한다. `UINT64_MAX`는 스트림 종료다. 저장기는 조립기·센서·모든 인코더가 지나간 구간부터 순서대로 커밋한다. 정상적으로 큐를 비운 뒤 `finish`가 마지막 구간을 처리한다.
3. 트랙별 승인 틱 열과 실제 출력 틱 열이 일치해야 한다. 영상과 CSV 각각에 `fflush → fdatasync → fclose`를 수행하고 실제 크기를 확인한다. `manifest.json`도 같은 절차를 거친다. `files` 목록과 `total_files`에는 매니페스트 자체를 넣지 않는다. `segment_duration_ns`는 설정한 구간 길이로, 마지막 구간이 짧아도 동일하다.
4. **`.part` 디렉터리 `fsync` → `rename()` → 부모 실행 디렉터리 `fsync` → 커밋 통지** 순서로 처리한다. 이름 변경 전에 실패하면 미완성 디렉터리를 보존한다. 변경 후 부모 동기화가 실패하면 최종 경로가 보이더라도 통지가 누락될 수 있다. 재기동 시 `count_incomplete`가 남은 `.part` 수를 집계한다.
5. 부팅 번호는 [next_boot](../src/app/main.cpp)가 출력 루트에 `flock`을 잡고 직전 값 + 1과 현재 UTC 마이크로초 중 큰 값을 고른다. 임시 파일 쓰기와 `fsync`, `.sv_boot_seq`로 이름 변경, **부모 디렉터리 `fsync`**를 마친 뒤 보고를 시작한다.

`SpaceBudget`은 열린 구간끼리 `fs::space()` 결과를 공유한다. 구간 생성과 매니페스트 작성 전에 새로 조회한다. 쓰기 직전에도 누적 요청이 8 MiB에 이르거나 1초가 지났거나 최소 여유량(기본 64 MiB)을 제외한 잔여 공간이 쓰기 후 16 MiB 미만이 될 때 다시 조회한다. 다른 프로세스가 공간을 쓸 수도 있어 실제 쓰기 오류도 확인한다.

이 절차는 디렉터리 공개 시점과 커밋 통지 시점을 분리한다. `SIGKILL` 시험으로는 장치 캐시까지 포함한 물리 정전 내구성을 입증할 수 없다. 실제 전원 차단 시험이 필요하다.

## 6. 제어와 상태 보고

### 6.1 Controller 상태 전이

```mermaid
stateDiagram-v2
    [*] --> idle
    idle --> starting : start
    failed --> starting : 새 start
    failed --> idle : stop
    starting --> running : 세션 기동 성공
    starting --> stopping : 기동 중 취소
    starting --> failed : 초기화 실패
    running --> stopping : stop 또는 종료 감지
    stopping --> idle : 회수 성공
    stopping --> failed : 회수 중 예외
```

정상 EOF, 틱 한도, 작업 예외로 저장 스레드가 종료하면 `poll`이 `stop`을 호출한다. 실행 중 실패도 `stopping`에서 `join`을 거쳐 `failed`로 전이한다. `SIGINT`와 `SIGTERM`은 메인 루프를 끝내고 실행 중인 세션을 정리한다. 자동 시작 모드는 녹화 실패 시 종료 코드 1을 반환한다. `--idle` 프로세스는 원격 `stop` 후에도 살아 있어 새 명령을 받을 수 있다.

### 6.2 HTTP와 SQLite

[서버](../server/app/main.py)의 Swagger UI는 `/docs`, 런타임 OpenAPI 명세는 `/openapi.json`에 있다. 기본 [SqliteStatusStore](../server/app/store.py)는 상태와 발행을 확인한 명령을 보존한다.

| 요청 | 처리와 응답 |
|---|---|
| `GET /healthz` | 프로세스가 응답하면 200을 반환한다. 수집기나 브로커의 준비 여부는 별도로 확인한다. |
| `POST /status` | 유효한 요청은 200을 반환한다. 수집기별 최신 순번이면 본문과 `received_at`을 바꾸고 `accepted=true`를 돌려준다. 중복·역순이면 `last_http_at`만 갱신한다. 스키마 위반과 `.part` 경로는 422다. |
| `GET /status` | 마지막으로 새 상태를 받은 수집기를 조회한다. `?collector_id=sv-01`로 한 대를 고를 수 있다. 미수신 시 404다. 응답에 `received_at`, `last_http_at`, `stale`을 추가한다. 최신 상태가 60초 이상 지났으면 `stale=true`다. `saved_files`는 최근 50건, `total_files`는 해당 실행의 누적 건수다. |
| `POST /control` | 새 명령의 브로커 확인을 받으면 202와 `command_id`를 돌려준다. 이미 확인한 같은 ID와 본문은 기존 영수증을 반환한다. 같은 ID에 다른 본문은 409, 잘못된 요청은 422, 발행 실패나 확인 시간 초과는 503이다. |

아래 예시는 `sv-01`의 특정 부팅 세션에만 적용된다. 실제 요청에는 상태에서 확인한 `boot_seq`를 넣거나 `target_boot_seq`를 생략한다. `command_id`를 생략하면 서버가 생성한다.

```json
{"command":"start","command_id":"capture-7","target_collector_id":"sv-01","target_boot_seq":7}
```

[MQTT 브리지](../server/app/mqtt_bridge.py)는 `target_collector_id`가 있으면 해당 수집기의 토픽을 사용한다. ID는 비어 있지 않은 토픽 한 단계여야 하며 `/`, `+`, `#`, NUL을 허용하지 않는다. 대상이 없으면 v1 공용 토픽으로 보낸다. 브로커의 확인을 최대 1.5초 기다린다.

### 6.3 MQTT 토픽과 전송 주기

| 토픽 | QoS / retain | 용도 |
|---|---|---|
| `video/control` | 1 / false | 대상 ID가 없는 v1 명령을 브로드캐스트한다. |
| `video/<collector_id>/control` | 1 / false | 지정한 수집기에 `start` 또는 `stop`을 전달한다. |
| `video/status` | 1 / false | 5초 주기, 상태 전이와 명령 처리 후에 발행한다. 서버는 HTTP와 같은 순서 규칙을 적용하고 `last_http_at`은 유지한다. |
| `video/availability` | 1 / true | 접속 시 `online`, 정상 종료 시 `offline`을 발행한다. 비정상 단절 시 브로커가 `offline` 유언 메시지(LWT)를 발행할 수 있다. |

[MqttClient](../src/net/mqtt_mosquitto_client.cpp)는 기본적으로 두 제어 토픽을 모두 구독하며 재연결 때 다시 구독한다. 보관 메시지로 표시된 명령은 무시한다. `--require-target-id`를 켜면 어느 토픽에서든 본문에 대상 ID가 있어야 한다. 일치하지 않으면 `ignored_target_collector`, 필수 ID가 빠졌으면 `rejected_missing_target_collector`로 기록한다. 그다음 프로세스 내 명령 이력으로 `duplicate`와 `conflict`를 구분하고 부팅 번호가 다르면 `boot_mismatch`로 처리한다.

`--disable-remote-control`은 두 제어 구독과 명령 접수를 막되 상태 전송과 가용성 발행은 유지한다. `--no-network`는 관제 통신 전체를 끈다. **토픽과 대상 검사는 암호학적 인증을 제공하지 않는다.** `video/availability`도 브로커에서 마지막으로 보관한 값 하나를 공유한다. 여러 수집기의 생존 여부는 장치별 토픽을 분리하기 전까지 수집기별 상태의 신선도와 함께 판단해야 한다.

[StatusReporter](../src/core/status_reporter.cpp)는 프로세스 기동 직후 H0를 보내고 녹화 시작·정지와 무관하게 25초 절대 격자로 `POST /status`를 시도한다. 놓친 회차나 직전 시도 시작 후 20초가 되기 전의 회차는 건너뛴다. [CurlClient](../src/net/http_curl_client.cpp)의 연결 제한은 2초, 전체 제한은 4초다. 실패하면 `http_failures`가 증가한다. 두 프로토콜 모두 `StatusBoard::next_report`를 따로 호출하므로 전송 실패나 역순 도착으로 서버가 보는 `status_seq`에 간격이 생길 수 있다.

## 7. C++17 구현과 자원 수명

### 7.1 인터페이스와 구현 선택

[make_resources](../src/app/factory.cpp)는 새 실행마다 영상 소스 N개, 인코더 N개, 센서 한 개와 선택적 싱크 팩토리를 구성한다. [미디어 팩토리](../include/sv/media_adapters.hpp) 중 `make_ffmpeg_source`, `make_gstreamer_source`, `make_cuda_source`, `make_nvenc_encoder`는 선택 의존성을 사용한다. `has_ffmpeg_backend()`와 `has_gstreamer_backend()`는 빌드 여부를 알려 준다. `has_cuda_nvenc_backend()`는 H.264 NVENC 등록과 CUDA 장치 생성 가능성을 확인한다. HEVC 사용 여부나 동시에 열 수 있는 세션 수는 실제 실행에서 확인해야 한다.

[벤치마크 팩토리](../include/sv/bench_adapters.hpp)는 사전 디코딩, Raw와 무저장 경로를 제공한다. [네트워크 팩토리](../include/sv/net_adapters.hpp)의 `make_http_client`와 `make_mqtt_client`는 프로세스 수명의 클라이언트를 만든다. `IClock`, `IEncoder`와 `ISegmentSink`를 교체하면 실제 장치 없이 시각 경계, 지연, 쓰기 실패를 시험할 수 있다.

**C++17 활용 대응표**

| 기능 | 사용처와 목적 |
|---|---|
| `std::filesystem` | `SegmentWriter`가 경로와 디렉터리를 만들고 여유 공간과 파일 크기를 확인한 뒤 이름을 바꾼다. |
| `std::variant`, `std::visit` | `VideoSourceConfig`, `SensorConfig`, `ReadVideo`, `ReadSensor`로 입력 종류와 결과를 구분한다. 저장기는 `WriteEvent`의 실제 타입에 맞는 함수를 호출한다. |
| `std::optional` | `max_sets`, 미도착 입력, 측정하지 못한 시각과 오차를 값 0과 구별한다. |
| 템플릿, `static_assert` | `BoundedQueue<T>`와 `SpscRingBuffer<T>`를 재사용한다. 링은 예외 없는 이동 생성과 원자 인덱스의 lock-free 조건을 컴파일 시 검사한다. C++17의 타입 특성으로 템플릿 제약을 명시한다. |
| RAII | `BufferLease`, `HwFrameHandle`, `JoiningThread`, `ScopeExit`, `NetworkRuntime`이 정상·예외 경로에서 각각 슬롯, 장치 참조, 스레드, 파일 디스크립터, 전역 라이브러리 자원을 회수한다. |

### 7.2 프레임 수명과 파일 루프

[PreparedFrame](../include/sv/frame.hpp)의 `has_payload()`는 CPU 리스 또는 하드웨어 소유자가 있는지 검사한다. [BufferLease](../include/sv/buffer_pool.hpp)는 `std::unique_ptr<Slot, ReturnSlot>`이다. 반환자가 `PoolState`를 공유하므로 풀이 먼저 사라져도 마지막 리스가 안전하게 슬롯을 반환한다. `HwFrameHandle::owner`에는 어댑터가 해제 방법을 담는다. `DmaBuf`는 수명 시험까지 진행했고 실제 카메라와의 버퍼 협상은 남아 있다.

기본 CPU 입력은 채널별로 I420 8슬롯을 할당한다. FHD 한 장은 3,110,400 B다. 라이브 입력은 `LatestFrameGrabber`의 전용 풀 8슬롯을 사용하고 `SourceTraits::owns_pool`을 설정한다. 자체 풀을 가진 입력과 직접 CUDA 디코더에는 세션이 64 B짜리 슬롯 하나만 둔다.

[FileVideoSource](../src/media/file_video_source.cpp)는 루프 경계에서 `CAP_PROP_POS_FRAMES=0`으로 이동한 뒤 `grab`한다. 실패하면 파일을 다시 열고 `grab`을 재시도한다. 아래는 서로 다른 시점의 WSL2 실행이다. M4 열은 4채널 FHD 30 fps 파일 입력, RSS 기울기는 별도 60초 소크에서 얻었다.

| 근거 | M4 기록 fps/채널 | CPU 코어 | 오차 p99 (ms) | 소크 RSS 추정 (MiB/10분) |
|---|---:|---:|---:|---:|
| 시크 전 `f043ce0`, 로컬 `quick-20261212T145600Z` | 29.800 | 3.179 | 0.0733 | +1,236.351 |
| 시크 적용 `9a3de1f`, `9161de6`에 수록한 보고서 | 30.000 | 2.958 | 0.1583 | +126.936 |
| 저장 동기화·하드닝 후 `88a5628` (`dirty=false`), [quick 보고서 §2·5](reports/perf_report.md) | 29.900 | 2.953 | 0.2382 | +177.057 |

시크 적용 직후 실행(`9a3de1f`)의 마지막 RSS는 **893,504 KiB ≈ 872.6 MiB**다. 마지막 10개 표본의 차이 4 KiB만으로 장기 추세를 판단하기 어렵다. 전 파일 `fdatasync`와 디렉터리 `fsync`를 도입한 `88a5628` 실행에서도 M4 p99는 `0.2382 ms`로 목표 1 ms 안에 들지만 시크 직후보다 커졌다. 실행 간 다른 변경도 있어 개별 변경의 효과는 분리하지 못했다.

`88a5628` 실행에서 소크 저장물 검증은 PASS였고 FD 14개와 스레드 91개는 전 구간 일정했다. 다만 첫 6초 이후 55개 표본으로 계산한 RSS 기울기는 `+177.057 MiB/10분`(**WARN**), 10초 간격의 내부 경계 5곳 주변에서 총 14세트(각 경계 1–4세트)가 탈락했다. 60초 관측 창을 10분 단위로 선형 환산했으므로 메모리 누수 여부(Gate LSan으로 별도 확인)나 장기 안정성은 30분 소크(`--profile must`) 등 추가 측정이 필요하다.

## 8. 설계 결정과 실측 근거

성능·스모크·백엔드 비교 수치의 기준은 clean HEAD **`88a5628`**(`dirty=false`, `sv_recorder` SHA-256 `ef91d229...f1cfb5`)에서 생성한 보고서이며, GTest Living Documentation([TEST_SPECIFICATION.md](TEST_SPECIFICATION.md), [gtest_summary.json](reports/gtest/gtest_summary.json))은 테스트 코드 1건만 보강한 clean HEAD **`f5468e1`**(`dirty=false`, 동일 `sv_recorder` 바이너리) 기준이다. 각 보고서의 생성 시점과 실행 조건을 함께 읽어야 한다.

### ADR-1. 세트 단위 승인을 기본으로 둔다

채널별로 독립 폐기하면 같은 순번의 프레임이 다른 틱을 가리킬 수 있다. 기본 `strict`는 인코딩 전에 세트 단위로 결정한다. [BM-D의 2 vCPU 제한](reports/perf_report.md)에서는 `19.100 fps`, 동기화 성공률 `0.63667`, p99 `10.3502 ms`로 **WARN**이었다(`verify_run.py` 구조 무결성은 통과). `overload`가 0이어도 동기화 단계에서 이미 세트를 잃을 수 있다.

### ADR-2. CPU 프레임은 I420 풀로 전달한다

I420은 픽셀당 1.5 B로 BGR24의 절반이며 x264에 그대로 전달할 수 있다. 풀은 동시에 빌려줄 슬롯 수를 제한한다. [풀 시험](../tests/unit/test_frame_payload_and_pool_bench.cpp)에서 새 벡터와 미리 사용한 슬롯을 각각 120회 비교했다. [GTest 측정값](TEST_SPECIFICATION.md)은 총 `7.065 → 0.845 ms`(`8.36×`), p99 `1,030.862 → 53.117 µs`(`19.4×`), 경미한 페이지 폴트 `1,519 → 0회`였다. 페이지별 접근과 벡터 초기화를 포함하는 시험이므로 전체 녹화 성능에 같은 배수를 적용할 수 없다.

### ADR-3. 기본 인코더는 과제에서 지정한 libx264다

선정 근거는 과제의 H.264 요구와 **M4 실시간 목표 달성**이다. [quick 실행 §1·2](reports/perf_report.md)은 WSL2에서 H 입력을 사용해 2초 예열 후 10초씩 한 번 측정했다. 사전 목표는 채널당 최저 기록률 `29.9 fps` 이상, `overload` 0, 동기화 성공률 `0.99` 이상, 관측 오차 p99 `1.0 ms` 이하다.

| 4채널 FHD 30 fps (`88a5628`, H 입력) | 기록 fps/채널 | 동기화 성공률 | overload | p99 (ms) | 승인행 최대 (ms) | CPU 코어 | 최대 RSS (KiB) | 목표 달성 |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| OpenCV 파일 + x264 | 29.900 | 0.996667 | 0 | 0.2382 | 0.2646 | 2.953 | 889,676 | **달성** |
| 사전 디코딩 + x264 | 29.800 | 1.000000 | 2 | 0.2371 | 0.2905 | 1.604 | 4,071,472 | 미달(`written_fps`, `overload`) |

사전 디코딩은 파일 전체를 메모리에 올리며 프로세스 CPU 표본에 초기화 구간이 섞일 수 있어 정상 처리 구간의 순수 비용으로 해석하기 어렵다. 위 실행은 M4(4×30) 1회 측정이며 3채널 20·30 fps 및 4채널 20 fps의 성능은 `--profile must`에서 측정한다.

[형식·코덱 비교 §4](reports/perf_report.md)는 세 실험을 구분한다.

- **실시간 FHD 저장.** 저동작 L 입력에서 4채널 Raw I420은 예열 포함 `4,478,976,000 B`(약 4.48 GB), `fdatasync` 포함 유효 처리율 `254.05 MB/s`(페이지 캐시 흡수 포함), 기록률 `30.000 fps`로 PASS였다. 무손실 4채널 30 fps의 순수 픽셀 데이터만 계산해도 `1920 × 1080 × 1.5 × 30 × 4 = 373.248 MB/s`가 필요해 저장장치 대역폭·용량 부담이 매우 크다. 동일 조건에서 `libx264`는 `30.000 fps`, `428,127 B`로 용량을 약 10,462배 줄였다.
- **오프라인 속도.** [quick 코덱 시험](../tools/offline_codec_bench.sh)은 **640×360, 4초** 영상으로 캡처·동기화·저장을 제외하고 비교했다. 고정 시드 노이즈 H의 4채널 동시 인코딩 합계는 `x264 2,330.10 fps`와 `x265 168.48 fps`로 약 13.8배 차이였다(L은 `3,966.94` 대 `591.86 fps`, 약 6.7배). 채널당 120프레임을 한 번 처리한 값이다.
- **레이트 제어.** H에서 ABR 6M에 VBV를 더하자 IDR 피크가 `248,632 B`에서 `78,844 B`로 약 3.15배 줄고 1초 창 변동계수(CV)가 `0.2653 → 0.2061`로 낮아졌다(평균 `6.98 Mbps`). L에서는 두 방식 모두 `39,634 B`로 차이가 없었다. H에서 관측한 감소를 일반 장면으로 확대할 수 없다. 현재 수집기의 실시간 x264 설정은 `CRF 23`이 기본이고 ABR·VBV는 오프라인 비교 조건이다.

### ADR-4. 파일 루프는 시크를 먼저 시도한다

파일을 매번 다시 열면 디코더 초기화 비용이 반복된다. §7.2의 시크 우선 경로는 기존 캡처 객체를 재사용하고 시크나 첫 읽기가 실패할 때만 다시 연다. 루프 후 첫 픽셀과 `source_epoch` 변경은 [파일 통합 시험](../tests/integration/test_x264_and_media.cpp)에서 확인한다.

### ADR-5. 단일 서버 상태는 SQLite에 유지한다

서버 재기동 후에도 최신 상태와 승인한 명령 ID를 조회할 수 있어야 한다. SQLite 트랜잭션과 Compose 볼륨을 사용해 별도 DB 서비스 없이 이력을 유지한다. 테스트에서는 같은 인터페이스의 메모리 저장소를 주입할 수 있다.

### ADR-6. 입력 규모와 장치에 따라 백엔드를 선택한다

[백엔드 전체 비교](reports/zero_copy_bench_report.md)(`88a5628`, `dirty=false`)는 네 규모에서 각 다섯 조합을 300틱씩 실행했다. 결과는 **PASS 13, WARN 5, FAIL 2**다. FHD는 H 파일 네 개를 순환하고, 4K는 `testsrc2` 파일 한 개를 네 채널이 공유한다. 기본 큐와 집계 간격은 `mutex`와 `50 ms`다.

**3–4채널 CPU 환경.** 과제 범위인 4채널 FHD와 4채널 4K에서 `FFmpeg CPU`와 `GStreamer` 모두 `30.000 fps`, 동기화 성공률 `1.0000`, 드롭 0건을 달성했다. 자원 효율은 `FFmpeg CPU`가 가장 우수하다(4ch FHD: `2.00 cores / 321.0 MiB / 12 threads` 대 `GStreamer` `2.29 cores / 426.8 MiB / 25 threads`, `OpenCV` `2.96 cores / 856.0 MiB / 76 threads`; 4ch 4K: `3.84 cores / 931.2 MiB` 대 `GStreamer` `5.08 cores / 1,239.4 MiB`, `OpenCV` `23.5 fps WARN / 7.08 cores / 2,635.9 MiB`). 두 경로 모두 BGR을 거치지 않고 I420 평면을 CPU 풀에 복사한다. 파일 입력의 기본값은 OpenCV로 유지한다.

**16채널 FHD 포화 조건.** 단일 실행에서 OpenCV는 `16.0 fps`로 붕괴했고, FFmpeg는 `23.4 fps / p99 2.546 ms`, GStreamer는 `22.3 fps / p99 6.888 ms`였다(모두 WARN). 1회 편차를 확인하기 위한 **3회 반복 실행**([gst_vs_ffmpeg_16ch_3run.md](reports/gst_vs_ffmpeg_16ch_3run.md), `88a5628`, `dirty=false`) 결과는 다음과 같다.

| 각 300틱 × 3회, strict (`88a5628`) | FFmpeg CPU + x264 | GStreamer + x264 |
|---|---:|---:|
| 회차별 기록 세트 수 | 223 / 242 / 233 | 231 / 228 / 239 |
| 총 기록 / 시도 | **698 / 900** | **698 / 900** |
| 누적 `missing` / `offset` / `timeout` / `overload` | 185 / 10 / 7 / 0 | 31 / 171 / 0 / 0 |
| 채널별 기록 fps 중앙값 | **23.3** | 23.1 |
| 오차 p99 중앙값 (ms) | **2.570** | 4.919 |
| CPU 코어 / 최대 RSS (MiB) / 최대 스레드 중앙값 | **9.28 / 1,075.3 / 36** | 10.63 / 1,448.2 / 88 |
| 검증 | 3회 모두 WARN | 3회 모두 WARN |

`strict`에서는 결손과 오차 초과가 모두 세트 손실이며, 이 3회 합계에서는 두 백엔드가 **정확히 698/900세트로 동률**이었다. 대신 손실 양상이 뚜렷이 갈린다. `GStreamer`는 `appsink(max-buffers=4)` 비동기 버퍼링으로 `missing`을 약 6분의 1(`185 → 31`)로 줄이고 `timeout`을 0건으로 억제했지만, `offset` 초과(`171` 대 `10`), `p99(4.919 ms)`, CPU(+1.35코어), RSS(+373 MiB), 스레드(+52개)가 커졌다. `FFmpeg CPU`는 적은 자원·낮은 지터가 강점이지만 동기 디코딩 구조상 포화 시 `missing` 비중이 크다. 따라서 **규모·목적별 조건부 선정**을 채택한다: 자원 효율·저지터 중심 CPU 환경(3–4채널 포함)은 `FFmpeg CPU`, 결손(`missing`) 억제나 향후 GStreamer HW 플러그인 경로가 필요한 환경은 `GStreamer`, 4K·고채널 GPU 가용 환경은 `CUDA NVDEC → NVENC`를 선택한다. 16채널 FHD는 두 CPU 백엔드 모두 30 fps 목표에 미달한다.

**4채널 4K30 입력과 GPU.** 같은 입력(`testsrc2` 단일 파일 4채널 공유)의 OpenCV + x264를 기준으로 비교했다. 표의 RSS는 호스트 프로세스 기준이다.

| 경로 (`88a5628`, 4ch 4K30) | 검증 | 기록 fps/채널 | p99 (ms) | CPU 코어 | 최대 RSS (MiB) | overload / 300 | CPU 감소율 |
|---|---|---:|---:|---:|---:|---:|---:|
| OpenCV + x264 | WARN | 23.5 | 3.6940 | 7.0809 | 2,635.9 | 0 | 기준 |
| FFmpeg CPU + x264 | PASS | **30.0** | **0.2311** | 3.8434 | 931.2 | 0 | -45.7% |
| GStreamer + x264 | PASS | **30.0** | 0.2416 | 5.0794 | 1,239.4 | 0 | -28.3% |
| CUDA NVDEC → H.264 NVENC | PASS | 29.4 | 0.2337 | **0.3057** | 270.2 | 6 | **-95.7%** |
| CUDA NVDEC → HEVC NVENC | PASS | 29.4 | 0.2319 | **0.3212** | **269.7** | 6 | **-95.5%** |

두 GPU 경로 모두 디코드 표면을 공유하고 압축된 NAL 패킷만 CPU 메모리로 복사한다. CPU를 약 95.5–95.7%, 호스트 RSS를 약 90% 줄이지만, 4K에서 각 6세트, 4채널 FHD에서도 5세트(H.264, `29.5 fps`)·4세트(HEVC, `29.6 fps`)를 과부하로 잃어 M4의 무과부하(`overload == 0`)·`written_fps >= 29.9` 기준에는 못 미쳤다. 8채널 FHD에서 H.264는 `28.4 fps`(`overload 14`, `missing 2`)로 WARN, HEVC는 `28.5 fps`(`overload 12`, `missing 3`)이지만 §10의 검증 범위가 달라 PASS였다.

RTX 4080 SUPER(드라이버 `610.88`)의 16채널 FHD 두 NVENC 조합은 세션을 열 때 `OpenEncodeSessionEx failed: incompatible client key (21)`로 실패했다. 8채널 성공과 16채널 실패만으로 장치의 정확한 세션 한도를 단정할 수 없다.

### ADR-7. Lock-Free SPSC는 선택 사항으로 둔다

기본은 **`QueueMode::Mutex`와 `50 ms` 배치 집계**다. [팬아웃 시험](../tests/unit/test_spsc_and_batch_bench.cpp)은 16채널 2,000세트에서 작업 구성 시작부터 마지막 소비자 도착까지 측정한다. [GTest 측정값](TEST_SPECIFICATION.md)(`f5468e1`)에서 mutex → SPSC로 바꾸자 `p50`은 `294.517 → 290.986 µs`, `p99`는 `526.939 → 520.168 µs`, 처리율은 `3,130 → 3,376 세트/초`(+7.9%)로 소폭 개선됐지만, `p99.9`는 `577.705 → 727.535 µs`, `max`는 `615.840 → 994.109 µs`로 꼬리 지연이 늘었다.

같은 시험군의 상태 갱신 모의 실험(60 fps 가정, 3프레임마다 발행)에서는 보드 잠금이 `32,000 → 667회`(-97.9%), 소요 시간이 `1,524.14 → 384.235 µs`(`3.97×`)로 줄었다. 실제 세션은 경과 시간(`status_batch_ms`)으로 집계한다.

동일한 clean HEAD(`88a5628`, `dirty=false`)에서 `mutex/spsc × 0/50 ms` 2×2 조건을 각 3회 반복한 [16채널 종단 비교](reports/spsc_16ch_report.md)(FFmpeg + x264, `300틱 × 3회` 중앙값) 결과는 다음과 같다.

| 큐 / 상태 집계 (16ch FHD, 3회 중앙값) | 기록 fps/채널 | 동기화 성공률 | 게시 오차 p99 (ms) | `missing` | CPU 코어 |
|---|---:|---:|---:|---:|---:|
| **mutex / 0 ms** | **24.7** | **0.8233** | **2.3920** | **47** | 9.88 |
| mutex / 50 ms | 23.5 | 0.7833 | 3.2692 | 60 | **8.78** |
| spsc / 0 ms | 23.7 | 0.7900 | 3.1259 | 53 | 9.89 |
| spsc / 50 ms | 24.0 | 0.8000 | 2.8291 | 53 | 9.17 |

4조건 모두 WARN이며 16채널 x264 인코딩(CPU 약 9–10코어)이 지배적 병목이어서 큐 모드 교체만으로는 실효 FPS를 끌어올리지 못했다(`mutex/0 ms`가 중앙값 fps·p99 모두 가장 높고, 동일 `50 ms` 배치 기준에서는 `spsc/50 ms`가 `mutex/50 ms`보다 0.5 fps 높음). 따라서 기본값은 **`QueueMode::Mutex`**로 유지하고, `--queue-mode spsc`는 인코딩이 오프로드된 초고빈도 환경용 선택 옵션으로 제공한다.

### ADR-8. 기본 계약을 유지하면서 장애 처리 범위를 넓힌다

`strict`와 v1 공용 제어를 기본으로 두고 부분 기록(`preserve`)과 대상 필수 정책(`--require-target-id`)을 설정으로 분리했다. [기록 정책 시험](../tests/unit/test_recording_policy.cpp)은 생존 채널과 하드웨어 시각 대체를, [서버 시험](../server/tests/test_api_contract.py)은 대상 라우팅과 거부를 다룬다. 전 파일·디렉터리 동기화는 커밋 비용을 늘릴 수 있고 히스토그램과 여유 공간 캐시는 각각 분위수 해상도와 조회 시점의 한계를 둔다. 하드닝 적용 후 clean HEAD `88a5628`에서 [Full Smoke 47/47 PASS](reports/smoke/88a56280d44c-20261213T142807Z-933/smoke_report.md)로 하위 호환을 재검증했다.

## 9. 장애 모드와 복구

| 장애 | 감지와 처리 | 복구·확인 |
|---|---|---|
| 영상 결손 또는 지연 | `strict`는 전체를 폐기하고 `preserve`는 생존 채널을 검사한다. `sets.csv`에 사유와 마스크를 남긴다. | 다음 틱에서 다시 판정한다. EOF와 예외는 §4.2를 따른다. |
| 인코더·디스크 처리량 부족 | 큐 승인 실패는 `overload`다. 먼저 승인한 출력은 정상 경로에서 기다렸다가 저장한다. | [느린 싱크 시험](../tests/integration/test_core_pipeline_e2e.cpp)으로 트랙 정합성을 본다. CPU 제한만으로 이 경로를 재현하지 못할 수 있다. |
| 공간 부족, 쓰기·동기화·이름 변경 오류 | 저장 예외가 파이프라인 취소를 일으킨다. `last_error`와 `failed`를 확인한다. | 공간·장치 상태를 확인하고 새 실행을 시작한다. 미완성 경로와 이름 변경 후 통지 실패를 구분한다. |
| HTTP 장애 | 연결·전체 시간 초과, 예외 또는 2xx 외 응답이면 `http_failures`가 증가한다. | 다음 예약 시도 후 `last_http_at` 갱신을 확인한다. |
| MQTT 단절 | 재접속 지연을 1–5초 범위로 설정한다. 통신이 끊겨도 로컬 기록은 계속된다. | 재접속 시 구독을 복구하고 `online`을 발행한다. 새 명령이 실제로 적용되는지 확인한다. |
| 수집기 `SIGKILL` | 브로커의 LWT와 상태 만료를 관찰한다. 작성 중인 `.part`가 남을 수 있다. | 재기동 후 증가한 `boot_seq`와 `incomplete_segments`를 확인한다. 자동 삭제하거나 미완성 구간을 승격하지 않는다. |

`T_recover`는 서비스가 다시 준비된 시점부터 기능 복구를 확인할 때까지다. API는 새로운 HTTP 성공, 브로커는 재구독 후 명령 적용이 기준이다. 아래는 clean HEAD `88a5628` 스모크 실행 1회의 관측치이며 [성능 보고서 §6](reports/perf_report.md)에 같은 이벤트 파일이 연동되어 있다.

| 근거 | API 복구 (`T_recover`) | API 중단 (`Outage`) | 브로커 복구 (`T_recover`) | 브로커 중단 (`Outage`) |
|---|---:|---:|---:|---:|
| `88a5628` (`dirty=false`) [스모크 이벤트](reports/smoke/88a56280d44c-20261213T142807Z-933/evidence/e2e__events.csv) · `sv-smoke-933` | 23.678초 | 49.982초 | 4.096초 | 5.798초 |

## 10. 품질 보증과 검증 범위

### 10.1 시험 계층

| 계층 | 구성과 검사 범위 |
|---|---|
| 단위 | [13개 바이너리 / 185케이스](../tests/unit/CMakeLists.txt). 시계·큐·동기화·수명·세션 재시작과 GMock 상호작용을 검사한다. |
| 통합 | [7개 바이너리 / 58케이스](../tests/integration/CMakeLists.txt). 코어, 미디어, FFmpeg, GStreamer, CUDA/NVENC, 벤치마크 어댑터, 네트워크를 다룬다. 단위와 합쳐 **20개 바이너리 / 총 243케이스**다. |
| 서버·도구 | 서버 계약 **47건**, 도구 **40건**이다. 도구는 [검증기·반례 23건](../tests/tools/test_verifiers.py)과 [명세 생성기 17건](../tests/tools/test_gtest_docs.py)으로 나뉜다. |
| 품질 게이트 | [gate.sh](../tools/gate.sh)가 정적 분석, Release, ASan+UBSan, 코어 TSan과 반복 시험을 묶는다. 검사 항목 수와 실제 통과 수는 실행별로 구분한다. |
| 종단·성능 | [smoke_test.sh](../tools/smoke_test.sh)는 녹화·분할·관제·장애 복구를, [bench_suite.sh](../tools/bench_suite.sh)와 [zero_copy_bench.sh](../tools/zero_copy_bench.sh)는 부하별 성능을 확인한다. |

**등록 건수와 실행 결과는 구분한다.** GMock을 포함한 전체 구성에서 CTest는 단위 케이스를 개별 등록하고 통합 시험을 필터로 묶는다. Release·ASan은 `185 + 9 = 194`항목, 코어 TSan은 `185 + 2 = 187`항목이다. TSan의 GTest 케이스는 단위 185건과 코어 통합 10건이다.

clean HEAD `f5468e1`(`dirty=false`)에서 생성한 [시험 명세](TEST_SPECIFICATION.md)와 [요약 JSON](reports/gtest/gtest_summary.json)의 결과는 다음과 같다. 요구사항·불변식에 연결된 통과 시험이 있어도 같은 항목에 SKIP이 있을 수 있다.

| 빌드 | GTest 케이스 | PASS | FAIL | SKIP |
|---|---:|---:|---:|---:|
| Release | 243 | 242 | 0 | 1 |
| ASan+UBSan (`ASAN_OPTIONS=detect_leaks=0`) | 243 | 237 | 0 | 6 |
| Clang TSan (`SV_CORE_ONLY`) | 195 | 195 | 0 | 0 |

실제 MQTT 통합 시험에는 격리한 로컬 브로커와 `SV_TEST_MQTT_PORT`가 필요하다. 위 실행의 Release는 MQTT 1건, ASan은 MQTT 1건과 CUDA 5건(ASan 환경 GPU 스킵)을 건너뛰었다. clean HEAD `88a5628`(`dirty=false`)의 [스모크 보고서](reports/smoke/88a56280d44c-20261213T142807Z-933/smoke_report.md)는 `179.5초`에 **47/47 PASS**(단위 185건, 서버 계약 47건, E2E 5개 녹화 검증 포함, 마스킹 증거 41개 `checksums.sha256` 전원 일치)를 기록했다. ST-08 RTSP/HLS와 물리 웹캠은 미실행이며 각각 `--with-network`와 `--with-webcam`으로 선택한다.

### 10.2 저장물 독립 검증

- [verify_run.py](../tools/verify_run.py)는 실행 디렉터리 하나를 받아 H.264 또는 `--raw-mode`의 I420을 검사한다. `sets.csv`의 참여 채널 게시 시각으로 오차와 판정을 재계산하고, `frames.csv`의 채널별 틱·바이트 범위와 매니페스트 회계를 대조한다. H.264에서는 Annex B, 첫 VCL과 디코딩도 확인한다.
- 합성·전용 샘플에는 바코드가 있다. 원본 정답표까지 비교하려면 `--ground-truth`를, 반복 파일에는 추가로 `--gt-wrap`을 쓴다. 일반 영상은 `--no-barcode`로 검사한다. 백엔드 비교의 H.264도 바코드를 생략했다. 동기화 성공률이나 기록 비율이 기본 `0.95`보다 낮으면 WARN이 될 수 있다. WARN도 종료 코드는 0이다.
- HEVC는 백엔드 시험의 `ffprobe`로 코덱·해상도·디코딩 프레임 수를 확인하고 매니페스트 크기와 채널별 `set_id`를 대조한다. 위 H.264 검사와 바코드·성능 경고 조건이 다르다.
- 검증기의 **거부형 반례 8종**은 SPS 제거, 첫 프레임 P 슬라이스, 마지막 AU 삭제, 바이트 오프셋 변조, 전 채널 한 프레임 밀림, 채널 교환, 2,000,001 ns를 승인으로 위조한 행, 빈 구간의 가짜 H.264다. `preserve` 트랙과 마스크 대조도 별도 시험한다.

[quick 성능 보고서](reports/perf_report.md)의 유효 실행 15건 중 온라인 `verify_run.py` 검증은 **PASS 6건과 WARN 1건(2 vCPU 제한)**이며, 나머지 8건은 오프라인 `ffmpeg` 코덱 시험(`exit 0`)이다. 유효 실행 수를 검증기 통과 수로 읽으면 경고와 검증 범위가 사라진다.

## 11. 상용화 전 남은 과제

**현재 구현 완료** 항목은 CUDA NVDEC와 NVENC, `SyncMonitor`의 고정 히스토그램, `fs::space()` 캐시, 라이브 입력의 중복 프레임 풀 제거, 전 파일 `fdatasync`와 디렉터리 `fsync`, `target_collector_id` 라우팅, `preserve` 모드와 하드웨어 시각 비교다.

| 영역 | 남은 구현과 검증 |
|---|---|
| 물리 동기화 | 실제 GMSL FSYNC 트리거와 PTP/PPS를 연결하고 공통 시계·노출 기준과 오차를 계측한다. |
| 장치 메모리 | Jetson에서 V4L2 DMABUF와 `NvBufSurface`의 포맷·버퍼 수명·장치 간 공유를 협상하고 검증한다. |
| 저장·전송 | fMP4 또는 MCAP 패키징, `io_uring`과 `O_DIRECT`의 저장 성능 평가, S3 중단 재개 업로드와 체크섬 검증을 구현한다. |
| 접근 제어와 관제 | mTLS 장치 신원 검증, MQTT ACL, API RBAC를 적용하고 장치별 가용성 토픽을 분리한다. 다수 수집기 환경에서 PostgreSQL 또는 TimescaleDB를 평가한다. |
| 운영·복구 | Prometheus와 OpenTelemetry, `/dev/watchdog`, 장애 복귀가 가능한 OTA 업데이트를 연동한다. |
| 이벤트 기록 | 사건 발생 전후 영상을 보존하는 블랙박스용 순환 버퍼를 구현한다. |
| 내구 시험 | 실제 전원 차단과 복구 시험, 24시간·72시간 환경 챔버 시험에서 데이터 보존, RSS, 온도와 드롭 추이를 확인한다. |
