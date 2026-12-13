#!/usr/bin/env python3
"""Single independent run verifier for smoke tests, benchmarks and graders.

Implements the independent checks in docs/design.md §10 against the disk schema in
docs/CONTRACTS.md.  It shares no decision code with the recorder: every verdict
is recomputed from the files on disk.

Layout::

    <run_dir>/segment_<NNN>/        (committed; ``.part`` directories are incomplete)
        channel_<c>.h264 | .yuv     (absent when manifest video_empty is true)
        frames.csv  sets.csv  sensors.csv  manifest.json

``<run_dir>`` may also be a single segment directory.

Hard checks (status ``FAIL``, exit 1):

* directory completeness: no ``.part`` segment, manifest present with every
  contract key and type, ``complete: true``, every file listed with matching
  ``bytes``/``count``, no unlisted file, channel files present exactly when
  ``video_empty`` is false;
* Annex-B structure and ``frames.csv`` byte index via ``tools/h264_inspect.py``;
* ``ffprobe -v error -f h264 -select_streams v:0 -count_frames ...`` (codec h264,
  expected width/height, yuv420p, ``nb_read_frames`` = index rows, empty stderr)
  and ``ffmpeg -nostdin -v error -xerror -err_detect explode -f h264 -i <f>
  -map 0:v:0 -f null -`` (exit 0, empty stderr);
* three-way content check: decoded barcode == ground truth for the tick ==
  ``frames.csv`` (channel, source_seq, set_id order) == ``sets.csv`` accepted
  column for every channel, excluding masked ticks only for preserve runs.
  Duplicates/regressions fail. Zero verified frames
  fail;
* every ``sets.csv`` row recomputed from raw ``publish_ns`` in integer ns
  (offset = max - min over complete observations, 2,000,000 ns passes,
  priority timeout > missing > offset > overload, deadline = target + period/2)
  and the accounting identities ``expected = missing + timeout + offset +
  sync_passed``, ``sync_passed = accepted + overload``, ``dropped = missing +
  timeout + offset + overload``, ``written == accepted``;
* segment mapping: ``target_ns(n) = floor(n * den * 1e9 / num)`` lies in the
  half-open ``segment_range``, segments are contiguous and ``start = id * D``;
  sensor samples lie in their segment's half-open range;
* sensor join (``tools/join_sensors.py``) never selects a future sample.

Soft checks (status ``WARN``, exit 0): ``sync_success_rate < --soft-sync-rate``
and per-channel written/expected ratio ``< --soft-fps-ratio``.

Exit codes: 0 PASS/WARN, 1 FAIL, 2 BLOCKED (missing tool or run directory).
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional, Sequence, Tuple

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import barcode_codec as bc  # noqa: E402
import h264_inspect  # noqa: E402
import join_sensors as js  # noqa: E402

MAX_OFFSET_NS = 2_000_000
NS_PER_S = 1_000_000_000
REASONS = ("timeout", "missing", "offset", "overload")
FRAMES_COLUMNS = ["channel", "set_id", "source_epoch", "source_seq", "source_pts", "timebase",
                  "publish_ns", "output_pts", "flags", "byte_offset", "byte_size"]
SENSORS_COLUMNS = ["sample_id", "sample_ns", "temperature_c", "humidity_pct", "acceleration_m_s2", "valid"]
MANIFEST_KEYS = {
    "schema_version": int, "run_id": str, "T0_utc": str, "segment_id": int, "segment_range": dict,
    "fps_ratio": dict, "width": int, "height": int, "channels": int, "counts": dict,
    "files": list, "video_empty": bool, "complete": bool,
}
COUNT_KEYS = ("expected_sets", "accepted_sets", "written_sets", "dropped_sets", "sensor_samples")
SEGMENT_RE = re.compile(r"^segment_(\d{3,})(\.part)?$")
MAX_LISTED = 200


def sets_columns(channels: int) -> List[str]:
    cols = ["set_id", "target_ns"]
    for c in range(channels):
        cols += [f"ch{c}_arrival_ns", f"ch{c}_ready_ns", f"ch{c}_publish_ns", f"ch{c}_age_us"]
    return cols + ["missing_mask", "offset_ns", "lateness_ns", "verdict", "drop_reason"]


# --------------------------------------------------------------------------- #
# Report
# --------------------------------------------------------------------------- #

@dataclass
class Report:
    run_dir: str
    hard: List[Dict[str, Any]] = field(default_factory=list)
    warn: List[Dict[str, Any]] = field(default_factory=list)
    checks: Dict[str, Dict[str, Any]] = field(default_factory=dict)
    segments: List[Dict[str, Any]] = field(default_factory=list)
    totals: Dict[str, Any] = field(default_factory=dict)
    blocked: List[str] = field(default_factory=list)

    def _check(self, name: str) -> Dict[str, Any]:
        return self.checks.setdefault(name, {"status": "PASS", "failures": 0, "warnings": 0})

    def ran(self, name: str) -> None:
        self._check(name)

    def skip(self, name: str, reason: str) -> None:
        c = self._check(name)
        if c["status"] == "PASS" and not c["failures"]:
            c["status"] = "SKIP"
            c["reason"] = reason

    def fail(self, check: str, message: str, segment: Optional[str] = None,
             channel: Optional[int] = None) -> None:
        c = self._check(check)
        c["status"] = "FAIL"
        c["failures"] += 1
        if c["failures"] <= MAX_LISTED:
            self.hard.append({"check": check, "segment": segment, "channel": channel, "message": message})

    def warning(self, check: str, message: str, segment: Optional[str] = None,
                channel: Optional[int] = None) -> None:
        c = self._check(check)
        if c["status"] in ("PASS", "SKIP"):
            c["status"] = "WARN"
        c["warnings"] += 1
        self.warn.append({"check": check, "segment": segment, "channel": channel, "message": message})

    @property
    def status(self) -> str:
        if self.blocked:
            return "BLOCKED"
        if any(c["status"] == "FAIL" for c in self.checks.values()):
            return "FAIL"
        if self.warn:
            return "WARN"
        return "PASS"

    @property
    def exit_code(self) -> int:
        return {"PASS": 0, "WARN": 0, "FAIL": 1, "BLOCKED": 2}[self.status]

    def failed_checks(self) -> List[str]:
        return sorted(n for n, c in self.checks.items() if c["status"] == "FAIL")

    def to_dict(self) -> Dict[str, Any]:
        return {
            "tool": "verify_run", "schema_version": 1, "run_dir": self.run_dir,
            "status": self.status, "exit_code": self.exit_code, "blocked": self.blocked,
            "failed_checks": self.failed_checks(), "hard_failures": self.hard,
            "warnings": self.warn, "checks": self.checks, "totals": self.totals,
            "segments": self.segments,
        }


# --------------------------------------------------------------------------- #
# Helpers
# --------------------------------------------------------------------------- #

def _int_or_none(text: Optional[str]) -> Optional[int]:
    t = "" if text is None else str(text).strip()
    if t == "":
        return None
    if not re.fullmatch(r"-?\d+", t):
        raise ValueError(f"not a decimal integer: {t!r}")
    return int(t)


def _read_csv(path: str) -> Tuple[List[str], List[Dict[str, str]]]:
    with open(path, newline="", encoding="utf-8") as fh:
        reader = csv.DictReader(fh)
        rows = list(reader)
        return [h for h in (reader.fieldnames or [])], rows


def _run(cmd: Sequence[str], timeout: float) -> Tuple[int, bytes, bytes]:
    try:
        p = subprocess.run(list(cmd), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           stdin=subprocess.DEVNULL, timeout=timeout, check=False)
        return p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired as exc:
        return 124, exc.stdout or b"", (exc.stderr or b"") + b"\n[verify_run] timeout"


def _first_lines(data: bytes, n: int = 3) -> str:
    lines = data.decode("utf-8", "replace").strip().splitlines()
    more = f" (+{len(lines) - n} more line(s))" if len(lines) > n else ""
    return " | ".join(lines[:n]) + more


@dataclass
class Options:
    ground_truth: Optional[str] = None
    soft_sync_rate: float = 0.95
    soft_fps_ratio: float = 0.95
    expected_width: Optional[int] = 1920
    expected_height: Optional[int] = 1080
    raw_mode: bool = False
    allow_incomplete: bool = False
    no_barcode: bool = False
    gt_wrap: bool = False
    segment_sec: Optional[int] = None
    sensor_max_age_ns: Optional[int] = None
    jobs: int = 4
    ffmpeg: Optional[str] = None
    ffprobe: Optional[str] = None
    tool_timeout: float = 600.0


@dataclass
class SetRow:
    set_id: int
    target_ns: int
    publish: List[Optional[int]]
    mask: int
    offset_ns: Optional[int]
    verdict: str
    reason: str


@dataclass
class Segment:
    name: str
    path: str
    seg_id: int
    manifest: Dict[str, Any] = field(default_factory=dict)
    channels: int = 0
    fps: Tuple[int, int] = (0, 1)
    start_ns: int = 0
    end_ns: int = 0
    video_empty: bool = False
    sets: List[SetRow] = field(default_factory=list)
    frames: Dict[int, List[Dict[str, str]]] = field(default_factory=dict)
    accepted_ids: List[int] = field(default_factory=list)
    derived: Dict[str, int] = field(default_factory=dict)
    sensors: List[js.SensorSample] = field(default_factory=list)
    summary: Dict[str, Any] = field(default_factory=dict)
    usable: bool = True

    @property
    def preserve(self) -> bool:
        return self.manifest.get("drop_policy") == "preserve"

    def expected_ticks(self, channel: int) -> List[int]:
        if not self.preserve:
            return self.accepted_ids
        return [row.set_id for row in self.sets
                if row.verdict == "accepted" and not (row.mask & (1 << channel))]


# --------------------------------------------------------------------------- #
# Verifier
# --------------------------------------------------------------------------- #

class RunVerifier:
    def __init__(self, run_dir: str, opts: Options) -> None:
        self.run_dir = os.path.abspath(run_dir)
        self.o = opts
        self.r = Report(self.run_dir)
        self.gt: Optional[Dict[int, List[Tuple[int, int, str]]]] = None
        self.barcode_stats = {"frames": 0, "ok": 0, "crc_error": 0, "unreadable": 0, "mismatch": 0}

    # ---------------------------------------------------------------- setup
    def _resolve_tools(self) -> bool:
        self.ffmpeg = self.o.ffmpeg or bc.find_tool("ffmpeg")
        self.ffprobe = self.o.ffprobe or bc.find_tool("ffprobe")
        if not self.ffmpeg:
            self.r.blocked.append("ffmpeg not found (set FFMPEG or PATH)")
        if not self.ffprobe:
            self.r.blocked.append("ffprobe not found (set FFPROBE or PATH)")
        return not self.r.blocked

    def _discover(self) -> List[Segment]:
        if not os.path.isdir(self.run_dir):
            self.r.blocked.append(f"run directory not found: {self.run_dir}")
            return []
        self.r.ran("layout")
        if os.path.isfile(os.path.join(self.run_dir, "manifest.json")):
            name = os.path.basename(self.run_dir.rstrip("/\\"))
            m = SEGMENT_RE.match(name)
            seg_id = int(m.group(1)) if m else -1
            return [Segment(name, self.run_dir, seg_id)]
        segs: List[Segment] = []
        for entry in sorted(os.listdir(self.run_dir)):
            full = os.path.join(self.run_dir, entry)
            m = SEGMENT_RE.match(entry)
            if not m or not os.path.isdir(full):
                continue
            if m.group(2):
                msg = f"incomplete segment directory {entry} present"
                if self.o.allow_incomplete:
                    self.r.warning("layout", msg, entry)
                else:
                    self.r.fail("layout", msg, entry)
                continue
            segs.append(Segment(entry, full, int(m.group(1))))
        segs.sort(key=lambda s: s.seg_id)
        if not segs:
            self.r.fail("layout", "no committed segment_<NNN> directory found")
        return segs

    # -------------------------------------------------------------- manifest
    def _check_manifest(self, s: Segment) -> None:
        self.r.ran("manifest")
        mpath = os.path.join(s.path, "manifest.json")
        if not os.path.isfile(mpath):
            self.r.fail("manifest", "manifest.json missing", s.name)
            s.usable = False
            return
        try:
            with open(mpath, encoding="utf-8") as fh:
                m = json.load(fh)
        except (OSError, ValueError) as exc:
            self.r.fail("manifest", f"manifest.json unreadable: {exc}", s.name)
            s.usable = False
            return
        if not isinstance(m, dict):
            self.r.fail("manifest", "manifest.json is not an object", s.name)
            s.usable = False
            return
        s.manifest = m
        for key, typ in MANIFEST_KEYS.items():
            v = m.get(key)
            ok = isinstance(v, typ) and not (typ is int and isinstance(v, bool))
            if not ok:
                self.r.fail("manifest", f"key {key!r} missing or not {typ.__name__}", s.name)
                s.usable = False
        if not s.usable:
            return
        if m["schema_version"] != 1:
            self.r.fail("manifest", f"schema_version {m['schema_version']} != 1", s.name)
        if m.get("drop_policy", "strict") not in ("strict", "preserve"):
            self.r.fail("manifest", "invalid drop_policy", s.name)
        if m["complete"] is not True:
            self.r.fail("manifest", "complete is not true", s.name)
        if s.seg_id >= 0 and m["segment_id"] != s.seg_id:
            self.r.fail("manifest", f"segment_id {m['segment_id']} != directory id {s.seg_id}", s.name)
        s.seg_id = m["segment_id"] if s.seg_id < 0 else s.seg_id
        rng, fps = m["segment_range"], m["fps_ratio"]
        try:
            s.start_ns, s.end_ns = int(rng["start_ns"]), int(rng["end_ns"])
            s.fps = (int(fps["num"]), int(fps["den"]))
        except (KeyError, TypeError, ValueError):
            self.r.fail("manifest", "segment_range {start_ns,end_ns} / fps_ratio {num,den} malformed", s.name)
            s.usable = False
            return
        if s.end_ns <= s.start_ns or s.start_ns < 0:
            self.r.fail("manifest", f"segment_range [{s.start_ns},{s.end_ns}) invalid", s.name)
        if s.fps[0] <= 0 or s.fps[1] <= 0:
            self.r.fail("manifest", f"fps_ratio {s.fps} invalid", s.name)
            s.usable = False
        s.channels = m["channels"]
        if s.channels <= 0:
            self.r.fail("manifest", "channels must be positive", s.name)
            s.usable = False
        for k in COUNT_KEYS:
            v = m["counts"].get(k)
            if not isinstance(v, int) or isinstance(v, bool) or v < 0:
                self.r.fail("manifest", f"counts.{k} missing or not a non-negative integer", s.name)
        s.video_empty = m["video_empty"]
        for key, exp in (("width", self.o.expected_width), ("height", self.o.expected_height)):
            if exp is not None and m[key] != exp:
                self.r.fail("manifest", f"{key} {m[key]} != expected {exp}", s.name)

    def _check_files(self, s: Segment) -> Dict[str, Dict[str, Any]]:
        self.r.ran("files")
        listed: Dict[str, Dict[str, Any]] = {}
        for i, e in enumerate(s.manifest.get("files", [])):
            if not isinstance(e, dict) or not isinstance(e.get("path"), str) \
                    or not isinstance(e.get("bytes"), int) or not isinstance(e.get("count"), int):
                self.r.fail("files", f"files[{i}] is not {{path,bytes,count}}", s.name)
                continue
            p = e["path"]
            if p != os.path.basename(p) or "/" in p or "\\" in p or p in ("", ".", ".."):
                self.r.fail("files", f"files[{i}].path {p!r} is not a relative basename", s.name)
                continue
            if p == "manifest.json":
                self.r.fail("files", "manifest.json must not list itself", s.name)
                continue
            if p in listed:
                self.r.fail("files", f"{p} listed twice", s.name)
            listed[p] = e
        present = set(os.listdir(s.path))
        for p, e in listed.items():
            fp = os.path.join(s.path, p)
            if p not in present or not os.path.isfile(fp):
                self.r.fail("files", f"listed file {p} missing", s.name)
                continue
            size = os.path.getsize(fp)
            if size != e["bytes"]:
                self.r.fail("files", f"{p}: manifest bytes {e['bytes']} != actual {size}", s.name)
        for p in sorted(present - set(listed) - {"manifest.json"}):
            self.r.fail("files", f"unlisted file {p} in segment directory", s.name)
        for req in ("frames.csv", "sets.csv", "sensors.csv"):
            if req not in present:
                self.r.fail("files", f"required file {req} missing", s.name)
        ext = ".yuv" if self.o.raw_mode else ".h264"
        chan_files = sorted(p for p in present if re.fullmatch(r"channel_\d+\.(h264|yuv)", p))
        expected = [f"channel_{c}{ext}" for c in range(s.channels)
                    if not s.preserve or s.expected_ticks(c)]
        if s.video_empty:
            if chan_files:
                self.r.fail("files", f"video_empty segment contains channel files {chan_files}", s.name)
        elif sorted(chan_files) != sorted(expected):
            self.r.fail("files", f"channel files {chan_files} != expected {expected}", s.name)
        return listed

    # ------------------------------------------------------------- sets.csv
    def _load_sets(self, s: Segment) -> None:
        self.r.ran("sets_schema")
        path = os.path.join(s.path, "sets.csv")
        if not os.path.isfile(path):
            return
        header, rows = _read_csv(path)
        exp = sets_columns(s.channels)
        if header != exp:
            self.r.fail("sets_schema", f"sets.csv header {header} != contract {exp}", s.name)
            if any(c not in header for c in exp):
                return
        for i, r in enumerate(rows, start=2):
            try:
                pub = [_int_or_none(r[f"ch{c}_publish_ns"]) for c in range(s.channels)]
                for c in range(s.channels):
                    _int_or_none(r[f"ch{c}_arrival_ns"])
                    _int_or_none(r[f"ch{c}_ready_ns"])
                    _int_or_none(r[f"ch{c}_age_us"])
                _int_or_none(r["lateness_ns"])
                sid, tgt, mask = _int_or_none(r["set_id"]), _int_or_none(r["target_ns"]), _int_or_none(r["missing_mask"])
                if sid is None or tgt is None or mask is None:
                    raise ValueError("set_id/target_ns/missing_mask empty")
                s.sets.append(SetRow(sid, tgt, pub, mask, _int_or_none(r["offset_ns"]),
                                     (r["verdict"] or "").strip(), (r["drop_reason"] or "").strip()))
            except ValueError as exc:
                self.r.fail("sets_schema", f"sets.csv line {i}: {exc}", s.name)

    def _recompute_sets(self, s: Segment) -> None:
        self.r.ran("sync_recompute")
        num, den = s.fps
        half_lo = (den * NS_PER_S) // (2 * num)
        half_hi = -(-(den * NS_PER_S) // (2 * num))
        full = (1 << s.channels) - 1
        derived = {"expected_sets": 0, "accepted_sets": 0, "sync_passed": 0, "dropped_sets": 0,
                   "timeout": 0, "missing": 0, "offset": 0, "overload": 0}
        prev = None
        for row in s.sets:
            tag = f"set {row.set_id}"
            derived["expected_sets"] += 1
            if prev is not None and row.set_id <= prev:
                self.r.fail("sync_recompute", f"{tag}: set_id not strictly increasing", s.name)
            prev = row.set_id
            if row.mask < 0 or row.mask > full:
                self.r.fail("sync_recompute", f"{tag}: missing_mask {row.mask} out of range", s.name)
            present = [p for c, p in enumerate(row.publish) if p is not None and not (row.mask >> c) & 1]
            evaluable = row.mask == 0 and len(present) == s.channels
            if s.preserve:
                for c, pub in enumerate(row.publish):
                    if bool(row.mask & (1 << c)) != (pub is None or pub > row.target_ns + half_lo):
                        self.r.fail("sync_recompute", f"{tag}: mask disagrees with channel {c} timing", s.name)
                evaluable = bool(present)
            if row.mask == 0 and len(present) != s.channels:
                self.r.fail("sync_recompute", f"{tag}: missing_mask 0 but publish_ns absent", s.name)
            offset = (max(present) - min(present)) if evaluable else None
            if evaluable and row.offset_ns != offset:
                self.r.fail("sync_recompute",
                            f"{tag}: offset_ns {row.offset_ns} != recomputed max-min {offset}", s.name)
            if not evaluable and row.offset_ns is not None:
                self.r.fail("sync_recompute", f"{tag}: offset_ns set for an incomplete observation", s.name)
            late_lo = any(p > row.target_ns + half_lo for p in present)   # past deadline (floor)
            late_hi = any(p > row.target_ns + half_hi for p in present)   # past deadline (ceil)
            # Expected verdict category (priority timeout > missing > offset > overload).
            if row.verdict == "accepted":
                if row.reason:
                    self.r.fail("sync_recompute", f"{tag}: accepted with drop_reason {row.reason!r}", s.name)
                if not evaluable:
                    self.r.fail("sync_recompute", f"{tag}: accepted but incomplete (mask {row.mask})", s.name)
                elif offset is not None and offset > MAX_OFFSET_NS:
                    self.r.fail("sync_recompute",
                                f"{tag}: accepted with raw publish offset {offset} ns > {MAX_OFFSET_NS}", s.name)
                if late_hi:
                    self.r.fail("sync_recompute", f"{tag}: accepted but a publish_ns is past the deadline", s.name)
                derived["accepted_sets"] += 1
                derived["sync_passed"] += 1
                continue
            if row.verdict != "dropped" or row.reason not in REASONS:
                self.r.fail("sync_recompute",
                            f"{tag}: verdict/drop_reason {row.verdict!r}/{row.reason!r} not in contract", s.name)
                continue
            derived["dropped_sets"] += 1
            derived[row.reason] += 1
            if s.preserve and present and row.reason in ("timeout", "missing"):
                self.r.fail("sync_recompute", f"{tag}: dropped despite available channels", s.name)
            if row.reason == "timeout":
                if row.mask == 0 and not late_lo:
                    self.r.fail("sync_recompute", f"{tag}: timeout but every channel published in time", s.name)
            elif row.reason == "missing":
                if row.mask == 0:
                    self.r.fail("sync_recompute", f"{tag}: missing but missing_mask is 0", s.name)
                if late_hi:
                    self.r.fail("sync_recompute", f"{tag}: missing but a late publish (timeout has priority)", s.name)
            elif row.reason == "offset":
                if not evaluable:
                    self.r.fail("sync_recompute", f"{tag}: offset drop on incomplete set", s.name)
                elif offset is not None and offset <= MAX_OFFSET_NS:
                    self.r.fail("sync_recompute",
                                f"{tag}: offset drop but raw offset {offset} ns <= {MAX_OFFSET_NS}", s.name)
                if late_hi:
                    self.r.fail("sync_recompute", f"{tag}: offset drop but late publish (timeout priority)", s.name)
            elif row.reason == "overload":
                if not evaluable or (offset is not None and offset > MAX_OFFSET_NS) or late_hi:
                    self.r.fail("sync_recompute", f"{tag}: overload drop on a set that failed sync", s.name)
                derived["sync_passed"] += 1
        s.derived = derived
        s.accepted_ids = [r.set_id for r in s.sets if r.verdict == "accepted"]

    def _check_accounting(self, s: Segment, listed: Dict[str, Dict[str, Any]]) -> None:
        self.r.ran("accounting")
        d, counts = s.derived, s.manifest.get("counts", {})
        if not d:
            return
        if d["expected_sets"] != d["missing"] + d["timeout"] + d["offset"] + d["sync_passed"]:
            self.r.fail("accounting", "expected != missing + timeout + offset + sync_passed", s.name)
        if d["sync_passed"] != d["accepted_sets"] + d["overload"]:
            self.r.fail("accounting", "sync_passed != accepted + overload", s.name)
        if d["dropped_sets"] != d["missing"] + d["timeout"] + d["offset"] + d["overload"]:
            self.r.fail("accounting", "dropped != missing + timeout + offset + overload", s.name)
        for k in ("expected_sets", "accepted_sets", "dropped_sets"):
            if counts.get(k) != d[k]:
                self.r.fail("accounting", f"manifest counts.{k} {counts.get(k)} != sets.csv {d[k]}", s.name)
        if counts.get("expected_sets") != counts.get("accepted_sets", 0) + counts.get("dropped_sets", 0):
            self.r.fail("accounting", "manifest expected_sets != accepted_sets + dropped_sets", s.name)
        if s.manifest.get("complete") is True and counts.get("written_sets") != counts.get("accepted_sets"):
            self.r.fail("accounting",
                        f"written_sets {counts.get('written_sets')} != accepted_sets {counts.get('accepted_sets')}",
                        s.name)
        e = listed.get("sets.csv")
        if e and e["count"] != len(s.sets):
            self.r.fail("files", f"sets.csv count {e['count']} != rows {len(s.sets)}", s.name)

    # ------------------------------------------------------- segment mapping
    def _check_mapping(self, s: Segment) -> None:
        self.r.ran("segment_mapping")
        num, den = s.fps
        if not s.sets:
            self.r.fail("segment_mapping", "sets.csv has no row (every attempted tick needs one)", s.name)
            return
        for row in s.sets:
            t = js.target_ns(row.set_id, num, den) if row.set_id >= 0 else None
            if t != row.target_ns:
                self.r.fail("segment_mapping", f"set {row.set_id}: target_ns {row.target_ns} != "
                            f"floor(n*{den}*1e9/{num}) = {t}", s.name)
            if not s.start_ns <= row.target_ns < s.end_ns:
                self.r.fail("segment_mapping", f"set {row.set_id}: target_ns {row.target_ns} outside "
                            f"[{s.start_ns},{s.end_ns})", s.name)
        ids = [r.set_id for r in s.sets]
        if ids != list(range(ids[0], ids[0] + len(ids))):
            self.r.fail("segment_mapping", "set_ids are not a contiguous tick range", s.name)
        first = -(-(s.start_ns * num) // (den * NS_PER_S))  # smallest n with target_ns(n) >= start
        if ids[0] != first:
            self.r.fail("segment_mapping", f"first set_id {ids[0]} != first tick of the segment {first}", s.name)

    # ------------------------------------------------------------ frames.csv
    def _load_frames(self, s: Segment, listed: Dict[str, Dict[str, Any]]) -> None:
        self.r.ran("frames_sets")
        path = os.path.join(s.path, "frames.csv")
        if not os.path.isfile(path):
            return
        header, rows = _read_csv(path)
        if header != FRAMES_COLUMNS:
            self.r.fail("frames_sets", f"frames.csv header {header} != contract {FRAMES_COLUMNS}", s.name)
            if any(c not in header for c in FRAMES_COLUMNS):
                return
        e = listed.get("frames.csv")
        if e and e["count"] != len(rows):
            self.r.fail("files", f"frames.csv count {e['count']} != rows {len(rows)}", s.name)
        for i, r in enumerate(rows, start=2):
            try:
                c = _int_or_none(r["channel"])
                for k in ("set_id", "source_epoch", "source_seq", "publish_ns", "output_pts",
                          "byte_offset", "byte_size"):
                    if _int_or_none(r[k]) is None:
                        raise ValueError(f"{k} empty")
                _int_or_none(r["source_pts"])
                if not re.fullmatch(r"\d+/\d+", (r["timebase"] or "").strip()):
                    raise ValueError(f"timebase {r['timebase']!r} is not a ratio")
                if (r["flags"] or "").strip() not in ("", "keyframe"):
                    raise ValueError(f"flags {r['flags']!r} not in ('', 'keyframe')")
            except ValueError as exc:
                self.r.fail("frames_sets", f"frames.csv line {i}: {exc}", s.name)
                continue
            if c is None or not 0 <= c < s.channels:
                self.r.fail("frames_sets", f"frames.csv line {i}: channel {c} out of range", s.name)
                continue
            s.frames.setdefault(c, []).append(r)

        pub = {row.set_id: row.publish for row in s.sets}
        for c in range(s.channels):
            rows_c = s.frames.get(c, [])
            ids = [int(r["set_id"]) for r in rows_c]
            expected = s.expected_ticks(c)
            if ids != expected:
                self.r.fail("frames_sets", f"frames.csv set_ids ({len(ids)}) != sets.csv accepted column "
                            f"({len(expected)}): first difference at index "
                            f"{next((k for k, (a, b) in enumerate(zip(ids, expected)) if a != b), min(len(ids), len(expected)))}",
                            s.name, c)
            prev_key = None
            for r in rows_c:
                sid = int(r["set_id"])
                key = (int(r["source_epoch"]), int(r["source_seq"]))
                if prev_key is not None and key <= prev_key:
                    self.r.fail("frames_sets", f"set {sid}: (source_epoch, source_seq) {key} duplicate or "
                                f"regressing after {prev_key}", s.name, c)
                prev_key = key
                if int(r["output_pts"]) != sid:
                    self.r.fail("frames_sets", f"set {sid}: output_pts {r['output_pts']} != tick", s.name, c)
                p = pub.get(sid)
                if p is not None and c < len(p) and p[c] != int(r["publish_ns"]):
                    self.r.fail("frames_sets", f"set {sid}: frames publish_ns {r['publish_ns']} != sets.csv "
                                f"ch{c}_publish_ns {p[c]}", s.name, c)
            fname = f"channel_{c}{'.yuv' if self.o.raw_mode else '.h264'}"
            e = listed.get(fname)
            if e and e["count"] != len(rows_c):
                self.r.fail("files", f"{fname} count {e['count']} != frames.csv rows {len(rows_c)}", s.name, c)
        if s.video_empty and any(s.frames.values()):
            self.r.fail("frames_sets", "video_empty segment has frames.csv rows", s.name)
        if s.video_empty and s.accepted_ids:
            self.r.fail("frames_sets", "video_empty segment has accepted sets", s.name)
        if not s.video_empty and not s.accepted_ids:
            self.r.fail("frames_sets", "segment without accepted sets must be video_empty", s.name)

    # ------------------------------------------------------------ channels
    def _channel_job(self, s: Segment, c: int) -> Dict[str, Any]:
        """Run every per-file check; returns findings (executed in a thread)."""
        out: Dict[str, Any] = {"fail": [], "warn": [], "skip": [], "barcodes": None, "info": {}}
        rows = s.frames.get(c, [])
        m = s.manifest
        if self.o.raw_mode:
            path = os.path.join(s.path, f"channel_{c}.yuv")
            fb = m["width"] * m["height"] * 3 // 2
            size = os.path.getsize(path)
            exp = 0
            for i, r in enumerate(rows):
                off, sz = int(r["byte_offset"]), int(r["byte_size"])
                if off != exp or sz != fb:
                    out["fail"].append(("frames_index", f"row {i}: [{off},+{sz}) != [{exp},+{fb})"))
                    break
                exp += sz
            if exp != size:
                out["fail"].append(("frames_index", f"index ends at {exp}, file size {size}"))
            decode_kwargs = {"input_format": "rawvideo", "width": m["width"], "height": m["height"]}
        else:
            path = os.path.join(s.path, f"channel_{c}.h264")
            res = h264_inspect.inspect_file(path, index_rows=rows)
            out["info"]["annexb"] = {k: v for k, v in res.summary().items() if k not in ("errors", "warnings")}
            for e in res.errors:
                chk = "frames_index" if e.code.startswith("index_") else "annexb"
                out["fail"].append((chk, f"{e.code}: {e.message}"))
            for w in res.warnings:
                out["warn"].append(("annexb", f"{w.code}: {w.message}"))
            rc, so, se = _run([self.ffprobe, "-v", "error", "-f", "h264", "-select_streams", "v:0",
                               "-count_frames", "-show_entries",
                               "stream=codec_name,width,height,pix_fmt,nb_read_frames", "-of", "json", path],
                              self.o.tool_timeout)
            try:
                st = json.loads(so.decode("utf-8", "replace") or "{}").get("streams", [{}])[0]
            except (ValueError, IndexError, AttributeError):
                st = {}
            out["info"]["ffprobe"] = {"rc": rc, **st}
            if rc != 0:
                out["fail"].append(("ffprobe", f"ffprobe exit {rc}: {_first_lines(se)}"))
            if se.strip():
                out["fail"].append(("ffprobe", f"ffprobe stderr not empty: {_first_lines(se)}"))
            expect = {"codec_name": "h264", "width": m["width"], "height": m["height"], "pix_fmt": "yuv420p"}
            for k, v in expect.items():
                if st.get(k) != v:
                    out["fail"].append(("ffprobe", f"{k} {st.get(k)!r} != {v!r}"))
            try:
                nb = int(st.get("nb_read_frames"))
            except (TypeError, ValueError):
                nb = None
            if nb != len(rows):
                out["fail"].append(("ffprobe", f"nb_read_frames {st.get('nb_read_frames')!r} != frames.csv rows {len(rows)}"))
            rc, _so, se = _run([self.ffmpeg, "-nostdin", "-v", "error", "-xerror", "-err_detect", "explode",
                                "-f", "h264", "-i", path, "-map", "0:v:0", "-f", "null", "-"], self.o.tool_timeout)
            out["info"]["strict_decode_rc"] = rc
            if rc != 0 or se.strip():
                out["fail"].append(("strict_decode", f"ffmpeg strict decode exit {rc}: {_first_lines(se)}"))
            decode_kwargs = {"input_format": "h264", "width": m["width"], "height": m["height"]}
        if self.o.no_barcode:
            out["skip"].append(("barcode", "--no-barcode"))
            return out
        try:
            bc.layout_for(m["width"], m["height"])
        except ValueError as exc:
            out["skip"].append(("barcode", f"frame too small for the barcode: {exc}"))
            return out
        try:
            out["barcodes"] = bc.decode_video(path, ffmpeg=self.ffmpeg, **decode_kwargs)
        except RuntimeError as exc:
            out["fail"].append(("barcode", f"barcode decode failed: {exc}"))
        return out

    def _check_barcodes(self, s: Segment, c: int, codes: List[bc.Barcode]) -> None:
        rows = s.frames.get(c, [])
        st = self.barcode_stats
        st["frames"] += len(codes)
        if len(codes) != len(rows):
            self.r.fail("barcode", f"decoded {len(codes)} frame(s) != frames.csv rows {len(rows)}", s.name, c)
        for code, r in zip(codes, rows):
            sid = int(r["set_id"])
            if code.status == bc.STATUS_CRC:
                st["crc_error"] += 1
                self.r.fail("barcode_crc", f"set {sid}: barcode CRC error", s.name, c)
                continue
            if code.status in bc.UNREADABLE:
                st["unreadable"] += 1
                self.r.fail("barcode_unreadable", f"set {sid}: barcode unreadable ({code.status})", s.name, c)
                continue
            bad = False
            if code.channel != c:
                bad = True
                self.r.fail("barcode", f"set {sid}: decoded channel {code.channel} in channel_{c} file", s.name, c)
            if code.seq != int(r["source_seq"]):
                bad = True
                self.r.fail("barcode", f"set {sid}: decoded source_seq {code.seq} != frames.csv "
                            f"{r['source_seq']}", s.name, c)
            if self.gt is not None:
                exp = self._gt_expected(s, c, sid, r)
                if exp is None:
                    bad = True
                    self.r.fail("ground_truth", f"set {sid}: no ground-truth row for this tick", s.name, c)
                elif code.hex != exp:
                    bad = True
                    self.r.fail("ground_truth", f"set {sid}: decoded {code.hex} != ground truth {exp}", s.name, c)
            if bad:
                st["mismatch"] += 1
            else:
                st["ok"] += 1

    def _gt_expected(self, s: Segment, c: int, sid: int, row: Dict[str, str]) -> Optional[str]:
        """Ground-truth barcode for tick ``sid``: source frame ``sid`` (mod length with --gt-wrap)."""
        assert self.gt is not None
        lst = self.gt.get(c)
        if not lst:
            return None
        n = len(lst)
        idx = sid % n if self.o.gt_wrap else sid
        if idx >= n:
            return None
        seq, _ep, hx = lst[idx]
        exp_epoch = sid // n if self.o.gt_wrap else None
        if int(row["source_seq"]) != seq:
            self.r.fail("ground_truth", f"set {sid}: frames.csv source_seq {row['source_seq']} != ground-truth "
                        f"source_seq {seq} for this tick", s.name, c)
        if exp_epoch is not None and int(row["source_epoch"]) != exp_epoch:
            self.r.fail("ground_truth", f"set {sid}: frames.csv source_epoch {row['source_epoch']} != loop "
                        f"epoch {exp_epoch}", s.name, c)
        return hx

    # -------------------------------------------------------------- sensors
    def _load_sensors(self, s: Segment, listed: Dict[str, Dict[str, Any]]) -> None:
        self.r.ran("sensors")
        path = os.path.join(s.path, "sensors.csv")
        if not os.path.isfile(path):
            return
        header, rows = _read_csv(path)
        if header != SENSORS_COLUMNS:
            self.r.fail("sensors", f"sensors.csv header {header} != contract {SENSORS_COLUMNS}", s.name)
        e = listed.get("sensors.csv")
        if e and e["count"] != len(rows):
            self.r.fail("files", f"sensors.csv count {e['count']} != rows {len(rows)}", s.name)
        cnt = s.manifest.get("counts", {}).get("sensor_samples")
        if cnt is not None and cnt != len(rows):
            self.r.fail("sensors", f"counts.sensor_samples {cnt} != sensors.csv rows {len(rows)}", s.name)
        for v in (r.get("valid", "") for r in rows):
            if (v or "").strip() not in ("0", "1"):
                self.r.fail("sensors", f"valid flag {v!r} is not 1/0", s.name)
                break
        rep = js.load_samples(path)
        for b in rep.bad_rows:
            self.r.fail("sensors", f"sensors.csv line {b['line']}: {b['reason']}", s.name)
        prev = None
        for smp in rep.samples:
            if not s.start_ns <= smp.sample_ns < s.end_ns:
                self.r.fail("sensors", f"sample {smp.sample_id} at {smp.sample_ns} ns outside "
                            f"[{s.start_ns},{s.end_ns})", s.name)
            if prev is not None and smp.sample_ns < prev:
                self.r.fail("sensors", f"sample {smp.sample_id}: sample_ns regresses", s.name)
            prev = smp.sample_ns
        s.sensors = rep.samples

    # ------------------------------------------------------------------ run
    def verify(self) -> Report:
        segs = self._discover()
        if self.r.blocked:
            return self.r
        if not self._resolve_tools():
            return self.r
        if self.o.ground_truth:
            try:
                self.gt = bc.load_ground_truth(self.o.ground_truth)
                self.r.ran("ground_truth")
            except (OSError, ValueError) as exc:
                self.r.blocked.append(f"ground truth unusable: {exc}")
                return self.r
        else:
            self.r.skip("ground_truth", "no --ground-truth given")

        jobs: List[Tuple[Segment, int]] = []
        for s in segs:
            self._check_manifest(s)
            if not s.usable:
                continue
            self._load_sets(s)
            self._recompute_sets(s)
            listed = self._check_files(s)
            self._check_accounting(s, listed)
            self._check_mapping(s)
            self._load_frames(s, listed)
            self._load_sensors(s, listed)
            if not s.video_empty:
                ext = ".yuv" if self.o.raw_mode else ".h264"
                for c in range(s.channels):
                    if os.path.isfile(os.path.join(s.path, f"channel_{c}{ext}")):
                        jobs.append((s, c))

        for name in ("annexb", "frames_index", "ffprobe", "strict_decode", "barcode",
                     "barcode_crc", "barcode_unreadable"):
            if self.o.raw_mode and name in ("annexb", "ffprobe", "strict_decode"):
                self.r.skip(name, "raw mode")
            else:
                self.r.ran(name)
        with ThreadPoolExecutor(max_workers=max(1, self.o.jobs)) as ex:
            results = list(ex.map(lambda sc: self._channel_job(*sc), jobs))
        info: Dict[Tuple[str, int], Dict[str, Any]] = {}
        for (s, c), res in zip(jobs, results):
            for chk, msg in res["fail"]:
                self.r.fail(chk, msg, s.name, c)
            for chk, msg in res["warn"]:
                self.r.warning(chk, msg, s.name, c)
            for chk, msg in res["skip"]:
                self.r.skip(chk, msg)
            if res["barcodes"] is not None:
                self._check_barcodes(s, c, res["barcodes"])
            info[(s.name, c)] = res["info"]

        usable = [s for s in segs if s.usable]
        self._run_level(usable)
        for s in segs:
            s.summary = {
                "name": s.name, "segment_id": s.seg_id, "video_empty": s.video_empty,
                "range_ns": [s.start_ns, s.end_ns], "sets": s.derived,
                "frames_per_channel": {str(c): len(s.frames.get(c, [])) for c in range(s.channels)},
                "sensor_samples": len(s.sensors),
                "channels": {str(c): info.get((s.name, c), {}) for c in range(s.channels)},
            }
            self.r.segments.append(s.summary)
        return self.r

    def _run_level(self, segs: List[Segment]) -> None:
        self.r.ran("run_consistency")
        if not segs:
            return
        first = segs[0]
        for s in segs[1:]:
            if s.preserve != first.preserve:
                self.r.fail("run_consistency", f"drop_policy differs from {first.name}", s.name)
            for key in ("run_id", "T0_utc", "fps_ratio", "width", "height", "channels"):
                if s.manifest.get(key) != first.manifest.get(key):
                    self.r.fail("run_consistency", f"manifest {key} differs from {first.name}", s.name)
        base = os.path.basename(self.run_dir.rstrip("/\\"))
        if base.startswith("run_") and first.manifest.get("run_id") != base[len("run_"):]:
            self.r.fail("run_consistency", f"run_id {first.manifest.get('run_id')!r} != directory {base!r}")
        if first.manifest.get("run_id", "").startswith("run_"):
            self.r.fail("run_consistency", "run_id must omit the run_ prefix")

        # Segment clock: D from --segment-sec, else from a segment with id > 0, else segment 0.
        d_ns: Optional[int] = None
        if self.o.segment_sec:
            d_ns = self.o.segment_sec * NS_PER_S
        else:
            for s in segs:
                if s.seg_id > 0:
                    d_ns = s.start_ns // s.seg_id
                    break
            if d_ns is None:
                d_ns = first.end_ns - first.start_ns
        clock = js.SegmentClock(d_ns) if d_ns and d_ns > 0 else None
        self.r.ran("segment_mapping")
        for i, s in enumerate(segs):
            if clock is None:
                break
            if (s.start_ns, s.end_ns) != clock.bounds(s.seg_id) and \
                    not (i == len(segs) - 1 and s.start_ns == clock.bounds(s.seg_id)[0]
                         and s.end_ns <= clock.bounds(s.seg_id)[1]):
                self.r.fail("segment_mapping", f"segment_range [{s.start_ns},{s.end_ns}) != "
                            f"[{s.seg_id}*D,({s.seg_id}+1)*D) with D={d_ns}", s.name)
            for row in s.sets:
                if clock.segment_of(row.target_ns) != s.seg_id:
                    self.r.fail("segment_mapping", f"set {row.set_id}: target maps to segment "
                                f"{clock.segment_of(row.target_ns)}", s.name)
        for a, b in zip(segs, segs[1:]):
            if b.seg_id != a.seg_id + 1:
                self.r.fail("segment_mapping", f"segment id gap {a.seg_id} -> {b.seg_id}", b.name)
            if a.end_ns != b.start_ns:
                self.r.fail("segment_mapping", f"range gap/overlap {a.end_ns} -> {b.start_ns}", b.name)
            if a.sets and b.sets and b.sets[0].set_id != a.sets[-1].set_id + 1:
                self.r.fail("segment_mapping", f"tick gap {a.sets[-1].set_id} -> {b.sets[0].set_id}", b.name)
        if segs[0].seg_id == 0 and segs[0].sets and segs[0].sets[0].set_id != 0:
            self.r.fail("segment_mapping", "first tick of segment 0 is not 0", segs[0].name)
        ids = [smp.sample_id for s in segs for smp in s.sensors]
        if any(b <= a for a, b in zip(ids, ids[1:])):
            self.r.fail("sensors", "sample_id not strictly increasing across the run")

        # Sensor join (independent implementation in join_sensors.py).
        self.r.ran("sensor_join")
        samples = [smp for s in segs for smp in s.sensors]
        targets = [(r.set_id, r.target_ns) for s in segs for r in s.sets if r.verdict == "accepted"]
        joiner = js.SensorJoiner(samples, clock, self.o.sensor_max_age_ns, 1)
        joined = joiner.join([t for _i, t in targets], [i for i, _t in targets])
        for jr in joined:
            if jr.sample is not None and jr.sample.sample_ns > jr.target_ns:
                self.r.fail("sensor_join", f"set {jr.set_id}: future sample selected")
        join_summary = js.summarize(joined, clock)

        # Totals and soft checks.
        tot = {k: 0 for k in ("expected_sets", "accepted_sets", "sync_passed", "dropped_sets",
                              "timeout", "missing", "offset", "overload")}
        written = 0
        for s in segs:
            for k in tot:
                tot[k] += s.derived.get(k, 0)
            written += int(s.manifest.get("counts", {}).get("written_sets", 0) or 0)
        frames_ch = {c: sum(len(s.frames.get(c, [])) for s in segs) for c in range(first.channels)}
        verified = sum(frames_ch.values())
        if verified == 0:
            self.r.fail("zero_frames", "run contains zero verified frames")
        else:
            self.r.ran("zero_frames")
        rate = (tot["sync_passed"] / tot["expected_sets"]) if tot["expected_sets"] else 0.0
        self.r.ran("soft_sync_rate")
        if rate < self.o.soft_sync_rate:
            self.r.warning("soft_sync_rate", f"sync_success_rate {rate:.4f} < {self.o.soft_sync_rate}")
        self.r.ran("soft_fps_ratio")
        ratios = {c: (n / tot["expected_sets"] if tot["expected_sets"] else 0.0) for c, n in frames_ch.items()}
        for c, ratio in ratios.items():
            if ratio < self.o.soft_fps_ratio:
                self.r.warning("soft_fps_ratio", f"written/expected {ratio:.4f} < {self.o.soft_fps_ratio}", None, c)
        self.r.totals = {
            **tot, "written_sets": written, "dropped": {k: tot[k] for k in REASONS},
            "sync_success_rate": rate, "segments": len(segs), "segment_duration_ns": d_ns,
            "frames_per_channel": {str(c): n for c, n in frames_ch.items()},
            "written_expected_ratio": {str(c): r for c, r in ratios.items()},
            "barcode": dict(self.barcode_stats), "sensor_join": join_summary,
        }


def verify(run_dir: str, **kwargs: Any) -> Dict[str, Any]:
    """Library entry point; keyword arguments map to :class:`Options` fields."""
    return RunVerifier(run_dir, Options(**kwargs)).verify().to_dict()


def _print_human(d: Dict[str, Any]) -> None:
    print(f"verify_run: {d['status']} ({d['run_dir']})")
    for b in d["blocked"]:
        print(f"  BLOCKED {b}")
    for name, c in sorted(d["checks"].items()):
        extra = f" ({c.get('reason')})" if c.get("reason") else ""
        print(f"  {c['status']:<5} {name}{extra}")
    for h in d["hard_failures"][:40]:
        loc = "/".join(str(x) for x in (h["segment"], None if h["channel"] is None else f"ch{h['channel']}") if x)
        print(f"  FAIL  [{h['check']}] {loc}: {h['message']}")
    for w in d["warnings"][:20]:
        print(f"  WARN  [{w['check']}] {w['message']}")
    t = d.get("totals") or {}
    if t:
        print(f"  totals: expected {t.get('expected_sets')} accepted {t.get('accepted_sets')} "
              f"written {t.get('written_sets')} dropped {t.get('dropped')} "
              f"rate {t.get('sync_success_rate', 0):.4f} barcode {t.get('barcode')}")


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Independently verify a recorder run directory.")
    ap.add_argument("run_dir")
    ap.add_argument("--ground-truth", help="ground_truth.csv (channel,source_seq,epoch,barcode_hex)")
    ap.add_argument("--gt-wrap", action="store_true", help="looped sources: tick n uses frame n mod length")
    ap.add_argument("--soft-sync-rate", type=float, default=0.95)
    ap.add_argument("--soft-fps-ratio", type=float, default=0.95)
    ap.add_argument("--expected-width", type=int, default=1920)
    ap.add_argument("--expected-height", type=int, default=1080)
    ap.add_argument("--raw-mode", action="store_true", help="channel files are raw I420 .yuv")
    ap.add_argument("--no-barcode", action="store_true", help="skip pixel barcode checks (reported as SKIP)")
    ap.add_argument("--allow-incomplete", action="store_true", help=".part segments are WARN instead of FAIL")
    ap.add_argument("--segment-sec", type=int, help="expected segment duration (default: from manifests)")
    ap.add_argument("--sensor-max-age-ns", type=int, default=None)
    ap.add_argument("--jobs", type=int, default=min(4, os.cpu_count() or 1))
    ap.add_argument("--json-out", help="write the JSON report to this file")
    ap.add_argument("--json", action="store_true", help="print the JSON report instead of a summary")
    args = ap.parse_args(argv)

    report = verify(args.run_dir, ground_truth=args.ground_truth, soft_sync_rate=args.soft_sync_rate,
                    soft_fps_ratio=args.soft_fps_ratio, expected_width=args.expected_width,
                    expected_height=args.expected_height, raw_mode=args.raw_mode,
                    allow_incomplete=args.allow_incomplete, no_barcode=args.no_barcode,
                    gt_wrap=args.gt_wrap, segment_sec=args.segment_sec,
                    sensor_max_age_ns=args.sensor_max_age_ns, jobs=args.jobs)
    if args.json_out:
        tmp = args.json_out + ".tmp"
        with open(tmp, "w", encoding="utf-8", newline="\n") as fh:
            json.dump(report, fh, indent=2, sort_keys=True)
            fh.write("\n")
        os.replace(tmp, args.json_out)
    if args.json:
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        _print_human(report)
    return int(report["exit_code"])


if __name__ == "__main__":
    sys.exit(main())
