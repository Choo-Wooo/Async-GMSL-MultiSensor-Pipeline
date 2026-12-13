# Zero-Copy 벤치마크 / Backend comparison

Git `88a5628` · dirty=`false` · recorder sha256 `ef91d2293799d17d69f89b4c6a78450aa88ff1c637b92c92a5e1938a93f1cfb5`

Profile `compare-spsc` · 30 fps · 300 sets · 10 s · Recorder `/home/wooch/build/sv-recorder/release/sv_recorder`

원본 / Raw CSV — `/home/wooch/sv-data/zero_copy/final-88a5628-spsc/runs.csv` · `/home/wooch/sv-data/zero_copy/final-88a5628-spsc/<scale>/<backend>/<queue_mode>/batch_<ms>/rep_<n>/samples.csv` (2 Hz)
각 실행 폴더의 run.log에 명령과 검증 결과를 기록합니다.

채널별 FPS는 기록한 세트 수를 10초로 나눈 값입니다. 동기화 성공률은 과부하로 제외한 세트도 포함합니다.
Offset p99 uses complete observations. CPU cores use process tick deltas over sampled wall time.
H.264 uses verify_run.py. HEVC uses ffprobe decoded counts, manifest sizes and set IDs.

## 16ch_1080p30

### Summary (Median across 3 repeats)

Medians use PASS and WARN runs. Brackets show all raw values in repeat order.

| Backend | Queue | Status batch (ms) | Valid / runs | FPS/ch | Sync rate | p99 ms | Overload | dropped_missing | dropped_offset | dropped_timeout | CPU cores | Peak MiB | Threads | FDs |
| --- | --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| ffmpeg_x264 | mutex | 0 | 3/3 | 24.7000 [25.1000, 24.3000, 24.7000] | 0.8233 [0.8367, 0.8100, 0.8233] | 2.3920 [0.9599, 2.4689, 2.3920] | 0 [0, 0, 0] | 47 [47, 53, 47] | 3 [0, 3, 5] | 1 [2, 1, 1] | 9.8842 [9.0647, 10.1248, 9.8842] | 1072.8789 [1075.9023, 1072.8789, 1070.7656] | 36 [36, 36, 36] | 38 [38, 38, 38] |
| ffmpeg_x264 | mutex | 50 | 3/3 | 23.5000 [23.5000, 23.5000, 22.1000] | 0.7833 [0.7833, 0.7833, 0.7367] | 3.2692 [2.3542, 3.2692, 3.5665] | 0 [0, 0, 0] | 60 [60, 57, 73] | 5 [4, 7, 5] | 1 [1, 1, 1] | 8.7791 [9.1284, 8.7791, 8.6430] | 1072.9297 [1074.8164, 1072.9297, 1068.6406] | 36 [36, 36, 36] | 38 [38, 38, 38] |
| ffmpeg_x264 | spsc | 0 | 3/3 | 23.7000 [23.4000, 24.3000, 23.7000] | 0.7900 [0.7800, 0.8100, 0.7900] | 3.1259 [3.1259, 2.8840, 3.4745] | 0 [0, 0, 0] | 53 [62, 53, 53] | 3 [3, 3, 9] | 1 [1, 1, 1] | 9.8905 [9.8905, 9.7161, 10.0844] | 1074.6484 [1074.6484, 1075.7695, 1067.2031] | 36 [36, 36, 36] | 38 [38, 38, 38] |
| ffmpeg_x264 | spsc | 50 | 3/3 | 24.0000 [24.0000, 24.2000, 24.0000] | 0.8000 [0.8000, 0.8067, 0.8000] | 2.8291 [2.8291, 2.8153, 2.8512] | 0 [0, 0, 0] | 53 [52, 53, 55] | 4 [7, 4, 4] | 1 [1, 1, 1] | 9.1709 [8.8698, 9.3712, 9.1709] | 1074.8047 [1075.2305, 1074.8047, 1073.8164] | 36 [36, 36, 36] | 38 [38, 38, 38] |

### Per-run results

| Backend | Queue | Status batch (ms) | Rep | 검증 | FPS/ch | Sync rate | p99 ms | Overload | dropped_missing | dropped_offset | dropped_timeout | CPU cores | Peak MiB | Threads | FDs |
| --- | --- | --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| ffmpeg_x264 | mutex | 0 | 1 | WARN | 25.1000 | 0.8367 | 0.9599 | 0 | 47 | 0 | 2 | 9.0647 | 1075.9023 | 36 | 38 |
| ffmpeg_x264 | mutex | 50 | 1 | WARN | 23.5000 | 0.7833 | 2.3542 | 0 | 60 | 4 | 1 | 9.1284 | 1074.8164 | 36 | 38 |
| ffmpeg_x264 | spsc | 0 | 1 | WARN | 23.4000 | 0.7800 | 3.1259 | 0 | 62 | 3 | 1 | 9.8905 | 1074.6484 | 36 | 38 |
| ffmpeg_x264 | spsc | 50 | 1 | WARN | 24.0000 | 0.8000 | 2.8291 | 0 | 52 | 7 | 1 | 8.8698 | 1075.2305 | 36 | 38 |
| ffmpeg_x264 | mutex | 0 | 2 | WARN | 24.3000 | 0.8100 | 2.4689 | 0 | 53 | 3 | 1 | 10.1248 | 1072.8789 | 36 | 38 |
| ffmpeg_x264 | mutex | 50 | 2 | WARN | 23.5000 | 0.7833 | 3.2692 | 0 | 57 | 7 | 1 | 8.7791 | 1072.9297 | 36 | 38 |
| ffmpeg_x264 | spsc | 0 | 2 | WARN | 24.3000 | 0.8100 | 2.8840 | 0 | 53 | 3 | 1 | 9.7161 | 1075.7695 | 36 | 38 |
| ffmpeg_x264 | spsc | 50 | 2 | WARN | 24.2000 | 0.8067 | 2.8153 | 0 | 53 | 4 | 1 | 9.3712 | 1074.8047 | 36 | 38 |
| ffmpeg_x264 | mutex | 0 | 3 | WARN | 24.7000 | 0.8233 | 2.3920 | 0 | 47 | 5 | 1 | 9.8842 | 1070.7656 | 36 | 38 |
| ffmpeg_x264 | mutex | 50 | 3 | WARN | 22.1000 | 0.7367 | 3.5665 | 0 | 73 | 5 | 1 | 8.6430 | 1068.6406 | 36 | 38 |
| ffmpeg_x264 | spsc | 0 | 3 | WARN | 23.7000 | 0.7900 | 3.4745 | 0 | 53 | 9 | 1 | 10.0844 | 1067.2031 | 36 | 38 |
| ffmpeg_x264 | spsc | 50 | 3 | WARN | 24.0000 | 0.8000 | 2.8512 | 0 | 55 | 4 | 1 | 9.1709 | 1073.8164 | 36 | 38 |

## 측정 범위 / Scope

WSL2 커널에서 V4L2 DMABUF 장치와 드라이버의 버퍼 공유 지원은 별도 확인이 필요합니다.
These file-based runs cover decoding and encoding. Camera DMA transfer across the WSL2 kernel boundary remains untested.
