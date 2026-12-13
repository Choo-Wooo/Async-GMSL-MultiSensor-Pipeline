# Smoke report `88a56280d44c-20261213T142807Z-933`

| 정합성 (Hard) | 성능 (BM) | 안전성 (Gate·Soak) | 선택 장치 (Webcam) |
|---|---|---|---|
| **PASS** | REPORTED (see docs/reports/perf_report.md) | Gate PASS (20261212T144933Z-184220); Soak: see perf_report.md BM-E | NOT RUN (--with-webcam) |

A short smoke pass proves integrity only; performance, long-run safety and the optional device are judged separately.

## Summary

- Overall: **PASS** (exit 0); mode `full`, project `sv-smoke-933`
- Time: prepare 0.0 s / tests 179.5 s / total 179.5 s (target 180 s)
- Counts: PASS 47
- Commit `88a56280d44c`, git_dirty `false`, generated 2026-12-13T14:30:59Z

## Requirement trace (ST-01 ~ ST-16)

Aliases: ST-13 = ST-04.annex, ST-14 = ST-10.order, ST-15 = ST-12.crash, ST-16 = ST-12.shutdown.

| ID | Tier | Scenario | Status | Checks | Evidence |
|---|---|---|---|---:|---|
| ST-01 | F/E | environment, ext4, Docker, paths | PASS | 8 | ST-01.crlf; ST-01.docker; ST-01.duration; ST-01.e2e-env; ST-01.ext4; ST-01.samples; ST-01.space; ST-01.tools |
| ST-02 | F/Q | presets, static analysis, SV_CORE_ONLY, build hash | PASS | 1 | ST-02.build-hash |
| ST-03 | F/Q | deterministic core + concurrency units | PASS | 1 | ST-03.unit |
| ST-04 | F/E | 3ch 25fps split + Annex-B/index | PASS | 2 | ST-04.split; ST-04.verify |
| ST-05 | F/E | 4ch 30fps barcode three-way, sync, sensors | PASS | 1 | ST-05.barcode |
| ST-06 | F | short last segment, first-frame drop IDR, empty segment | PASS | 3 | ST-06.ctest; ST-06.short-last; ST-06.verify |
| ST-07 | F | MP4/AVI + CSV recovery + invalid config | PASS | 3 | ST-07.containers; ST-07.csv-recovery; ST-07.invalid-config |
| ST-08 | E/Ext | RTSP/HLS ingest, outage, recovery, seeded sensor | NOT RUN | 0 | requires --with-network |
| ST-09 | F/H | webcam: fake grabber / physical device | PASS | 1 | ST-09.grabber |
| ST-10 | F/E | Compose E2E, OpenAPI, 404, stale, saved_files | PASS | 7 | ST-10.boot-h0; ST-10.e2e; ST-10.empty-404; ST-10.openapi; ST-10.pytest; ST-10.saved-files; ST-10.schema |
| ST-11 | F/E | command idempotency, 409/422, 3 restarts | PASS | 7 | ST-11.api-unit; ST-11.conflict-409; ST-11.malformed-422; ST-11.redelivery; ST-11.restart3; ST-11.start-202; ST-11.target-boot-seq |
| ST-12 | F/E | fault isolation H0-H3, broker restart, sink faults | PASS | 6 | ST-12.a-h2-fail; ST-12.a-h3-recover; ST-12.a-isolation; ST-12.b-broker; ST-12.sink-faults; ST-12.verify-runs |
| ST-13 | F/E | alias ST-04.annex | PASS | 1 | ST-13.annex |
| ST-14 | F/E | alias ST-10.order | PASS | 2 | ST-14.h1; ST-14.order-unit |
| ST-15 | E | alias ST-12.crash (SIGKILL/LWT/incomplete) | PASS | 2 | ST-15.lwt-retain; ST-15.sigkill |
| ST-16 | F/E | alias ST-12.shutdown (SIGTERM) | PASS | 2 | ST-16.sigterm; ST-16.sigterm-fast |

## FAIL / BLOCKED / TIMEOUT / WARN / SKIP reasons

- none

## All checks

| Sub-check | Status | Req | Duration (s) | Detail |
|---|---|:---:|---:|---|
| `ST-01.tools` | PASS | Y | 0.0 | bash 5.1.16(1)-release;Python 3.10.12;ffmpeg version 4.4.2-0ubuntu0.22.04.1 Copyright (c) 2000-2021 the FFmpeg develop;cmake version 3.22.1 |
| `ST-01.crlf` | PASS | Y | 0.0 | no CRLF in tracked text types |
| `ST-01.ext4` | PASS | Y | 0.0 | SV_DATA_ROOT fs=ext4 |
| `ST-01.space` | PASS | Y | 0.0 | 906 GiB free |
| `ST-02.build-hash` | PASS | Y | 0.0 | source hash d273a983ab9d |
| `ST-01.samples` | PASS | Y | 0.0 | checksums.sha256 verified |
| `ST-01.docker` | PASS | Y | 0.0 | 5.8.1, project sv-smoke-933 |
| `ST-03.unit` | PASS | Y | 1.2 | 185 test(s): 100% tests passed, 0 tests failed out of 185 |
| `ST-04.split` | PASS | Y | 6.6 | segments 000:50 001:50 002:50 |
| `ST-04.verify` | PASS | Y | 0.0 | verify_run PASS (rc=0) |
| `ST-13.annex` | PASS | Y | 0.0 | alias of ST-04.verify (h264_inspect + ffprobe/ffmpeg -xerror) |
| `ST-05.barcode` | PASS | Y | 0.0 | verify_run PASS (rc=0) |
| `ST-06.short-last` | PASS | Y | 0.0 | segments 000:50 001:50 002:25 |
| `ST-06.verify` | PASS | Y | 0.0 | verify_run PASS (rc=0) |
| `ST-07.containers` | PASS | Y | 2.8 | verify_run PASS (rc=0) |
| `ST-07.csv-recovery` | PASS | Y | 0.0 | sensor CSV line 12: non_numeric |
| `ST-07.invalid-config` | PASS | Y | 0.0 | 4/4 invalid configurations rejected |
| `ST-06.ctest` | PASS | Y | 18.8 | 5 gtest(s) passed via filters (logs/gtest_st06.log) |
| `ST-09.grabber` | PASS | Y | 0.4 | 6 gtest(s) passed via filters (logs/gtest_st09.log) |
| `ST-12.sink-faults` | PASS | Y | 0.2 | 23 gtest(s) passed via filters (logs/gtest_st12.log) |
| `ST-16.sigterm-fast` | PASS | Y | 0.0 | exit 0 in 220 ms, last segment committed; verify_run PASS (rc=0) |
| `ST-10.pytest` | PASS | Y | 1.9 | 47 passed in 0.99s |
| `ST-14.order-unit` | PASS | Y | 0.0 | out-of-order 200, last_http_at only (pytest) |
| `ST-11.api-unit` | PASS | Y | 0.0 | pytest server/tests |
| `ST-01.e2e-env` | PASS | Y | 8.4 | project=sv-smoke-933 api=127.0.0.1:59807 broker=127.0.0.1:51615 mqtt-client=host |
| `ST-10.empty-404` | PASS | Y | 0.0 | HTTP 404 |
| `ST-10.openapi` | PASS | Y | 0.0 | normalized diff = 0 |
| `ST-10.boot-h0` | PASS | Y | 0.2 | availability online=yes; H0 after 0.21s boot_seq=1797172138093044 state='idle' |
| `ST-10.schema` | PASS | Y | 0.0 | H0 body validates against served schema |
| `ST-11.start-202` | PASS | Y | 0.2 | HTTP 202, command_id echoed=True, running=yes run_id=1797172138093044-1797172138260146632-1 |
| `ST-11.conflict-409` | PASS | Y | 0.0 | HTTP 409 |
| `ST-11.malformed-422` | PASS | Y | 0.0 | HTTP [422, 422, 422] |
| `ST-14.h1` | PASS | Y | 24.8 | H0->H1 25.02s (window 20..30 s) |
| `ST-10.saved-files` | PASS | Y | 0.0 | 50 entries, total_files=72, .part entries=0 |
| `ST-12.a-h2-fail` | PASS | Y | 25.2 | MQTT counter 0->1 |
| `ST-12.a-isolation` | PASS | Y | 25.2 | written_sets 600->1200, committed segments 12->24 |
| `ST-12.a-h3-recover` | PASS | Y | 24.8 | H3 at +75.00s, T_recover=23.68s, stale=False |
| `ST-12.b-broker` | PASS | Y | 6.0 | 503 during outage=yes, collector online again=yes, stop(B) 202=yes, idle=yes, T_recover=4.10s |
| `ST-11.redelivery` | PASS | Y | 6.5 | raw MQTT redelivery=sent, API re-POST HTTP 202; 2 status messages, all 'idle' |
| `ST-11.target-boot-seq` | PASS | Y | 6.6 | HTTP 202; 2 status messages, all 'idle' |
| `ST-11.restart3` | PASS | Y | 8.1 | run_ids=['1797172138093044-1797172138260146632-1', '1797172138093044-1797172226342447689-2', '1797172138093044-1797172229044003464-3', '1797172138093044-1797172231717089697-4'] |
| `ST-16.sigterm` | PASS | Y | 2.5 | exit 0 in 0.06s (WARN >2 s), offline published=yes |
| `ST-12.verify-runs` | PASS | Y | 12.0 | 5/5 PASS |
| `ST-15.lwt-retain` | PASS | - | 2.7 | fresh subscriber received retained 'offline' LWT |
| `ST-15.sigkill` | PASS | Y | 9.7 | LWT offline ok, 1 .part kept & counted, offline start (HTTP 202) not replayed, reboot in 6.9s |
| `ST-10.e2e` | PASS | - | 137.4 | orchestrator rc=0 in 137 s |
| `ST-01.duration` | PASS | - | 0.0 | full took 178s (target < 180s) |

## Evidence

`evidence/` holds 41 masked file(s), 634 KiB (limit 2 MiB), verified by `evidence/checksums.sha256`. Raw data stays under `$SV_DATA_ROOT/smoke/20261213T142807Z-933/`.
Published log copies use `.log.txt` and replace directory separators with `__`.
