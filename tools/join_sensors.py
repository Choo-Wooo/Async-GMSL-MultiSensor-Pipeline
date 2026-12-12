#!/usr/bin/env python3
"""Offline video-set <-> sensor joiner (INTEGRATED_DESIGN.md §1 "센서 결합", §2.4, §6.2-5).

Contract (all times are integer nanoseconds relative to the session ``T0``):

* ``target_ns(n) = floor(n * fps_den * 1e9 / fps_num)`` -- exact integer math,
  so fractional rates (30000/1001) never drift.
* ``segment(t) = t div D`` -- every segment is the half-open interval
  ``[k*D, (k+1)*D)``: ``D-1`` belongs to segment 0, ``D`` and ``D+1`` to
  segment 1.  With 30000/1001 fps and D = 180 s, tick 5394 -> segment 0 and
  tick 5395 -> segment 1.
* For each target the joiner picks the most recent *valid* sample with
  ``sample_ns <= target_ns``.  A sample from the future is never used.
* Lookback crosses segment boundaries: the first frames of segment ``k`` may use
  the last sample of segment ``k-1`` (``max_lookback_segments``, default 1).
* No sample yet -> ``null`` with reason ``no_sample``; a sample older than
  ``max_age_ns`` -> ``null`` with reason ``expired``; a sample older than the
  lookback window -> ``null`` with reason ``beyond_lookback``.

Inputs accepted for samples: the recorder's ``sensors.csv``
(``sample_id,sample_ns,temperature_c,humidity_pct,acceleration_m_s2,valid``) or
the sample-input format without ``sample_id``/``valid``.  Unparseable rows are
skipped and reported with their line number.

CLI::

    python3 tools/join_sensors.py --run-dir out/run_x --out joined.csv
    python3 tools/join_sensors.py --sensors s.csv --ticks 0:300 --fps 30000/1001 \
        --segment-duration-ns 180000000000 [--max-age-ns 500000000] [--json]
"""

from __future__ import annotations

import argparse
import bisect
import csv
import glob
import json
import math
import os
import sys
from dataclasses import dataclass, field
from fractions import Fraction
from typing import Dict, Iterable, List, Optional, Sequence, Tuple

NS_PER_S = 1_000_000_000
VALUE_FIELDS = ("temperature_c", "humidity_pct", "acceleration_m_s2")

REASON_OK = "ok"
REASON_NO_SAMPLE = "no_sample"
REASON_EXPIRED = "expired"
REASON_BEYOND_LOOKBACK = "beyond_lookback"


def parse_fps(value) -> Tuple[int, int]:
    """Return ``(num, den)`` from ``"30000/1001"``, ``"30"``, ``(30, 1)`` or a Fraction."""
    if isinstance(value, (tuple, list)) and len(value) == 2:
        num, den = int(value[0]), int(value[1])
    elif isinstance(value, Fraction):
        num, den = value.numerator, value.denominator
    elif isinstance(value, dict):
        num = int(value.get("num", value.get("numerator")))
        den = int(value.get("den", value.get("denominator", 1)))
    else:
        text = str(value).strip()
        if "/" in text:
            a, b = text.split("/", 1)
            num, den = int(a), int(b)
        else:
            f = Fraction(text)
            num, den = f.numerator, f.denominator
    if num <= 0 or den <= 0:
        raise ValueError(f"invalid fps {value!r}")
    return num, den


def target_ns(n: int, fps_num: int, fps_den: int) -> int:
    """Exact ``floor(n * fps_den * 1e9 / fps_num)`` for tick ``n``."""
    if n < 0:
        raise ValueError("tick must be non-negative")
    return (n * fps_den * NS_PER_S) // fps_num


@dataclass(frozen=True)
class SegmentClock:
    """Half-open ``[k*D, (k+1)*D)`` segment mapping shared by video and sensors."""

    duration_ns: int

    def __post_init__(self) -> None:
        if self.duration_ns <= 0:
            raise ValueError("segment duration must be positive")

    def segment_of(self, t_ns: int) -> int:
        if t_ns < 0:
            raise ValueError("time before T0 has no segment")
        return t_ns // self.duration_ns

    def bounds(self, k: int) -> Tuple[int, int]:
        return k * self.duration_ns, (k + 1) * self.duration_ns

    def video_segment(self, n: int, fps_num: int, fps_den: int) -> int:
        return self.segment_of(target_ns(n, fps_num, fps_den))


@dataclass(frozen=True)
class SensorSample:
    sample_id: int
    sample_ns: int
    values: Tuple[Optional[float], ...] = ()
    valid: bool = True
    line: int = 0


@dataclass
class JoinResult:
    target_ns: int
    segment: Optional[int]
    sample: Optional[SensorSample]
    reason: str
    age_ns: Optional[int] = None
    set_id: Optional[int] = None

    def to_row(self, clock: Optional[SegmentClock]) -> Dict[str, object]:
        s = self.sample
        row: Dict[str, object] = {
            "set_id": "" if self.set_id is None else self.set_id,
            "target_ns": self.target_ns,
            "segment": "" if self.segment is None else self.segment,
            "sample_id": "" if s is None else s.sample_id,
            "sample_ns": "" if s is None else s.sample_ns,
            "sample_segment": "" if (s is None or clock is None) else clock.segment_of(s.sample_ns),
            "age_ns": "" if self.age_ns is None else self.age_ns,
            "reason": self.reason,
        }
        for i, name in enumerate(VALUE_FIELDS):
            v = None if s is None or i >= len(s.values) else s.values[i]
            row[name] = "" if v is None else repr(v)
        return row


@dataclass
class LoadReport:
    samples: List[SensorSample] = field(default_factory=list)
    bad_rows: List[Dict[str, object]] = field(default_factory=list)


def _parse_valid(text: Optional[str]) -> bool:
    if text is None:
        return True
    t = str(text).strip().lower()
    if t in ("", "1", "true", "yes", "y", "t", "ok", "valid"):
        return True
    if t in ("0", "false", "no", "n", "f", "invalid"):
        return False
    raise ValueError(f"bad valid flag {text!r}")


def load_samples(path: str, id_offset: int = 0) -> LoadReport:
    """Read a sensors CSV; bad rows are reported, never silently used."""
    rep = LoadReport()
    with open(path, newline="", encoding="utf-8") as fh:
        reader = csv.reader(fh)
        try:
            header = [h.strip() for h in next(reader)]
        except StopIteration:
            return rep
        if "sample_ns" not in header:
            raise ValueError(f"{path}: missing sample_ns column")
        idx = {h: i for i, h in enumerate(header)}
        auto_id = id_offset
        for lineno, row in enumerate(reader, start=2):
            if not row or all(not c.strip() for c in row):
                if row:
                    rep.bad_rows.append({"file": path, "line": lineno, "reason": "empty_row"})
                continue
            if len(row) != len(header):
                rep.bad_rows.append({"file": path, "line": lineno,
                                     "reason": f"column_count {len(row)} != {len(header)}"})
                continue
            try:
                t = int(row[idx["sample_ns"]].strip())
                if t < 0:
                    raise ValueError("negative sample_ns")
                if "sample_id" in idx:
                    sid = int(row[idx["sample_id"]].strip())
                else:
                    sid = auto_id
                valid = _parse_valid(row[idx["valid"]]) if "valid" in idx else True
                vals: List[Optional[float]] = []
                for name in VALUE_FIELDS:
                    if name not in idx:
                        vals.append(None)
                        continue
                    cell = row[idx[name]].strip()
                    if cell == "":
                        vals.append(None)
                        if valid and "valid" not in idx:
                            raise ValueError(f"empty {name}")
                        continue
                    v = float(cell)
                    if not math.isfinite(v):
                        if valid:
                            raise ValueError(f"non-finite {name}")
                        vals.append(None)
                        continue
                    vals.append(v)
            except ValueError as exc:
                rep.bad_rows.append({"file": path, "line": lineno, "reason": str(exc)})
                continue
            auto_id += 1
            rep.samples.append(SensorSample(sid, t, tuple(vals), valid, lineno))
    return rep


class SensorJoiner:
    """Latest-valid-sample-not-after-target lookup (never uses a future sample)."""

    def __init__(self, samples: Iterable[SensorSample], clock: Optional[SegmentClock] = None,
                 max_age_ns: Optional[int] = None, max_lookback_segments: Optional[int] = 1) -> None:
        valid = [s for s in samples if s.valid]
        # stable sort: equal timestamps keep file order, the later row wins.
        valid.sort(key=lambda s: s.sample_ns)
        self._samples = valid
        self._times = [s.sample_ns for s in valid]
        self.clock = clock
        self.max_age_ns = max_age_ns
        self.max_lookback_segments = max_lookback_segments

    def join_one(self, t_ns: int, set_id: Optional[int] = None) -> JoinResult:
        seg = self.clock.segment_of(t_ns) if self.clock else None
        i = bisect.bisect_right(self._times, t_ns) - 1
        if i < 0:
            return JoinResult(t_ns, seg, None, REASON_NO_SAMPLE, None, set_id)
        s = self._samples[i]
        assert s.sample_ns <= t_ns, "future sample selected"
        age = t_ns - s.sample_ns
        if self.max_age_ns is not None and age > self.max_age_ns:
            return JoinResult(t_ns, seg, None, REASON_EXPIRED, age, set_id)
        if self.clock is not None and self.max_lookback_segments is not None:
            if seg - self.clock.segment_of(s.sample_ns) > self.max_lookback_segments:
                return JoinResult(t_ns, seg, None, REASON_BEYOND_LOOKBACK, age, set_id)
        return JoinResult(t_ns, seg, s, REASON_OK, age, set_id)

    def join(self, targets: Iterable[int], set_ids: Optional[Sequence[int]] = None) -> List[JoinResult]:
        out = []
        for k, t in enumerate(targets):
            out.append(self.join_one(t, None if set_ids is None else set_ids[k]))
        return out


def summarize(results: Sequence[JoinResult], clock: Optional[SegmentClock]) -> Dict[str, object]:
    reasons: Dict[str, int] = {}
    cross = 0
    max_age = None
    for r in results:
        reasons[r.reason] = reasons.get(r.reason, 0) + 1
        if r.sample is not None:
            if clock is not None and clock.segment_of(r.sample.sample_ns) != r.segment:
                cross += 1
            if max_age is None or (r.age_ns or 0) > max_age:
                max_age = r.age_ns
    return {"targets": len(results), "reasons": reasons, "cross_segment_lookbacks": cross,
            "max_age_ns": max_age}


# --------------------------------------------------------------------------- #
# Run-directory helpers
# --------------------------------------------------------------------------- #

def _segment_dirs(run_dir: str) -> List[str]:
    if os.path.isfile(os.path.join(run_dir, "manifest.json")):
        return [run_dir]
    return sorted(d for d in glob.glob(os.path.join(run_dir, "segment_*"))
                  if os.path.isdir(d) and not d.endswith(".part"))


def load_run(run_dir: str) -> Tuple[List[SensorSample], List[Tuple[int, int]], List[Dict[str, object]], List[Dict[str, object]]]:
    """Return (samples, [(set_id, target_ns) of accepted sets], manifests, bad rows)."""
    samples: List[SensorSample] = []
    targets: List[Tuple[int, int]] = []
    bad: List[Dict[str, object]] = []
    manifests: List[Dict[str, object]] = []
    for d in _segment_dirs(run_dir):
        mpath = os.path.join(d, "manifest.json")
        if os.path.isfile(mpath):
            with open(mpath, encoding="utf-8") as fh:
                manifests.append(json.load(fh))
        spath = os.path.join(d, "sensors.csv")
        if os.path.isfile(spath):
            rep = load_samples(spath)
            samples.extend(rep.samples)
            bad.extend(rep.bad_rows)
        setpath = os.path.join(d, "sets.csv")
        if os.path.isfile(setpath):
            with open(setpath, newline="", encoding="utf-8") as fh:
                for r in csv.DictReader(fh):
                    if str(r.get("verdict", "")).strip().lower() == "accepted":
                        targets.append((int(r["set_id"]), int(r["target_ns"])))
    return samples, targets, manifests, bad


def manifest_clock(manifests: Sequence[Dict[str, object]]) -> Tuple[Optional[Tuple[int, int]], Optional[int]]:
    """``(fps, D)`` from contract manifests (``fps_ratio {num,den}``, ``segment_range``).

    D is ``start_ns / segment_id`` of any segment with id > 0, otherwise the length of
    segment 0's half-open range (which may be short for a single, final segment).
    """
    fps: Optional[Tuple[int, int]] = None
    d_ns: Optional[int] = None
    for m in manifests:
        if fps is None and "fps_ratio" in m:
            try:
                fps = parse_fps(m["fps_ratio"])
            except (ValueError, TypeError):
                fps = None
        rng = m.get("segment_range")
        seg = m.get("segment_id")
        if isinstance(rng, dict) and isinstance(seg, int) and seg > 0 and d_ns is None:
            d_ns = int(rng["start_ns"]) // seg
    if d_ns is None:
        for m in manifests:
            rng = m.get("segment_range")
            if isinstance(rng, dict) and m.get("segment_id") == 0:
                d_ns = int(rng["end_ns"]) - int(rng["start_ns"])
                break
    return fps, d_ns


OUT_FIELDS = ["set_id", "target_ns", "segment", "sample_id", "sample_ns", "sample_segment",
              "age_ns", "reason", *VALUE_FIELDS]


def write_joined(path: str, results: Sequence[JoinResult], clock: Optional[SegmentClock]) -> None:
    with open(path, "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=OUT_FIELDS, lineterminator="\n")
        w.writeheader()
        for r in results:
            w.writerow(r.to_row(clock))


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Join accepted video sets with the latest past sensor sample.")
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--run-dir", help="run directory (segment_*/sensors.csv + sets.csv + manifest.json)")
    src.add_argument("--sensors", nargs="+", help="sensor CSV file(s)")
    ap.add_argument("--ticks", help="tick range a:b (half-open) to join when --sensors is used")
    ap.add_argument("--fps", help="frame rate num/den (default: manifest fps_ratio)")
    ap.add_argument("--segment-duration-ns", type=int, help="segment duration D in ns (default: manifest)")
    ap.add_argument("--max-age-ns", type=int, default=None, help="samples older than this join as null")
    ap.add_argument("--max-lookback-segments", type=int, default=1)
    ap.add_argument("--out", help="write the joined CSV here")
    ap.add_argument("--json", action="store_true", help="print a JSON summary")
    args = ap.parse_args(argv)

    bad: List[Dict[str, object]] = []
    manifests: List[Dict[str, object]] = []
    try:
        if args.run_dir:
            samples, pairs, manifests, bad = load_run(args.run_dir)
        else:
            samples = []
            for p in args.sensors:
                rep = load_samples(p, id_offset=len(samples))
                samples.extend(rep.samples)
                bad.extend(rep.bad_rows)
            pairs = []
        m_fps, m_d = manifest_clock(manifests)
        fps = parse_fps(args.fps) if args.fps else m_fps
        d_ns = args.segment_duration_ns or m_d
        if not args.run_dir:
            if not args.ticks or fps is None:
                ap.error("--sensors needs --ticks and --fps")
            a, b = (int(x) for x in args.ticks.split(":"))
            pairs = [(n, target_ns(n, fps[0], fps[1])) for n in range(a, b)]
    except (OSError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    clock = SegmentClock(d_ns) if d_ns else None
    joiner = SensorJoiner(samples, clock, args.max_age_ns, args.max_lookback_segments)
    results = joiner.join([t for _n, t in pairs], [n for n, _t in pairs])
    if args.out:
        write_joined(args.out, results, clock)
    summary = summarize(results, clock)
    summary.update({"samples": len(samples), "bad_rows": bad[:100], "bad_row_count": len(bad),
                    "fps": None if fps is None else f"{fps[0]}/{fps[1]}", "segment_duration_ns": d_ns})
    if args.json:
        print(json.dumps(summary, indent=2, sort_keys=True))
    else:
        print(f"joined {summary['targets']} target(s) with {len(samples)} sample(s): {summary['reasons']}, "
              f"cross-segment lookbacks {summary['cross_segment_lookbacks']}, bad rows {len(bad)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
