# Zero-Copy 벤치마크 / Backend comparison

Profile `full` · 30 fps · 300 sets · 10 s · Recorder `/home/wooch/build/sv-recorder/release/sv_recorder`

원본 / Raw CSV — `/home/wooch/sv-data/zero_copy/20261213-042326/runs.csv` · `/home/wooch/sv-data/zero_copy/20261213-042326/<scale>/<backend>/samples.csv` (2 Hz)
각 실행 폴더의 run.log에 명령과 검증 결과를 기록합니다.

채널별 FPS는 기록한 세트 수를 10초로 나눈 값입니다. 동기화 성공률은 과부하로 제외한 세트도 포함합니다.
Offset p99 uses complete observations. CPU cores use process tick deltas over sampled wall time.
H.264 uses verify_run.py. HEVC uses ffprobe decoded counts, manifest sizes and set IDs.

## 4ch_1080p30

| Backend | 검증 | FPS/ch | Sync rate | p99 ms | Overload | CPU cores | Peak MiB | Threads | FDs |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| opencv_x264 | PASS | 29.9000 | 0.9967 | 0.7348 | 0 | 2.6947 | 855.3281 | 76 | 14 |
| ffmpeg_x264 | PASS | 29.9000 | 0.9967 | 0.7215 | 0 | 1.9937 | 320.5547 | 12 | 14 |
| gstreamer_x264 | PASS | 29.9000 | 0.9967 | 0.7456 | 0 | 2.2720 | 426.8867 | 25 | 38 |
| cuda_h264_nvenc | PASS | 29.6000 | 1.0000 | 0.5249 | 4 | 0.2664 | 226.9414 | 16 | 30 |
| cuda_hevc_nvenc | PASS | 29.6000 | 1.0000 | 0.4819 | 4 | 0.2531 | 231.2109 | 16 | 30 |

## 8ch_1080p30

| Backend | 검증 | FPS/ch | Sync rate | p99 ms | Overload | CPU cores | Peak MiB | Threads | FDs |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| opencv_x264 | PASS | 29.8000 | 0.9933 | 0.7281 | 0 | 6.9422 | 1639.7461 | 148 | 22 |
| ffmpeg_x264 | PASS | 29.9000 | 0.9967 | 0.6574 | 0 | 5.0181 | 571.8398 | 20 | 22 |
| gstreamer_x264 | PASS | 29.9000 | 0.9967 | 0.7124 | 0 | 5.5674 | 771.5234 | 45 | 70 |
| cuda_h264_nvenc | PASS | 28.5000 | 0.9933 | 0.6742 | 13 | 0.5213 | 276.3008 | 24 | 38 |
| cuda_hevc_nvenc | PASS | 28.7000 | 0.9967 | 0.6355 | 12 | 0.5090 | 282.1406 | 24 | 38 |

## 16ch_1080p30

| Backend | 검증 | FPS/ch | Sync rate | p99 ms | Overload | CPU cores | Peak MiB | Threads | FDs |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| opencv_x264 | WARN | 21.1000 | 0.7033 | 7.2618 | 0 | 12.1493 | 3160.2773 | 292 | 38 |
| ffmpeg_x264 | PASS | 29.1000 | 0.9700 | 0.5513 | 0 | 10.8741 | 1075.4922 | 36 | 38 |
| gstreamer_x264 | PASS | 28.9000 | 0.9633 | 3.1189 | 0 | 11.8539 | 1460.5000 | 86 | 134 |
| cuda_h264_nvenc | FAIL | — | — | — | — | 0.6990 | 379.0156 | 40 | 47 |
| cuda_hevc_nvenc | FAIL | — | — | — | — | 0.7791 | 385.5391 | 40 | 46 |

## 4ch_4k30

| Backend | 검증 | FPS/ch | Sync rate | p99 ms | Overload | CPU cores | Peak MiB | Threads | FDs |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| opencv_x264 | WARN | 27.2000 | 0.9067 | 1.9731 | 0 | 7.1938 | 2579.8477 | 76 | 14 |
| ffmpeg_x264 | PASS | 29.9000 | 0.9967 | 0.5202 | 0 | 3.6754 | 931.0195 | 12 | 14 |
| gstreamer_x264 | PASS | 29.9000 | 0.9967 | 0.6288 | 0 | 5.0308 | 1240.4023 | 27 | 38 |
| cuda_h264_nvenc | PASS | 29.4000 | 0.9967 | 0.4229 | 5 | 0.3263 | 270.0859 | 16 | 30 |
| cuda_hevc_nvenc | PASS | 29.3000 | 0.9967 | 0.4884 | 6 | 0.3263 | 269.8633 | 16 | 30 |

## 측정 범위 / Scope

WSL2 커널에서 V4L2 DMABUF 장치와 드라이버의 버퍼 공유 지원은 별도 확인이 필요합니다.
These file-based runs cover decoding and encoding. Camera DMA transfer across the WSL2 kernel boundary remains untested.
