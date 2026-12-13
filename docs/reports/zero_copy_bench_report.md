# Zero-Copy 벤치마크 / Backend comparison

Git `88a5628` · dirty=`false` · recorder sha256 `ef91d2293799d17d69f89b4c6a78450aa88ff1c637b92c92a5e1938a93f1cfb5`

Profile `full` · 30 fps · 300 sets · 10 s · Recorder `/home/wooch/build/sv-recorder/release/sv_recorder`

원본 / Raw CSV — `/home/wooch/sv-data/zero_copy/final-88a5628-full/runs.csv` · `/home/wooch/sv-data/zero_copy/final-88a5628-full/<scale>/<backend>/samples.csv` (2 Hz)
각 실행 폴더의 run.log에 명령과 검증 결과를 기록합니다.

채널별 FPS는 기록한 세트 수를 10초로 나눈 값입니다. 동기화 성공률은 과부하로 제외한 세트도 포함합니다.
Offset p99 uses complete observations. CPU cores use process tick deltas over sampled wall time.
H.264 uses verify_run.py. HEVC uses ffprobe decoded counts, manifest sizes and set IDs.

## 4ch_1080p30

| Backend | Rep | 검증 | FPS/ch | Sync rate | p99 ms | Overload | dropped_missing | dropped_offset | dropped_timeout | CPU cores | Peak MiB | Threads | FDs |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| opencv_x264 | 1 | PASS | 30.0000 | 1.0000 | 0.2380 | 0 | 0 | 0 | 0 | 2.9576 | 856.0273 | 76 | 14 |
| ffmpeg_x264 | 1 | PASS | 30.0000 | 1.0000 | 0.2325 | 0 | 0 | 0 | 0 | 2.0046 | 320.9844 | 12 | 14 |
| gstreamer_x264 | 1 | PASS | 30.0000 | 1.0000 | 0.2346 | 0 | 0 | 0 | 0 | 2.2894 | 426.8320 | 25 | 38 |
| cuda_h264_nvenc | 1 | PASS | 29.5000 | 1.0000 | 0.2246 | 5 | 0 | 0 | 0 | 0.2561 | 228.4023 | 16 | 30 |
| cuda_hevc_nvenc | 1 | PASS | 29.6000 | 1.0000 | 0.2332 | 4 | 0 | 0 | 0 | 0.2406 | 229.6172 | 16 | 30 |

## 8ch_1080p30

| Backend | Rep | 검증 | FPS/ch | Sync rate | p99 ms | Overload | dropped_missing | dropped_offset | dropped_timeout | CPU cores | Peak MiB | Threads | FDs |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| opencv_x264 | 1 | PASS | 29.9000 | 0.9967 | 0.3876 | 0 | 0 | 0 | 1 | 6.5273 | 1637.0430 | 148 | 22 |
| ffmpeg_x264 | 1 | PASS | 30.0000 | 1.0000 | 0.3681 | 0 | 0 | 0 | 0 | 4.8472 | 572.6523 | 20 | 22 |
| gstreamer_x264 | 1 | PASS | 30.0000 | 1.0000 | 0.3583 | 0 | 0 | 0 | 0 | 5.2199 | 771.5000 | 45 | 70 |
| cuda_h264_nvenc | 1 | WARN | 28.4000 | 0.9933 | 0.3629 | 14 | 2 | 0 | 0 | 0.5085 | 276.9375 | 24 | 38 |
| cuda_hevc_nvenc | 1 | PASS | 28.5000 | 0.9900 | 0.3381 | 12 | 3 | 0 | 0 | 0.4786 | 283.5000 | 24 | 38 |

## 16ch_1080p30

| Backend | Rep | 검증 | FPS/ch | Sync rate | p99 ms | Overload | dropped_missing | dropped_offset | dropped_timeout | CPU cores | Peak MiB | Threads | FDs |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| opencv_x264 | 1 | WARN | 16.0000 | 0.5333 | 11.0758 | 0 | 55 | 71 | 14 | 10.0498 | 3201.7969 | 292 | 38 |
| ffmpeg_x264 | 1 | WARN | 23.4000 | 0.7800 | 2.5460 | 0 | 54 | 11 | 1 | 10.0550 | 1075.8242 | 36 | 38 |
| gstreamer_x264 | 1 | WARN | 22.3000 | 0.7433 | 6.8883 | 0 | 19 | 57 | 1 | 10.0501 | 1459.6523 | 86 | 134 |
| cuda_h264_nvenc | 1 | FAIL | — | — | — | — | — | — | — | 0.6626 | 379.0000 | 40 | 48 |
| cuda_hevc_nvenc | 1 | FAIL | — | — | — | — | — | — | — | 0.5961 | 386.7812 | 40 | 48 |

## 4ch_4k30

| Backend | Rep | 검증 | FPS/ch | Sync rate | p99 ms | Overload | dropped_missing | dropped_offset | dropped_timeout | CPU cores | Peak MiB | Threads | FDs |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| opencv_x264 | 1 | WARN | 23.5000 | 0.7833 | 3.6940 | 0 | 33 | 8 | 24 | 7.0809 | 2635.9219 | 76 | 14 |
| ffmpeg_x264 | 1 | PASS | 30.0000 | 1.0000 | 0.2311 | 0 | 0 | 0 | 0 | 3.8434 | 931.1602 | 12 | 14 |
| gstreamer_x264 | 1 | PASS | 30.0000 | 1.0000 | 0.2416 | 0 | 0 | 0 | 0 | 5.0794 | 1239.3906 | 25 | 38 |
| cuda_h264_nvenc | 1 | PASS | 29.4000 | 1.0000 | 0.2337 | 6 | 0 | 0 | 0 | 0.3057 | 270.1562 | 16 | 30 |
| cuda_hevc_nvenc | 1 | PASS | 29.4000 | 1.0000 | 0.2319 | 6 | 0 | 0 | 0 | 0.3212 | 269.7227 | 16 | 30 |

## 측정 범위 / Scope

WSL2 커널에서 V4L2 DMABUF 장치와 드라이버의 버퍼 공유 지원은 별도 확인이 필요합니다.
These file-based runs cover decoding and encoding. Camera DMA transfer across the WSL2 kernel boundary remains untested.
