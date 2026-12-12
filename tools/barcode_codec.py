#!/usr/bin/env python3
"""Macroblock-aligned luma barcode encoder/decoder (INTEGRATED_DESIGN.md §6.2-3, §7.1-2).

Every source frame carries a black/white barcode in a band at the top of the
luma (Y) plane.  The band is a grid of square cells whose size is a multiple of
16 (H.264 macroblock aligned) so that lossy ``libx264 -preset ultrafast``
compression keeps each cell flat.

Bit layout (MSB first, 64 cells): an 8-bit preamble ``0xB2`` followed by the
56-bit payload::

    channel (8) | source_seq (32) | epoch (8) | CRC-8 (8)

The CRC is CRC-8/SMBUS (poly 0x07, init 0x00, no reflection, no xor-out) over
the 6 payload bytes ``channel, source_seq (big endian), epoch``.  ``barcode_hex``
is the 56-bit payload as 14 lower-case hex digits.

A ``1`` bit is painted white (Y=235), a ``0`` bit black (Y=16).  The decoder
averages the central half (``cell/4`` margin) of every cell and thresholds at
128; a mean inside ``[96, 160]`` is reported as *ambiguous*.  Decode outcomes are
kept separate from synchronisation verdicts:

* ``ok``           - preamble and CRC valid;
* ``crc_error``    - all cells readable, preamble valid, CRC mismatch;
* ``ambiguous``    - at least one cell mean inside the ambiguous window;
* ``bad_preamble`` - readable cells but the preamble does not match
  (no barcode / misaligned / wrong frame size).

``crc_error`` is counted as *CRC bad*, ``ambiguous``/``bad_preamble`` as
*unreadable*; neither is a sync failure.

Fast path: :func:`decode_video` lets ``ffmpeg -vf crop`` cut only the barcode
band out of every decoded frame (``-pix_fmt yuv420p``, of which only the Y bytes
are used, so no range conversion touches the luma values).

CLI::

    python3 tools/barcode_codec.py encode --channel 1 --seq 42 --epoch 0
    python3 tools/barcode_codec.py decode video.mp4 [--ground-truth gt.csv --channel 0] [--json]
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from typing import Dict, Iterator, List, Optional, Sequence, Tuple

PREAMBLE = 0xB2
PREAMBLE_BITS = 8
PAYLOAD_BITS = 56
TOTAL_BITS = PREAMBLE_BITS + PAYLOAD_BITS
Y_WHITE = 235
Y_BLACK = 16
THRESHOLD = 128
AMBIGUOUS_LO = 96
AMBIGUOUS_HI = 160
MB = 16

STATUS_OK = "ok"
STATUS_CRC = "crc_error"
STATUS_AMBIGUOUS = "ambiguous"
STATUS_PREAMBLE = "bad_preamble"
UNREADABLE = frozenset({STATUS_AMBIGUOUS, STATUS_PREAMBLE})


# --------------------------------------------------------------------------- #
# Payload
# --------------------------------------------------------------------------- #

def crc8(data: bytes, poly: int = 0x07, init: int = 0x00) -> int:
    crc = init
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ poly) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def _check_fields(channel: int, seq: int, epoch: int) -> None:
    if not 0 <= channel <= 0xFF:
        raise ValueError(f"channel {channel} out of 8-bit range")
    if not 0 <= seq <= 0xFFFFFFFF:
        raise ValueError(f"source_seq {seq} out of 32-bit range")
    if not 0 <= epoch <= 0xFF:
        raise ValueError(f"epoch {epoch} out of 8-bit range")


def payload_bytes(channel: int, seq: int, epoch: int) -> bytes:
    _check_fields(channel, seq, epoch)
    body = bytes([channel]) + seq.to_bytes(4, "big") + bytes([epoch])
    return body + bytes([crc8(body)])


def barcode_hex(channel: int, seq: int, epoch: int) -> str:
    return payload_bytes(channel, seq, epoch).hex()


def payload_bits(channel: int, seq: int, epoch: int) -> List[int]:
    value = (PREAMBLE << PAYLOAD_BITS) | int.from_bytes(payload_bytes(channel, seq, epoch), "big")
    return [(value >> (TOTAL_BITS - 1 - i)) & 1 for i in range(TOTAL_BITS)]


@dataclass(frozen=True)
class Barcode:
    status: str
    channel: Optional[int] = None
    seq: Optional[int] = None
    epoch: Optional[int] = None
    crc: Optional[int] = None
    hex: Optional[str] = None
    ambiguous_cells: int = 0
    min_margin: int = 0   # smallest |mean - 128| over all cells

    @property
    def ok(self) -> bool:
        return self.status == STATUS_OK

    def to_dict(self) -> Dict[str, object]:
        return {
            "status": self.status, "channel": self.channel, "seq": self.seq,
            "epoch": self.epoch, "hex": self.hex, "ambiguous_cells": self.ambiguous_cells,
            "min_margin": self.min_margin,
        }


def decode_bits(bits: Sequence[int], ambiguous_cells: int = 0, min_margin: int = 0) -> Barcode:
    if len(bits) != TOTAL_BITS:
        raise ValueError("need exactly 64 bits")
    value = 0
    for b in bits:
        value = (value << 1) | (1 if b else 0)
    if ambiguous_cells:
        return Barcode(STATUS_AMBIGUOUS, ambiguous_cells=ambiguous_cells, min_margin=min_margin)
    if (value >> PAYLOAD_BITS) != PREAMBLE:
        return Barcode(STATUS_PREAMBLE, min_margin=min_margin)
    payload = (value & ((1 << PAYLOAD_BITS) - 1)).to_bytes(7, "big")
    channel = payload[0]
    seq = int.from_bytes(payload[1:5], "big")
    epoch = payload[5]
    crc = payload[6]
    status = STATUS_OK if crc8(payload[:6]) == crc else STATUS_CRC
    return Barcode(status, channel, seq, epoch, crc, payload.hex(), 0, min_margin)


# --------------------------------------------------------------------------- #
# Layout
# --------------------------------------------------------------------------- #

@dataclass(frozen=True)
class Layout:
    width: int
    height: int
    cell: int
    cells_per_row: int
    rows: int

    @property
    def band_height(self) -> int:
        return self.rows * self.cell

    def cell_origin(self, bit_index: int) -> Tuple[int, int]:
        r, c = divmod(bit_index, self.cells_per_row)
        return c * self.cell, r * self.cell


def default_cell(width: int) -> int:
    return 32 if width >= 1280 else 16


def layout_for(width: int, height: int, cell: Optional[int] = None) -> Layout:
    cell = cell or default_cell(width)
    if cell < MB or cell % MB:
        raise ValueError(f"cell size {cell} must be a multiple of {MB}")
    cpr = width // cell
    if cpr < 1:
        raise ValueError(f"frame width {width} smaller than one cell ({cell})")
    rows = -(-TOTAL_BITS // cpr)
    lay = Layout(width, height, cell, cpr, rows)
    if lay.band_height > height:
        raise ValueError(f"barcode band ({lay.band_height}px) taller than frame ({height}px)")
    return lay


# --------------------------------------------------------------------------- #
# Encoding into a Y plane
# --------------------------------------------------------------------------- #

def band_rows(layout: Layout, channel: int, seq: int, epoch: int) -> List[bytes]:
    """Return the ``band_height`` luma rows (each ``width`` bytes) of the barcode."""
    bits = payload_bits(channel, seq, epoch)
    w, c = layout.width, layout.cell
    rows: List[bytes] = []
    for r in range(layout.rows):
        row = bytearray([Y_BLACK]) * w
        for k in range(layout.cells_per_row):
            idx = r * layout.cells_per_row + k
            if idx < TOTAL_BITS and bits[idx]:
                row[k * c:(k + 1) * c] = bytes([Y_WHITE]) * c
        row_b = bytes(row)
        rows.extend([row_b] * c)
    return rows


def stamp_y_plane(y_plane: bytearray, layout: Layout, channel: int, seq: int, epoch: int) -> None:
    """Overwrite the barcode band inside a mutable Y plane (``width*height`` bytes)."""
    w = layout.width
    for i, row in enumerate(band_rows(layout, channel, seq, epoch)):
        y_plane[i * w:(i + 1) * w] = row


def decode_luma(band: bytes, layout: Layout, stride: Optional[int] = None) -> Barcode:
    """Decode a barcode from luma bytes holding at least the band rows."""
    stride = stride or layout.width
    c = layout.cell
    m = c // 4
    span = c - 2 * m
    bits: List[int] = []
    ambiguous = 0
    min_margin = 255
    for idx in range(TOTAL_BITS):
        x0, y0 = layout.cell_origin(idx)
        total = 0
        for y in range(y0 + m, y0 + c - m):
            base = y * stride + x0 + m
            total += sum(band[base:base + span])
        mean = total // (span * span)
        if AMBIGUOUS_LO <= mean <= AMBIGUOUS_HI:
            ambiguous += 1
        min_margin = min(min_margin, abs(mean - THRESHOLD))
        bits.append(1 if mean >= THRESHOLD else 0)
    return decode_bits(bits, ambiguous, min_margin)


# --------------------------------------------------------------------------- #
# Video decoding (ffmpeg crop fast path)
# --------------------------------------------------------------------------- #

def find_tool(name: str) -> Optional[str]:
    env = os.environ.get(name.upper())
    if env and os.path.exists(env):
        return env
    found = shutil.which(name)
    if found:
        return found
    for cand in (rf"C:\Program Files\ffmpeg\bin\{name}.exe", f"/usr/bin/{name}", f"/usr/local/bin/{name}"):
        if os.path.exists(cand):
            return cand
    return None


def probe_size(path: str, input_format: Optional[str] = None,
               ffprobe: Optional[str] = None) -> Tuple[int, int]:
    ffprobe = ffprobe or find_tool("ffprobe")
    if not ffprobe:
        raise RuntimeError("ffprobe not found")
    cmd = [ffprobe, "-v", "error"]
    if input_format:
        cmd += ["-f", input_format]
    cmd += ["-select_streams", "v:0", "-show_entries", "stream=width,height", "-of", "json", path]
    out = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    try:
        st = json.loads(out.stdout.decode("utf-8", "replace"))["streams"][0]
        return int(st["width"]), int(st["height"])
    except (KeyError, IndexError, ValueError, TypeError) as exc:
        raise RuntimeError(f"cannot probe frame size of {path}") from exc


def iter_video_barcodes(path: str, width: Optional[int] = None, height: Optional[int] = None,
                        cell: Optional[int] = None, input_format: Optional[str] = None,
                        raw_pix_fmt: str = "yuv420p",
                        ffmpeg: Optional[str] = None) -> Iterator[Barcode]:
    """Yield one :class:`Barcode` per decoded frame of ``path``.

    ``input_format`` is passed as ``-f`` (e.g. ``h264`` for Annex-B files or
    ``rawvideo`` for raw I420, in which case width/height are required).
    """
    ffmpeg = ffmpeg or find_tool("ffmpeg")
    if not ffmpeg:
        raise RuntimeError("ffmpeg not found")
    if width is None or height is None:
        if input_format == "rawvideo":
            raise ValueError("raw video needs explicit width/height")
        width, height = probe_size(path, input_format)
    lay = layout_for(width, height, cell)
    bh = lay.band_height
    cmd = [ffmpeg, "-nostdin", "-v", "error"]
    if input_format == "rawvideo":
        cmd += ["-f", "rawvideo", "-pix_fmt", raw_pix_fmt, "-s", f"{width}x{height}"]
    elif input_format:
        cmd += ["-f", input_format]
    cmd += ["-i", path, "-map", "0:v:0", "-an", "-vsync", "0",
            "-vf", f"crop={width}:{bh}:0:0", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"]
    y_size = width * bh
    frame_size = y_size + 2 * ((width // 2) * (bh // 2))
    # stderr goes to a temporary file: a corrupt stream can make ffmpeg emit far
    # more diagnostics than a pipe buffer holds, which would deadlock the reader.
    with tempfile.TemporaryFile() as errf:
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=errf)
        assert proc.stdout is not None
        completed = False
        try:
            while True:
                buf = proc.stdout.read(frame_size)
                if not buf:
                    break
                if len(buf) < frame_size:
                    raise RuntimeError(f"truncated frame from ffmpeg ({len(buf)} of {frame_size} bytes)")
                yield decode_luma(buf[:y_size], lay)
            completed = True
        finally:
            proc.stdout.close()
            if not completed and proc.poll() is None:
                proc.kill()
            rc = proc.wait()
        errf.seek(0)
        err = errf.read(2000)
    if rc != 0:
        raise RuntimeError(f"ffmpeg failed ({rc}) decoding {path}: {err.decode('utf-8', 'replace')[:400]}")


def decode_video(path: str, **kwargs) -> List[Barcode]:
    return list(iter_video_barcodes(path, **kwargs))


# --------------------------------------------------------------------------- #
# Ground truth
# --------------------------------------------------------------------------- #

GT_FIELDS = ["channel", "source_seq", "epoch", "barcode_hex"]


def write_ground_truth(path: str, rows: Sequence[Tuple[int, int, int]]) -> None:
    with open(path, "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh, lineterminator="\n")
        w.writerow(GT_FIELDS)
        for ch, seq, ep in rows:
            w.writerow([ch, seq, ep, barcode_hex(ch, seq, ep)])


def load_ground_truth(path: str) -> Dict[int, List[Tuple[int, int, str]]]:
    """Return ``{channel: [(source_seq, epoch, barcode_hex), ...]}`` in file order.

    Raises ``ValueError`` when a row's ``barcode_hex`` disagrees with its fields.
    """
    out: Dict[int, List[Tuple[int, int, str]]] = {}
    with open(path, newline="", encoding="utf-8") as fh:
        reader = csv.DictReader(fh)
        missing = [f for f in GT_FIELDS if f not in (reader.fieldnames or [])]
        if missing:
            raise ValueError(f"{path}: missing column(s) {missing}")
        for lineno, r in enumerate(reader, start=2):
            ch, seq, ep = int(r["channel"]), int(r["source_seq"]), int(r["epoch"])
            hx = r["barcode_hex"].strip().lower()
            if hx != barcode_hex(ch, seq, ep):
                raise ValueError(f"{path}:{lineno}: barcode_hex {hx} inconsistent with fields")
            out.setdefault(ch, []).append((seq, ep, hx))
    return out


@dataclass
class DecodeStats:
    frames: int = 0
    ok: int = 0
    crc_error: int = 0
    unreadable: int = 0
    mismatch: int = 0

    def to_dict(self) -> Dict[str, int]:
        return dict(self.__dict__)


def compare_to_truth(codes: Sequence[Barcode], expected_hex: Sequence[str]) -> Tuple[DecodeStats, List[str]]:
    """Positional comparison of decoded barcodes against an expected list."""
    st = DecodeStats(frames=len(codes))
    problems: List[str] = []
    if len(codes) != len(expected_hex):
        problems.append(f"decoded {len(codes)} frame(s), expected {len(expected_hex)}")
    for i, (bc, ex) in enumerate(zip(codes, expected_hex)):
        if bc.status == STATUS_CRC:
            st.crc_error += 1
            problems.append(f"frame {i}: CRC error")
        elif bc.status in UNREADABLE:
            st.unreadable += 1
            problems.append(f"frame {i}: unreadable ({bc.status})")
        elif bc.hex != ex:
            st.mismatch += 1
            problems.append(f"frame {i}: decoded {bc.hex} != expected {ex}")
        else:
            st.ok += 1
    return st, problems


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Luma barcode encoder/decoder")
    sub = ap.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("encode", help="print the barcode hex/bits of one payload")
    e.add_argument("--channel", type=int, required=True)
    e.add_argument("--seq", type=int, required=True)
    e.add_argument("--epoch", type=int, default=0)
    d = sub.add_parser("decode", help="decode barcodes from a video file")
    d.add_argument("video")
    d.add_argument("--format", dest="input_format", default=None,
                   help="ffmpeg input format (h264 for Annex-B, rawvideo for raw I420)")
    d.add_argument("--width", type=int)
    d.add_argument("--height", type=int)
    d.add_argument("--cell", type=int)
    d.add_argument("--ground-truth", help="ground_truth.csv to compare against")
    d.add_argument("--channel", type=int, help="channel to select in the ground truth")
    d.add_argument("--json", action="store_true")
    args = ap.parse_args(argv)

    if args.cmd == "encode":
        print(json.dumps({"barcode_hex": barcode_hex(args.channel, args.seq, args.epoch),
                          "bits": "".join(map(str, payload_bits(args.channel, args.seq, args.epoch)))}))
        return 0

    input_format = args.input_format
    if input_format is None and args.video.lower().endswith(".h264"):
        input_format = "h264"
    try:
        codes = decode_video(args.video, width=args.width, height=args.height, cell=args.cell,
                             input_format=input_format)
    except (RuntimeError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    result: Dict[str, object] = {"video": args.video, "frames": len(codes),
                                 "status_counts": {}}
    counts: Dict[str, int] = {}
    for bc in codes:
        counts[bc.status] = counts.get(bc.status, 0) + 1
    result["status_counts"] = counts
    rc = 0 if codes and all(bc.ok for bc in codes) else 1
    if args.ground_truth:
        gt = load_ground_truth(args.ground_truth)
        ch = args.channel if args.channel is not None else (codes[0].channel if codes and codes[0].ok else 0)
        expected = [hx for _s, _e, hx in gt.get(ch, [])]
        st, problems = compare_to_truth(codes, expected)
        result["comparison"] = st.to_dict()
        result["problems"] = problems[:50]
        rc = 0 if not problems else 1
    if args.json:
        print(json.dumps(result, indent=2, sort_keys=True))
    else:
        print(f"{'OK  ' if rc == 0 else 'FAIL'} {args.video}: {len(codes)} frame(s) {counts}")
        for p in result.get("problems", [])[:20]:  # type: ignore[union-attr]
            print(f"  {p}")
    return rc


if __name__ == "__main__":
    sys.exit(main())
