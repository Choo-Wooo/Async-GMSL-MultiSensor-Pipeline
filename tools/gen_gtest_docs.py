#!/usr/bin/env python3
"""Living Documentation generator for the SV Recorder GoogleTest suites.

Reads the JSON reports written by ``--gtest_output=json:<file>`` and renders
an executable test specification (Markdown) plus a machine readable summary.

Every GTest records its specification with ``RecordProperty`` (see
``tests/integration/int_spec_doc.hpp``)::

    spec_req    comma separated requirement ids  (REQ-3.1 .. REQ-3.7)
    spec_inv    comma separated invariant ids    (INV-1 .. INV-7) or ""
    spec_title  scenario title
    spec_given / spec_when / spec_then
    metric_<name>  optional measured value

GTest prints those properties as extra keys of each test object. The
generator cross-references them with up to three build variants: the primary
run (``--json-dir``, normally Release), ASan+UBSan and Clang TSan.

Exit codes (the documents are always written first):
    0  every test passed (and, with --strict-coverage, every REQ/INV has a PASS)
    1  at least one test failed in any variant
    2  --strict-coverage: some REQ/INV has no passing test
    3  both 1 and 2
    4  usage or input error (no readable GTest JSON in --json-dir)
"""

from __future__ import annotations

import argparse
import datetime as _dt
import json
import os
import platform
import re
import subprocess
import sys
from collections import OrderedDict
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Tuple

SCHEMA_VERSION = 1

EXIT_OK = 0
EXIT_TEST_FAILURE = 1
EXIT_COVERAGE_GAP = 2
EXIT_INPUT_ERROR = 4

PASS, FAIL, SKIP, DISABLED = "PASS", "FAIL", "SKIP", "DISABLED"
STATUS_ICON = {PASS: "✅", FAIL: "❌", SKIP: "⏭️", DISABLED: "⏸️"}

# Variant key -> display label. The primary variant is always "release".
VARIANTS: "OrderedDict[str, str]" = OrderedDict(
    [("release", "Release"), ("asan", "ASan+UBSan"), ("tsan", "Clang TSan")]
)

REQUIREMENTS: "OrderedDict[str, Tuple[str, str]]" = OrderedDict(
    [
        ("REQ-3.1", ("입력 추상화",
                     "IVideoSource(File/Webcam/NetworkStream) · ISensorSource(Csv/Simulated mt19937) 인터페이스와 구현")),
        ("REQ-3.2", ("비동기 파이프라인 & 동기화",
                     "캡처→인코딩→저장 Producer–Consumer, mutex/condition_variable, future/promise 종료·예외 전파, "
                     "steady_clock 타임스탬프, 채널 간 ≤ 2 ms, 동기화 확인 API·로그")),
        ("REQ-3.3", ("인코딩 & 저장",
                     "libx264 H.264 인코딩, 타임스탬프 검증 후 인코딩, 설정 간격마다 새 파일, std::filesystem 경로 관리")),
        ("REQ-3.4", ("네트워크 통신 (HTTP)",
                     "최소 20 s 간격 HTTP POST 상태 JSON 전송 (libcurl), 실패 격리")),
        ("REQ-3.5", ("IPC/RPC (MQTT)",
                     "video/status 상태 발행, video/control start/stop 명령 수신")),
        ("REQ-3.6", ("OpenAPI 서버 연동",
                     "POST /status · GET /status · POST /control → MQTT 전달, OpenAPI 스펙과 상태 본문 계약")),
        ("REQ-3.7", ("테스트 & 문서",
                     "유닛 테스트(동기화 로직 포함), 전체 파이프라인·동기화 통합 테스트, 문서화")),
    ]
)

INVARIANTS: "OrderedDict[str, Tuple[str, str]]" = OrderedDict(
    [
        ("INV-1", ("전 채널 프레임 정합성",
                   "확정 구간의 채널별 .h264 k번째 프레임은 항상 같은 set_id(= tick)")),
        ("INV-2", ("단독 디코딩 보장",
                   "확정 구간의 .h264는 SPS/PPS + IDR로 시작하고 독립 디코딩 가능")),
        ("INV-3", ("손실·폐기 회계 보존",
                   "expected = missing + timeout + offset + sync_passed, sync_passed = accepted + overload, "
                   "dropped = Σ dropped.*")),
        ("INV-4", ("정직한 2 ms 동기화",
                   "accepted 세트는 offset ≤ 2,000,000 ns, 폐기 전 max/p99 오차와 통과율을 숨기지 않음")),
        ("INV-5", ("완결 구간만 공개",
                   "모든 생산자 완료 표지·tick 대조·I/O 성공 후 rename된 구간만 saved_files에 노출")),
        ("INV-6", ("무교착 종료",
                   "큐가 close/abort되면 생산자·소비자 어느 스레드도 무한 대기하지 않음")),
        ("INV-7", ("무오염 재시작",
                   "start/stop 반복 후에도 이전 세션의 promise·큐·버퍼 풀·통계가 남지 않음")),
    ]
)

SPEC_KEYS = ("spec_req", "spec_inv", "spec_title", "spec_given", "spec_when", "spec_then")
STANDARD_TEST_KEYS = {
    "name", "status", "result", "timestamp", "time", "classname", "failures",
    "value_param", "type_param", "file", "line", "properties",
}
ID_PATTERN = re.compile(r"^(REQ-3\.[0-9]+|INV-[0-9]+)$")


# ---------------------------------------------------------------- model


class Run:
    """One test case observed in one variant."""

    __slots__ = ("status", "time_ms", "failures")

    def __init__(self, status: str, time_ms: float, failures: List[str]):
        self.status = status
        self.time_ms = time_ms
        self.failures = failures

    def to_json(self) -> dict:
        return {"status": self.status, "time_ms": round(self.time_ms, 3), "failures": self.failures}


class TestCase:
    __slots__ = ("binary", "suite", "name", "spec", "metrics", "runs")

    def __init__(self, binary: str, suite: str, name: str):
        self.binary = binary
        self.suite = suite
        self.name = name
        self.spec: Dict[str, str] = {}
        self.metrics: "OrderedDict[str, str]" = OrderedDict()
        self.runs: Dict[str, Run] = {}

    @property
    def test_id(self) -> str:
        return f"{self.suite}.{self.name}"

    @property
    def key(self) -> Tuple[str, str, str]:
        return (self.binary, self.suite, self.name)

    @property
    def anchor(self) -> str:
        return "t-" + re.sub(r"[^a-z0-9]+", "-", f"{self.binary}-{self.suite}-{self.name}".lower()).strip("-")

    @property
    def annotated(self) -> bool:
        return bool(self.spec.get("spec_title") or self.spec.get("spec_req"))

    def ids(self, key: str) -> List[str]:
        raw = self.spec.get(key, "")
        return [part.strip() for part in raw.split(",") if part.strip()]

    @property
    def reqs(self) -> List[str]:
        return self.ids("spec_req")

    @property
    def invs(self) -> List[str]:
        return self.ids("spec_inv")

    def primary(self) -> Optional[Run]:
        return self.runs.get("release")

    def status(self, variant: str = "release") -> Optional[str]:
        run = self.runs.get(variant)
        return run.status if run else None

    def overall_status(self) -> str:
        statuses = [run.status for run in self.runs.values()]
        if FAIL in statuses:
            return FAIL
        if PASS in statuses:
            return PASS
        if SKIP in statuses:
            return SKIP
        return DISABLED


class Collection:
    def __init__(self) -> None:
        self.tests: "OrderedDict[Tuple[str, str, str], TestCase]" = OrderedDict()
        self.files: Dict[str, List[str]] = {variant: [] for variant in VARIANTS}
        self.binaries: Dict[str, List[str]] = {variant: [] for variant in VARIANTS}
        self.wall_ms: Dict[str, float] = {variant: 0.0 for variant in VARIANTS}
        self.warnings: List[str] = []

    def get(self, binary: str, suite: str, name: str) -> TestCase:
        key = (binary, suite, name)
        if key not in self.tests:
            self.tests[key] = TestCase(binary, suite, name)
        return self.tests[key]

    def variants_present(self) -> List[str]:
        return [variant for variant in VARIANTS if self.files[variant]]

    def cases(self) -> List[TestCase]:
        return list(self.tests.values())


# ---------------------------------------------------------------- parsing


def parse_time_ms(value: object) -> float:
    if isinstance(value, (int, float)):
        return float(value) * 1000.0
    if isinstance(value, str):
        text = value.strip()
        if text.endswith("s"):
            text = text[:-1]
        try:
            return float(text) * 1000.0
        except ValueError:
            return 0.0
    return 0.0


_LATIN1_HIGH = re.compile("[\u0080-ÿ]")


def fix_utf8(text: str) -> str:
    """Repairs UTF-8 that GoogleTest escaped byte by byte.

    GoogleTest 1.11 writes every byte >= 0x80 of a property or failure message
    as its own ``\\u00XX`` escape, so json.load() yields one Latin-1 character
    per UTF-8 byte ("상" becomes "ì\\x83\\x81"). When the string round-trips
    through Latin-1 into valid UTF-8 it is decoded back; anything else (real
    Latin-1 text, already decoded Unicode) is returned unchanged.
    """
    if not _LATIN1_HIGH.search(text):
        return text
    try:
        return text.encode("latin-1").decode("utf-8")
    except (UnicodeEncodeError, UnicodeDecodeError):
        return text


def classify(test: dict) -> Tuple[str, List[str]]:
    failures: List[str] = []
    for failure in test.get("failures") or []:
        if isinstance(failure, dict):
            failures.append(fix_utf8(str(failure.get("failure") or failure.get("message") or "failure")))
        else:
            failures.append(fix_utf8(str(failure)))
    status = str(test.get("status", "RUN")).upper()
    result = str(test.get("result", "COMPLETED")).upper()
    if failures:
        return FAIL, failures
    if status == "NOTRUN" or result == "SUPPRESSED":
        return DISABLED, failures
    if result == "SKIPPED":
        return SKIP, failures
    return PASS, failures


def extract_properties(test: dict) -> Dict[str, str]:
    props: Dict[str, str] = {}
    for key, value in test.items():
        if key not in STANDARD_TEST_KEYS:
            props[key] = "" if value is None else str(value)
    # Newer GoogleTest releases may emit a "properties" list or mapping.
    extra = test.get("properties")
    if isinstance(extra, dict):
        for key, value in extra.items():
            props[str(key)] = "" if value is None else str(value)
    elif isinstance(extra, list):
        for item in extra:
            if isinstance(item, dict) and "name" in item:
                props[str(item["name"])] = str(item.get("value", ""))
    return {fix_utf8(key): fix_utf8(value) for key, value in props.items()}


def load_report(path: Path) -> Optional[dict]:
    try:
        with path.open(encoding="utf-8") as handle:
            data = json.load(handle)
    except (OSError, UnicodeDecodeError, json.JSONDecodeError):
        return None
    if not isinstance(data, dict) or not isinstance(data.get("testsuites"), list):
        return None
    return data


def ingest_dir(collection: Collection, variant: str, directory: Path) -> int:
    """Loads every GTest JSON report of a directory. Returns the file count."""
    loaded = 0
    for path in sorted(directory.glob("*.json")):
        report = load_report(path)
        if report is None:
            collection.warnings.append(f"{variant}: {path.name} is not a GoogleTest JSON report; skipped")
            continue
        # GoogleTest never writes "binary"; tools/run_gtest_docs.sh sets it on the
        # reports it synthesizes for crashes and nonzero exits.
        binary = str(report.get("binary") or path.stem)
        loaded += 1
        collection.files[variant].append(str(path))
        if binary not in collection.binaries[variant]:
            collection.binaries[variant].append(binary)
        collection.wall_ms[variant] += parse_time_ms(report.get("time", 0))
        for suite in report["testsuites"]:
            suite_name = str(suite.get("name", "?"))
            for test in suite.get("testsuite") or []:
                name = str(test.get("name", "?"))
                case = collection.get(binary, str(test.get("classname", suite_name)), name)
                status, failures = classify(test)
                if variant in case.runs:
                    collection.warnings.append(f"{variant}: duplicate result for {binary}:{case.test_id}; kept the last")
                case.runs[variant] = Run(status, parse_time_ms(test.get("time", 0)), failures)
                props = extract_properties(test)
                # The primary variant owns the specification; others only fill gaps.
                for key, value in props.items():
                    if key in SPEC_KEYS:
                        if variant == "release" or key not in case.spec:
                            case.spec[key] = value
                    elif key.startswith("metric_"):
                        metric = key[len("metric_"):]
                        if variant == "release" or metric not in case.metrics:
                            case.metrics[metric] = value
    return loaded


# ---------------------------------------------------------------- analysis


class Tally:
    __slots__ = ("total", "passed", "failed", "skipped", "disabled", "time_ms")

    def __init__(self) -> None:
        self.total = self.passed = self.failed = self.skipped = self.disabled = 0
        self.time_ms = 0.0

    def add(self, run: Run) -> None:
        self.total += 1
        self.time_ms += run.time_ms
        if run.status == PASS:
            self.passed += 1
        elif run.status == FAIL:
            self.failed += 1
        elif run.status == SKIP:
            self.skipped += 1
        else:
            self.disabled += 1

    def to_json(self) -> dict:
        return {
            "total": self.total, "passed": self.passed, "failed": self.failed,
            "skipped": self.skipped, "disabled": self.disabled, "time_ms": round(self.time_ms, 3),
        }


def tally(cases: Iterable[TestCase], variant: str) -> Tally:
    result = Tally()
    for case in cases:
        run = case.runs.get(variant)
        if run is not None:
            result.add(run)
    return result


def coverage(cases: List[TestCase], catalog: "OrderedDict[str, Tuple[str, str]]", field: str) -> "OrderedDict[str, dict]":
    table: "OrderedDict[str, dict]" = OrderedDict()
    for item_id, (title, description) in catalog.items():
        mapped = [case for case in cases if item_id in (case.reqs if field == "req" else case.invs)]
        entry = {"title": title, "description": description, "tests": mapped, "variants": {}}
        for variant in VARIANTS:
            runs = [case.runs[variant] for case in mapped if variant in case.runs]
            entry["variants"][variant] = {
                "total": len(runs),
                "passed": sum(1 for run in runs if run.status == PASS),
                "failed": sum(1 for run in runs if run.status == FAIL),
            }
        primary = entry["variants"]["release"]
        if not mapped:
            state = "NOT_COVERED"
        elif primary["passed"] == 0:
            state = "FAILING" if primary["failed"] else "NOT_RUN"
        elif primary["failed"] or any(entry["variants"][v]["failed"] for v in VARIANTS):
            state = "PARTIAL"
        else:
            state = "COVERED"
        entry["state"] = state
        table[item_id] = entry
    return table


COVERAGE_BADGE = {
    "COVERED": "✅ COVERED",
    "PARTIAL": "⚠️ PARTIAL",
    "FAILING": "❌ FAILING",
    "NOT_RUN": "⏭️ NOT RUN",
    "NOT_COVERED": "⛔ NOT COVERED",
}


def lint(cases: List[TestCase]) -> dict:
    unannotated = [f"{case.binary}:{case.test_id}" for case in cases if not case.annotated]
    unknown = []
    for case in cases:
        for item in case.reqs + case.invs:
            if not ID_PATTERN.match(item) or (item not in REQUIREMENTS and item not in INVARIANTS):
                unknown.append(f"{case.binary}:{case.test_id} -> {item}")
    incomplete = [
        f"{case.binary}:{case.test_id}"
        for case in cases
        if case.annotated and not all(case.spec.get(key) for key in ("spec_title", "spec_given", "spec_when", "spec_then"))
    ]
    return {"unannotated": unannotated, "unknown_ids": unknown, "incomplete_gwt": incomplete}


# ---------------------------------------------------------------- environment


def git_info(repo: Path) -> dict:
    def run(*args: str) -> Optional[str]:
        try:
            out = subprocess.run(
                ["git", "-C", str(repo), *args], capture_output=True, text=True, timeout=10, check=False
            )
        except (OSError, subprocess.SubprocessError):
            return None
        return out.stdout.strip() if out.returncode == 0 else None

    commit = run("rev-parse", "--short=12", "HEAD")
    if commit is None:
        return {"commit": "n/a", "branch": "n/a", "dirty": None, "note": "not a git repository"}
    branch = run("rev-parse", "--abbrev-ref", "HEAD") or "n/a"
    status = run("status", "--porcelain", "--untracked-files=no")
    return {"commit": commit, "branch": branch, "dirty": bool(status) if status is not None else None}


def parse_env_pairs(pairs: List[str]) -> "OrderedDict[str, str]":
    env: "OrderedDict[str, str]" = OrderedDict()
    for pair in pairs:
        key, sep, value = pair.partition("=")
        if sep and key.strip():
            env[key.strip()] = value.strip()
    return env


# ---------------------------------------------------------------- markdown helpers


def md(text: object) -> str:
    """Escapes text for a single Markdown table cell."""
    value = "" if text is None else str(text)
    value = value.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("|", "\\|")
    value = value.replace("\r\n", "\n").strip().replace("\n", "<br>")
    return value


def mermaid_label(text: str) -> str:
    return text.replace('"', "#quot;")


def mermaid_id(prefix: str, text: str) -> str:
    return prefix + re.sub(r"[^A-Za-z0-9]", "_", text)


def fmt_ms(value: float) -> str:
    if value >= 1000:
        return f"{value:,.0f}"
    if value >= 10:
        return f"{value:.0f}"
    return f"{value:.1f}" if value else "0"


def badge(label: str, message: str, color: str) -> str:
    def enc(text: str) -> str:
        return text.replace("-", "--").replace("_", "__").replace(" ", "%20").replace("/", "%2F").replace("+", "%2B")

    return f"![{label}: {message}](https://img.shields.io/badge/{enc(label)}-{enc(message)}-{color})"


def status_cell(case: TestCase, variant: str) -> str:
    status = case.status(variant)
    return "—" if status is None else f"{STATUS_ICON[status]} {status}"


def link(case: TestCase) -> str:
    return f"[`{case.test_id}`](#{case.anchor})"


# ---------------------------------------------------------------- rendering


def render_header(out: List[str], coll: Collection, ctx: dict) -> None:
    cases = coll.cases()
    primary = tally(cases, "release")
    failed_any = sum(1 for case in cases if case.overall_status() == FAIL)
    req_ok = sum(1 for entry in ctx["req"].values() if entry["state"] in ("COVERED", "PARTIAL"))
    inv_ok = sum(1 for entry in ctx["inv"].values() if entry["state"] in ("COVERED", "PARTIAL"))
    suites = {(case.binary, case.suite) for case in cases}

    out.append("# SV Recorder — 실행 가능한 테스트 명세서 (Living Documentation)")
    out.append("")
    out.append("> [!NOTE]")
    out.append("> 이 문서는 `tools/gen_gtest_docs.py`가 GoogleTest `--gtest_output=json` 실측 결과로 **자동 생성**합니다. "
               "직접 수정하지 말고 `bash tools/run_gtest_docs.sh`로 재생성하세요. 명세는 각 테스트의 "
               "`RecordProperty(spec_*)` 주석에서, 상태·시간·지표는 실제 실행에서 옵니다.")
    out.append("")
    color = "brightgreen" if failed_any == 0 else "red"
    out.append(" ".join([
        badge("tests", f"{primary.passed}/{primary.total} passed", color),
        badge("REQ", f"{req_ok}/{len(REQUIREMENTS)} covered", "brightgreen" if req_ok == len(REQUIREMENTS) else "orange"),
        badge("INV", f"{inv_ok}/{len(INVARIANTS)} covered", "brightgreen" if inv_ok == len(INVARIANTS) else "orange"),
        badge("variants", " + ".join(VARIANTS[v] for v in coll.variants_present()), "blue"),
    ]))
    out.append("")
    if failed_any:
        out.append("> [!CAUTION]")
        out.append(f"> **{failed_any}개 테스트가 FAIL** 상태입니다. 아래 [실패 목록](#실패-목록)을 확인하세요.")
        out.append("")
    if ctx["strict"]["enabled"] and ctx["strict"]["missing"]:
        out.append("> [!WARNING]")
        out.append("> `--strict-coverage`: 통과 테스트가 없는 항목 — " + ", ".join(f"`{m}`" for m in ctx["strict"]["missing"]))
        out.append("")

    out.append("## 1. 실행 요약")
    out.append("")
    out.append("| 항목 | 값 |")
    out.append("|---|---|")
    out.append(f"| 생성 시각 (UTC) | `{ctx['generated_at']}` |")
    git = ctx["git"]
    git_text = f"`{git['commit']}` ({git['branch']})" if git["commit"] != "n/a" else f"n/a — {git.get('note', '')}"
    if git.get("dirty"):
        git_text += " · 커밋되지 않은 변경 있음"
    out.append(f"| Git | {md(git_text)} |")
    out.append(f"| 생성 환경 | {md(ctx['host'])} |")
    for key, value in ctx["env"].items():
        out.append(f"| {md(key)} | {md(value)} |")
    out.append(f"| 테스트 바이너리 / 스위트 / 케이스 | {len({c.binary for c in cases})} / {len(suites)} / {len(cases)} |")
    out.append(f"| Release 결과 | ✅ PASS {primary.passed} · ❌ FAIL {primary.failed} · "
               f"⏭️ SKIP {primary.skipped} · ⏸️ DISABLED {primary.disabled} |")
    out.append(f"| 요구사항 / 불변식 커버리지 | REQ {req_ok}/{len(REQUIREMENTS)} · INV {inv_ok}/{len(INVARIANTS)} |")
    out.append("")
    out.append("### 1.1 빌드 변형 실행 매트릭스")
    out.append("")
    out.append("| 변형 | 바이너리 | 케이스 | ✅ PASS | ❌ FAIL | ⏭️ SKIP | ⏸️ DISABLED | 합계 시간 (s) | 판정 |")
    out.append("|---|---:|---:|---:|---:|---:|---:|---:|---|")
    for variant, label in VARIANTS.items():
        if not coll.files[variant]:
            out.append(f"| {label} | — | — | — | — | — | — | — | 미실행 |")
            continue
        t = tally(cases, variant)
        verdict = "✅ GREEN" if t.failed == 0 else "❌ RED"
        out.append(f"| {label} | {len(coll.binaries[variant])} | {t.total} | {t.passed} | {t.failed} | "
                   f"{t.skipped} | {t.disabled} | {coll.wall_ms[variant] / 1000:.2f} | {verdict} |")
    out.append("")
    out.append("<details><summary>바이너리별 결과</summary>")
    out.append("")
    out.append("| 바이너리 | " + " | ".join(VARIANTS[v] for v in VARIANTS) + " |")
    out.append("|---|" + "---|" * len(VARIANTS))
    binaries = sorted({case.binary for case in cases})
    for binary in binaries:
        cells = []
        own = [case for case in cases if case.binary == binary]
        for variant in VARIANTS:
            t = tally(own, variant)
            cells.append("—" if t.total == 0 else f"{'✅' if t.failed == 0 else '❌'} {t.passed}/{t.total}")
        out.append(f"| `{binary}` | " + " | ".join(cells) + " |")
    out.append("")
    out.append("</details>")
    out.append("")


def render_failures(out: List[str], coll: Collection) -> None:
    failing = [case for case in coll.cases() if case.overall_status() == FAIL]
    if not failing:
        return
    out.append("### 실패 목록")
    out.append("")
    out.append("| 테스트 | 바이너리 | 변형 | 첫 실패 메시지 |")
    out.append("|---|---|---|---|")
    for case in failing:
        for variant, run in case.runs.items():
            if run.status != FAIL:
                continue
            first = run.failures[0] if run.failures else ""
            out.append(f"| {link(case)} | `{case.binary}` | {VARIANTS[variant]} | {md(first[:400])} |")
    out.append("")


def render_traceability(out: List[str], title: str, intro: str, table: "OrderedDict[str, dict]", per_variant: bool) -> None:
    out.append(title)
    out.append("")
    out.append(intro)
    out.append("")
    if per_variant:
        out.append("| ID | 불변식 | 검증 GTest 케이스 | Release | ASan+UBSan | TSan | 상태 |")
        out.append("|---|---|---|---:|---:|---:|---|")
    else:
        out.append("| ID | 요구사항 명세 | 검증 GTest 케이스 | 통과 / 전체 | 상태 |")
        out.append("|---|---|---|---:|---|")
    for item_id, entry in table.items():
        tests = entry["tests"]
        listing = "<br>".join(
            f"{STATUS_ICON[case.overall_status()]} {link(case)}" for case in tests
        ) or "—"
        spec = f"**{md(entry['title'])}**<br>{md(entry['description'])}"
        if per_variant:
            cells = []
            for variant in VARIANTS:
                v = entry["variants"][variant]
                cells.append("—" if v["total"] == 0 else f"{'✅' if v['failed'] == 0 else '❌'} {v['passed']}/{v['total']}")
            out.append(f"| **{item_id}** | {spec} | {listing} | " + " | ".join(cells) +
                       f" | {COVERAGE_BADGE[entry['state']]} |")
        else:
            v = entry["variants"]["release"]
            out.append(f"| **{item_id}** | {spec} | {listing} | {v['passed']} / {v['total']} | "
                       f"{COVERAGE_BADGE[entry['state']]} |")
    out.append("")


def render_mermaid(out: List[str], coll: Collection) -> None:
    cases = coll.cases()
    out.append("## 4. 테스트 아키텍처")
    out.append("")
    out.append("```mermaid")
    out.append("flowchart TB")
    layers = [
        ("UNIT", "Unit 계층 — LSP Typed · GMock · Core (sv_unit_*)", lambda b: b.startswith("sv_unit")),
        ("INTEG", "Integration 계층 — Core E2E · Media · Bench · Net (sv_integration_*)",
         lambda b: b.startswith("sv_integration")),
        ("OTHER", "기타 GTest 바이너리", lambda b: not b.startswith(("sv_unit", "sv_integration"))),
    ]
    classes: Dict[str, List[str]] = {"pass": [], "fail": [], "idle": []}
    used_layers: List[str] = []
    for layer_id, label, accept in layers:
        binaries = sorted({case.binary for case in cases if accept(case.binary)})
        if not binaries and layer_id == "OTHER":
            continue
        used_layers.append(layer_id)
        out.append(f'    subgraph {layer_id}["{mermaid_label(label)}"]')
        out.append("        direction LR")
        if not binaries:
            node = f"{layer_id}_none"
            out.append(f'        {node}["{mermaid_label("이번 실행에 JSON 결과 없음")}"]')
            classes["idle"].append(node)
        for binary in binaries:
            own = [case for case in cases if case.binary == binary]
            t = tally(own, "release")
            failed = any(case.overall_status() == FAIL for case in own)
            node = mermaid_id("B_", binary)
            text = f"{binary}<br/>{len(own)} cases · {t.passed} pass"
            out.append(f'        {node}["{mermaid_label(text)}"]')
            classes["fail" if failed else "pass"].append(node)
        out.append("    end")
    out.append(f'    subgraph SMOKE["{mermaid_label("Smoke / E2E 계층")}"]')
    out.append("        direction LR")
    out.append(f'        S1["{mermaid_label("ctest -L smoke")}"]')
    out.append(f'        S2["{mermaid_label("tools/smoke_test.sh · tests/e2e (Compose)")}"]')
    out.append("    end")
    out.append(f'    subgraph DOCS["{mermaid_label("Living Documentation 파이프라인")}"]')
    out.append("        direction LR")
    out.append(f'        D1["{mermaid_label("RecordProperty spec_* · metric_*")}"]')
    out.append(f'        D2["{mermaid_label("--gtest_output=json (Release · ASan+UBSan · TSan)")}"]')
    out.append(f'        D3["{mermaid_label("tools/gen_gtest_docs.py")}"]')
    out.append(f'        D4["{mermaid_label("docs/TEST_SPECIFICATION.md")}"]')
    out.append(f'        D5["{mermaid_label("docs/reports/gtest/gtest_summary.json")}"]')
    out.append("        D1 --> D2 --> D3")
    out.append("        D3 --> D4")
    out.append("        D3 --> D5")
    out.append("    end")
    chain = [layer for layer in ("UNIT", "INTEG") if layer in used_layers] + ["SMOKE", "DOCS"]
    out.append("    " + " --> ".join(chain))
    if "OTHER" in used_layers:
        out.append("    OTHER --> DOCS")
    out.append(f'    TDD["{mermaid_label("tools/tdd_loop.sh — Red → Green → Refactor")}"] -.-> UNIT')
    out.append("    TDD -.-> D3")
    out.append("    classDef pass fill:#dcfce7,stroke:#15803d,color:#14532d")
    out.append("    classDef fail fill:#fee2e2,stroke:#b91c1c,color:#7f1d1d")
    out.append("    classDef idle fill:#f3f4f6,stroke:#9ca3af,color:#374151")
    for name, nodes in classes.items():
        if nodes:
            out.append(f"    class {','.join(nodes)} {name}")
    out.append("```")
    out.append("")


def render_bdd(out: List[str], coll: Collection) -> None:
    cases = coll.cases()
    present = coll.variants_present()
    out.append("## 5. 실행 가능한 BDD 명세서")
    out.append("")
    out.append("각 케이스의 Given / When / Then은 테스트 코드의 `SV_SPEC(...)`에서, 상태·소요 시간·지표는 이번 실행에서 "
               "자동으로 채워집니다.")
    out.append("")
    groups: "OrderedDict[Tuple[str, str], List[TestCase]]" = OrderedDict()
    for case in sorted(cases, key=lambda c: (c.binary, c.suite)):
        groups.setdefault((case.binary, case.suite), []).append(case)
    current_binary = None
    for (binary, suite), members in groups.items():
        if binary != current_binary:
            out.append(f"### `{binary}`")
            out.append("")
            current_binary = binary
        t = tally(members, "release")
        out.append(f"#### 스위트 `{suite}` — {t.passed}/{t.total} PASS · {fmt_ms(t.time_ms)} ms")
        out.append("")
        header = "| 상태 | 케이스 | 시나리오 | ms | REQ | INV |"
        sep = "|---|---|---|---:|---|---|"
        extra = [v for v in present if v != "release"]
        for variant in extra:
            header += f" {VARIANTS[variant]} |"
            sep += "---|"
        out.append(header)
        out.append(sep)
        for case in members:
            run = case.primary()
            ms = fmt_ms(run.time_ms) if run else "—"
            row = (f"| {status_cell(case, 'release')} | [`{case.name}`](#{case.anchor}) | "
                   f"{md(case.spec.get('spec_title', '')) or '_(명세 미부착)_'} | {ms} | "
                   f"{md(', '.join(case.reqs)) or '—'} | {md(', '.join(case.invs)) or '—'} |")
            for variant in extra:
                row += f" {status_cell(case, variant)} |"
            out.append(row)
        out.append("")
        for case in members:
            render_case(out, case, present)


def render_case(out: List[str], case: TestCase, present: List[str]) -> None:
    icon = STATUS_ICON[case.overall_status()]
    title = case.spec.get("spec_title") or "명세 미부착"
    out.append(f'<a id="{case.anchor}"></a>')
    out.append("")
    out.append(f"##### {icon} `{case.test_id}` — {md(title)}")
    out.append("")
    out.append("| 항목 | 내용 |")
    out.append("|---|---|")
    states = []
    for variant in present:
        run = case.runs.get(variant)
        if run is not None:
            states.append(f"{VARIANTS[variant]} {STATUS_ICON[run.status]} {run.status} ({fmt_ms(run.time_ms)} ms)")
    out.append(f"| 상태 | {' · '.join(states) or '미실행'} |")
    out.append(f"| 요구사항 | {md(', '.join(case.reqs)) or '—'} |")
    out.append(f"| 불변식 | {md(', '.join(case.invs)) or '—'} |")
    if case.annotated:
        out.append(f"| **Given** | {md(case.spec.get('spec_given', '')) or '—'} |")
        out.append(f"| **When** | {md(case.spec.get('spec_when', '')) or '—'} |")
        out.append(f"| **Then** | {md(case.spec.get('spec_then', '')) or '—'} |")
    else:
        out.append("| 명세 | ⚠️ `SV_SPEC(...)`가 부착되지 않았습니다 |")
    if case.metrics:
        metrics = " · ".join(f"`{md(name)}` = **{md(value)}**" for name, value in case.metrics.items())
        out.append(f"| 측정 지표 | {metrics} |")
    for variant, run in case.runs.items():
        if run.status == FAIL and run.failures:
            text = "\n\n".join(run.failures)
            if len(text) > 1500:
                text = text[:1500] + " …"
            out.append(f"| ❌ 실패 ({VARIANTS[variant]}) | <code>{md(text)}</code> |")
    out.append(f"| 바이너리 | `{case.binary}` |")
    out.append("")


def render_lint(out: List[str], findings: dict, warnings: List[str]) -> None:
    out.append("## 6. 명세 품질 점검")
    out.append("")
    out.append("| 점검 | 건수 |")
    out.append("|---|---:|")
    out.append(f"| `SV_SPEC` 미부착 케이스 | {len(findings['unannotated'])} |")
    out.append(f"| Given/When/Then 일부 누락 | {len(findings['incomplete_gwt'])} |")
    out.append(f"| 알 수 없는 REQ/INV ID | {len(findings['unknown_ids'])} |")
    out.append(f"| 입력 경고 | {len(warnings)} |")
    out.append("")
    details = [
        ("`SV_SPEC` 미부착", findings["unannotated"]),
        ("Given/When/Then 일부 누락", findings["incomplete_gwt"]),
        ("알 수 없는 ID", findings["unknown_ids"]),
        ("입력 경고", warnings),
    ]
    for label, items in details:
        if not items:
            continue
        out.append(f"<details><summary>{label} ({len(items)})</summary>")
        out.append("")
        for item in items:
            out.append(f"- `{item}`")
        out.append("")
        out.append("</details>")
        out.append("")


def render_tdd(out: List[str]) -> None:
    out.append("## 7. TDD 개발 워크플로우")
    out.append("")
    out.append("```mermaid")
    out.append("flowchart LR")
    out.append('    R["RED — 실패하는 GTest + SV_SPEC 작성"] --> G["GREEN — 최소 구현으로 통과"]')
    out.append('    G --> F["REFACTOR — 중복 제거 · 계약 유지"]')
    out.append('    F --> L["LIVING DOC — run_gtest_docs.sh로 명세 동기화"]')
    out.append("    L --> R")
    out.append("```")
    out.append("")
    out.append("1. **Red** — 요구사항(`REQ-3.x`)과 불변식(`INV-n`)을 먼저 정하고 `SV_SPEC(req, inv, title, given, when, then)`을 "
               "첫 줄에 둔 GTest를 작성합니다. `bash tools/tdd_loop.sh release 'Suite.*'`가 빨간 **RED** 배너와 실패 위치를 보여줘야 합니다.")
    out.append("2. **Green** — 테스트를 통과시키는 최소 구현을 넣고 같은 명령으로 초록 **GREEN** 배너를 확인합니다. "
               "증분 빌드(`cmake --build --preset <preset> --parallel 8`)만 수행하므로 루프가 빠릅니다.")
    out.append("3. **Refactor** — 동작을 유지한 채 구조를 정리합니다. 시간 민감 테스트는 `ctest --preset release -L integration`"
               "(RUN_SERIAL 유지)으로, 경쟁 조건은 `tsan` 프리셋으로 재확인합니다.")
    out.append("4. **Living Doc** — `--docs`를 붙이면 이 문서와 `gtest_summary.json`이 실측 결과로 재생성됩니다.")
    out.append("")
    out.append("```bash")
    out.append("# TDD 루프: 빌드 → 필터 실행 → (선택) 명세서 동기화")
    out.append("bash tools/tdd_loop.sh release 'CorePipelineE2E.*'")
    out.append("bash tools/tdd_loop.sh tsan 'BoundedQueue*:EncodeFanout*' --docs")
    out.append("")
    out.append("# 전체 Living Documentation 재생성 (Release + 있으면 ASan+UBSan/TSan 교차 표시)")
    out.append("bash tools/run_gtest_docs.sh")
    out.append("SV_DOCS_STRICT=1 bash tools/run_gtest_docs.sh   # REQ/INV 미커버 시 실패")
    out.append("")
    out.append("# 생성기 직접 호출")
    out.append("python3 tools/gen_gtest_docs.py --json-dir <release-json-dir> \\")
    out.append("    [--asan-json-dir <dir>] [--tsan-json-dir <dir>] \\")
    out.append("    --out-md docs/TEST_SPECIFICATION.md --out-json docs/reports/gtest/gtest_summary.json --strict-coverage")
    out.append("```")
    out.append("")
    out.append("| 종료 코드 | 의미 |")
    out.append("|---:|---|")
    out.append("| 0 | 모든 테스트 통과 (strict 모드면 모든 REQ/INV에 PASS 케이스 존재) |")
    out.append("| 1 | 한 변형 이상에서 FAIL 존재 |")
    out.append("| 2 | `--strict-coverage`: PASS 케이스가 없는 REQ/INV 존재 |")
    out.append("| 3 | 1과 2 동시 |")
    out.append("| 4 | 입력 오류 (읽을 수 있는 GTest JSON 없음) |")
    out.append("")


def render_markdown(coll: Collection, ctx: dict) -> str:
    out: List[str] = []
    render_header(out, coll, ctx)
    render_failures(out, coll)
    render_traceability(
        out, "## 2. 요구사항 추적표 (Requirement Traceability Matrix)",
        "과제 원문 §3 요구사항(`REQ-3.1`~`REQ-3.7`)마다 이를 검증하는 GTest 케이스와 Release 통과 수를 자동 집계합니다.",
        ctx["req"], per_variant=False,
    )
    render_traceability(
        out, "## 3. 7대 설계 불변식 추적표",
        "설계안 §1의 불변식(`INV-1`~`INV-7`)마다 검증 케이스와 빌드 변형별 통과 수(Release / ASan+UBSan / TSan)를 보여줍니다. "
        "`—`는 해당 변형에서 그 케이스를 실행하지 않았음을 뜻합니다(TSan 프리셋은 sv_core 전용).",
        ctx["inv"], per_variant=True,
    )
    render_mermaid(out, coll)
    render_bdd(out, coll)
    render_lint(out, ctx["lint"], coll.warnings)
    render_tdd(out)
    out.append("---")
    out.append("")
    out.append(f"_Generated by `tools/gen_gtest_docs.py` (schema v{SCHEMA_VERSION}) at {ctx['generated_at']}._")
    out.append("")
    return "\n".join(out)


# ---------------------------------------------------------------- summary json


def summary_json(coll: Collection, ctx: dict, exit_code: int) -> dict:
    cases = coll.cases()

    def coverage_json(table: "OrderedDict[str, dict]") -> dict:
        return OrderedDict(
            (item_id, {
                "title": entry["title"],
                "description": entry["description"],
                "state": entry["state"],
                "tests": [f"{case.binary}:{case.test_id}" for case in entry["tests"]],
                "variants": entry["variants"],
            })
            for item_id, entry in table.items()
        )

    return OrderedDict([
        ("schema_version", SCHEMA_VERSION),
        ("generated_at", ctx["generated_at"]),
        ("git", ctx["git"]),
        ("host", ctx["host"]),
        ("environment", ctx["env"]),
        ("variants", OrderedDict(
            (variant, {
                "label": VARIANTS[variant],
                "files": coll.files[variant],
                "binaries": coll.binaries[variant],
                "wall_time_ms": round(coll.wall_ms[variant], 3),
                "totals": tally(cases, variant).to_json(),
            })
            for variant in VARIANTS if coll.files[variant]
        )),
        ("requirements", coverage_json(ctx["req"])),
        ("invariants", coverage_json(ctx["inv"])),
        ("tests", [
            OrderedDict([
                ("id", case.test_id),
                ("binary", case.binary),
                ("suite", case.suite),
                ("name", case.name),
                ("status", case.overall_status()),
                ("spec", {key[len("spec_"):]: case.spec.get(key, "") for key in SPEC_KEYS}),
                ("req", case.reqs),
                ("inv", case.invs),
                ("metrics", case.metrics),
                ("runs", {variant: run.to_json() for variant, run in case.runs.items()}),
            ])
            for case in cases
        ]),
        ("lint", ctx["lint"]),
        ("warnings", coll.warnings),
        ("strict_coverage", ctx["strict"]),
        ("exit_code", exit_code),
    ])


# ---------------------------------------------------------------- main


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Render docs/TEST_SPECIFICATION.md from GoogleTest JSON reports (Living Documentation).")
    parser.add_argument("--json-dir", action="append", required=True, type=Path,
                        help="directory of primary (Release) --gtest_output=json reports; repeatable")
    parser.add_argument("--asan-json-dir", type=Path, help="optional ASan+UBSan report directory")
    parser.add_argument("--tsan-json-dir", type=Path, help="optional Clang TSan report directory")
    parser.add_argument("--out-md", type=Path, default=Path("docs/TEST_SPECIFICATION.md"))
    parser.add_argument("--out-json", type=Path, default=Path("docs/reports/gtest/gtest_summary.json"))
    parser.add_argument("--strict-coverage", action="store_true",
                        help="fail unless every REQ-3.1..3.7 and INV-1..7 has at least one passing test")
    parser.add_argument("--env", action="append", default=[], metavar="KEY=VALUE",
                        help="extra environment row for the summary table; repeatable")
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parent.parent,
                        help="repository root used for git metadata")
    parser.add_argument("--generated-at", help="override the UTC generation timestamp (RFC 3339)")
    return parser


def main(argv: Optional[List[str]] = None) -> int:
    args = build_parser().parse_args(argv)
    coll = Collection()

    primary_files = 0
    for directory in args.json_dir:
        if not directory.is_dir():
            print(f"gen_gtest_docs: --json-dir {directory} is not a directory", file=sys.stderr)
            return EXIT_INPUT_ERROR
        primary_files += ingest_dir(coll, "release", directory)
    if primary_files == 0:
        print("gen_gtest_docs: no GoogleTest JSON report found in --json-dir", file=sys.stderr)
        return EXIT_INPUT_ERROR
    for variant, directory in (("asan", args.asan_json_dir), ("tsan", args.tsan_json_dir)):
        if directory is None:
            continue
        if not directory.is_dir():
            coll.warnings.append(f"{variant}: {directory} is not a directory; variant skipped")
            continue
        if ingest_dir(coll, variant, directory) == 0:
            coll.warnings.append(f"{variant}: no GoogleTest JSON report in {directory}")

    cases = coll.cases()
    req = coverage(cases, REQUIREMENTS, "req")
    inv = coverage(cases, INVARIANTS, "inv")
    missing = [item for item, entry in list(req.items()) + list(inv.items())
               if entry["variants"]["release"]["passed"] == 0]
    generated_at = args.generated_at or _dt.datetime.now(_dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    ctx = {
        "generated_at": generated_at,
        "git": git_info(args.repo),
        "host": f"{platform.system()} {platform.release()} · {platform.machine()} · Python {platform.python_version()}",
        "env": parse_env_pairs(args.env),
        "req": req,
        "inv": inv,
        "lint": lint(cases),
        "strict": {"enabled": bool(args.strict_coverage), "ok": not missing, "missing": missing},
    }

    failed = [case for case in cases if case.overall_status() == FAIL]
    exit_code = EXIT_OK
    if failed:
        exit_code |= EXIT_TEST_FAILURE
    if args.strict_coverage and missing:
        exit_code |= EXIT_COVERAGE_GAP

    markdown = render_markdown(coll, ctx)
    args.out_md.parent.mkdir(parents=True, exist_ok=True)
    with args.out_md.open("w", encoding="utf-8", newline="\n") as handle:
        handle.write(markdown)
    args.out_json.parent.mkdir(parents=True, exist_ok=True)
    with args.out_json.open("w", encoding="utf-8", newline="\n") as handle:
        json.dump(summary_json(coll, ctx, exit_code), handle, ensure_ascii=False, indent=2)
        handle.write("\n")

    primary = tally(cases, "release")
    print(f"gen_gtest_docs: {primary.passed}/{primary.total} passed (release), "
          f"{len(failed)} failing case(s) across variants, "
          f"REQ {sum(1 for e in req.values() if e['variants']['release']['passed'])}/{len(req)}, "
          f"INV {sum(1 for e in inv.values() if e['variants']['release']['passed'])}/{len(inv)}")
    for case in failed:
        print(f"  FAIL {case.binary}:{case.test_id}", file=sys.stderr)
    if args.strict_coverage and missing:
        print("gen_gtest_docs: --strict-coverage gap: " + ", ".join(missing), file=sys.stderr)
    for warning in coll.warnings:
        print(f"gen_gtest_docs: warning: {warning}", file=sys.stderr)
    print(f"gen_gtest_docs: wrote {args.out_md} and {args.out_json}")
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
