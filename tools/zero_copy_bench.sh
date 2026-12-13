#!/usr/bin/env bash
# Usage: bash tools/zero_copy_bench.sh --profile full --dry-run
#        bash tools/zero_copy_bench.sh --compare-spsc --backend ffmpeg_x264 --repeat 3 --dry-run
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
exec python3 - "$root" "$@" <<'PY'
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
from itertools import product
import json
import math
import os
from pathlib import Path
import shlex
import shutil
from statistics import median
import subprocess as sp
import sys
import time

root = Path(sys.argv[1])
data = Path(os.getenv("SV_DATA_ROOT", Path.home() / "sv-data"))
build = Path(os.getenv("SV_BUILD_ROOT", Path.home() / "build/sv-recorder"))
recorder = os.getenv("SV_RECORDER_BIN", str(build / "release/sv_recorder"))
backends = {
    "opencv_x264": ("file", "x264"),
    "ffmpeg_x264": ("ffmpeg", "x264"),
    "gstreamer_x264": ("gstreamer", "x264"),
    "cuda_h264_nvenc": ("cuda", "h264_nvenc"),
    "cuda_hevc_nvenc": ("cuda", "hevc_nvenc"),
}
scales = {"4ch_1080p30": (4, 1920, 1080), "8ch_1080p30": (8, 1920, 1080),
          "16ch_1080p30": (16, 1920, 1080), "4ch_4k30": (4, 3840, 2160)}
parser = argparse.ArgumentParser(prog="zero_copy_bench.sh")
parser.add_argument("--profile", choices=["quick", "full"], default="quick",
                    help="quick runs 4ch 1080p30 only, full runs all four scales")
parser.add_argument("--backend", choices=backends, action="append", help="repeat to select backends")
parser.add_argument("--scale", choices=scales, action="append",
                    help="repeat to select scales, overriding the profile and comparison defaults")
parser.add_argument("--compare-spsc", action="store_true",
                    help="cross mutex and SPSC with 0 and 50 ms status batching (default scale 16ch 1080p30)")
parser.add_argument("--repeat", type=int, default=1, metavar="N",
                    help="run each configuration N times (default 1)")
parser.add_argument("--out", type=Path, default=data / "zero_copy" / time.strftime("%Y%m%d-%H%M%S"))
parser.add_argument("--report", type=Path, default=root / "docs/reports/zero_copy_bench_report.md")
parser.add_argument("--dry-run", action="store_true", help="print commands without creating files")
args = parser.parse_args(sys.argv[2:])
if args.repeat < 1:
    parser.error("--repeat must be a positive integer")
out = args.out.resolve()
sample4k = data / "samples/4K/channel_0.mp4"


def provenance():
    try:
        commit = sp.check_output(["git", "rev-parse", "--short", "HEAD"], cwd=root, text=True).strip()
        dirty = bool(sp.check_output(["git", "status", "--porcelain"], cwd=root))
    except (OSError, sp.CalledProcessError):
        commit, dirty = "unavailable", "unknown"
    binary = shutil.which(recorder)
    digest = hashlib.sha256(Path(binary).read_bytes()).hexdigest() if binary else "unavailable"
    return f"Git `{commit}` · dirty=`{str(dirty).lower()}` · recorder sha256 `{digest}`"


def prepare_4k():
    if sample4k.is_file() and sample4k.stat().st_size:
        return
    temp = sample4k.with_suffix(f".{os.getpid()}.mp4")
    cmd = ["ffmpeg", "-v", "error", "-nostdin", "-f", "lavfi", "-i",
           "testsrc2=size=3840x2160:rate=30", "-frames:v", "300", "-c:v", "libx264",
           "-threads", "1", "-preset", "ultrafast", "-pix_fmt", "yuv420p", str(temp)]
    if args.dry_run:
        print(shlex.join(cmd), "&& mv", shlex.quote(str(temp)), shlex.quote(str(sample4k)))
        return
    sample4k.parent.mkdir(parents=True, exist_ok=True)
    try:
        sp.run(cmd, check=True)
        temp.replace(sample4k)
    finally:
        temp.unlink(missing_ok=True)


def record(cmd, folder, log, result):
    samples = []
    start = time.monotonic()
    with sp.Popen(cmd, stdout=log, stderr=sp.STDOUT) as proc:
        base = Path("/proc") / str(proc.pid)
        try:
            while proc.poll() is None:
                elapsed = time.monotonic() - start
                if elapsed > 180:
                    raise TimeoutError("recorder exceeded 180 seconds")
                try:
                    # Fields 14 and 15, after removing pid and parenthesized comm.
                    stat = (base / "stat").read_text().rsplit(")", 1)[1].split()
                    status = dict(line.split(":", 1) for line in (base / "status").read_text().splitlines())
                    samples.append((elapsed, int(stat[11]), int(stat[12]), int(status["VmRSS"].split()[0]),
                                    int(status["Threads"]), int(status["FDSize"]), len(os.listdir(base / "fd"))))
                except (FileNotFoundError, ProcessLookupError, KeyError):
                    pass  # process exited between procfs reads
                try:
                    proc.wait(timeout=0.5)
                except sp.TimeoutExpired:
                    continue
        finally:
            if proc.poll() is None:
                proc.kill()
            with (folder / "samples.csv").open("w", newline="") as f:
                writer = csv.writer(f, lineterminator="\n")
                writer.writerow("seconds utime stime rss_kib threads fd_size open_fds".split())
                writer.writerows(samples)
    if len(samples) >= 2:
        a, b = samples[0], samples[-1]
        ticks = b[1] + b[2] - a[1] - a[2]
        result.update(cpu_cores=ticks / os.sysconf("SC_CLK_TCK") / (b[0] - a[0]),
                      max_rss_mib=max(s[3] for s in samples) / 1024,
                      max_threads=max(s[4] for s in samples), max_fds=max(s[6] for s in samples))
    if proc.returncode:
        raise RuntimeError(f"recorder exit {proc.returncode}")
    if len(samples) < 2:
        raise RuntimeError("insufficient procfs samples")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def check_hevc(segment, manifest, accepted, channels, width, height):
    files = {entry["path"]: entry for entry in manifest["files"]}
    require(files["sets.csv"]["count"] == 300 and files["frames.csv"]["count"] == channels * len(accepted),
            "manifest row counts differ")
    for name, entry in files.items():
        require((segment / name).stat().st_size == entry["bytes"], f"size mismatch for {name}")
    ids = [[] for _ in range(channels)]
    with (segment / "frames.csv").open() as f:
        for row in csv.DictReader(f):
            ch = int(row["channel"])
            require(0 <= ch < channels, "invalid channel")
            ids[ch].append(int(row["set_id"]))
    for ch in range(channels):
        name = f"channel_{ch}.h265"
        require(ids[ch] == accepted and files[name]["count"] == len(accepted), f"frame mismatch for {name}")
        probe = sp.run(["ffprobe", "-v", "error", "-count_frames", "-select_streams", "v:0",
                        "-show_entries", "stream=codec_name,width,height,nb_read_frames", "-of", "json",
                        str(segment / name)], capture_output=True, text=True, check=True)
        stream, = json.loads(probe.stdout)["streams"]
        require(not probe.stderr and stream["codec_name"] == "hevc" and stream["width"] == width
                and stream["height"] == height and int(stream["nb_read_frames"]) == len(accepted),
                f"HEVC decode mismatch for {name} {probe.stderr}")


def verify(folder, log, result, codec, channels, width, height):
    run, = folder.glob("run_*")
    status = "PASS"
    if codec != "hevc_nvenc":
        path = folder / "verify.json"
        sp.run([sys.executable, "-B", str(root / "tools/verify_run.py"), str(run), "--no-barcode",
                "--expected-width", str(width), "--expected-height", str(height), "--json-out", str(path)],
               stdout=log, stderr=sp.STDOUT, check=False)
        status = json.loads(path.read_text())["status"]
    # The default 180-second segment covers the entire ten-second schedule.
    path, = run.glob("*/manifest.json")
    m = json.loads(path.read_text())
    require(m["complete"] is True and m["channels"] == channels and m["width"] == width
            and m["height"] == height and m["fps_ratio"] == {"num": 30, "den": 1}
            and not list(run.glob("*.part")), "incomplete or unexpected recording")
    with (path.parent / "sets.csv").open() as f:
        rows = list(csv.DictReader(f))
    require([int(r["set_id"]) for r in rows] == list(range(300)), "expected ticks 0 through 299")
    require(all((r["verdict"] == "accepted" and not r["drop_reason"]) or
                (r["verdict"] == "dropped" and r["drop_reason"] in ("timeout", "missing", "offset", "overload"))
                for r in rows), "invalid set verdict")
    accepted = [int(r["set_id"]) for r in rows if r["verdict"] == "accepted"]
    counts = m["counts"]
    require(counts["expected_sets"] == 300 and counts["dropped_sets"] == 300 - len(accepted)
            and counts["written_sets"] == counts["accepted_sets"] == len(accepted), "set accounting mismatch")
    drops = Counter(r["drop_reason"] for r in rows if r["verdict"] == "dropped")
    offsets = sorted(int(r["offset_ns"]) for r in rows if r["offset_ns"] and r["missing_mask"] == "0")
    result.update(written_fps=len(accepted) / 10, sync_success_rate=(len(accepted) + drops["overload"]) / 300,
                  dropped_overload=drops["overload"], dropped_missing=drops["missing"],
                  dropped_offset=drops["offset"], dropped_timeout=drops["timeout"],
                  p99_offset_ms=offsets[math.ceil(.99 * len(offsets)) - 1] / 1e6 if offsets else "")
    require(accepted, "no frames written")
    if codec == "hevc_nvenc":
        check_hevc(path.parent, m, accepted, channels, width, height)
    return status


factors = {"backend": "Backend"}
if args.compare_spsc:
    factors.update(queue_mode="Queue", status_batch_ms="Status batch (ms)")
metrics = {"written_fps": "FPS/ch", "sync_success_rate": "Sync rate", "p99_offset_ms": "p99 ms",
           "dropped_overload": "Overload", "dropped_missing": "dropped_missing",
           "dropped_offset": "dropped_offset", "dropped_timeout": "dropped_timeout",
           "cpu_cores": "CPU cores", "max_rss_mib": "Peak MiB", "max_threads": "Threads", "max_fds": "FDs"}
columns = ["scale", *factors, "rep", "verify", *metrics]


def fmt(value):
    if value is None or value == "":
        return "—"
    return f"{value:.4f}" if isinstance(value, float) else str(value)


def table_row(values):
    return "| " + " | ".join(fmt(v) for v in values) + " |"


def table_header(*labels):
    names = [*factors.values(), *labels, *metrics.values()]
    return [table_row(names), table_row(["---"] * (len(factors) + len(labels)) + ["---:"] * len(metrics))]


def summary(group):
    by_config = defaultdict(list)
    for row in group:
        by_config[tuple(row[k] for k in factors)].append(row)
    yield from table_header("Valid / runs")
    for config, rows in by_config.items():
        valid = [r for r in rows if r["verify"] in ("PASS", "WARN")]
        cells = [*config, f"{len(valid)}/{len(rows)}"]
        for key in metrics:
            values = [r[key] for r in valid if r.get(key) not in (None, "")]
            raw = ", ".join(fmt(r.get(key)) for r in rows)
            cells.append(f"{fmt(median(values) if values else None)} [{raw}]")
        yield table_row(cells)


def report(results):
    with (out / "runs.csv").open("w", newline="") as f:
        writer = csv.DictWriter(f, columns, lineterminator="\n")
        writer.writeheader()
        writer.writerows(results)
    profile = "compare-spsc" if args.compare_spsc else args.profile
    if args.scale:
        profile = ("compare-spsc " if args.compare_spsc else "") + ", ".join(dict.fromkeys(args.scale))
    variant = "/<queue_mode>/batch_<ms>" if args.compare_spsc else ""
    if args.repeat > 1:
        variant += "/rep_<n>"
    lines = ["# Zero-Copy 벤치마크 / Backend comparison", "",
             source_info, "",
             f"Profile `{profile}` · 30 fps · 300 sets · 10 s · Recorder `{recorder}`", "",
             f"원본 / Raw CSV — `{out}/runs.csv` · `{out}/<scale>/<backend>{variant}/samples.csv` (2 Hz)",
             "각 실행 폴더의 run.log에 명령과 검증 결과를 기록합니다.", "",
             "채널별 FPS는 기록한 세트 수를 10초로 나눈 값입니다. 동기화 성공률은 과부하로 제외한 세트도 포함합니다.",
             "Offset p99 uses complete observations. CPU cores use process tick deltas over sampled wall time.",
             "H.264 uses verify_run.py. HEVC uses ffprobe decoded counts, manifest sizes and set IDs.", ""]
    for scale in scales:
        group = [r for r in results if r["scale"] == scale]
        if not group:
            continue
        lines += [f"## {scale}", ""]
        if args.repeat > 1:
            lines += [f"### Summary (Median across {args.repeat} repeats)", "",
                      "Medians use PASS and WARN runs. Brackets show all raw values in repeat order.", ""]
            lines.extend(summary(group))
            lines += ["", "### Per-run results", ""]
        lines.extend(table_header("Rep", "검증"))
        for row in group:
            lines.append(table_row(row.get(key) for key in columns[1:]))
        lines.append("")
    lines += ["## 측정 범위 / Scope", "",
              "WSL2 커널에서 V4L2 DMABUF 장치와 드라이버의 버퍼 공유 지원은 별도 확인이 필요합니다.",
              "These file-based runs cover decoding and encoding. Camera DMA transfer across the WSL2 kernel boundary remains untested.", ""]
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text("\n".join(lines), encoding="utf-8")


def runs():
    variants = product(("mutex", "spsc"), (0, 50)) if args.compare_spsc else [(None, None)]
    return product(range(1, args.repeat + 1), dict.fromkeys(args.backend or backends), variants)


results = []
if not args.dry_run:
    source_info = provenance()  # Capture before report/output creation can dirty the checkout.
    out.mkdir(parents=True, exist_ok=False)
for scale, (channels, width, height) in scales.items():
    if args.scale:
        if scale not in args.scale:
            continue
    elif args.compare_spsc:
        if channels != 16:
            continue
    elif args.profile == "quick" and scale != "4ch_1080p30":
        continue
    if width == 3840:
        prepare_4k()
    for rep, backend, (queue_mode, batch_ms) in runs():
        mode, codec = backends[backend]
        folder = out / scale / backend
        if queue_mode:
            folder = folder / queue_mode / f"batch_{batch_ms}"
        if args.repeat > 1:
            folder /= f"rep_{rep}"
        cmd = [recorder, "--no-network", "--out", str(folder), "--source-mode", mode, "--codec", codec,
               "--channels", str(channels), "--width", str(width), "--height", str(height),
               "--fps", "30", "--max-sets", "300", "--loop", "--opencv-threads", "1"]
        if queue_mode:
            cmd.extend(["--queue-mode", queue_mode, "--status-batch-ms", str(batch_ms)])
        if mode in ("ffmpeg", "gstreamer"):
            cmd.extend(["--decoder-threads", "1"])
        for i in range(channels):
            source = sample4k if width == 3840 else data / f"samples/H/channel_{i % 4}.mp4"
            cmd.extend(["--input", str(source)])
        print(shlex.join(cmd), flush=True)
        if args.dry_run:
            continue
        folder.mkdir(parents=True)
        result = dict(scale=scale, backend=backend, rep=rep, verify="FAIL")
        if queue_mode:
            result.update(queue_mode=queue_mode, status_batch_ms=batch_ms)
        with (folder / "run.log").open("w") as log:
            print(shlex.join(cmd), file=log, flush=True)
            try:
                record(cmd, folder, log, result)
                result["verify"] = verify(folder, log, result, codec, channels, width, height)
            except (OSError, ValueError, KeyError, RuntimeError, TimeoutError, sp.SubprocessError) as exc:
                print(exc, file=log)
            print(result, file=log)
        results.append(result)
        report(results)
        print(result, flush=True)
if results:
    print(args.report, out / "runs.csv")
    sys.exit(int(any(r["verify"] not in ("PASS", "WARN") for r in results)))
PY
