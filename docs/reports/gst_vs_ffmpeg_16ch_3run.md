# Zero-Copy 벤치마크 / Backend comparison

Git `88a5628` · dirty=`false` · recorder sha256 `ef91d2293799d17d69f89b4c6a78450aa88ff1c637b92c92a5e1938a93f1cfb5`

Profile `16ch_1080p30` · 30 fps · 300 sets · 10 s · Recorder `/home/wooch/build/sv-recorder/release/sv_recorder`

원본 / Raw CSV — `/home/wooch/sv-data/zero_copy/final-88a5628-gst-vs-ffmpeg/runs.csv` · `/home/wooch/sv-data/zero_copy/final-88a5628-gst-vs-ffmpeg/<scale>/<backend>/rep_<n>/samples.csv` (2 Hz)
각 실행 폴더의 run.log에 명령과 검증 결과를 기록합니다.

채널별 FPS는 기록한 세트 수를 10초로 나눈 값입니다. 동기화 성공률은 과부하로 제외한 세트도 포함합니다.
Offset p99 uses complete observations. CPU cores use process tick deltas over sampled wall time.
H.264 uses verify_run.py. HEVC uses ffprobe decoded counts, manifest sizes and set IDs.

## 16ch_1080p30

### Summary (Median across 3 repeats)

Medians use PASS and WARN runs. Brackets show all raw values in repeat order.

| Backend | Valid / runs | FPS/ch | Sync rate | p99 ms | Overload | dropped_missing | dropped_offset | dropped_timeout | CPU cores | Peak MiB | Threads | FDs |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| ffmpeg_x264 | 3/3 | 23.3000 [22.3000, 24.2000, 23.3000] | 0.7767 [0.7433, 0.8067, 0.7767] | 2.5703 [2.8167, 2.5703, 1.7871] | 0 [0, 0, 0] | 61 [70, 54, 61] | 4 [5, 4, 1] | 2 [2, 0, 5] | 9.2801 [9.4436, 9.2801, 8.9960] | 1075.2734 [1075.7656, 1075.0938, 1075.2734] | 36 [36, 36, 36] | 38 [38, 38, 38] |
| gstreamer_x264 | 3/3 | 23.1000 [23.1000, 22.8000, 23.9000] | 0.7700 [0.7700, 0.7600, 0.7967] | 4.9187 [4.4949, 6.9706, 4.9187] | 0 [0, 0, 0] | 11 [11, 17, 3] | 58 [58, 55, 58] | 0 [0, 0, 0] | 10.6301 [10.6301, 10.6762, 10.1926] | 1448.2305 [1456.9180, 1448.2305, 1436.1094] | 88 [86, 89, 88] | 134 [134, 134, 134] |

### Per-run results

| Backend | Rep | 검증 | FPS/ch | Sync rate | p99 ms | Overload | dropped_missing | dropped_offset | dropped_timeout | CPU cores | Peak MiB | Threads | FDs |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| ffmpeg_x264 | 1 | WARN | 22.3000 | 0.7433 | 2.8167 | 0 | 70 | 5 | 2 | 9.4436 | 1075.7656 | 36 | 38 |
| gstreamer_x264 | 1 | WARN | 23.1000 | 0.7700 | 4.4949 | 0 | 11 | 58 | 0 | 10.6301 | 1456.9180 | 86 | 134 |
| ffmpeg_x264 | 2 | WARN | 24.2000 | 0.8067 | 2.5703 | 0 | 54 | 4 | 0 | 9.2801 | 1075.0938 | 36 | 38 |
| gstreamer_x264 | 2 | WARN | 22.8000 | 0.7600 | 6.9706 | 0 | 17 | 55 | 0 | 10.6762 | 1448.2305 | 89 | 134 |
| ffmpeg_x264 | 3 | WARN | 23.3000 | 0.7767 | 1.7871 | 0 | 61 | 1 | 5 | 8.9960 | 1075.2734 | 36 | 38 |
| gstreamer_x264 | 3 | WARN | 23.9000 | 0.7967 | 4.9187 | 0 | 3 | 58 | 0 | 10.1926 | 1436.1094 | 88 | 134 |

## 측정 범위 / Scope

WSL2 커널에서 V4L2 DMABUF 장치와 드라이버의 버퍼 공유 지원은 별도 확인이 필요합니다.
These file-based runs cover decoding and encoding. Camera DMA transfer across the WSL2 kernel boundary remains untested.
