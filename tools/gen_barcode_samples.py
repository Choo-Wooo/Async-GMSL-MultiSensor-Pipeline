#!/usr/bin/env python3
"""Barcode-stamped sample video + sensor CSV generator (INTEGRATED_DESIGN.md §6.2-3, §7.1-2).

Produces, under ``--out`` (default ``${SV_DATA_ROOT:-$HOME/sv-data}/samples``)::

    L/channel_<c>.mp4|avi    low-entropy content (gradient + slow moving box)
    H/channel_<c>.mp4|avi    high-entropy content (fixed-seed noise + motion)
    L/ground_truth.csv       channel,source_seq,epoch,barcode_hex (one row per frame)
    H/ground_truth.csv
    sensor_sample.csv        normal 10 Hz series
    sensor_malformed.csv     normal -> broken rows -> normal fixture
    sensor_malformed.expected.json   line numbers / reasons of the broken rows
    samples_manifest.json    parameters + size/sha256 of every file
    checksums.sha256         ``sha256sum -c`` compatible list

Every frame's luma carries the barcode of ``(channel, source_seq=frame index,
epoch)`` (see ``tools/barcode_codec.py``); MP4 and AVI of the same content hold
identical barcodes so they share one ``ground_truth.csv``.  Content is fully
deterministic for a given ``--seed``; each channel gets its own motion phase.

The module is importable: :class:`FrameSource` renders I420 frames that tests
feed straight into ``ffmpeg``.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import random
import subprocess
import sys
from fractions import Fraction
from typing import Dict, List, Optional, Sequence

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import barcode_codec as bc  # noqa: E402

MOTION_RANGE = 64          # max texture shift in pixels (H content)
SENSOR_PERIOD_NS = 100_000_000   # 10 Hz
SENSOR_HEADER = ["sample_ns", "temperature_c", "humidity_pct", "acceleration_m_s2"]


# --------------------------------------------------------------------------- #
# Frame rendering
# --------------------------------------------------------------------------- #

def _block_noise(rng: random.Random, width: int, height: int, block: int, lo: int, hi: int) -> bytes:
    """Fixed-seed noise texture made of ``block``x``block`` squares in ``[lo, hi]``.

    ``block=1`` is per-pixel white noise (incompressible: ~0.8 MB per 1080p frame
    with x264 ultrafast CRF 23); the default 8 keeps the content high-entropy and
    in constant motion while keeping a 10 s, 4-channel 1080p sample set small.
    """
    bw = -(-width // block)
    bh = -(-height // block)
    scale = bytes(lo + (v * (hi - lo + 1) >> 8) for v in range(256))
    rows = []
    for _ in range(bh):
        coarse = rng.randbytes(bw).translate(scale)
        row = b"".join(bytes([v]) * block for v in coarse)[:width] if block > 1 else coarse
        rows.extend([row] * block)
    return b"".join(rows[:height])


class FrameSource:
    """Deterministic I420 frame renderer with the luma barcode stamped on top."""

    def __init__(self, content: str, channel: int, width: int, height: int,
                 seed: int = 20261212, epoch: int = 0, cell: Optional[int] = None,
                 noise_block: int = 8) -> None:
        if content not in ("L", "H"):
            raise ValueError("content must be 'L' or 'H'")
        if width % 2 or height % 2:
            raise ValueError("width/height must be even for yuv420p")
        self.content = content
        self.channel = channel
        self.width = width
        self.height = height
        self.epoch = epoch
        self.layout = bc.layout_for(width, height, cell)
        self.phase = (channel * 977 + seed) % 10007
        rng = random.Random(seed * 1000003 + channel * 7919)
        w, h = width, height
        cw, ch = w // 2, h // 2
        if content == "H":
            m = MOTION_RANGE
            self._tw = w + m
            self._luma_tex = _block_noise(rng, self._tw, h + m, noise_block, 24, 232)
            self._ctw = cw + m // 2
            cblock = max(1, noise_block // 2)
            self._cb_tex = _block_noise(rng, self._ctw, ch + m // 2, cblock, 96, 160)
            self._cr_tex = _block_noise(rng, self._ctw, ch + m // 2, cblock, 96, 160)
        else:
            base = bytes(60 + (x * 100) // max(1, w - 1) for x in range(w))
            self._base_row = base
            self._box = max(16, (w // 12) & ~1)
            self._box_y = max(self.layout.band_height + 16, h // 2 - self._box // 2)
            self._gray_c = bytes([128]) * (cw * ch)
        self._band_c_rows = bytes([128]) * (cw * (self.layout.band_height // 2))

    def _luma_rows(self, seq: int) -> List[bytes]:
        w, h = self.width, self.height
        if self.content == "H":
            m = MOTION_RANGE
            dx = (self.phase + seq * 7) % m
            dy = (self.phase // 3 + seq * 3) % m
            tw, tex = self._tw, self._luma_tex
            return [tex[(y + dy) * tw + dx:(y + dy) * tw + dx + w] for y in range(h)]
        rows = [self._base_row] * h
        box = self._box
        span = max(1, w - box)
        x = (self.phase + seq * 4) % span
        box_row = self._base_row[:x] + bytes([210]) * box + self._base_row[x + box:]
        for y in range(self._box_y, min(h, self._box_y + box)):
            rows[y] = box_row
        return rows

    def _chroma(self, seq: int, tex: bytes) -> bytes:
        cw, ch = self.width // 2, self.height // 2
        m = MOTION_RANGE // 2
        dx = (self.phase + seq * 5) % m
        dy = (self.phase // 5 + seq * 2) % m
        tw = self._ctw
        return b"".join(tex[(y + dy) * tw + dx:(y + dy) * tw + dx + cw] for y in range(ch))

    def frame(self, seq: int, barcode_seq: Optional[int] = None,
              barcode_channel: Optional[int] = None) -> bytes:
        """Return one I420 frame; barcode fields default to (channel, seq, epoch)."""
        rows = self._luma_rows(seq)
        band = bc.band_rows(self.layout,
                            self.channel if barcode_channel is None else barcode_channel,
                            seq if barcode_seq is None else barcode_seq, self.epoch)
        rows[:len(band)] = band
        y = b"".join(rows)
        band_c = len(self._band_c_rows)
        if self.content == "H":
            u = self._band_c_rows + self._chroma(seq, self._cb_tex)[band_c:]
            v = self._band_c_rows + self._chroma(seq + 1, self._cr_tex)[band_c:]
        else:
            u = v = self._gray_c
        return y + u + v


# --------------------------------------------------------------------------- #
# Encoding
# --------------------------------------------------------------------------- #

def parse_fps(text: str) -> Fraction:
    f = Fraction(text) if "/" in text else Fraction(text).limit_denominator(1001)
    if f <= 0:
        raise ValueError("fps must be positive")
    return f


def _sha256(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def encode_channel(src: FrameSource, frames: int, fps: Fraction, outputs: Dict[str, str],
                   crf: int = 23, gop: Optional[int] = None, ffmpeg: Optional[str] = None) -> None:
    """Pipe ``frames`` rendered frames into one ffmpeg process writing every output."""
    ffmpeg = ffmpeg or bc.find_tool("ffmpeg")
    if not ffmpeg:
        raise RuntimeError("ffmpeg not found (set FFMPEG or add it to PATH)")
    gop = gop or max(1, int(round(float(fps))))
    cmd = [ffmpeg, "-nostdin", "-v", "error", "-y",
           "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{src.width}x{src.height}",
           "-r", f"{fps.numerator}/{fps.denominator}", "-i", "-"]
    for fmt, path in outputs.items():
        cmd += ["-map", "0:v:0"]
        if fmt == "mp4":
            cmd += ["-c:v", "libx264", "-preset", "ultrafast", "-crf", str(crf), "-bf", "0",
                    "-g", str(gop), "-pix_fmt", "yuv420p", "-movflags", "+faststart", path]
        elif fmt == "avi":
            cmd += ["-c:v", "mpeg4", "-q:v", "4", "-bf", "0", "-g", str(gop),
                    "-pix_fmt", "yuv420p", path]
        elif fmt == "h264":
            cmd += ["-c:v", "libx264", "-preset", "ultrafast", "-crf", str(crf), "-bf", "0",
                    "-g", str(gop), "-pix_fmt", "yuv420p", "-f", "h264", path]
        else:
            raise ValueError(f"unknown format {fmt}")
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stderr=subprocess.PIPE)
    assert proc.stdin is not None
    try:
        for seq in range(frames):
            proc.stdin.write(src.frame(seq))
    except BrokenPipeError:
        pass
    finally:
        proc.stdin.close()
    err = proc.stderr.read() if proc.stderr else b""
    if proc.stderr:
        proc.stderr.close()
    if proc.wait() != 0:
        raise RuntimeError(f"ffmpeg encode failed: {err.decode('utf-8', 'replace')[:600]}")


def generate_video_set(out_dir: str, content: str, channels: int, frames: int, width: int,
                       height: int, fps: Fraction, formats: Sequence[str], seed: int,
                       epoch: int = 0, cell: Optional[int] = None, crf: int = 23,
                       verify: bool = False, noise_block: int = 8, log=print) -> Dict[str, object]:
    cdir = os.path.join(out_dir, content)
    os.makedirs(cdir, exist_ok=True)
    gt_rows = []
    files: List[str] = []
    for c in range(channels):
        src = FrameSource(content, c, width, height, seed=seed, epoch=epoch, cell=cell,
                          noise_block=noise_block)
        outputs = {fmt: os.path.join(cdir, f"channel_{c}.{fmt}") for fmt in formats}
        log(f"[gen] {content} channel {c}: {frames} frame(s) {width}x{height} -> "
            f"{', '.join(os.path.basename(p) for p in outputs.values())}")
        encode_channel(src, frames, fps, outputs, crf=crf)
        files.extend(outputs.values())
        gt_rows.extend((c, s, epoch) for s in range(frames))
    gt_path = os.path.join(cdir, "ground_truth.csv")
    bc.write_ground_truth(gt_path, gt_rows)
    files.append(gt_path)
    result: Dict[str, object] = {"content": content, "files": files, "ground_truth": gt_path}
    if verify:
        gt = bc.load_ground_truth(gt_path)
        for path in files:
            if path.endswith(".csv"):
                continue
            ch = int(os.path.basename(path).split(".")[0].split("_")[1])
            codes = bc.decode_video(path, cell=cell)
            stats, problems = bc.compare_to_truth(codes, [hx for _s, _e, hx in gt[ch]])
            log(f"[verify] {os.path.relpath(path, out_dir)}: {stats.to_dict()}")
            if problems:
                raise RuntimeError(f"barcode verification failed for {path}: {problems[:5]}")
    return result


# --------------------------------------------------------------------------- #
# Sensor CSV fixtures
# --------------------------------------------------------------------------- #

def _sensor_values(i: int, rng: random.Random) -> List[str]:
    t = i * SENSOR_PERIOD_NS / 1e9
    temp = 22.0 + 3.0 * math.sin(2 * math.pi * t / 60.0) + rng.uniform(-0.05, 0.05)
    hum = 45.0 + 5.0 * math.sin(2 * math.pi * t / 90.0 + 1.0) + rng.uniform(-0.2, 0.2)
    acc = 9.81 + 0.3 * math.sin(2 * math.pi * t / 2.0) + rng.uniform(-0.05, 0.05)
    return [str(i * SENSOR_PERIOD_NS), f"{temp:.3f}", f"{hum:.2f}", f"{acc:.4f}"]


def write_sensor_sample(path: str, seconds: float, seed: int) -> int:
    rng = random.Random(seed)
    n = int(round(seconds * 1e9 / SENSOR_PERIOD_NS))
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(",".join(SENSOR_HEADER) + "\n")
        for i in range(n):
            fh.write(",".join(_sensor_values(i, rng)) + "\n")
    return n


def write_sensor_malformed(path: str, seed: int) -> Dict[str, object]:
    """normal (10 rows) -> broken rows -> normal (15 rows); returns the expectations."""
    rng = random.Random(seed + 1)
    lines = [",".join(SENSOR_HEADER)]
    good_before = [_sensor_values(i, rng) for i in range(10)]
    lines.extend(",".join(v) for v in good_before)
    broken = [
        ("1000000000,abc,45.00,9.8100", "non_numeric"),
        ("1010000000,22.500,45.00", "missing_column"),
        (",,,", "empty_fields"),
        ("1030000000,nan,45.00,9.8100", "not_finite"),
        ("1040000000,22.500,45.00,9.8100,99", "extra_column"),
        ("-5,22.500,45.00,9.8100", "negative_timestamp"),
        ("1050000000,22.500,145.00,9.8100", "humidity_out_of_range"),
        ("500000000,22.500,45.00,9.8100", "timestamp_regression"),
    ]
    bad_lines = []
    for text, reason in broken:
        lines.append(text)
        bad_lines.append({"line": len(lines), "reason": reason, "text": text})
    good_after = [_sensor_values(i, rng) for i in range(11, 26)]
    first_after_line = len(lines) + 1
    lines.extend(",".join(v) for v in good_after)
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(lines) + "\n")
    return {
        "file": os.path.basename(path),
        "header_line": 1,
        "good_rows": len(good_before) + len(good_after),
        "bad_lines": bad_lines,
        "last_good_before_bad": {"line": 11, "sample_ns": int(good_before[-1][0])},
        "first_good_after_bad": {"line": first_after_line, "sample_ns": int(good_after[0][0])},
    }


def write_sensor_fixtures(out_dir: str, seconds: float, seed: int) -> List[str]:
    os.makedirs(out_dir, exist_ok=True)
    sample = os.path.join(out_dir, "sensor_sample.csv")
    bad = os.path.join(out_dir, "sensor_malformed.csv")
    expected = os.path.join(out_dir, "sensor_malformed.expected.json")
    write_sensor_sample(sample, seconds, seed)
    exp = write_sensor_malformed(bad, seed)
    with open(expected, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(exp, fh, indent=2)
        fh.write("\n")
    return [sample, bad, expected]


# --------------------------------------------------------------------------- #
# CLI
# --------------------------------------------------------------------------- #

def default_out_dir() -> str:
    root = os.environ.get("SV_DATA_ROOT") or os.path.join(os.path.expanduser("~"), "sv-data")
    return os.path.join(root, "samples")


def write_manifest(out_dir: str, params: Dict[str, object], files: Sequence[str]) -> None:
    entries = []
    for p in sorted(set(files)):
        rel = os.path.relpath(p, out_dir).replace(os.sep, "/")
        entries.append({"path": rel, "bytes": os.path.getsize(p), "sha256": _sha256(p)})
    with open(os.path.join(out_dir, "samples_manifest.json"), "w", encoding="utf-8", newline="\n") as fh:
        json.dump({"schema_version": 1, "generator": "tools/gen_barcode_samples.py",
                   "params": params, "files": entries}, fh, indent=2)
        fh.write("\n")
    with open(os.path.join(out_dir, "checksums.sha256"), "w", encoding="utf-8", newline="\n") as fh:
        for e in entries:
            fh.write(f"{e['sha256']}  {e['path']}\n")


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Generate barcode-stamped sample videos and sensor CSVs.")
    ap.add_argument("--out", default=None, help="output directory (default ${SV_DATA_ROOT:-$HOME/sv-data}/samples)")
    ap.add_argument("--channels", type=int, default=4)
    ap.add_argument("--fps", default="30", help="frame rate, e.g. 30 or 30000/1001")
    ap.add_argument("--duration", type=float, default=10.0, help="seconds per video")
    ap.add_argument("--frames", type=int, default=None, help="frame count (overrides --duration)")
    ap.add_argument("--width", type=int, default=1920)
    ap.add_argument("--height", type=int, default=1080)
    ap.add_argument("--content", default="L,H", help="comma list of L,H")
    ap.add_argument("--formats", default="mp4,avi", help="comma list of mp4,avi,h264")
    ap.add_argument("--seed", type=int, default=20261212)
    ap.add_argument("--epoch", type=int, default=0)
    ap.add_argument("--cell", type=int, default=None, help="barcode cell size (multiple of 16)")
    ap.add_argument("--crf", type=int, default=23)
    ap.add_argument("--noise-block", type=int, default=8,
                    help="H content noise block size in pixels (1 = per-pixel white noise)")
    ap.add_argument("--sensor-seconds", type=float, default=60.0)
    ap.add_argument("--no-video", action="store_true", help="only write the sensor CSV fixtures")
    ap.add_argument("--no-sensors", action="store_true", help="do not write sensor CSV fixtures")
    ap.add_argument("--verify", action="store_true", help="decode every video and compare to ground truth")
    args = ap.parse_args(argv)

    out_dir = os.path.abspath(args.out or default_out_dir())
    os.makedirs(out_dir, exist_ok=True)
    try:
        fps = parse_fps(args.fps)
    except (ValueError, ZeroDivisionError) as exc:
        print(f"error: invalid --fps: {exc}", file=sys.stderr)
        return 2
    frames = args.frames if args.frames is not None else int(round(args.duration * float(fps)))
    if frames <= 0:
        print("error: frame count must be positive", file=sys.stderr)
        return 2
    contents = [c.strip().upper() for c in args.content.split(",") if c.strip()]
    formats = [f.strip().lower() for f in args.formats.split(",") if f.strip()]
    files: List[str] = []
    try:
        if not args.no_video:
            for content in contents:
                res = generate_video_set(out_dir, content, args.channels, frames, args.width,
                                         args.height, fps, formats, args.seed, args.epoch,
                                         args.cell, args.crf, verify=args.verify,
                                         noise_block=args.noise_block)
                files.extend(res["files"])  # type: ignore[arg-type]
        if not args.no_sensors:
            files.extend(write_sensor_fixtures(out_dir, args.sensor_seconds, args.seed))
    except (RuntimeError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    params = {k: v for k, v in vars(args).items() if k != "out"}
    params.update({"frames": frames, "fps": f"{fps.numerator}/{fps.denominator}"})
    write_manifest(out_dir, params, files)
    print(f"[gen] wrote {len(files)} file(s) to {out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
