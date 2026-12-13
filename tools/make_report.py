#!/usr/bin/env python3
"""Recompute docs/reports/perf_report.md from saved benchmark artefacts only.

Subcommands
    header runs|samples|events|quality
        print the canonical CSV header (single source of truth for bench scripts)
    summarize-run --run-dir D --samples F --verify-json J --meta k=v ...
        reduce one finished run (sets.csv / frames.csv / samples / verify JSON) to a
        runs.csv row on stdout; used by tools/bench_suite.sh
    report --bench-dir DIR [--output docs/reports/perf_report.md]
        read bench_manifest.json, runs.csv, samples.csv, events.csv, quality.csv (and the
        soak run's sets.csv) and write the Markdown report

Benchmark statistics (docs/design.md §10) include median, min~max, the raw values and
the sample variance (n-1). INVALID runs remain visible but are excluded from statistics.
Pre-registered M4 targets are counted per run.

Only the Python 3 standard library is used.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import math
import os
import statistics
import sys
from collections import Counter, defaultdict
from pathlib import Path
from typing import Any, Dict, Iterable, List, Optional, Sequence, Tuple

HEADERS = {
    "runs": ["run_id", "bm", "condition", "content", "source", "codec", "rc", "channels", "fps", "repeat",
             "order", "cpuset", "threads", "target_kbps", "warmup_s", "measure_s", "frames", "wall_s", "cpu_s",
             "cores_used", "core_ms_per_frame", "fps_total", "written_fps_min", "dropped_overload",
             "sync_success_rate", "p99_offset_ms", "bytes", "bitrate_kbps", "eff_mb_s", "rss_max_kb", "verify",
             "valid", "notes"],
    "samples": ["run_id", "t_s", "utime_ticks", "stime_ticks", "cpu_cores", "rss_kb", "threads", "fds",
                "read_bytes", "write_bytes", "dirty_kb", "writeback_kb", "vol_ctxt", "nonvol_ctxt"],
    "events": ["run_id", "t_s", "event", "detail", "value"],
    "quality": ["bm", "content", "codec", "rc", "param", "frames", "bytes", "bitrate_kbps", "target_kbps",
                "bitrate_err_pct", "ssim_y", "psnr_y", "psnr_y_min", "psnr_y_p05", "ssim_rows", "psnr_rows",
                "cv_1s", "peak_1s_kbps", "peak_10s_kbps", "idr_peak_bytes", "match", "notes"],
}

# Pre-registered M4 targets (4ch x 30 fps libx264, all vCPUs)
M4_TARGETS = {
    "written_fps_min": (">=", 29.9),
    "dropped_overload": ("==", 0.0),
    "sync_success_rate": (">=", 0.99),
    "p99_offset_ms": ("<=", 1.0),
}
RSS_SLOPE_WARN_MIB_PER_10MIN = 1.0
SOAK_EXCLUDE_S = 300.0


# --------------------------------------------------------------------------- helpers
def fnum(value: Any) -> Optional[float]:
    if value is None:
        return None
    try:
        v = float(str(value).strip())
    except ValueError:
        return None
    return v if math.isfinite(v) else None


def read_csv(path: Path) -> List[Dict[str, str]]:
    if not path.is_file():
        return []
    with open(path, newline="", encoding="utf-8") as fh:
        return [row for row in csv.DictReader(fh)]


def percentile(values: Sequence[float], q: float) -> Optional[float]:
    """Nearest-rank percentile (q in 0..100) - simple, reproducible by hand."""
    if not values:
        return None
    ordered = sorted(values)
    rank = max(1, math.ceil(q / 100.0 * len(ordered)))
    return ordered[rank - 1]


def fmt(v: Optional[float], digits: int = 3) -> str:
    if v is None:
        return "n/a"
    if abs(v) >= 1000:
        return f"{v:,.0f}"
    return f"{v:.{digits}f}"


def cell(value: Any) -> str:
    """Markdown-table-safe cell text."""
    return " ".join(str(value if value is not None else "").replace("|", " / ").split())


def describe(values: Sequence[float], digits: int = 3) -> Tuple[str, str, str, str]:
    """(median, min~max, raw values, sample variance)."""
    if not values:
        return "n/a", "n/a", "-", "n/a"
    med = statistics.median(values)
    rng = f"{fmt(min(values), digits)}~{fmt(max(values), digits)}"
    raw = ", ".join(fmt(v, digits) for v in values)
    var = fmt(statistics.variance(values), digits + 2) if len(values) >= 2 else "n/a"
    return fmt(med, digits), rng, raw, var


def linreg(xs: Sequence[float], ys: Sequence[float]) -> Optional[Tuple[float, float]]:
    n = len(xs)
    if n < 3:
        return None
    mx, my = sum(xs) / n, sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    if sxx == 0:
        return None
    slope = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx
    return slope, my - slope * mx


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def clk_tck() -> int:
    try:
        return int(os.sysconf("SC_CLK_TCK"))
    except (AttributeError, ValueError, OSError):
        return 100


def committed_segments(run_dir: Path) -> List[Path]:
    return sorted(p for p in run_dir.glob("segment_*") if p.is_dir() and not p.name.endswith(".part"))


# --------------------------------------------------------------------------- summarize-run
def summarize_run(args: argparse.Namespace) -> int:
    meta: Dict[str, str] = {}
    for item in args.meta or []:
        key, _, value = item.partition("=")
        meta[key] = value
    run_dir = Path(args.run_dir)
    fps = fnum(meta.get("fps")) or 0.0
    channels = int(fnum(meta.get("channels")) or 0)
    warmup_s = fnum(meta.get("warmup_s")) or 0.0
    measure_s_planned = fnum(meta.get("measure_s")) or 0.0
    warmup_ticks = int(round(warmup_s * fps))

    sets: List[Dict[str, str]] = []
    frames_per_ch: Dict[int, int] = defaultdict(int)
    total_bytes = 0
    for seg in committed_segments(run_dir):
        sets += read_csv(seg / "sets.csv")
        for row in read_csv(seg / "frames.csv"):
            sid = int(row["set_id"])
            if sid >= warmup_ticks:
                frames_per_ch[int(row["channel"])] += 1
        for f in list(seg.glob("channel_*.h264")) + list(seg.glob("channel_*.yuv")):
            total_bytes += f.stat().st_size

    window = [r for r in sets if int(r["set_id"]) >= warmup_ticks]
    total_ticks = (max(int(r["set_id"]) for r in sets) + 1) if sets else int((warmup_s + measure_s_planned) * fps)
    measure_s = (total_ticks - warmup_ticks) / fps if fps else 0.0
    expected = len(window)
    accepted = sum(1 for r in window if r.get("verdict") == "accepted")
    overload = sum(1 for r in window if r.get("drop_reason") == "overload")
    sync_rate = (accepted + overload) / expected if expected else None
    offsets = [int(r["offset_ns"]) / 1e6 for r in window
               if (r.get("missing_mask") or "0") in ("0", "") and (r.get("offset_ns") or "").strip()]
    p99 = percentile(offsets, 99)
    written_min = (min(frames_per_ch.get(c, 0) for c in range(channels)) / measure_s) \
        if channels and measure_s > 0 else None
    frames_window = sum(frames_per_ch.values())

    samples = [r for r in read_csv_noheader(Path(args.samples), HEADERS["samples"])]
    tck = clk_tck()
    cpu_s = cores = None
    in_win = [r for r in samples if (fnum(r["t_s"]) or 0) >= warmup_s]
    pick = in_win if len(in_win) >= 2 else samples
    if len(pick) >= 2:
        a, b = pick[0], pick[-1]
        dt = (fnum(b["t_s"]) or 0) - (fnum(a["t_s"]) or 0)
        dticks = (int(b["utime_ticks"]) + int(b["stime_ticks"])) - (int(a["utime_ticks"]) + int(a["stime_ticks"]))
        cpu_s = dticks / tck
        cores = cpu_s / dt if dt > 0 else None
    rss = [fnum(r["rss_kb"]) for r in samples if fnum(r["rss_kb"]) is not None]
    core_ms = 1000.0 * cpu_s / frames_window if cpu_s is not None and frames_window else None

    t_start, t_end = fnum(meta.get("t_start")), fnum(meta.get("t_end"))
    wall = (t_end - t_start) if t_start is not None and t_end is not None else None
    sync_s = fnum(meta.get("sync_s")) or 0.0
    duration = total_ticks / fps if fps else None
    bitrate = total_bytes * 8 / duration / channels / 1000 if duration and channels else None
    eff = total_bytes / 1e6 / (wall + sync_s) if meta.get("codec") == "raw" and wall else None

    verify = "MISSING"
    vpath = Path(args.verify_json) if args.verify_json else None
    if meta.get("codec") == "null":
        verify = "N/A"
    elif vpath and vpath.is_file():
        try:
            verify = json.loads(vpath.read_text(encoding="utf-8")).get("status", "MISSING")
        except (OSError, json.JSONDecodeError):
            verify = "UNREADABLE"
    notes = meta.get("notes", "")
    rc_ok = meta.get("rc", "0") == "0"
    valid = rc_ok and verify in ("PASS", "WARN", "N/A") and "missing" not in notes
    extra = meta.get("extra", "").split()
    threads = extra[extra.index("--x264-threads") + 1] if "--x264-threads" in extra else "1"
    if extra:
        notes = (notes + ";" if notes else "") + "args=" + "_".join(extra)

    row = {
        "run_id": meta.get("run_id", run_dir.name), "bm": meta.get("bm", ""), "condition": meta.get("condition", ""),
        "content": meta.get("content", ""), "source": meta.get("source", ""), "codec": meta.get("codec", ""),
        "rc": "crf" if meta.get("codec") == "x264" else meta.get("codec", ""), "channels": channels,
        "fps": meta.get("fps", ""), "repeat": meta.get("repeat", ""), "order": meta.get("order", ""),
        "cpuset": meta.get("cpuset", "all"), "threads": threads, "target_kbps": "",
        "warmup_s": fmt(warmup_s, 1), "measure_s": fmt(measure_s, 3), "frames": frames_window,
        "wall_s": fmt(wall, 3) if wall is not None else "", "cpu_s": fmt(cpu_s, 3) if cpu_s is not None else "",
        "cores_used": fmt(cores, 3) if cores is not None else "",
        "core_ms_per_frame": fmt(core_ms, 4) if core_ms is not None else "",
        "fps_total": fmt(frames_window / measure_s, 3) if measure_s else "",
        "written_fps_min": fmt(written_min, 3) if written_min is not None else "",
        "dropped_overload": overload, "sync_success_rate": f"{sync_rate:.6f}" if sync_rate is not None else "",
        "p99_offset_ms": f"{p99:.4f}" if p99 is not None else "", "bytes": total_bytes,
        "bitrate_kbps": f"{bitrate:.1f}" if bitrate is not None else "",
        "eff_mb_s": f"{eff:.2f}" if eff is not None else "",
        "rss_max_kb": int(max(rss)) if rss else "", "verify": verify, "valid": 1 if valid else 0,
        "notes": notes.replace(",", ";"),
    }
    w = csv.writer(sys.stdout, lineterminator="\n")
    w.writerow([row[k] for k in HEADERS["runs"]])
    return 0


def read_csv_noheader(path: Path, header: List[str]) -> Iterable[Dict[str, str]]:
    if not path.is_file():
        return []
    with open(path, newline="", encoding="utf-8") as fh:
        rows = list(csv.reader(fh))
    if rows and rows[0] and rows[0][0] == header[0]:
        rows = rows[1:]
    return [dict(zip(header, r)) for r in rows if len(r) >= len(header) - 1]


# --------------------------------------------------------------------------- report
class Bench:
    def __init__(self, root: Path) -> None:
        self.root = root
        self.manifest: Dict[str, Any] = {}
        mpath = root / "bench_manifest.json"
        if mpath.is_file():
            self.manifest = json.loads(mpath.read_text(encoding="utf-8"))
        repeats = self.manifest.get("params", {}).get("repeats", self.manifest.get("repeats"))
        self.repeat_text = f"{repeats} repeat{'s' if str(repeats) != '1' else ''}" if repeats else None
        self.runs = read_csv(root / "runs.csv")
        self.samples = read_csv(root / "samples.csv")
        self.events = read_csv(root / "events.csv")
        self.quality = read_csv(root / "quality.csv")
        self.samples_by_run: Dict[str, List[Dict[str, str]]] = defaultdict(list)
        for s in self.samples:
            self.samples_by_run[s["run_id"]].append(s)

    @staticmethod
    def valid(r: Dict[str, str]) -> bool:
        return r.get("valid") == "1"


def metric_table(lines: List[str], groups: Dict[Tuple[str, ...], List[Dict[str, str]]], keys: Sequence[str],
                 group_title: str, metrics: Sequence[Tuple[str, str, int]]) -> None:
    lines.append(f"| {group_title} | Metric | Median | Min~Max | Raw values | s² | Valid / runs |")
    lines.append("|---|---|---:|---|---|---:|---:|")
    for key in sorted(groups):
        rows = groups[key]
        ok = [r for r in rows if Bench.valid(r)]
        label = " / ".join(k for k in key if k)
        for col, name, digits in metrics:
            vals = [v for v in (fnum(r.get(col)) for r in ok) if v is not None]
            med, rng, raw, var = describe(vals, digits)
            lines.append(f"| {label} | {name} | {med} | {rng} | {raw} | {var} | {len(ok)}/{len(rows)} |")
            label = ""
    _ = keys


PERF_METRICS = [
    ("written_fps_min", "written fps (min ch)", 3),
    ("cores_used", "cores used", 3),
    ("core_ms_per_frame", "core ms/frame", 4),
    ("sync_success_rate", "sync success rate", 5),
    ("p99_offset_ms", "p99 offset (ms)", 4),
    ("dropped_overload", "dropped overload", 0),
    ("rss_max_kb", "RSS max (KiB)", 0),
]


def section_targets(b: Bench, L: List[str]) -> None:
    L.append("## 1. Pre-registered M4 targets (4ch x 30 fps, libx264, all vCPUs)\n")
    L.append("Targets fixed before measurement: per-channel `written_fps >= 29.9`, `dropped_overload == 0`, "
             "`sync_success_rate >= 0.99`, complete-sample offset `p99 <= 1.0 ms`. Counted per run; a single "
             "violation is never offset by a median.\n")
    rows = [r for r in b.runs if r.get("bm") == "BM-B" and r.get("condition") == "M4"]
    if not rows:
        L.append("_No M4 runs in this data set._\n")
        return
    L.append("| Run | Source | written fps min | overload | sync rate | p99 ms | verify | Targets met |")
    L.append("|---|---|---:|---:|---:|---:|---|---|")
    met = 0
    for r in rows:
        if not Bench.valid(r):
            L.append(f"| {r['run_id']} | {r['source']} | - | - | - | - | {r['verify']} | **INVALID** |")
            continue
        misses = []
        for col, (op, thr) in M4_TARGETS.items():
            v = fnum(r.get(col))
            ok = v is not None and ((op == ">=" and v >= thr) or (op == "<=" and v <= thr) or (op == "==" and v == thr))
            if not ok:
                misses.append(col)
        met += not misses
        L.append(f"| {r['run_id']} | {r['source']} | {r.get('written_fps_min') or 'n/a'} | {r.get('dropped_overload')} | "
                 f"{r.get('sync_success_rate') or 'n/a'} | {r.get('p99_offset_ms') or 'n/a'} | {r['verify']} | "
                 f"{'yes' if not misses else 'no: ' + ', '.join(misses)} |")
    L.append(f"\n**{met} / {len(rows)} M4 runs met every pre-registered target** "
             f"({sum(1 for r in rows if not Bench.valid(r))} INVALID).\n")


def section_bm_b(b: Bench, L: List[str]) -> None:
    L.append("## 2. BM-B required load matrix (M1 3x20, M2 3x30, M3 4x20, M4 4x30) x {file, preloaded}\n")
    rows = [r for r in b.runs if r.get("bm") == "BM-B"]
    if not rows:
        L.append("_No BM-B runs._\n")
        return
    groups: Dict[Tuple[str, ...], List[Dict[str, str]]] = defaultdict(list)
    for r in rows:
        groups[(r["condition"], r["source"], r["content"])].append(r)
    metric_table(L, groups, (), "Condition / source / content", PERF_METRICS)
    L.append("")


def section_bm_cd(b: Bench, L: List[str]) -> None:
    L.append("## 3. BM-C ablations and BM-D vCPU limits (one factor at a time vs M4 file H)\n")
    L.append("vCPU sets are chosen from `lscpu -p=CPU,CORE` so that every vCPU sits on a different guest core "
             "(SMT-contiguous sets are a separate sensitivity check). Always \"vCPU\", never \"physical core\".\n")
    rows = [r for r in b.runs if r.get("bm") in ("BM-C", "BM-D")]
    base = [r for r in b.runs if r.get("bm") == "BM-B" and r.get("condition") == "M4" and r.get("source") == "file"]
    if not rows:
        L.append("_No BM-C/BM-D runs._\n")
        return
    groups: Dict[Tuple[str, ...], List[Dict[str, str]]] = defaultdict(list)
    for r in base:
        groups[("baseline M4 file H", "all")].append(r)
    for r in rows:
        groups[(f"{r['bm']} {r['condition']}", r.get("cpuset") or "all")].append(r)
    metric_table(L, groups, (), "Arm / cpuset", PERF_METRICS[:6])
    sat = [r for r in rows if r.get("bm") == "BM-D" and Bench.valid(r) and (fnum(r.get("dropped_overload")) or 0) > 0]
    if sat:
        L.append(f"\nOverload drops observed in {len(sat)} BM-D run(s); all listed runs passed verify_run hard "
                 "checks, i.e. overload preserved integrity.\n")
    else:
        L.append("\nNo overload drop under the tested vCPU limits: **관측 범위에서 미포화** (overload path is "
                 "covered by the deterministic SlowEncoder test instead).\n")


def offline_param(row: Dict[str, str], key: str) -> Optional[str]:
    """Read key=value metadata from the shared CSV notes column."""
    for field in (row.get("notes") or "").split(";"):
        name, sep, value = field.partition("=")
        if sep and name == key:
            return value
    return None


def section_bm_a(b: Bench, L: List[str]) -> None:
    L.append("## 4. BM-A format / codec / rate-control comparison\n")
    rt = [r for r in b.runs if r.get("bm") == "BM-A-rt"]
    L.append("### 4.1 In-pipeline real time: raw I420 vs libx264 (2 s warm-up + 10 s, fdatasync included)\n")
    if rt:
        groups: Dict[Tuple[str, ...], List[Dict[str, str]]] = defaultdict(list)
        for r in rt:
            groups[(r["content"], r["codec"])].append(r)
        metric_table(L, groups, (), "Content / codec", [
            ("eff_mb_s", "effective MB/s (incl. fdatasync)", 2), ("cores_used", "cores used", 3),
            ("written_fps_min", "written fps (min ch)", 3), ("bytes", "bytes written", 0)])
        L.append("\nRaw throughput includes the page cache until `sync -f` returns; `Dirty`/`Writeback` from "
                 "/proc/meminfo are in samples.csv. These are page-cache-inclusive numbers.\n")
    else:
        L.append("_No real-time BM-A runs._\n")

    off = [r for r in b.runs if r.get("bm") == "BM-A-offline"]
    L.append("### 4.2 Offline codec speed (ffmpeg CLI, pure codec, no capture/sync)\n")
    if off:
        # Older suite runs used --quick or the default offline_codec_bench.sh size.
        sizes = {"quick": "640x360", "must": "1920x1080", "stretch": "1920x1080"}
        L.append("| Run | Mode | Content | Codec | Size | Clip s | Frames | Wall s | CPU s | Cores | Aggregate fps | kbps/ch | Valid |")
        L.append("|---|---|---|---|---|---:|---:|---:|---:|---:|---:|---:|---|")
        for r in off:
            size = offline_param(r, "size") or sizes.get(b.manifest.get("profile"), "n/a")
            L.append(f"| {r['run_id']} | {r['condition']} | {r['content']} | {r['codec']} | "
                     f"{cell(size)} | {r['measure_s']} | {r['frames']} | "
                     f"{r['wall_s']} | {r['cpu_s']} | {r['cores_used']} | {r['fps_total']} | {r['bitrate_kbps']} | "
                     f"{'yes' if Bench.valid(r) else 'INVALID'} |")
        L.append("")
    else:
        L.append("_No offline speed rows._\n")

    q = b.quality
    L.append("### 4.3 Equal bitrate (6 Mbit/s/ch) and equal SSIM-Y comparison\n")
    pairs = [r for r in q if r.get("rc") in ("abr-pair", "crf-match")]
    if pairs:
        L.append("| Content | Codec | Comparison | Param | kbps (x264 / x265) | SSIM-Y | PSNR-Y | Verdict | Notes |")
        L.append("|---|---|---|---|---|---|---|---|---|")
        for r in pairs:
            L.append("| " + " | ".join(cell(r.get(k)) for k in ("content", "codec", "rc", "param", "bitrate_kbps",
                                                                 "ssim_y", "psnr_y", "match", "notes")) + " |")
        L.append("\nSavings are quoted only for `matched` rows (|dSSIM-Y| <= 0.002); `saturated`, "
                 "`non_monotonic` or `bracket` rows list the neighbouring points instead.\n")
    else:
        L.append("_No codec comparison rows._\n")
    L.append("### 4.4 Storage predictability: x264 CRF 23 vs ABR 6M vs ABR 6M + VBV (6M/12M)\n")
    rc = [r for r in q if r.get("match") == "rate_control"]
    if rc:
        # Match ratestats() in offline_codec_bench.sh, including short or truncated encodes.
        rates = {r["content"]: fnum(r.get("fps")) for r in off}
        L.append("| Content | RC | kbps | CV (1 s windows) | Peak 1 s kbps | Window s | Peak kbps | IDR peak bytes | SSIM-Y |")
        L.append("|---|---|---:|---:|---:|---:|---:|---:|---:|")
        for r in rc:
            fps = fnum(offline_param(r, "fps")) or rates.get(r["content"])
            frames = fnum(r.get("frames"))
            window = f"{min(10, frames / fps):g}" if frames and fps else "n/a"
            L.append(f"| {r['content']} | {r['rc']} | {r['bitrate_kbps']} | {r['cv_1s']} | {r['peak_1s_kbps']} | "
                     f"{window} | {r['peak_10s_kbps']} | {r['idr_peak_bytes']} | {r['ssim_y']} |")
        L.append("\nPeak kbps uses a sliding 10 s window. For clips shorter than 10 s, the window covers "
                 "the entire clip and the peak equals its average bitrate.\n")
    else:
        L.append("_No rate-control rows._\n")
    bad_rows = [r for r in q if "row_count_mismatch" in (r.get("notes") or "")]
    if bad_rows:
        L.append(f"> {len(bad_rows)} quality row(s) had psnr/ssim stats row counts different from the frame "
                 "count and must not be cited.\n")


def soak_boundaries(b: Bench, run_id: str) -> Tuple[Optional[float], List[Dict[str, Any]]]:
    run_root = b.root / "runs" / run_id
    run_dirs = sorted(run_root.glob("run_*"))
    if not run_dirs:
        return None, []
    segs = committed_segments(run_dirs[-1])
    seg_ns = None
    sets: List[Tuple[float, Dict[str, str]]] = []
    for seg in segs:
        m = seg / "manifest.json"
        if seg_ns is None and m.is_file():
            rng = json.loads(m.read_text(encoding="utf-8")).get("segment_range", {})
            if "start_ns" in rng and "end_ns" in rng:
                seg_ns = int(rng["end_ns"]) - int(rng["start_ns"])
        for r in read_csv(seg / "sets.csv"):
            sets.append((int(r["target_ns"]) / 1e9, r))
    if not seg_ns or not sets:
        return None, []
    d = seg_ns / 1e9
    # Count only transitions into committed segments, even if the last one has a single tick.
    horizon = max(t for t, _ in sets)
    cpu = [(fnum(s["t_s"]), fnum(s["cpu_cores"])) for s in b.samples_by_run.get(run_id, [])]
    cpu = [(t, c) for t, c in cpu if t is not None and c is not None]
    out = []
    k = 1
    while k < len(segs) and k * d <= horizon:
        edge, mid = k * d, (k - 0.5) * d

        def win(lo: float, hi: float) -> Dict[str, Any]:
            rows = [r for t, r in sets if lo <= t < hi]
            late = [int(r["lateness_ns"]) / 1e6 for r in rows if (r.get("lateness_ns") or "").strip()]
            offs = [int(r["offset_ns"]) / 1e6 for r in rows
                    if (r.get("offset_ns") or "").strip() and (r.get("missing_mask") or "0") in ("0", "")]
            drops = sum(1 for r in rows if r.get("verdict") != "accepted")
            cc = [c for t, c in cpu if lo <= t < hi]
            return {"late_max": max(late) if late else None, "p99": percentile(offs, 99), "drops": drops,
                    "cpu": statistics.mean(cc) if cc else None}
        out.append({"k": k, "edge_s": edge, "edge": win(edge - 2, edge + 2), "mid": win(mid - 2, mid + 2)})
        k += 1
    return d, out


def section_soak(b: Bench, L: List[str]) -> Optional[int]:
    L.append("## 5. BM-E long-run stability (soak) and boundary observations\n")
    soak_runs = [r for r in b.runs if r.get("bm") == "BM-E"]
    if not soak_runs:
        L.append("_No soak run._\n")
        return None
    rotations = 0
    complete = True
    for r in soak_runs:
        rid = r["run_id"]
        samples = b.samples_by_run.get(rid, [])
        pts = [(fnum(s["t_s"]), fnum(s["rss_kb"])) for s in samples]
        pts = [(t, v) for t, v in pts if t is not None and v is not None]
        horizon = max((t for t, _ in pts), default=0.0)
        exclude = SOAK_EXCLUDE_S if horizon > 2 * SOAK_EXCLUDE_S else horizon * 0.1
        used = [(t, v) for t, v in pts if t >= exclude]
        reg = linreg([t for t, _ in used], [v for _, v in used])
        L.append(f"### {rid} ({r.get('condition')}, verify {r.get('verify')}, {'valid' if Bench.valid(r) else 'INVALID'})\n")
        if reg:
            slope_mib_10 = reg[0] * 600 / 1024
            flag = "**WARN** (investigate)" if slope_mib_10 > RSS_SLOPE_WARN_MIB_PER_10MIN else "below WARN threshold"
            L.append(f"- RSS linear regression after first {exclude:.0f} s over {len(used)} samples: "
                     f"slope **{slope_mib_10:+.3f} MiB / 10 min** ({flag}, threshold +{RSS_SLOPE_WARN_MIB_PER_10MIN} "
                     "MiB/10 min). A flat RSS does not prove absence of leaks; ASan/LSan in the Gate covers that.")
        else:
            L.append("- RSS regression: not enough samples.")
        for col, name in (("fds", "open FDs"), ("threads", "threads")):
            vals = [fnum(s[col]) for s in samples if fnum(s.get(col)) is not None and (fnum(s["t_s"]) or 0) >= exclude]
            if vals:
                base = statistics.median(vals)
                L.append(f"- {name}: median {base:g}, min {min(vals):g}, max {max(vals):g}, last {vals[-1]:g} "
                         f"({'returns to baseline' if vals[-1] <= base else 'above baseline at end'})")
        d, bounds = soak_boundaries(b, rid)
        rotations += len(bounds)
        if d is None:
            complete = False
        if bounds:
            L.append(f"\nSegment length D = {d:g} s, {len(bounds)} internal rotation(s). Window: boundary +-2 s vs "
                     "segment middle 4 s. Few samples: reported as observations, no statistical claim.\n")
            L.append("| # | Boundary s | max lateness ms (edge / mid) | p99 offset ms (edge / mid) | drops (edge / mid) | "
                     "cores (edge / mid) |")
            L.append("|---:|---:|---|---|---|---|")
            for bd in bounds:
                e, m = bd["edge"], bd["mid"]
                L.append(f"| {bd['k']} | {bd['edge_s']:.0f} | {fmt(e['late_max'])} / {fmt(m['late_max'])} | "
                         f"{fmt(e['p99'], 4)} / {fmt(m['p99'], 4)} | {e['drops']} / {m['drops']} | "
                         f"{fmt(e['cpu'])} / {fmt(m['cpu'])} |")
        L.append("")
    return rotations if complete else None


def section_recovery(b: Bench, L: List[str]) -> None:
    L.append("## 6. Recovery time (T_recover) and outage (MTTR)\n")
    L.append("`T_recover = user-visible function confirmed - service ready`; outage = confirmed - outage start "
             "(external runner monotonic clock; API: next new HTTP 200, broker: command applied after SUBACK).\n")
    by: Dict[Tuple[str, str], Dict[str, List[float]]] = defaultdict(lambda: defaultdict(list))
    for e in b.events:
        if e.get("event") in ("outage_start", "service_ready", "function_confirmed"):
            t = fnum(e.get("t_s"))
            if t is not None:
                by[(e.get("run_id", ""), e.get("detail", ""))][e["event"]].append(t)
    rows = []
    for (run, comp), ev in sorted(by.items()):
        for i, conf in enumerate(ev.get("function_confirmed", [])):
            ready = ev.get("service_ready", [None] * (i + 1))[i] if i < len(ev.get("service_ready", [])) else None
            start = ev.get("outage_start", [None] * (i + 1))[i] if i < len(ev.get("outage_start", [])) else None
            rows.append((run, comp, conf - ready if ready is not None else None, conf - start if start is not None else None))
    if not rows:
        L.append("_No recovery events (pass `--e2e-events <smoke raw>/e2e/events.csv` to bench_suite.sh)._\n")
        return
    L.append("| Source | Component | T_recover s | Outage s |")
    L.append("|---|---|---:|---:|")
    for run, comp, tr, out in rows:
        L.append(f"| {run} | {comp} | {fmt(tr)} | {fmt(out)} |")
    for comp in sorted({r[1] for r in rows}):
        vals = [r[3] for r in rows if r[1] == comp and r[3] is not None]
        if vals:
            L.append(f"\nMTTR {comp}: {fmt(statistics.mean(vals))} s over {len(vals)} outage(s).")
    L.append("")


def section_invalid(b: Bench, L: List[str]) -> None:
    bad = [r for r in b.runs if not Bench.valid(r)]
    L.append("## 7. INVALID runs (kept, excluded from statistics)\n")
    if not bad:
        online = Counter(r.get("verify") for r in b.runs if r.get("bm") != "BM-A-offline")
        offline = len(b.runs) - sum(online.values())
        skipped = sum(online.values()) - online["PASS"] - online["WARN"]
        extra = f", {skipped} not verified" if skipped else ""
        L.append(f"None (0 INVALID; online verify_run: {online['PASS']} PASS, {online['WARN']} WARN{extra}; "
                 f"offline ffmpeg runs: {offline} exit-0).\n")
        return
    L.append("| Run | BM | Condition | verify | Notes |")
    L.append("|---|---|---|---|---|")
    for r in bad:
        L.append(f"| {cell(r['run_id'])} | {cell(r['bm'])} | {cell(r['condition'])} | {cell(r.get('verify') or '-')} | "
                 f"{cell(r.get('notes'))} |")
    L.append("")


def section_threats(b: Bench, L: List[str], rotations: Optional[int]) -> None:
    host = b.manifest.get("host", {})
    L.append("## 8. Threats to validity\n")
    L.append(f"- **WSL2 VM**: guest scheduler and VHDX storage sit on a Hyper-V VM "
             f"({'detected' if host.get('wsl') else 'not detected'}); timer jitter and fdatasync cost differ from bare metal.")
    L.append("- **Fast host**: a Ryzen 7 9800X3D class CPU is far faster than typical evaluation machines; BM-D "
             "vCPU limits approximate weaker hosts but do not reproduce their caches or memory bandwidth.")
    L.append("- **Synthetic content**: L/H clips (gradient/test pattern, fixed-seed noise) bound but do not "
             "represent camera footage; bitrate and SSIM results transfer only qualitatively.")
    soak = (f"Soak boundary effects ({rotations} rotation{'s' if rotations != 1 else ''}) are observations only."
            if rotations is not None else "Soak boundary data is unavailable.")
    plan = (f"The load matrix specifies {b.repeat_text} per arm." if b.repeat_text
            else "No repeat count was recorded in a manifest.")
    L.append(f"- **Small samples** limit statistical inference. {plan} "
             f"Sample variance requires at least two valid runs. No significance test was performed. {soak}")
    L.append("- **Page cache**: raw I420 throughput includes cache absorption until `sync -f` completes.")
    L.append("- **Offline codec numbers** exclude capture, synchronisation and storage; they must not be added "
             "to in-pipeline x264 results.\n")


def section_provenance(b: Bench, L: List[str]) -> None:
    L.append("## 9. Raw data and provenance\n")
    m = b.manifest
    params = m.get("params", {})
    L.append(f"- Profile `{m.get('profile', '?')}`, started {m.get('started_at', '?')}, finished {m.get('finished_at', '?')}")
    L.append(f"- Git `{m.get('git', {}).get('commit', '?')}` dirty={m.get('git', {}).get('dirty', '?')}; recorder "
             f"sha256 `{(m.get('recorder', {}) or {}).get('sha256') or '?'}`")
    L.append(f"- Method: warm-up {params.get('warmup_s', '?')} s excluded, {params.get('measure_s', '?')} s measured, "
             f"{b.repeat_text or 'repeat count unavailable'}, rest {params.get('rest_s', '?')} s; "
             f"cpusets 4={params.get('cpuset4', '?')} "
             f"2={params.get('cpuset2', '?')}")
    L.append("\n| File | Rows | SHA-256 |")
    L.append("|---|---:|---|")
    for name in ("bench_manifest.json", "runs.csv", "samples.csv", "events.csv", "quality.csv"):
        p = b.root / name
        if p.is_file():
            rows = sum(1 for _ in open(p, encoding="utf-8")) - (0 if name.endswith(".json") else 1)
            L.append(f"| {name} | {rows} | `{sha256(p)}` |")
        else:
            L.append(f"| {name} | - | missing |")
    L.append("\nRegenerate: `python3 tools/make_report.py report --bench-dir <DIR> --output docs/reports/perf_report.md`.\n")


def build_report(root: Path) -> str:
    b = Bench(root)
    L: List[str] = ["# Performance report: 4-channel storage / encoding benchmarks\n"]
    n_valid = sum(1 for r in b.runs if Bench.valid(r))
    L.append(f"Generated from saved artefacts only ({len(b.runs)} runs, {n_valid} valid, "
             f"{len(b.samples)} samples, {len(b.quality)} quality rows). Statistics: median, min~max, raw values, "
             "sample variance s² (n-1).\n")
    section_targets(b, L)
    section_bm_b(b, L)
    section_bm_cd(b, L)
    section_bm_a(b, L)
    rotations = section_soak(b, L)
    section_recovery(b, L)
    section_invalid(b, L)
    section_threats(b, L, rotations)
    section_provenance(b, L)
    return "\n".join(L).rstrip() + "\n"


def cmd_report(args: argparse.Namespace) -> int:
    root = Path(args.bench_dir)
    if not (root / "runs.csv").is_file() and not (root / "quality.csv").is_file():
        print(f"no runs.csv / quality.csv in {root}", file=sys.stderr)
        return 2
    text = build_report(root)
    out = Path(args.output)
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_suffix(out.suffix + ".tmp")
    tmp.write_text(text, encoding="utf-8", newline="\n")
    os.replace(tmp, out)
    print(f"wrote {out}", file=sys.stderr)
    return 0


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    h = sub.add_parser("header")
    h.add_argument("kind", choices=sorted(HEADERS))
    s = sub.add_parser("summarize-run")
    s.add_argument("--run-dir", required=True)
    s.add_argument("--samples", required=True)
    s.add_argument("--verify-json", default="")
    s.add_argument("--meta", nargs="*", default=[])
    r = sub.add_parser("report")
    r.add_argument("--bench-dir", required=True)
    r.add_argument("--output", default=str(Path(__file__).resolve().parents[1] / "docs" / "reports" / "perf_report.md"))
    args = ap.parse_args(argv)
    if args.cmd == "header":
        print(",".join(HEADERS[args.kind]))
        return 0
    if args.cmd == "summarize-run":
        return summarize_run(args)
    return cmd_report(args)


if __name__ == "__main__":
    sys.exit(main())
