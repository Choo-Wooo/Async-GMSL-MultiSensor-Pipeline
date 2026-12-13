# Zero-Copy 벤치마크 / Backend comparison

Profile `full` · 30 fps · 300 sets · 10 s · Recorder `/home/wooch/build/sv-recorder/release/sv_recorder`

원본 / Raw CSV — `/home/wooch/sv-data/zero_copy/20261213-150607/runs.csv` · `/home/wooch/sv-data/zero_copy/20261213-150607/<scale>/<backend>/samples.csv` (2 Hz)
각 실행 폴더의 run.log에 명령과 검증 결과를 기록합니다.

채널별 FPS는 기록한 세트 수를 10초로 나눈 값입니다. 동기화 성공률은 과부하로 제외한 세트도 포함합니다.
Offset p99 uses complete observations. CPU cores use process tick deltas over sampled wall time.
H.264 uses verify_run.py. HEVC uses ffprobe decoded counts, manifest sizes and set IDs.

## 4ch_1080p30

| Backend | 검증 | FPS/ch | Sync rate | p99 ms | Overload | CPU cores | Peak MiB | Threads | FDs |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| opencv_x264 | PASS | 30.0000 | 1.0000 | 0.2216 | 0 | 2.5885 | 855.2148 | 76 | 14 |
| ffmpeg_x264 | PASS | 30.0000 | 1.0000 | 0.2459 | 0 | 1.9529 | 320.9180 | 12 | 14 |
| gstreamer_x264 | PASS | 30.0000 | 1.0000 | 0.2293 | 0 | 2.1144 | 427.0742 | 26 | 38 |
| cuda_h264_nvenc | PASS | 29.5000 | 1.0000 | 0.2229 | 5 | 0.2559 | 227.6445 | 16 | 30 |
| cuda_hevc_nvenc | PASS | 29.5000 | 1.0000 | 0.1954 | 5 | 0.2396 | 230.4297 | 16 | 30 |

## 8ch_1080p30

| Backend | 검증 | FPS/ch | Sync rate | p99 ms | Overload | CPU cores | Peak MiB | Threads | FDs |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| opencv_x264 | PASS | 29.9000 | 0.9967 | 0.3591 | 0 | 6.1223 | 1638.8516 | 148 | 22 |
| ffmpeg_x264 | PASS | 30.0000 | 1.0000 | 0.3570 | 0 | 4.5084 | 572.5586 | 20 | 22 |
| gstreamer_x264 | PASS | 30.0000 | 1.0000 | 0.3592 | 0 | 4.9465 | 772.7070 | 45 | 70 |
| cuda_h264_nvenc | WARN | 28.4000 | 0.9933 | 0.3517 | 14 | 0.4922 | 276.1289 | 24 | 38 |
| cuda_hevc_nvenc | PASS | 28.3000 | 0.9900 | 0.3100 | 14 | 0.4768 | 282.4961 | 24 | 38 |

## 16ch_1080p30

| Backend | 검증 | FPS/ch | Sync rate | p99 ms | Overload | CPU cores | Peak MiB | Threads | FDs |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| opencv_x264 | WARN | 19.7000 | 0.6567 | 4.6813 | 0 | 10.2540 | 3199.2930 | 292 | 38 |
| ffmpeg_x264 | WARN | 27.7000 | 0.9233 | 0.5631 | 0 | 9.3059 | 1076.5195 | 36 | 38 |
| gstreamer_x264 | WARN | 28.1000 | 0.9367 | 4.0469 | 0 | 10.6825 | 1466.8789 | 86 | 134 |
| cuda_h264_nvenc | FAIL | — | — | — | — | 0.7189 | 378.1133 | 40 | 44 |
| cuda_hevc_nvenc | FAIL | — | — | — | — | 0.7227 | 386.9062 | 40 | 44 |

## 4ch_4k30

| Backend | 검증 | FPS/ch | Sync rate | p99 ms | Overload | CPU cores | Peak MiB | Threads | FDs |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| opencv_x264 | WARN | 27.5000 | 0.9167 | 2.0300 | 0 | 7.4431 | 2610.5703 | 76 | 14 |
| ffmpeg_x264 | PASS | 30.0000 | 1.0000 | 0.2367 | 0 | 3.6869 | 931.0625 | 12 | 14 |
| gstreamer_x264 | PASS | 30.0000 | 1.0000 | 0.2356 | 0 | 4.9716 | 1239.8672 | 26 | 38 |
| cuda_h264_nvenc | PASS | 29.3000 | 1.0000 | 0.2216 | 7 | 0.3077 | 270.9258 | 16 | 30 |
| cuda_hevc_nvenc | PASS | 29.4000 | 1.0000 | 0.2034 | 6 | 0.3175 | 269.6289 | 16 | 30 |

## 측정 범위 / Scope

WSL2 커널에서 V4L2 DMABUF 장치와 드라이버의 버퍼 공유 지원은 별도 확인이 필요합니다.
These file-based runs cover decoding and encoding. Camera DMA transfer across the WSL2 kernel boundary remains untested.
