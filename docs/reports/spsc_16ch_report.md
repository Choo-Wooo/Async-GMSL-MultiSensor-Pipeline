# Zero-Copy 벤치마크 / Backend comparison

Profile `compare-spsc` · 30 fps · 300 sets · 10 s · Recorder `/home/wooch/build/sv-recorder/release/sv_recorder`

원본 / Raw CSV — `/home/wooch/sv-data/zero_copy/20261213-042118/runs.csv` · `/home/wooch/sv-data/zero_copy/20261213-042118/<scale>/<backend>/<queue_mode>/samples.csv` (2 Hz)
각 실행 폴더의 run.log에 명령과 검증 결과를 기록합니다.

채널별 FPS는 기록한 세트 수를 10초로 나눈 값입니다. 동기화 성공률은 과부하로 제외한 세트도 포함합니다.
Offset p99 uses complete observations. CPU cores use process tick deltas over sampled wall time.
H.264 uses verify_run.py. HEVC uses ffprobe decoded counts, manifest sizes and set IDs.

## 16ch_1080p30

| Backend | Queue | Status batch (ms) | 검증 | FPS/ch | Sync rate | p99 ms | Overload | CPU cores | Peak MiB | Threads | FDs |
|---|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| ffmpeg_x264 | mutex | 0 | PASS | 29.4000 | 0.9800 | 0.5661 | 0 | 10.8321 | 1075.8750 | 36 | 38 |
| ffmpeg_x264 | spsc | 50 | PASS | 28.6000 | 0.9533 | 4.4513 | 0 | 10.9353 | 1076.0195 | 36 | 38 |

## 측정 범위 / Scope

WSL2 커널에서 V4L2 DMABUF 장치와 드라이버의 버퍼 공유 지원은 별도 확인이 필요합니다.
These file-based runs cover decoding and encoding. Camera DMA transfer across the WSL2 kernel boundary remains untested.
