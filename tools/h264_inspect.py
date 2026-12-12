#!/usr/bin/env python3
"""Pure-Python Annex-B H.264 bitstream inspector (INTEGRATED_DESIGN.md §6.2-1).

Independent from the product code: it re-reads the ``.h264`` file and checks

* every NAL unit behind a 3-byte (``00 00 01``) or 4-byte (``00 00 00 01``)
  start code, with ``forbidden_zero_bit == 0`` and a non-empty payload;
* the file starts with a start code (no leading garbage);
* the first VCL NAL (type 1..5) is an IDR slice (type 5) and an SPS (7)
  followed by a PPS (8) precede it (AUD 9, SEI 6 and multi-slice pictures are
  allowed);
* access-unit (AU) boundaries (H.264 7.4.1.2.3, simplified for streams without
  redundant pictures/auxiliary layers), each AU holding at least one VCL NAL and
  never mixing IDR and non-IDR slices;
* optionally the ``frames.csv`` byte index of one channel: first offset 0,
  positive sizes, contiguous (no gaps / no overlaps), last range ending at the
  real file size, every range starting on a start code, one row per AU with the
  same offset/size, and the keyframe flag equal to "AU contains an IDR slice".

Usage::

    python3 tools/h264_inspect.py channel_0.h264 [--frames frames.csv --channel 0] [--json]

Exit codes: 0 = valid, 1 = invalid bitstream / index, 2 = usage or I/O error.
The module is importable: :func:`inspect_file`, :func:`inspect_bytes`,
:func:`parse_nals`, :func:`split_access_units`, :func:`check_index`.
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import sys
from dataclasses import dataclass, field
from typing import Dict, Iterable, List, Optional, Sequence

NAL_SLICE = 1
NAL_IDR = 5
NAL_SEI = 6
NAL_SPS = 7
NAL_PPS = 8
NAL_AUD = 9
NAL_END_SEQ = 10
NAL_END_STREAM = 11
NAL_FILLER = 12

VCL_TYPES = frozenset(range(1, 6))
# NAL types that start a new access unit when they follow a VCL NAL of the
# current AU (H.264 7.4.1.2.3).
AU_PREFIX_TYPES = frozenset({NAL_SEI, NAL_SPS, NAL_PPS, NAL_AUD, 14, 15, 16, 17, 18})

NAL_NAMES = {
    1: "SLICE", 2: "DPA", 3: "DPB", 4: "DPC", 5: "IDR", 6: "SEI", 7: "SPS",
    8: "PPS", 9: "AUD", 10: "END_SEQ", 11: "END_STREAM", 12: "FILLER",
    13: "SPS_EXT", 14: "PREFIX", 15: "SUBSET_SPS", 19: "AUX_SLICE", 20: "SLICE_EXT",
}


@dataclass
class Nal:
    """One NAL unit located inside an Annex-B byte stream."""

    start: int          # offset of the first start-code byte
    sc_len: int         # 3 or 4
    payload: int        # offset of the NAL header byte
    end: int            # exclusive end of the NAL (trailing zero bytes trimmed)
    header: int         # raw NAL header byte (or -1 when the NAL is empty)

    @property
    def nal_type(self) -> int:
        return self.header & 0x1F if self.header >= 0 else -1

    @property
    def ref_idc(self) -> int:
        return (self.header >> 5) & 0x03 if self.header >= 0 else -1

    @property
    def forbidden_bit(self) -> int:
        return (self.header >> 7) & 0x01 if self.header >= 0 else 0

    @property
    def size(self) -> int:
        return self.end - self.payload


@dataclass
class AccessUnit:
    """A coded picture plus the non-VCL NAL units that precede it."""

    index: int
    offset: int
    size: int
    nal_types: List[int]
    keyframe: bool
    first_mb: List[int] = field(default_factory=list)

    def to_dict(self) -> Dict[str, object]:
        return {
            "index": self.index,
            "offset": self.offset,
            "size": self.size,
            "keyframe": self.keyframe,
            "nal_types": self.nal_types,
        }


@dataclass
class Issue:
    code: str
    message: str
    offset: Optional[int] = None
    au: Optional[int] = None

    def to_dict(self) -> Dict[str, object]:
        d: Dict[str, object] = {"code": self.code, "message": self.message}
        if self.offset is not None:
            d["offset"] = self.offset
        if self.au is not None:
            d["au"] = self.au
        return d


@dataclass
class InspectResult:
    path: str
    file_size: int
    nals: List[Nal]
    access_units: List[AccessUnit]
    errors: List[Issue]
    warnings: List[Issue]
    index_checked: bool = False
    index_rows: int = 0

    @property
    def ok(self) -> bool:
        return not self.errors

    def nal_histogram(self) -> Dict[str, int]:
        hist: Dict[str, int] = {}
        for n in self.nals:
            name = NAL_NAMES.get(n.nal_type, str(n.nal_type))
            hist[name] = hist.get(name, 0) + 1
        return hist

    def summary(self, include_aus: bool = False) -> Dict[str, object]:
        first_vcl = next((n for n in self.nals if n.nal_type in VCL_TYPES), None)
        d: Dict[str, object] = {
            "path": self.path,
            "ok": self.ok,
            "file_size": self.file_size,
            "nal_count": len(self.nals),
            "nal_types": self.nal_histogram(),
            "access_units": len(self.access_units),
            "keyframes": sum(1 for a in self.access_units if a.keyframe),
            "first_vcl_type": first_vcl.nal_type if first_vcl else None,
            "max_slices_per_au": max(
                (sum(1 for t in a.nal_types if t in VCL_TYPES) for a in self.access_units),
                default=0,
            ),
            "index_checked": self.index_checked,
            "index_rows": self.index_rows,
            "errors": [e.to_dict() for e in self.errors],
            "warnings": [w.to_dict() for w in self.warnings],
        }
        if include_aus:
            d["au_list"] = [a.to_dict() for a in self.access_units]
        return d


# --------------------------------------------------------------------------- #
# Low level parsing
# --------------------------------------------------------------------------- #

def find_start_codes(data: bytes) -> List[tuple]:
    """Return ``[(start, sc_len), ...]`` for every Annex-B start code.

    A ``00 00 01`` preceded by a zero byte is reported as a 4-byte start code
    beginning at that zero byte (``zero_byte`` + ``start_code_prefix_one_3bytes``).
    """
    out: List[tuple] = []
    pos = 0
    n = len(data)
    find = data.find
    while True:
        i = find(b"\x00\x00\x01", pos)
        if i < 0:
            break
        if i > 0 and data[i - 1] == 0:
            out.append((i - 1, 4))
        else:
            out.append((i, 3))
        pos = i + 3
        if pos >= n:
            break
    return out


def parse_nals(data: bytes) -> List[Nal]:
    """Split an Annex-B byte stream into NAL units."""
    codes = find_start_codes(data)
    nals: List[Nal] = []
    for k, (start, sc_len) in enumerate(codes):
        payload = start + sc_len
        end = codes[k + 1][0] if k + 1 < len(codes) else len(data)
        # trailing_zero_8bits belong to the byte stream, not the NAL.
        trimmed = end
        while trimmed > payload and data[trimmed - 1] == 0:
            trimmed -= 1
        header = data[payload] if payload < trimmed else -1
        nals.append(Nal(start=start, sc_len=sc_len, payload=payload, end=trimmed, header=header))
    return nals


def _rbsp_prefix(data: bytes, start: int, end: int, limit: int = 32) -> bytes:
    """Return up to ``limit`` RBSP bytes (emulation-prevention bytes removed)."""
    out = bytearray()
    zeros = 0
    i = start
    while i < end and len(out) < limit:
        b = data[i]
        if zeros >= 2 and b == 0x03:
            zeros = 0
            i += 1
            continue
        out.append(b)
        zeros = zeros + 1 if b == 0 else 0
        i += 1
    return bytes(out)


def _read_ue(buf: bytes) -> Optional[int]:
    """Decode the first Exp-Golomb ue(v) value of ``buf`` (None if truncated)."""
    bitpos = 0
    total = len(buf) * 8

    def bit(p: int) -> int:
        return (buf[p >> 3] >> (7 - (p & 7))) & 1

    zeros = 0
    while bitpos < total and bit(bitpos) == 0:
        zeros += 1
        bitpos += 1
        if zeros > 31:
            return None
    if bitpos >= total:
        return None
    bitpos += 1  # the terminating 1
    if bitpos + zeros > total:
        return None
    value = 0
    for _ in range(zeros):
        value = (value << 1) | bit(bitpos)
        bitpos += 1
    return (1 << zeros) - 1 + value


def first_mb_in_slice(data: bytes, nal: Nal) -> Optional[int]:
    if nal.nal_type not in VCL_TYPES or nal.size < 2:
        return None
    return _read_ue(_rbsp_prefix(data, nal.payload + 1, nal.end, 16))


def split_access_units(data: bytes, nals: Sequence[Nal]) -> List[AccessUnit]:
    """Group NAL units into access units; AU byte ranges tile the stream."""
    groups: List[List[Nal]] = []
    cur: List[Nal] = []
    cur_has_vcl = False
    for nal in nals:
        t = nal.nal_type
        new_au = False
        if cur_has_vcl:
            if t in AU_PREFIX_TYPES:
                new_au = True
            elif t in VCL_TYPES:
                fmb = first_mb_in_slice(data, nal)
                new_au = fmb == 0
        if new_au:
            groups.append(cur)
            cur = []
            cur_has_vcl = False
        cur.append(nal)
        if t in VCL_TYPES:
            cur_has_vcl = True
    if cur:
        groups.append(cur)

    aus: List[AccessUnit] = []
    for idx, g in enumerate(groups):
        offset = g[0].start
        end = groups[idx + 1][0].start if idx + 1 < len(groups) else len(data)
        types = [n.nal_type for n in g]
        aus.append(
            AccessUnit(
                index=idx,
                offset=offset,
                size=end - offset,
                nal_types=types,
                keyframe=NAL_IDR in types,
                first_mb=[first_mb_in_slice(data, n) for n in g if n.nal_type in VCL_TYPES],
            )
        )
    return aus


# --------------------------------------------------------------------------- #
# Validation
# --------------------------------------------------------------------------- #

def _validate_stream(data: bytes, nals: List[Nal], aus: List[AccessUnit],
                     errors: List[Issue], warnings: List[Issue]) -> None:
    if not data:
        errors.append(Issue("empty_file", "file is empty"))
        return
    if not nals:
        errors.append(Issue("no_start_code", "no Annex-B start code found"))
        return
    if nals[0].start != 0:
        errors.append(Issue("leading_garbage",
                            f"{nals[0].start} byte(s) before the first start code", 0))

    for i, n in enumerate(nals):
        if n.header < 0:
            errors.append(Issue("empty_nal", f"NAL #{i} has no payload", n.start))
            continue
        if n.forbidden_bit:
            errors.append(Issue("forbidden_zero_bit",
                                f"NAL #{i} (type {n.nal_type}) has forbidden_zero_bit=1", n.start))
        if n.nal_type == 0:
            errors.append(Issue("nal_type_zero", f"NAL #{i} has unspecified type 0", n.start))
        if n.nal_type in (NAL_IDR, NAL_SPS, NAL_PPS) and n.ref_idc == 0:
            errors.append(Issue("nal_ref_idc_zero",
                                f"NAL #{i} type {n.nal_type} must have nal_ref_idc != 0", n.start))
        if n.nal_type in (NAL_SEI, NAL_AUD, NAL_END_SEQ, NAL_END_STREAM, NAL_FILLER) and n.ref_idc not in (0, -1):
            warnings.append(Issue("nal_ref_idc_nonzero",
                                  f"NAL #{i} type {n.nal_type} has nal_ref_idc={n.ref_idc}", n.start))

    first_vcl_idx = next((i for i, n in enumerate(nals) if n.nal_type in VCL_TYPES), None)
    if first_vcl_idx is None:
        errors.append(Issue("no_vcl", "stream contains no VCL (slice) NAL unit"))
    else:
        fv = nals[first_vcl_idx]
        if fv.nal_type != NAL_IDR:
            errors.append(Issue("first_vcl_not_idr",
                                f"first VCL NAL is type {fv.nal_type}, expected IDR (5)", fv.start))
        before = [n.nal_type for n in nals[:first_vcl_idx]]
        sps_pos = [i for i, t in enumerate(before) if t == NAL_SPS]
        pps_pos = [i for i, t in enumerate(before) if t == NAL_PPS]
        if not sps_pos:
            errors.append(Issue("missing_sps", "no SPS (7) before the first VCL NAL", fv.start))
        if not pps_pos:
            errors.append(Issue("missing_pps", "no PPS (8) before the first VCL NAL", fv.start))
        if sps_pos and pps_pos and not any(p > sps_pos[0] for p in pps_pos):
            errors.append(Issue("sps_pps_order", "no PPS follows the SPS before the first VCL NAL",
                                fv.start))
        allowed_before = {NAL_SPS, NAL_PPS, NAL_AUD, NAL_SEI, 13, 14, 15}
        odd = sorted({t for t in before if t not in allowed_before})
        if odd:
            warnings.append(Issue("unexpected_prefix_nal",
                                  f"unexpected NAL types before the first VCL: {odd}"))

    for au in aus:
        vcl = [t for t in au.nal_types if t in VCL_TYPES]
        if not vcl:
            # A trailing end-of-stream / filler group is tolerated as a warning.
            if all(t in (NAL_END_SEQ, NAL_END_STREAM, NAL_FILLER) for t in au.nal_types):
                warnings.append(Issue("trailing_non_vcl", "trailing AU without a VCL NAL",
                                      au.offset, au.index))
            else:
                errors.append(Issue("au_without_vcl", f"AU {au.index} has no VCL NAL",
                                    au.offset, au.index))
            continue
        if NAL_IDR in vcl and any(t != NAL_IDR for t in vcl):
            errors.append(Issue("mixed_idr_slices", f"AU {au.index} mixes IDR and non-IDR slices",
                                au.offset, au.index))
        if au.first_mb and au.first_mb[0] not in (0, None):
            errors.append(Issue("au_first_mb_nonzero",
                                f"AU {au.index} first slice has first_mb_in_slice={au.first_mb[0]}",
                                au.offset, au.index))


def parse_keyframe_flag(value: object) -> bool:
    """Interpret a ``frames.csv`` ``flags`` cell as keyframe yes/no.

    Accepted: integer bitmask (bit 0 = keyframe), ``K``/``K_``/``key``/``keyframe``/
    ``idr``/``I`` (case-insensitive, may be combined with ``|``/``;``/space).
    """
    s = str(value if value is not None else "").strip()
    if not s:
        return False
    try:
        return bool(int(s, 0) & 1)
    except ValueError:
        pass
    tokens = [t for t in s.replace("|", " ").replace(";", " ").replace("+", " ").split() if t]
    for tok in tokens:
        tl = tok.lower()
        if tl in ("k", "k_", "key", "keyframe", "idr", "i", "true", "yes") or "key" in tl or "idr" in tl:
            return True
    return False


def check_index(data: bytes, aus: Sequence[AccessUnit], rows: Sequence[Dict[str, str]],
                errors: List[Issue], warnings: List[Issue]) -> None:
    """Compare ``frames.csv`` byte ranges of one channel against the bitstream."""
    file_size = len(data)
    if not rows:
        errors.append(Issue("index_empty", "frames.csv has no row for this channel"))
        return
    expected = 0
    parsed = []
    for i, r in enumerate(rows):
        try:
            off = int(str(r.get("byte_offset", "")).strip())
            size = int(str(r.get("byte_size", "")).strip())
        except ValueError:
            errors.append(Issue("index_parse", f"row {i}: non-integer byte_offset/byte_size"))
            return
        parsed.append((off, size, parse_keyframe_flag(r.get("flags", ""))))

    for i, (off, size, _key) in enumerate(parsed):
        if i == 0 and off != 0:
            errors.append(Issue("index_first_offset", f"first byte_offset is {off}, expected 0", off))
        if size <= 0:
            errors.append(Issue("index_size", f"row {i}: byte_size {size} is not positive", off))
        if off != expected:
            kind = "gap" if off > expected else "overlap"
            errors.append(Issue(f"index_{kind}",
                                f"row {i}: byte_offset {off} != previous end {expected} ({kind})", off))
        if off < 0 or off >= file_size:
            errors.append(Issue("index_out_of_file", f"row {i}: byte_offset {off} outside file", off))
        elif not (data.startswith(b"\x00\x00\x01", off) or data.startswith(b"\x00\x00\x00\x01", off)):
            errors.append(Issue("index_not_start_code", f"row {i}: byte_offset {off} is not a start code",
                                off))
        expected = off + size
    if expected != file_size:
        errors.append(Issue("index_end", f"index ends at {expected}, file size is {file_size}", expected))

    if len(parsed) != len(aus):
        errors.append(Issue("index_count",
                            f"frames.csv has {len(parsed)} row(s), bitstream has {len(aus)} AU(s)"))
    for i, ((off, size, key), au) in enumerate(zip(parsed, aus)):
        if off != au.offset or size != au.size:
            errors.append(Issue("index_au_mismatch",
                                f"row {i}: [{off},+{size}) != AU [{au.offset},+{au.size})", off, i))
        if key != au.keyframe:
            errors.append(Issue("index_keyframe_flag",
                                f"row {i}: keyframe flag {key} but AU keyframe={au.keyframe}", off, i))


def inspect_bytes(data: bytes, path: str = "<memory>",
                  index_rows: Optional[Sequence[Dict[str, str]]] = None) -> InspectResult:
    nals = parse_nals(data)
    aus = split_access_units(data, nals)
    errors: List[Issue] = []
    warnings: List[Issue] = []
    _validate_stream(data, nals, aus, errors, warnings)
    res = InspectResult(path=path, file_size=len(data), nals=nals, access_units=aus,
                        errors=errors, warnings=warnings)
    if index_rows is not None:
        check_index(data, aus, index_rows, errors, warnings)
        res.index_checked = True
        res.index_rows = len(index_rows)
    return res


def load_index_rows(frames_csv: str, channel: Optional[int]) -> List[Dict[str, str]]:
    with open(frames_csv, newline="", encoding="utf-8") as fh:
        rows = list(csv.DictReader(fh))
    if channel is None:
        return rows
    out = []
    for r in rows:
        try:
            if int(str(r.get("channel", "")).strip()) == channel:
                out.append(r)
        except ValueError:
            continue
    return out


def inspect_file(path: str, frames_csv: Optional[str] = None, channel: Optional[int] = None,
                 index_rows: Optional[Iterable[Dict[str, str]]] = None) -> InspectResult:
    with open(path, "rb") as fh:
        data = fh.read()
    rows = None
    if index_rows is not None:
        rows = list(index_rows)
    elif frames_csv is not None:
        rows = load_index_rows(frames_csv, channel)
    return inspect_bytes(data, path=path, index_rows=rows)


def _guess_channel(path: str) -> Optional[int]:
    base = os.path.basename(path)
    stem = base.split(".")[0]
    if stem.startswith("channel_"):
        try:
            return int(stem[len("channel_"):])
        except ValueError:
            return None
    return None


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Validate an Annex-B H.264 file (and its frames.csv index).")
    ap.add_argument("h264", help="Annex-B .h264 file")
    ap.add_argument("--frames", help="frames.csv to cross-check byte_offset/byte_size/flags")
    ap.add_argument("--channel", type=int, default=None,
                    help="channel id to select in frames.csv (default: from channel_N file name)")
    ap.add_argument("--json", action="store_true", help="print a JSON summary")
    ap.add_argument("--list-aus", action="store_true", help="include every AU in the JSON summary")
    args = ap.parse_args(argv)

    channel = args.channel
    if args.frames and channel is None:
        channel = _guess_channel(args.h264)
        if channel is None:
            print("error: --channel is required when it cannot be derived from the file name",
                  file=sys.stderr)
            return 2
    try:
        res = inspect_file(args.h264, frames_csv=args.frames, channel=channel)
    except OSError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if args.json:
        print(json.dumps(res.summary(include_aus=args.list_aus), indent=2, sort_keys=True))
    else:
        s = res.summary()
        print(f"{'OK  ' if res.ok else 'FAIL'} {args.h264}: {s['access_units']} AU, "
              f"{s['keyframes']} keyframe(s), NALs {s['nal_types']}")
        for e in res.errors:
            print(f"  ERROR {e.code}: {e.message}")
        for w in res.warnings:
            print(f"  WARN  {w.code}: {w.message}")
    return 0 if res.ok else 1


if __name__ == "__main__":
    sys.exit(main())
