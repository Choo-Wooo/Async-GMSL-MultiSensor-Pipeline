# Performance report: 4-channel storage / encoding benchmarks

Generated from saved artefacts only (15 runs, 15 valid, 152 samples, 21 quality rows). Statistics: median, min~max, raw values, sample variance s² (n-1).

## 1. Pre-registered M4 targets (4ch x 30 fps, libx264, all vCPUs)

Targets fixed before measurement: per-channel `written_fps >= 29.9`, `dropped_overload == 0`, `sync_success_rate >= 0.99`, complete-sample offset `p99 <= 1.0 ms`. Counted per run; a single violation is never offset by a median.

| Run | Source | written fps min | overload | sync rate | p99 ms | verify | Targets met |
|---|---|---:|---:|---:|---:|---|---|
| B-M4-file-H-r1 | file | 29.900 | 0 | 0.996667 | 0.2382 | PASS | yes |
| B-M4-preloaded-H-r1 | preloaded | 29.800 | 2 | 1.000000 | 0.2371 | PASS | no: written_fps_min, dropped_overload |

**1 / 2 M4 runs met every pre-registered target** (0 INVALID).

## 2. BM-B required load matrix (M1 3x20, M2 3x30, M3 4x20, M4 4x30) x {file, preloaded}

| Condition / source / content | Metric | Median | Min~Max | Raw values | s² | Valid / runs |
|---|---|---:|---|---|---:|---:|
| M4 / file / H | written fps (min ch) | 29.900 | 29.900~29.900 | 29.900 | n/a | 1/1 |
|  | cores used | 2.953 | 2.953~2.953 | 2.953 | n/a | 1/1 |
|  | core ms/frame | 24.6906 | 24.6906~24.6906 | 24.6906 | n/a | 1/1 |
|  | sync success rate | 0.99667 | 0.99667~0.99667 | 0.99667 | n/a | 1/1 |
|  | p99 offset (ms) | 0.2382 | 0.2382~0.2382 | 0.2382 | n/a | 1/1 |
|  | dropped overload | 0 | 0~0 | 0 | n/a | 1/1 |
|  | RSS max (KiB) | 889,676 | 889,676~889,676 | 889,676 | n/a | 1/1 |
| M4 / preloaded / H | written fps (min ch) | 29.800 | 29.800~29.800 | 29.800 | n/a | 1/1 |
|  | cores used | 1.604 | 1.604~1.604 | 1.604 | n/a | 1/1 |
|  | core ms/frame | 20.1930 | 20.1930~20.1930 | 20.1930 | n/a | 1/1 |
|  | sync success rate | 1.00000 | 1.00000~1.00000 | 1.00000 | n/a | 1/1 |
|  | p99 offset (ms) | 0.2371 | 0.2371~0.2371 | 0.2371 | n/a | 1/1 |
|  | dropped overload | 2 | 2~2 | 2 | n/a | 1/1 |
|  | RSS max (KiB) | 4,071,472 | 4,071,472~4,071,472 | 4,071,472 | n/a | 1/1 |

## 3. BM-C ablations and BM-D vCPU limits (one factor at a time vs M4 file H)

vCPU sets are chosen from `lscpu -p=CPU,CORE` so that every vCPU sits on a different guest core (SMT-contiguous sets are a separate sensitivity check). Always "vCPU", never "physical core".

| Arm / cpuset | Metric | Median | Min~Max | Raw values | s² | Valid / runs |
|---|---|---:|---|---|---:|---:|
| BM-C x264_threads=2 / all | written fps (min ch) | 29.900 | 29.900~29.900 | 29.900 | n/a | 1/1 |
|  | cores used | 3.304 | 3.304~3.304 | 3.304 | n/a | 1/1 |
|  | core ms/frame | 27.6254 | 27.6254~27.6254 | 27.6254 | n/a | 1/1 |
|  | sync success rate | 0.99667 | 0.99667~0.99667 | 0.99667 | n/a | 1/1 |
|  | p99 offset (ms) | 0.2959 | 0.2959~0.2959 | 0.2959 | n/a | 1/1 |
|  | dropped overload | 0 | 0~0 | 0 | n/a | 1/1 |
| BM-D taskset_0_2 / 0,2 | written fps (min ch) | 19.100 | 19.100~19.100 | 19.100 | n/a | 1/1 |
|  | cores used | 1.734 | 1.734~1.734 | 1.734 | n/a | 1/1 |
|  | core ms/frame | 22.7618 | 22.7618~22.7618 | 22.7618 | n/a | 1/1 |
|  | sync success rate | 0.63667 | 0.63667~0.63667 | 0.63667 | n/a | 1/1 |
|  | p99 offset (ms) | 10.3502 | 10.3502~10.3502 | 10.3502 | n/a | 1/1 |
|  | dropped overload | 0 | 0~0 | 0 | n/a | 1/1 |
| baseline M4 file H / all | written fps (min ch) | 29.900 | 29.900~29.900 | 29.900 | n/a | 1/1 |
|  | cores used | 2.953 | 2.953~2.953 | 2.953 | n/a | 1/1 |
|  | core ms/frame | 24.6906 | 24.6906~24.6906 | 24.6906 | n/a | 1/1 |
|  | sync success rate | 0.99667 | 0.99667~0.99667 | 0.99667 | n/a | 1/1 |
|  | p99 offset (ms) | 0.2382 | 0.2382~0.2382 | 0.2382 | n/a | 1/1 |
|  | dropped overload | 0 | 0~0 | 0 | n/a | 1/1 |

No overload drop under the tested vCPU limits: **관측 범위에서 미포화** (overload path is covered by the deterministic SlowEncoder test instead).

## 4. BM-A format / codec / rate-control comparison

### 4.1 In-pipeline real time: raw I420 vs libx264 (2 s warm-up + 10 s, fdatasync included)

| Content / codec | Metric | Median | Min~Max | Raw values | s² | Valid / runs |
|---|---|---:|---|---|---:|---:|
| L / raw | effective MB/s (incl. fdatasync) | 254.05 | 254.05~254.05 | 254.05 | n/a | 1/1 |
|  | cores used | 0.684 | 0.684~0.684 | 0.684 | n/a | 1/1 |
|  | written fps (min ch) | 30.000 | 30.000~30.000 | 30.000 | n/a | 1/1 |
|  | bytes written | 4,478,976,000 | 4,478,976,000~4,478,976,000 | 4,478,976,000 | n/a | 1/1 |
| L / x264 | effective MB/s (incl. fdatasync) | n/a | n/a | - | n/a | 1/1 |
|  | cores used | 0.626 | 0.626~0.626 | 0.626 | n/a | 1/1 |
|  | written fps (min ch) | 30.000 | 30.000~30.000 | 30.000 | n/a | 1/1 |
|  | bytes written | 428,127 | 428,127~428,127 | 428,127 | n/a | 1/1 |

Raw throughput includes the page cache until `sync -f` returns; `Dirty`/`Writeback` from /proc/meminfo are in samples.csv. These are page-cache-inclusive numbers.

### 4.2 Offline codec speed (ffmpeg CLI, pure codec, no capture/sync)

| Run | Mode | Content | Codec | Size | Clip s | Frames | Wall s | CPU s | Cores | Aggregate fps | kbps/ch | Valid |
|---|---|---|---|---|---:|---:|---:|---:|---:|---:|---:|---|
| bma-L-x264-single-r1 | single | L | x264 | 640x360 | 4 | 120 | 0.102 | 0.091 | 0.891 | 1181.29 | 5229.3 | yes |
| bma-L-x264-concurrent4-r1 | concurrent4 | L | x264 | 640x360 | 4 | 480 | 0.121 | 0.358 | 2.959 | 3966.94 | 5258.5 | yes |
| bma-L-x265-single-r1 | single | L | x265 | 640x360 | 4 | 120 | 0.714 | 0.655 | 0.917 | 168.10 | 5919.3 | yes |
| bma-L-x265-concurrent4-r1 | concurrent4 | L | x265 | 640x360 | 4 | 480 | 0.811 | 2.861 | 3.528 | 591.86 | 5875.0 | yes |
| bma-H-x264-single-r1 | single | H | x264 | 640x360 | 4 | 120 | 0.169 | 0.155 | 0.921 | 711.64 | 6616.4 | yes |
| bma-H-x264-concurrent4-r1 | concurrent4 | H | x264 | 640x360 | 4 | 480 | 0.206 | 0.670 | 3.252 | 2330.10 | 6604.7 | yes |
| bma-H-x265-single-r1 | single | H | x265 | 640x360 | 4 | 120 | 2.864 | 2.630 | 0.918 | 41.91 | 6908.4 | yes |
| bma-H-x265-concurrent4-r1 | concurrent4 | H | x265 | 640x360 | 4 | 480 | 2.849 | 10.362 | 3.637 | 168.48 | 6856.8 | yes |

### 4.3 Equal bitrate (6 Mbit/s/ch) and equal SSIM-Y comparison

| Content | Codec | Comparison | Param | kbps (x264 / x265) | SSIM-Y | PSNR-Y | Verdict | Notes |
|---|---|---|---|---|---|---|---|---|
| L | x264 / x265 | abr-pair | 6M | 5229.3 / 5919.3 | 0.923400 / 0.923411 | 25.8011 / 25.8046 | 동일 목표 | 실측 불일치 |
| L | x265 | crf-match | 25.00 |  | 0.922673 | 25.8900 | matched | saving_pct=18.76 vs x264 CRF23 (target SSIM-Y 0.924330) |
| H | x264 / x265 | abr-pair | 6M | 6616.4 / 6908.4 | 0.201200 / 0.193329 | 20.7991 / 20.7185 | 동일 목표 | 실측 불일치 |
| H | x265 | crf-match | 10..40 |  | 0.152338..0.187781 | 19.5308..21.0502 | non_monotonic | no saving claimed; neighbours CRF 10/40 with PSNR-Y (target SSIM-Y 0.159306) |

Savings are quoted only for `matched` rows (|dSSIM-Y| <= 0.002); `saturated`, `non_monotonic` or `bracket` rows list the neighbouring points instead.

### 4.4 Storage predictability: x264 CRF 23 vs ABR 6M vs ABR 6M + VBV (6M/12M)

| Content | RC | kbps | CV (1 s windows) | Peak 1 s kbps | Window s | Peak kbps | IDR peak bytes | SSIM-Y |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| L | crf | 1998.0 | 0.0435 | 2127.4 | 4 | 1998.0 | 20781 | 0.924330 |
| L | abr | 5229.3 | 0.0447 | 5545.5 | 4 | 5229.3 | 39634 | 0.923400 |
| L | vbv | 5210.4 | 0.0448 | 5519.5 | 4 | 5210.4 | 39634 | 0.923402 |
| H | crf | 24124.8 | 0.0081 | 24456.7 | 4 | 24124.8 | 183721 | 0.159306 |
| H | abr | 6616.4 | 0.2653 | 9611.7 | 4 | 6616.4 | 248632 | 0.201200 |
| H | vbv | 6981.6 | 0.2061 | 9474.0 | 4 | 6981.6 | 78844 | 0.193952 |

Peak kbps uses a sliding 10 s window. For clips shorter than 10 s, the window covers the entire clip and the peak equals its average bitrate.

## 5. BM-E long-run stability (soak) and boundary observations

### E-soak-mini (soak_mini, verify PASS, valid)

- RSS linear regression after first 6 s over 55 samples: slope **+177.057 MiB / 10 min** (**WARN** (investigate), threshold +1.0 MiB/10 min). A flat RSS does not prove absence of leaks; ASan/LSan in the Gate covers that.
- open FDs: median 14, min 14, max 14, last 14 (returns to baseline)
- threads: median 91, min 91, max 91, last 91 (returns to baseline)

Segment length D = 10 s, 5 internal rotation(s). Window: boundary +-2 s vs segment middle 4 s. Few samples: reported as observations, no statistical claim.

| # | Boundary s | max lateness ms (edge / mid) | p99 offset ms (edge / mid) | drops (edge / mid) | cores (edge / mid) |
|---:|---:|---|---|---|---|
| 1 | 10 | 2.365 / 2.474 | 0.2472 / 0.2420 | 3 / 0 | 2.978 / 2.961 |
| 2 | 20 | 2.448 / 2.444 | 0.2367 / 0.2530 | 1 / 0 | 2.921 / 2.922 |
| 3 | 30 | 3.087 / 2.458 | 0.2518 / 0.2801 | 2 / 0 | 2.911 / 2.970 |
| 4 | 40 | 2.476 / 2.614 | 0.2006 / 0.3240 | 4 / 0 | 2.877 / 2.970 |
| 5 | 50 | 5.371 / 2.410 | 0.2339 / 0.2347 | 4 / 0 | 2.933 / 2.920 |

## 6. Recovery time (T_recover) and outage (MTTR)

`T_recover = user-visible function confirmed - service ready`; outage = confirmed - outage start (external runner monotonic clock; API: next new HTTP 200, broker: command applied after SUBACK).

| Source | Component | T_recover s | Outage s |
|---|---|---:|---:|
| e2e-sv-smoke-933 | api | 23.678 | 49.982 |
| e2e-sv-smoke-933 | broker | 4.096 | 5.798 |

MTTR api: 49.982 s over 1 outage(s).

MTTR broker: 5.798 s over 1 outage(s).

## 7. INVALID runs (kept, excluded from statistics)

None (0 INVALID; online verify_run: 6 PASS, 1 WARN; offline ffmpeg runs: 8 exit-0).

## 8. Threats to validity

- **WSL2 VM**: guest scheduler and VHDX storage sit on a Hyper-V VM (detected); timer jitter and fdatasync cost differ from bare metal.
- **Fast host**: a Ryzen 7 9800X3D class CPU is far faster than typical evaluation machines; BM-D vCPU limits approximate weaker hosts but do not reproduce their caches or memory bandwidth.
- **Synthetic content**: L/H clips (gradient/test pattern, fixed-seed noise) bound but do not represent camera footage; bitrate and SSIM results transfer only qualitatively.
- **Small samples** limit statistical inference. The load matrix specifies 1 repeat per arm. Sample variance requires at least two valid runs. No significance test was performed. Soak boundary effects (5 rotations) are observations only.
- **Page cache**: raw I420 throughput includes cache absorption until `sync -f` completes.
- **Offline codec numbers** exclude capture, synchronisation and storage; they must not be added to in-pipeline x264 results.

## 9. Raw data and provenance

- Profile `quick`, started 2026-12-13T14:32:50Z, finished 2026-12-13T14:36:25Z
- Git `88a56280d44c0d5deac6a5b7ac14ab0b0e9a629a` dirty=False; recorder sha256 `ef91d2293799d17d69f89b4c6a78450aa88ff1c637b92c92a5e1938a93f1cfb5`
- Method: warm-up 2 s excluded, 10 s measured, 1 repeat, rest 2 s; cpusets 4=0,2,4,6 2=0,2

| File | Rows | SHA-256 |
|---|---:|---|
| bench_manifest.json | 117 | `4b9e60b61868d3e8dd1887d27504f0bcecc2584acb20f660542e356d8021fa41` |
| runs.csv | 15 | `6e9b75fcfa952c6e6f3cab8f8adea1a272829e31f44e5eb05e1c6732738f5d54` |
| samples.csv | 152 | `b5adbdcf9c206aa203c116660e57b14ead4bbc0735f91fcbefb64f2cd46ae14e` |
| events.csv | 34 | `72229e4cae3da985559a19b0a459fd9ff2c8fac317e1560793e7d1b5068b577a` |
| quality.csv | 21 | `783d078b4ebded844deee9cae445da5d55746203a7164cbfe198d1ca3642b091` |

Regenerate: `python3 tools/make_report.py report --bench-dir <DIR> --output docs/reports/perf_report.md`.
