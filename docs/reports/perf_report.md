# Performance report: 4-channel storage / encoding benchmarks

Generated from saved artefacts only (15 runs, 15 valid, 151 samples, 21 quality rows). Statistics: median, min~max, raw values, sample variance s² (n-1).

## 1. Pre-registered M4 targets (4ch x 30 fps, libx264, all vCPUs)

Targets fixed before measurement: per-channel `written_fps >= 29.9`, `dropped_overload == 0`, `sync_success_rate >= 0.99`, complete-sample offset `p99 <= 1.0 ms`. Counted per run; a single violation is never offset by a median.

| Run | Source | written fps min | overload | sync rate | p99 ms | verify | Targets met |
|---|---|---:|---:|---:|---:|---|---|
| B-M4-file-H-r1 | file | 30.000 | 0 | 1.000000 | 0.1583 | PASS | yes |
| B-M4-preloaded-H-r1 | preloaded | 30.000 | 0 | 1.000000 | 0.0872 | PASS | yes |

**2 / 2 M4 runs met every pre-registered target** (0 INVALID).

## 2. BM-B required load matrix (M1 3x20, M2 3x30, M3 4x20, M4 4x30) x {file, preloaded}

| Condition / source / content | Metric | Median | Min~Max | Raw values | s² | Valid / runs |
|---|---|---:|---|---|---:|---:|
| M4 / file / H | written fps (min ch) | 30.000 | 30.000~30.000 | 30.000 | n/a | 1/1 |
|  | cores used | 2.958 | 2.958~2.958 | 2.958 | n/a | 1/1 |
|  | core ms/frame | 24.6500 | 24.6500~24.6500 | 24.6500 | n/a | 1/1 |
|  | sync success rate | 1.00000 | 1.00000~1.00000 | 1.00000 | n/a | 1/1 |
|  | p99 offset (ms) | 0.1583 | 0.1583~0.1583 | 0.1583 | n/a | 1/1 |
|  | dropped overload | 0 | 0~0 | 0 | n/a | 1/1 |
|  | RSS max (KiB) | 888,740 | 888,740~888,740 | 888,740 | n/a | 1/1 |
| M4 / preloaded / H | written fps (min ch) | 30.000 | 30.000~30.000 | 30.000 | n/a | 1/1 |
|  | cores used | 1.674 | 1.674~1.674 | 1.674 | n/a | 1/1 |
|  | core ms/frame | 19.5333 | 19.5333~19.5333 | 19.5333 | n/a | 1/1 |
|  | sync success rate | 1.00000 | 1.00000~1.00000 | 1.00000 | n/a | 1/1 |
|  | p99 offset (ms) | 0.0872 | 0.0872~0.0872 | 0.0872 | n/a | 1/1 |
|  | dropped overload | 0 | 0~0 | 0 | n/a | 1/1 |
|  | RSS max (KiB) | 4,068,076 | 4,068,076~4,068,076 | 4,068,076 | n/a | 1/1 |

## 3. BM-C ablations and BM-D vCPU limits (one factor at a time vs M4 file H)

vCPU sets are chosen from `lscpu -p=CPU,CORE` so that every vCPU sits on a different guest core (SMT-contiguous sets are a separate sensitivity check). Always "vCPU", never "physical core".

| Arm / cpuset | Metric | Median | Min~Max | Raw values | s² | Valid / runs |
|---|---|---:|---|---|---:|---:|
| BM-C x264_threads=2 / all | written fps (min ch) | 29.900 | 29.900~29.900 | 29.900 | n/a | 1/1 |
|  | cores used | 3.215 | 3.215~3.215 | 3.215 | n/a | 1/1 |
|  | core ms/frame | 26.8813 | 26.8813~26.8813 | 26.8813 | n/a | 1/1 |
|  | sync success rate | 0.99667 | 0.99667~0.99667 | 0.99667 | n/a | 1/1 |
|  | p99 offset (ms) | 0.0768 | 0.0768~0.0768 | 0.0768 | n/a | 1/1 |
|  | dropped overload | 0 | 0~0 | 0 | n/a | 1/1 |
| BM-D taskset_0_2 / 0,2 | written fps (min ch) | 23.200 | 23.200~23.200 | 23.200 | n/a | 1/1 |
|  | cores used | 1.750 | 1.750~1.750 | 1.750 | n/a | 1/1 |
|  | core ms/frame | 18.8578 | 18.8578~18.8578 | 18.8578 | n/a | 1/1 |
|  | sync success rate | 0.77333 | 0.77333~0.77333 | 0.77333 | n/a | 1/1 |
|  | p99 offset (ms) | 9.3347 | 9.3347~9.3347 | 9.3347 | n/a | 1/1 |
|  | dropped overload | 0 | 0~0 | 0 | n/a | 1/1 |
| baseline M4 file H / all | written fps (min ch) | 30.000 | 30.000~30.000 | 30.000 | n/a | 1/1 |
|  | cores used | 2.958 | 2.958~2.958 | 2.958 | n/a | 1/1 |
|  | core ms/frame | 24.6500 | 24.6500~24.6500 | 24.6500 | n/a | 1/1 |
|  | sync success rate | 1.00000 | 1.00000~1.00000 | 1.00000 | n/a | 1/1 |
|  | p99 offset (ms) | 0.1583 | 0.1583~0.1583 | 0.1583 | n/a | 1/1 |
|  | dropped overload | 0 | 0~0 | 0 | n/a | 1/1 |

No overload drop under the tested vCPU limits: **관측 범위에서 미포화** (overload path is covered by the deterministic SlowEncoder test instead).

## 4. BM-A format / codec / rate-control comparison

### 4.1 In-pipeline real time: raw I420 vs libx264 (2 s warm-up + 10 s, fdatasync included)

| Content / codec | Metric | Median | Min~Max | Raw values | s² | Valid / runs |
|---|---|---:|---|---|---:|---:|
| L / raw | effective MB/s (incl. fdatasync) | 246.23 | 246.23~246.23 | 246.23 | n/a | 1/1 |
|  | cores used | 0.644 | 0.644~0.644 | 0.644 | n/a | 1/1 |
|  | written fps (min ch) | 28.100 | 28.100~28.100 | 28.100 | n/a | 1/1 |
|  | bytes written | 4,242,585,600 | 4,242,585,600~4,242,585,600 | 4,242,585,600 | n/a | 1/1 |
| L / x264 | effective MB/s (incl. fdatasync) | n/a | n/a | - | n/a | 1/1 |
|  | cores used | 0.642 | 0.642~0.642 | 0.642 | n/a | 1/1 |
|  | written fps (min ch) | 30.000 | 30.000~30.000 | 30.000 | n/a | 1/1 |
|  | bytes written | 427,052 | 427,052~427,052 | 427,052 | n/a | 1/1 |

Raw throughput includes the page cache until `sync -f` returns; `Dirty`/`Writeback` from /proc/meminfo are in samples.csv. These are page-cache-inclusive numbers.

### 4.2 Offline codec speed (ffmpeg CLI, pure codec, no capture/sync)

| Run | Mode | Content | Codec | Frames | Wall s | CPU s | Cores | Aggregate fps | kbps/ch | Valid |
|---|---|---|---|---:|---:|---:|---:|---:|---:|---|
| bma-L-x264-single-r1 | single | L | x264 | 120 | 0.088 | 0.088 | 0.992 | 1357.96 | 5229.3 | yes |
| bma-L-x264-concurrent4-r1 | concurrent4 | L | x264 | 480 | 0.126 | 0.405 | 3.214 | 3809.52 | 5258.5 | yes |
| bma-L-x265-single-r1 | single | L | x265 | 120 | 0.688 | 0.687 | 0.998 | 174.40 | 5919.3 | yes |
| bma-L-x265-concurrent4-r1 | concurrent4 | L | x265 | 480 | 0.723 | 2.753 | 3.808 | 663.90 | 5875.0 | yes |
| bma-H-x264-single-r1 | single | H | x264 | 120 | 0.159 | 0.152 | 0.953 | 753.01 | 6616.4 | yes |
| bma-H-x264-concurrent4-r1 | concurrent4 | H | x264 | 480 | 0.177 | 0.613 | 3.463 | 2711.86 | 6604.7 | yes |
| bma-H-x265-single-r1 | single | H | x265 | 120 | 2.459 | 2.456 | 0.999 | 48.81 | 6908.4 | yes |
| bma-H-x265-concurrent4-r1 | concurrent4 | H | x265 | 480 | 2.536 | 9.954 | 3.925 | 189.27 | 6856.8 | yes |

### 4.3 Equal bitrate (6 Mbit/s/ch) and equal SSIM-Y comparison

| Content | Codec | Comparison | Param | kbps (x264 / x265) | SSIM-Y | PSNR-Y | Verdict | Notes |
|---|---|---|---|---|---|---|---|---|
| L | x264 / x265 | abr-pair | 6M | 5229.3 / 5919.3 | 0.923400 / 0.923411 | 25.8011 / 25.8046 | 동일 목표 | 실측 불일치 |
| L | x265 | crf-match | 25.00 |  | 0.922673 | 25.8900 | matched | saving_pct=18.76 vs x264 CRF23 (target SSIM-Y 0.924330) |
| H | x264 / x265 | abr-pair | 6M | 6616.4 / 6908.4 | 0.201200 / 0.193329 | 20.7991 / 20.7185 | 동일 목표 | 실측 불일치 |
| H | x265 | crf-match | 10..40 |  | 0.152338..0.187781 | 19.5308..21.0502 | non_monotonic | no saving claimed; neighbours CRF 10/40 with PSNR-Y (target SSIM-Y 0.159306) |

Savings are quoted only for `matched` rows (|dSSIM-Y| <= 0.002); `saturated`, `non_monotonic` or `bracket` rows list the neighbouring points instead.

### 4.4 Storage predictability: x264 CRF 23 vs ABR 6M vs ABR 6M + VBV (6M/12M)

| Content | RC | kbps | CV (1 s windows) | Peak 1 s kbps | Peak 10 s kbps | IDR peak bytes | SSIM-Y |
|---|---|---:|---:|---:|---:|---:|---:|
| L | crf | 1998.0 | 0.0435 | 2127.4 | 1998.0 | 20781 | 0.924330 |
| L | abr | 5229.3 | 0.0447 | 5545.5 | 5229.3 | 39634 | 0.923400 |
| L | vbv | 5210.4 | 0.0448 | 5519.5 | 5210.4 | 39634 | 0.923402 |
| H | crf | 24124.8 | 0.0081 | 24456.7 | 24124.8 | 183721 | 0.159306 |
| H | abr | 6616.4 | 0.2653 | 9611.7 | 6616.4 | 248632 | 0.201200 |
| H | vbv | 6981.6 | 0.2061 | 9474.0 | 6981.6 | 78844 | 0.193952 |

## 5. BM-E long-run stability (soak) and boundary observations

### E-soak-mini (soak_mini, verify PASS, valid)

- RSS linear regression after first 6 s over 55 samples: slope **+126.936 MiB / 10 min** (**WARN** (investigate), threshold +1.0 MiB/10 min). A flat RSS does not prove absence of leaks; ASan/LSan in the Gate covers that.
- open FDs: median 15, min 15, max 15, last 15 (returns to baseline)
- threads: median 91, min 91, max 91, last 91 (returns to baseline)

Segment length D = 10 s, 5 internal rotation(s). Window: boundary +-2 s vs segment middle 4 s. Few samples: reported as observations, no statistical claim.

| # | Boundary s | max lateness ms (edge / mid) | p99 offset ms (edge / mid) | drops (edge / mid) | cores (edge / mid) |
|---:|---:|---|---|---|---|
| 1 | 10 | 0.173 / 0.174 | 0.0844 / 0.0631 | 1 / 0 | 2.975 / 2.920 |
| 2 | 20 | 4.811 / 0.260 | 0.1763 / 0.1544 | 1 / 0 | 2.920 / 2.958 |
| 3 | 30 | 0.431 / 0.195 | 0.0845 / 0.0671 | 1 / 0 | 2.975 / 2.947 |
| 4 | 40 | 2.366 / 0.188 | 0.1677 / 0.0935 | 1 / 0 | 2.980 / 2.935 |
| 5 | 50 | 4.797 / 0.184 | 0.0869 / 0.0804 | 1 / 0 | 2.960 / 3.032 |

## 6. Recovery time (T_recover) and outage (MTTR)

`T_recover = user-visible function confirmed - service ready`; outage = confirmed - outage start (external runner monotonic clock; API: next new HTTP 200, broker: command applied after SUBACK).

| Source | Component | T_recover s | Outage s |
|---|---|---:|---:|
| e2e-sv-smoke-198763 | api | 18.841 | 49.970 |
| e2e-sv-smoke-198763 | broker | 4.030 | 5.683 |

MTTR api: 49.970 s over 1 outage(s).

MTTR broker: 5.683 s over 1 outage(s).

## 7. INVALID runs (kept, excluded from statistics)

None: every run passed verify_run.py hard checks and exited 0.

## 8. Threats to validity

- **WSL2 VM**: guest scheduler and VHDX storage sit on a Hyper-V VM (detected); timer jitter and fdatasync cost differ from bare metal.
- **Fast host**: a Ryzen 7 9800X3D class CPU is far faster than typical evaluation machines; BM-D vCPU limits approximate weaker hosts but do not reproduce their caches or memory bandwidth.
- **Synthetic content**: L/H clips (gradient/test pattern, fixed-seed noise) bound but do not represent camera footage; bitrate and SSIM results transfer only qualitatively.
- **Small samples**: 3 repeats per arm; variance is reported but no significance test is claimed. Soak boundary effects (9 rotations) are observations only.
- **Page cache**: raw I420 throughput includes cache absorption until `sync -f` completes.
- **Offline codec numbers** exclude capture, synchronisation and storage; they must not be added to in-pipeline x264 results.

## 9. Raw data and provenance

- Profile `quick`, started 2026-12-12T15:05:48Z, finished 2026-12-12T15:09:32Z
- Git `9a3de1f4bed333ed9e269870fbec946ab951d055` dirty=False; recorder sha256 `6b937d4564edd7d414b21c9520f362c37ba515b2244cc13801f5356a97d435fd`
- Method: warm-up 2 s excluded, 10 s measured, 1 repeats, rest 2 s; cpusets 4=0,2,4,6 2=0,2

| File | Rows | SHA-256 |
|---|---:|---|
| bench_manifest.json | 117 | `78826b34f1e3fa14b9b2534f12e8e26cf0b723e1636d65549243d443daaa972a` |
| runs.csv | 15 | `5d1b5c8764ad8b97fb73db2580309513eef81b25b21a6fb6721dfb91908c8dd2` |
| samples.csv | 151 | `61dee9a6dae5d286681289e4378be6b0814c2e10b78adc626a336ad4082e2642` |
| events.csv | 34 | `3ba9c76b3d62d19dd38920b97e47cdbd381751b174f1eb99d6414466e6090507` |
| quality.csv | 21 | `e1a883916c6c703427516222a16c8a0838d1eed1e855d4b66d05efe4bc41e59a` |

Regenerate: `python3 tools/make_report.py report --bench-dir <DIR> --output docs/reports/perf_report.md`.
