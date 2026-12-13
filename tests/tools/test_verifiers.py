#!/usr/bin/env python3
"""Self-regression tests for the independent verifiers (INTEGRATED_DESIGN.md §6.2/§6.3).

Real FFmpeg/libx264 builds a contract-shaped run directory (docs/CONTRACTS.md
"Disk schema"), then counterexamples are derived from it and must be rejected.

Run with only the standard library::

    python -m unittest tests/tools/test_verifiers.py -v

Requires ``ffmpeg``/``ffprobe`` with libx264 on PATH (or FFMPEG/FFPROBE env vars,
or the default Windows install path); the FFmpeg-backed cases are skipped with a
reason otherwise.
"""

from __future__ import annotations

import contextlib
import csv
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from typing import Dict, List, Optional, Sequence, Tuple

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOLS = os.path.join(ROOT, "tools")
sys.path.insert(0, TOOLS)

import barcode_codec as bc  # noqa: E402
import gen_barcode_samples as gen  # noqa: E402
import h264_inspect  # noqa: E402
import join_sensors as js  # noqa: E402
import verify_run  # noqa: E402

FFMPEG = bc.find_tool("ffmpeg")
FFPROBE = bc.find_tool("ffprobe")


def _has_libx264() -> bool:
    if not FFMPEG:
        return False
    p = subprocess.run([FFMPEG, "-hide_banner", "-encoders"], stdout=subprocess.PIPE,
                       stderr=subprocess.DEVNULL, check=False)
    return b"libx264" in p.stdout


HAVE_FFMPEG = bool(FFMPEG and FFPROBE and _has_libx264())
NEED_FFMPEG = unittest.skipUnless(HAVE_FFMPEG, "ffmpeg/ffprobe with libx264 not available")

# Fixture geometry: 4 channels, 320x240 (16 px barcode cells), 25 fps, D = 1 s.
W, H, N_CH = 320, 240, 4
FPS = (25, 1)
D_NS = 1_000_000_000
TICKS = 60                       # seg0 [0,25), seg1 [25,50) all missing, seg2 [50,60) short
X264_PARAMS = "aud=1:slices=4:repeat-headers=1:bframes=0:keyint=10:min-keyint=10:scenecut=0:threads=1"
HALF_PERIOD = FPS[1] * 1_000_000_000 // (2 * FPS[0])


def target(n: int) -> int:
    return js.target_ns(n, *FPS)


def plan_sets() -> List[Dict[str, object]]:
    """Deterministic SetRecord plan covering every verdict and the ±1 ns offset boundary."""
    plan = []
    for n in range(TICKS):
        t = target(n)
        offset = (n % 5) * 100_000
        verdict, reason, mask, late = "accepted", "", 0, False
        if n == 3:
            verdict, reason, offset = "dropped", "offset", 2_000_001
        elif n == 5:
            offset = 2_000_000          # passes (boundary inclusive)
        elif n == 6:
            offset = 1_999_999
        elif n == 7:
            verdict, reason, mask = "dropped", "missing", 0b0100
        elif n == 11:
            verdict, reason, late = "dropped", "timeout", True
        elif n == 15:
            verdict, reason = "dropped", "overload"
        elif 25 <= n < 50:
            verdict, reason, mask = "dropped", "missing", 0b0001
        elif n == 50:
            verdict, reason, mask = "dropped", "missing", 0b1000
        base = t + 50_000
        pub: List[Optional[int]] = []
        for c in range(N_CH):
            if (mask >> c) & 1:
                pub.append(None)
            else:
                pub.append(base + (offset * c) // (N_CH - 1))
        if late:
            pub[1] = t + HALF_PERIOD + 1
        present = [p for p in pub if p is not None]
        complete = mask == 0
        plan.append({
            "set_id": n, "target_ns": t, "publish": pub, "mask": mask,
            "offset_ns": (max(present) - min(present)) if complete else None,
            "lateness_ns": (max(present) - t) if present else None,
            "verdict": verdict, "reason": reason,
        })
    return plan


def encode_annexb(frames: Sequence[bytes], path: str) -> None:
    cmd = [FFMPEG, "-nostdin", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "yuv420p",
           "-s", f"{W}x{H}", "-r", f"{FPS[0]}/{FPS[1]}", "-i", "-", "-map", "0:v:0",
           "-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p",
           "-x264-params", X264_PARAMS, "-f", "h264", path]
    p = subprocess.run(cmd, input=b"".join(frames), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       check=False)
    if p.returncode != 0:
        raise RuntimeError(p.stderr.decode("utf-8", "replace"))


def ffprobe_packets(path: str) -> List[Tuple[int, int, bool]]:
    """(pos, size, keyframe) per packet from FFmpeg's own h264 parser (independent index)."""
    p = subprocess.run([FFPROBE, "-v", "error", "-f", "h264", "-show_entries", "packet=pos,size,flags",
                        "-of", "json", path], stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
    pk = json.loads(p.stdout.decode("utf-8"))["packets"]
    return [(int(x["pos"]), int(x["size"]), x["flags"].startswith("K")) for x in pk]


def read_bytes(path: str) -> bytes:
    with open(path, "rb") as fh:
        return fh.read()


def write_bytes(path: str, data: bytes) -> None:
    with open(path, "wb") as fh:
        fh.write(data)


def read_json(path: str) -> Dict[str, object]:
    with open(path, encoding="utf-8") as fh:
        return json.load(fh)


def _write_csv(path: str, header: Sequence[str], rows: Sequence[Sequence[object]]) -> None:
    with open(path, "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh, lineterminator="\n")
        w.writerow(header)
        for r in rows:
            w.writerow(["" if v is None else v for v in r])


def _read_csv(path: str) -> Tuple[List[str], List[Dict[str, str]]]:
    with open(path, newline="", encoding="utf-8") as fh:
        rd = csv.DictReader(fh)
        rows = list(rd)
        return list(rd.fieldnames or []), rows


def _rewrite_csv(path: str, header: List[str], rows: List[Dict[str, str]]) -> None:
    with open(path, "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=header, lineterminator="\n")
        w.writeheader()
        w.writerows(rows)


def refresh_manifest(seg_dir: str) -> None:
    """Recompute files[].bytes/count after a mutation (so only the targeted defect remains)."""
    mpath = os.path.join(seg_dir, "manifest.json")
    with open(mpath, encoding="utf-8") as fh:
        m = json.load(fh)
    _h, frames = _read_csv(os.path.join(seg_dir, "frames.csv"))
    for e in m["files"]:
        e["bytes"] = os.path.getsize(os.path.join(seg_dir, e["path"]))
        if e["path"].startswith("channel_"):
            c = int(e["path"].split("_")[1].split(".")[0])
            e["count"] = sum(1 for r in frames if int(r["channel"]) == c)
        else:
            _h2, rows = _read_csv(os.path.join(seg_dir, e["path"]))
            e["count"] = len(rows)
    with open(mpath, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(m, fh, indent=2)


def reindex_channel(seg_dir: str, c: int) -> None:
    """Rewrite channel c's frames.csv byte ranges from the (mutated) bitstream's AUs."""
    data = read_bytes(os.path.join(seg_dir, f"channel_{c}.h264"))
    aus = h264_inspect.split_access_units(data, h264_inspect.parse_nals(data))
    header, rows = _read_csv(os.path.join(seg_dir, "frames.csv"))
    mine = [r for r in rows if int(r["channel"]) == c]
    for r, au in zip(mine, aus):
        r["byte_offset"], r["byte_size"] = str(au.offset), str(au.size)
        r["flags"] = "keyframe" if au.keyframe else ""
    if len(aus) < len(mine):
        drop = {id(r) for r in mine[len(aus):]}
        rows = [r for r in rows if id(r) not in drop]
    _rewrite_csv(os.path.join(seg_dir, "frames.csv"), header, rows)
    refresh_manifest(seg_dir)


def build_run(root: str, content_shift: int = 0) -> Tuple[str, str]:
    """Build ``root/run_test01`` + ``root/ground_truth.csv``; returns their paths.

    ``content_shift`` stamps source frame ``n + shift`` at tick ``n`` on every
    channel and records it consistently in frames.csv (the "all channels slipped
    by one frame" defect, invisible to cross-channel comparison).
    """
    run_dir = os.path.join(root, "run_test01")
    os.makedirs(run_dir)
    plan = plan_sets()
    sources = [gen.FrameSource("H" if c >= 2 else "L", c, W, H, seed=7) for c in range(N_CH)]
    gt_path = os.path.join(root, "ground_truth.csv")
    bc.write_ground_truth(gt_path, [(c, s, 0) for c in range(N_CH) for s in range(TICKS + 2)])

    segments = [(0, 0, 25, D_NS), (1, 25, 50, 2 * D_NS), (2, 50, 60, target(60))]
    sample_id = 0
    for seg_id, first, last, end_ns in segments:
        seg = os.path.join(run_dir, f"segment_{seg_id:03d}")
        os.makedirs(seg)
        start_ns = seg_id * D_NS
        rows = plan[first:last]
        accepted = [r for r in rows if r["verdict"] == "accepted"]
        frames_rows: List[List[object]] = []
        files = []
        if accepted:
            for c in range(N_CH):
                path = os.path.join(seg, f"channel_{c}.h264")
                encode_annexb([sources[c].frame(int(r["set_id"]) + content_shift) for r in accepted], path)
                packets = ffprobe_packets(path)
                assert len(packets) == len(accepted), (len(packets), len(accepted))
                for r, (pos, size, key) in zip(accepted, packets):
                    n = int(r["set_id"])
                    frames_rows.append([c, n, 0, n + content_shift, n + content_shift, f"{FPS[1]}/{FPS[0]}",
                                        r["publish"][c], n, "keyframe" if key else "", pos, size])
                files.append({"path": f"channel_{c}.h264", "bytes": os.path.getsize(path),
                              "count": len(accepted)})
        frames_rows.sort(key=lambda x: (x[1], x[0]))
        _write_csv(os.path.join(seg, "frames.csv"), verify_run.FRAMES_COLUMNS, frames_rows)

        set_rows = []
        for r in rows:
            row: List[object] = [r["set_id"], r["target_ns"]]
            for c in range(N_CH):
                p = r["publish"][c]
                row += ["", None if p is None else int(r["target_ns"]) - 5_000_000, p, ""]
            row += [r["mask"], r["offset_ns"], r["lateness_ns"], r["verdict"], r["reason"]]
            set_rows.append(row)
        _write_csv(os.path.join(seg, "sets.csv"), verify_run.sets_columns(N_CH), set_rows)

        # Sensors: 10 Hz from 150 ms (ticks 0..3 have no sample yet), boundary samples
        # at D-1 / D / D+1; segment 2's first sample is at 2.05 s, so ticks 51 (2.04 s)
        # and earlier must look back to segment 1's last sample (1.95 s).
        times = list(range(150_000_000, 3 * D_NS, 100_000_000)) + [D_NS - 1, D_NS, D_NS + 1]
        times = sorted(t for t in set(times) if start_ns <= t < end_ns)
        sens_rows = []
        for t in times:
            valid = 0 if t == 450_000_000 else 1
            vals = ["", "", ""] if not valid else [f"{22 + t / 1e10:.3f}", "45.00", "9.8100"]
            sens_rows.append([sample_id, t, *vals, valid])
            sample_id += 1
        _write_csv(os.path.join(seg, "sensors.csv"), verify_run.SENSORS_COLUMNS, sens_rows)

        n_acc = len(accepted)
        files += [
            {"path": "frames.csv", "bytes": 0, "count": len(frames_rows)},
            {"path": "sets.csv", "bytes": 0, "count": len(set_rows)},
            {"path": "sensors.csv", "bytes": 0, "count": len(sens_rows)},
        ]
        manifest = {
            "schema_version": 1, "run_id": "test01", "T0_utc": "2026-12-12T00:00:00Z",
            "segment_id": seg_id, "segment_range": {"start_ns": start_ns, "end_ns": end_ns},
            "fps_ratio": {"num": FPS[0], "den": FPS[1]}, "width": W, "height": H, "channels": N_CH,
            "counts": {"expected_sets": len(rows), "accepted_sets": n_acc, "written_sets": n_acc,
                       "dropped_sets": len(rows) - n_acc, "sensor_samples": len(sens_rows)},
            "files": files, "video_empty": n_acc == 0, "complete": True,
        }
        with open(os.path.join(seg, "manifest.json"), "w", encoding="utf-8", newline="\n") as fh:
            json.dump(manifest, fh, indent=2)
        refresh_manifest(seg)
    return run_dir, gt_path


def run_verify(run_dir: str, gt: Optional[str], **kw) -> Dict[str, object]:
    opts = dict(ground_truth=gt, expected_width=W, expected_height=H, soft_sync_rate=0.0,
                soft_fps_ratio=0.0)
    opts.update(kw)
    return verify_run.verify(run_dir, **opts)


# --------------------------------------------------------------------------- #
# Pure-Python unit tests (no FFmpeg)
# --------------------------------------------------------------------------- #

class BarcodeCodecTest(unittest.TestCase):
    def test_contract_layout_and_crc(self) -> None:
        self.assertEqual(bc.layout_for(1920, 1080).cell, 32)
        self.assertEqual(bc.layout_for(1920, 1080).cells_per_row, 60)
        self.assertEqual(bc.layout_for(1920, 1080).band_height, 64)
        self.assertEqual(bc.layout_for(320, 240).cell, 16)
        self.assertEqual(bc.crc8(b"123456789"), 0xF4)   # CRC-8/SMBUS check value
        self.assertEqual(bc.payload_bits(0, 0, 0)[:8], [1, 0, 1, 1, 0, 0, 1, 0])  # 0xB2
        hx = bc.barcode_hex(3, 0x01020304, 9)
        self.assertEqual(hx[:12], "030102030409")
        self.assertEqual(len(hx), 14)

    def test_roundtrip_and_failure_classes(self) -> None:
        lay = bc.layout_for(320, 240)
        y = bytearray([128]) * (320 * 240)
        bc.stamp_y_plane(y, lay, 2, 4_000_000_000, 255)
        code = bc.decode_luma(bytes(y), lay)
        self.assertTrue(code.ok)
        self.assertEqual((code.channel, code.seq, code.epoch), (2, 4_000_000_000, 255))
        # Flip one payload cell (bit 20) -> CRC error, not "unreadable".
        x0, y0 = lay.cell_origin(20)
        flipped = bytearray(y)
        inverse = bc.Y_WHITE if y[y0 * 320 + x0] == bc.Y_BLACK else bc.Y_BLACK
        for yy in range(y0, y0 + lay.cell):
            flipped[yy * 320 + x0: yy * 320 + x0 + lay.cell] = bytes([inverse]) * lay.cell
        self.assertEqual(bc.decode_luma(bytes(flipped), lay).status, bc.STATUS_CRC)
        # Mid-grey cell -> ambiguous.
        grey = bytearray(y)
        for yy in range(y0, y0 + lay.cell):
            grey[yy * 320 + x0: yy * 320 + x0 + lay.cell] = bytes([128]) * lay.cell
        self.assertEqual(bc.decode_luma(bytes(grey), lay).status, bc.STATUS_AMBIGUOUS)
        # No barcode at all -> bad preamble.
        self.assertEqual(bc.decode_luma(bytes([16]) * (320 * 240), lay).status, bc.STATUS_PREAMBLE)


class H264InspectSyntheticTest(unittest.TestCase):
    @staticmethod
    def nal(t: int, ref: int = 3, body: bytes = b"\x88\x84") -> bytes:
        return bytes([(ref << 5) | t]) + body

    def test_mixed_start_codes_and_order(self) -> None:
        # 4-byte SPS/PPS/IDR, 3-byte P slice; first_mb_in_slice=0 is ue '1' -> 0x80.
        s4, s3 = b"\x00\x00\x00\x01", b"\x00\x00\x01"
        stream = (s4 + self.nal(7) + s4 + self.nal(8) + s4 + self.nal(5, body=b"\x88")
                  + s3 + self.nal(1, 2, b"\x9a"))
        r = h264_inspect.inspect_bytes(stream)
        self.assertEqual([n.sc_len for n in r.nals], [4, 4, 4, 3])
        self.assertEqual(len(r.access_units), 2)
        self.assertTrue(r.ok, [e.to_dict() for e in r.errors])
        bad = h264_inspect.inspect_bytes(s4 + self.nal(8) + s4 + self.nal(7) + s4 + self.nal(5, body=b"\x88"))
        self.assertIn("sps_pps_order", [e.code for e in bad.errors])
        forb = h264_inspect.inspect_bytes(s4 + self.nal(7) + s4 + self.nal(8) + s4 + bytes([0x80 | 0x65, 0x88]))
        self.assertIn("forbidden_zero_bit", [e.code for e in forb.errors])
        garbage = h264_inspect.inspect_bytes(b"\xff" + stream)
        self.assertIn("leading_garbage", [e.code for e in garbage.errors])

    def test_keyframe_flag_parsing(self) -> None:
        self.assertTrue(h264_inspect.parse_keyframe_flag("keyframe"))
        self.assertFalse(h264_inspect.parse_keyframe_flag(""))


class JoinSensorsTest(unittest.TestCase):
    """Counterexample 8: D-1/D/D+1 boundaries, cross-segment lookback, 30000/1001 ticks."""

    def test_half_open_boundaries(self) -> None:
        clock = js.SegmentClock(D_NS)
        self.assertEqual(clock.segment_of(D_NS - 1), 0)
        self.assertEqual(clock.segment_of(D_NS), 1)
        self.assertEqual(clock.segment_of(D_NS + 1), 1)
        self.assertEqual(clock.bounds(1), (D_NS, 2 * D_NS))

    def test_fractional_fps_tick_boundary(self) -> None:
        clock = js.SegmentClock(180 * 1_000_000_000)
        self.assertEqual(js.target_ns(5394, 30000, 1001), 179_979_800_000)
        self.assertEqual(clock.video_segment(5394, 30000, 1001), 0)
        self.assertEqual(clock.video_segment(5395, 30000, 1001), 1)
        self.assertEqual(js.target_ns(1, 30000, 1001), 33_366_666)          # floor, no drift
        self.assertEqual(js.target_ns(30000, 30000, 1001), 1001 * 1_000_000_000)
        self.assertEqual(js.parse_fps("30000/1001"), (30000, 1001))
        self.assertEqual(js.parse_fps({"num": 25, "den": 1}), (25, 1))

    def test_latest_past_sample_and_lookback(self) -> None:
        clock = js.SegmentClock(D_NS)
        samples = [js.SensorSample(0, 500_000_000), js.SensorSample(1, D_NS - 1),
                   js.SensorSample(2, D_NS + 1), js.SensorSample(3, D_NS + 2, valid=False),
                   js.SensorSample(4, 3 * D_NS + 5)]
        j = js.SensorJoiner(samples, clock, max_age_ns=None, max_lookback_segments=1)
        r = j.join([0, 499_999_999, D_NS - 1, D_NS, D_NS + 1, D_NS + 3, 2 * D_NS + 7, 3 * D_NS + 4])
        self.assertEqual(r[0].reason, js.REASON_NO_SAMPLE)          # initial no-sample -> null
        self.assertIsNone(r[0].sample)
        self.assertEqual(r[1].reason, js.REASON_NO_SAMPLE)          # 1 ns before the first sample
        self.assertEqual(r[2].sample.sample_id, 1)                  # sample exactly at target used
        self.assertEqual(r[3].sample.sample_id, 1)                  # tick at D uses D-1 (lookback)
        self.assertEqual(r[3].segment, 1)
        self.assertEqual(clock.segment_of(r[3].sample.sample_ns), 0)
        self.assertEqual(r[4].sample.sample_id, 2)                  # D+1 sample at D+1 target
        self.assertEqual(r[5].sample.sample_id, 2)                  # invalid sample 3 skipped
        self.assertEqual(r[6].sample.sample_id, 2)                  # segment 2 looks back to segment 1
        self.assertEqual(r[7].reason, js.REASON_BEYOND_LOOKBACK)    # seg 3 cannot reach seg 1
        for res in r:                                               # never a future sample
            if res.sample is not None:
                self.assertLessEqual(res.sample.sample_ns, res.target_ns)
        expired = js.SensorJoiner(samples, clock, max_age_ns=10).join_one(D_NS + 3 + 100)
        self.assertEqual(expired.reason, js.REASON_EXPIRED)
        self.assertIsNone(expired.sample)

    def test_malformed_sensor_fixture(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            gen.write_sensor_fixtures(d, 5.0, 1)
            exp = read_json(os.path.join(d, "sensor_malformed.expected.json"))
            rep = js.load_samples(os.path.join(d, "sensor_malformed.csv"))
            bad_lines = {b["line"] for b in rep.bad_rows}
            # every broken row except the (well-formed) range/regression ones is rejected by the parser
            parse_bad = {b["line"] for b in exp["bad_lines"]
                         if b["reason"] not in ("humidity_out_of_range", "timestamp_regression")}
            self.assertTrue(parse_bad <= bad_lines, (parse_bad, bad_lines))
            ns = [s.sample_ns for s in rep.samples]
            self.assertIn(exp["first_good_after_bad"]["sample_ns"], ns)
            self.assertEqual(len(js.load_samples(os.path.join(d, "sensor_sample.csv")).samples), 50)
            with open(os.path.join(d, "sensor_sample.csv"), "rb") as fh:
                self.assertNotIn(b"\r\n", fh.read())


# --------------------------------------------------------------------------- #
# FFmpeg-backed run verification
# --------------------------------------------------------------------------- #

@NEED_FFMPEG
class VerifyRunTest(unittest.TestCase):
    tmp: str
    base_run: str
    gt: str

    @classmethod
    def setUpClass(cls) -> None:
        cls.tmp = tempfile.mkdtemp(prefix="sv verify ")   # space in path on purpose
        cls.base_run, cls.gt = build_run(os.path.join(cls.tmp, "base"))

    @classmethod
    def tearDownClass(cls) -> None:
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def copy_run(self, name: str) -> str:
        dst = os.path.join(self.tmp, name, "run_test01")
        shutil.copytree(self.base_run, dst)
        return dst

    def assertFailsWith(self, rep: Dict[str, object], *checks: str) -> None:
        self.assertEqual(rep["status"], "FAIL", json.dumps(rep["hard_failures"][:5], indent=1))
        self.assertEqual(rep["exit_code"], 1)
        for c in checks:
            self.assertIn(c, rep["failed_checks"], rep["failed_checks"])

    # ------------------------------------------------------------ positive
    def test_00_valid_multislice_aud_sei_run_passes(self) -> None:
        seg0 = os.path.join(self.base_run, "segment_000")
        res = h264_inspect.inspect_file(os.path.join(seg0, "channel_0.h264"),
                                        frames_csv=os.path.join(seg0, "frames.csv"), channel=0)
        self.assertTrue(res.ok, [e.to_dict() for e in res.errors])
        s = res.summary()
        self.assertGreaterEqual(s["max_slices_per_au"], 2, "fixture must be multi-slice")
        self.assertIn("AUD", s["nal_types"])
        self.assertIn("SEI", s["nal_types"])
        self.assertGreaterEqual(s["keyframes"], 2)
        rep = run_verify(self.base_run, self.gt)
        self.assertEqual(rep["status"], "PASS", json.dumps(rep["hard_failures"][:10], indent=1))
        t = rep["totals"]
        self.assertEqual(t["expected_sets"], TICKS)
        self.assertEqual(t["dropped"], {"timeout": 1, "missing": 27, "offset": 1, "overload": 1})
        self.assertEqual(t["accepted_sets"], TICKS - 30)
        self.assertEqual(t["barcode"]["ok"], (TICKS - 30) * N_CH)
        self.assertGreater(t["sensor_join"]["cross_segment_lookbacks"], 0)
        self.assertGreater(t["sensor_join"]["reasons"].get("no_sample", 0), 0)
        self.assertTrue(rep["segments"][1]["video_empty"])
        for name in ("annexb", "ffprobe", "strict_decode", "ground_truth", "sync_recompute", "accounting"):
            self.assertEqual(rep["checks"][name]["status"], "PASS", name)

    def test_01_soft_thresholds_warn_but_exit_zero_via_cli(self) -> None:
        out = os.path.join(self.tmp, "soft.json")
        p = subprocess.run([sys.executable, os.path.join(TOOLS, "verify_run.py"), self.base_run,
                            "--ground-truth", self.gt, "--expected-width", str(W),
                            "--expected-height", str(H), "--json-out", out],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
        self.assertEqual(p.returncode, 0, p.stdout.decode() + p.stderr.decode())
        rep = read_json(out)
        self.assertEqual(rep["status"], "WARN")
        self.assertEqual(rep["checks"]["soft_sync_rate"]["status"], "WARN")
        self.assertEqual(rep["hard_failures"], [])

    def test_02_wrong_expected_resolution_fails(self) -> None:
        rep = run_verify(self.base_run, self.gt, expected_width=1920, expected_height=1080)
        self.assertFailsWith(rep, "manifest")

    def test_03_preserved_tracks_require_matching_masks_and_manifest(self) -> None:
        seg = os.path.join(self.copy_run("preserved"), "segment_002")
        sets = os.path.join(seg, "sets.csv")
        header, rows = _read_csv(sets)
        for row in rows:
            if row["verdict"] == "accepted":
                row["missing_mask"] = "2"
                row["ch1_publish_ns"] = ""
            else:
                row["missing_mask"] = "15"
                for channel in range(N_CH):
                    row[f"ch{channel}_publish_ns"] = ""
        _rewrite_csv(sets, header, rows)
        frames = os.path.join(seg, "frames.csv")
        columns, index = _read_csv(frames)
        _rewrite_csv(frames, columns, [r for r in index if r["channel"] != "1"])
        os.remove(os.path.join(seg, "channel_1.h264"))
        path = os.path.join(seg, "manifest.json")
        manifest = read_json(path)
        manifest["files"] = [e for e in manifest["files"] if e["path"] != "channel_1.h264"]
        write_bytes(path, json.dumps(manifest).encode())
        refresh_manifest(seg)
        self.assertFailsWith(run_verify(seg, self.gt), "sync_recompute", "frames_sets", "files")
        manifest = read_json(path)
        manifest["drop_policy"] = "preserve"
        write_bytes(path, json.dumps(manifest).encode())
        rep = run_verify(seg, self.gt)
        self.assertEqual(rep["status"], "PASS", rep["hard_failures"])
        rows[-1]["missing_mask"] = "0"
        _rewrite_csv(sets, header, rows)
        refresh_manifest(seg)
        self.assertFailsWith(run_verify(seg, self.gt), "sync_recompute", "frames_sets", "files")

    # ------------------------------------------------------- counterexamples
    def test_10_sps_removed_rejected_even_though_ffprobe_exits_zero(self) -> None:
        run = self.copy_run("no_sps")
        seg = os.path.join(run, "segment_000")
        path = os.path.join(seg, "channel_0.h264")
        data = read_bytes(path)
        nals = h264_inspect.parse_nals(data)
        keep = []
        for i, n in enumerate(nals):
            end = nals[i + 1].start if i + 1 < len(nals) else len(data)
            if n.nal_type != h264_inspect.NAL_SPS:
                keep.append(data[n.start:end])
        write_bytes(path, b"".join(keep))
        reindex_channel(seg, 0)
        probe = subprocess.run([FFPROBE, "-v", "error", "-f", "h264", "-count_frames", "-show_entries",
                                "stream=nb_read_frames", "-of", "json", path],
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
        self.assertEqual(probe.returncode, 0, "premise: ffprobe exits 0 without SPS")
        res = h264_inspect.inspect_file(path)
        self.assertIn("missing_sps", [e.code for e in res.errors])
        self.assertFailsWith(run_verify(run, self.gt), "annexb", "ffprobe", "strict_decode")

    def test_11_first_frame_p_slice_rejected(self) -> None:
        run = self.copy_run("first_p")
        seg = os.path.join(run, "segment_000")
        path = os.path.join(seg, "channel_0.h264")
        data = read_bytes(path)
        nals = h264_inspect.parse_nals(data)
        first_p = next(i for i, n in enumerate(nals) if n.nal_type == 1)
        keep = []
        for i, n in enumerate(nals):
            end = nals[i + 1].start if i + 1 < len(nals) else len(data)
            if i < first_p and n.nal_type == h264_inspect.NAL_IDR:
                continue           # drop the IDR slices, keep AUD/SPS/PPS/SEI
            keep.append(data[n.start:end])
        write_bytes(path, b"".join(keep))
        reindex_channel(seg, 0)
        res = h264_inspect.inspect_file(path)
        self.assertIn("first_vcl_not_idr", [e.code for e in res.errors])
        self.assertFailsWith(run_verify(run, self.gt), "annexb")

    def test_12_last_access_unit_removed_rejected(self) -> None:
        run = self.copy_run("no_last_au")
        seg = os.path.join(run, "segment_002")
        path = os.path.join(seg, "channel_3.h264")
        data = read_bytes(path)
        aus = h264_inspect.split_access_units(data, h264_inspect.parse_nals(data))
        write_bytes(path, data[:aus[-1].offset])
        refresh_manifest(seg)       # manifest bytes follow the file; frames.csv still lists the AU
        self.assertTrue(h264_inspect.inspect_file(path).ok, "truncated stream itself is well-formed")
        self.assertFailsWith(run_verify(run, self.gt), "frames_index", "ffprobe")

    def test_13_tampered_byte_offset_rejected(self) -> None:
        run = self.copy_run("bad_offset")
        seg = os.path.join(run, "segment_000")
        header, rows = _read_csv(os.path.join(seg, "frames.csv"))
        target_row = [r for r in rows if r["channel"] == "1"][3]
        target_row["byte_offset"] = str(int(target_row["byte_offset"]) + 1)
        _rewrite_csv(os.path.join(seg, "frames.csv"), header, rows)
        refresh_manifest(seg)
        rep = run_verify(run, self.gt)
        self.assertFailsWith(rep, "frames_index")
        self.assertEqual(rep["failed_checks"], ["frames_index"])

    def test_14_all_channels_shifted_one_frame_rejected(self) -> None:
        root = os.path.join(self.tmp, "shifted")
        run, gt = build_run(root, content_shift=1)
        # Premise: channels agree with each other (cross-channel comparison passes).
        seg = os.path.join(run, "segment_000")
        decoded = [[b.seq for b in bc.decode_video(os.path.join(seg, f"channel_{c}.h264"),
                                                   input_format="h264", width=W, height=H)]
                   for c in range(N_CH)]
        self.assertTrue(all(d == decoded[0] for d in decoded))
        rep_no_gt = run_verify(run, None)
        self.assertNotIn("barcode", rep_no_gt["failed_checks"], "internally consistent without truth")
        rep = run_verify(run, gt)
        self.assertFailsWith(rep, "ground_truth")
        self.assertGreater(rep["checks"]["ground_truth"]["failures"], 0)

    def test_15_channels_zero_and_one_swapped_rejected(self) -> None:
        run = self.copy_run("swap01")
        for seg_name in ("segment_000", "segment_002"):
            seg = os.path.join(run, seg_name)
            a, b = os.path.join(seg, "channel_0.h264"), os.path.join(seg, "channel_1.h264")
            tmp = a + ".swap"
            os.replace(a, tmp)
            os.replace(b, a)
            os.replace(tmp, b)
            header, rows = _read_csv(os.path.join(seg, "frames.csv"))
            r0 = [r for r in rows if r["channel"] == "0"]
            r1 = [r for r in rows if r["channel"] == "1"]
            for x, y in zip(r0, r1):
                for k in ("byte_offset", "byte_size", "flags"):
                    x[k], y[k] = y[k], x[k]
            _rewrite_csv(os.path.join(seg, "frames.csv"), header, rows)
            refresh_manifest(seg)
        rep = run_verify(run, self.gt)
        self.assertFailsWith(rep, "barcode", "ground_truth")
        for chk in ("annexb", "frames_index", "ffprobe", "strict_decode"):
            self.assertNotIn(chk, rep["failed_checks"], "swap keeps every bitstream valid")

    def test_16_offset_2000001ns_marked_accepted_rejected(self) -> None:
        run = self.copy_run("offset_lie")
        seg = os.path.join(run, "segment_000")
        sh, srows = _read_csv(os.path.join(seg, "sets.csv"))
        row = next(r for r in srows if r["set_id"] == "8")
        self.assertEqual(row["verdict"], "accepted")
        p0 = int(row["ch0_publish_ns"])
        row["ch3_publish_ns"] = str(p0 + 2_000_001)
        for c in (1, 2):
            row[f"ch{c}_publish_ns"] = str(p0 + 1000 * c)
        row["offset_ns"] = "2000001"          # honest raw log, dishonest verdict
        row["lateness_ns"] = str(p0 + 2_000_001 - int(row["target_ns"]))
        _rewrite_csv(os.path.join(seg, "sets.csv"), sh, srows)
        fh_, frows = _read_csv(os.path.join(seg, "frames.csv"))
        for fr in frows:
            if fr["set_id"] == "8":
                fr["publish_ns"] = row[f"ch{fr['channel']}_publish_ns"]
        _rewrite_csv(os.path.join(seg, "frames.csv"), fh_, frows)
        refresh_manifest(seg)
        rep = run_verify(run, self.gt)
        self.assertFailsWith(rep, "sync_recompute")
        self.assertEqual(rep["failed_checks"], ["sync_recompute"])
        self.assertTrue(any("2000001" in h["message"] for h in rep["hard_failures"]))

    def test_17_part_directory_and_cli_exit_code(self) -> None:
        run = self.copy_run("with_part")
        shutil.copytree(os.path.join(run, "segment_002"), os.path.join(run, "segment_003.part"))
        p = subprocess.run([sys.executable, os.path.join(TOOLS, "verify_run.py"), run, "--ground-truth",
                            self.gt, "--expected-width", str(W), "--expected-height", str(H), "--json"],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
        self.assertEqual(p.returncode, 1)
        rep = json.loads(p.stdout.decode("utf-8"))
        self.assertIn("layout", rep["failed_checks"])
        rep2 = run_verify(run, self.gt, allow_incomplete=True)
        self.assertEqual(rep2["status"], "WARN")

    def test_18_fake_h264_in_empty_segment_and_zero_frames_rejected(self) -> None:
        run = self.copy_run("fake_empty")
        seg1 = os.path.join(run, "segment_001")
        shutil.copy(os.path.join(run, "segment_000", "channel_0.h264"), os.path.join(seg1, "channel_0.h264"))
        self.assertFailsWith(run_verify(run, self.gt), "files")
        only_empty = os.path.join(self.tmp, "only_empty", "run_test01")
        os.makedirs(only_empty)
        shutil.copytree(os.path.join(self.base_run, "segment_001"), os.path.join(only_empty, "segment_001"))
        self.assertFailsWith(run_verify(only_empty, self.gt), "zero_frames")


@NEED_FFMPEG
class SampleGeneratorTest(unittest.TestCase):
    def test_generator_quick_mp4_avi_ground_truth(self) -> None:
        with tempfile.TemporaryDirectory(prefix="sv gen ") as d:
            log = io.StringIO()
            with contextlib.redirect_stdout(log):
                rc = gen.main(["--out", d, "--width", "320", "--height", "240", "--frames", "12",
                               "--channels", "2", "--fps", "30000/1001", "--verify", "--sensor-seconds", "2"])
            self.assertEqual(rc, 0, log.getvalue())
            self.assertIn("'ok': 12", log.getvalue())
            for content in ("L", "H"):
                gt = bc.load_ground_truth(os.path.join(d, content, "ground_truth.csv"))
                self.assertEqual(sorted(gt), [0, 1])
                for fmt in ("mp4", "avi"):
                    codes = bc.decode_video(os.path.join(d, content, f"channel_1.{fmt}"))
                    st, problems = bc.compare_to_truth(codes, [hx for _s, _e, hx in gt[1]])
                    self.assertEqual(problems, [])
                    self.assertEqual(st.ok, 12)
            man = read_json(os.path.join(d, "samples_manifest.json"))
            self.assertEqual(man["params"]["fps"], "30000/1001")

    @unittest.skipUnless(shutil.which("bash"), "bash not available")
    def test_gen_samples_sh_quick_with_space_in_path(self) -> None:
        with tempfile.TemporaryDirectory(prefix="sv sh ") as d:
            out = os.path.join(d, "out dir")
            env = dict(os.environ, PYTHON=sys.executable)
            if FFMPEG:
                env["PATH"] = os.path.dirname(FFMPEG) + os.pathsep + env.get("PATH", "")
            script = os.path.join(TOOLS, "gen_samples.sh")
            with open(script, "rb") as fh:
                self.assertNotIn(b"\r\n", fh.read())
            p = subprocess.run(["bash", script.replace("\\", "/"), "--out", out.replace("\\", "/"), "--quick",
                                "--channels", "1", "--duration", "0.5", "--formats", "mp4"],
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env, check=False)
            self.assertEqual(p.returncode, 0, p.stdout.decode() + p.stderr.decode())
            self.assertTrue(os.path.isfile(os.path.join(out, "L", "channel_0.mp4")))
            self.assertTrue(os.path.isfile(os.path.join(out, "sensor_malformed.csv")))


if __name__ == "__main__":
    unittest.main()
