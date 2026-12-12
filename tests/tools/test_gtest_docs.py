#!/usr/bin/env python3
"""Self-regression tests for the Living Documentation generator.

``tools/gen_gtest_docs.py`` turns GoogleTest ``--gtest_output=json`` reports
(with ``RecordProperty`` spec_* / metric_* keys) into
``docs/TEST_SPECIFICATION.md`` and ``gtest_summary.json``. These tests feed it
synthetic reports shaped exactly like GoogleTest 1.11 output and check the
rendered document and the exit codes.

Run with only the standard library::

    python3 -m unittest tests/tools/test_gtest_docs.py -v
"""

from __future__ import annotations

import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Dict, List, Optional

ROOT = Path(__file__).resolve().parents[2]
GENERATOR = ROOT / "tools" / "gen_gtest_docs.py"

ALL_REQ = [f"REQ-3.{n}" for n in range(1, 8)]
ALL_INV = [f"INV-{n}" for n in range(1, 8)]


def case(name: str, req: str, inv: str = "", *, title: Optional[str] = None, failures: Optional[List[str]] = None,
         status: str = "RUN", result: str = "COMPLETED", time: str = "0.012s",
         metrics: Optional[Dict[str, str]] = None, spec: bool = True) -> dict:
    """One GoogleTest 1.11 test object; properties are inline keys."""
    test = {"name": name, "status": status, "result": result, "timestamp": "2026-12-12T00:00:00Z", "time": time}
    if spec:
        test.update({
            "spec_req": req,
            "spec_inv": inv,
            "spec_title": title or f"시나리오 {name}",
            "spec_given": f"Given-{name}",
            "spec_when": f"When-{name}",
            "spec_then": f"Then-{name}",
        })
    for key, value in (metrics or {}).items():
        test[f"metric_{key}"] = value
    if failures:
        test["failures"] = [{"failure": text, "type": ""} for text in failures]
    return test


def report(suites: Dict[str, List[dict]], binary: Optional[str] = None) -> dict:
    testsuites = []
    total = failures = 0
    for suite_name, tests in suites.items():
        for test in tests:
            test.setdefault("classname", suite_name)
        n_fail = sum(1 for test in tests if test.get("failures"))
        total += len(tests)
        failures += n_fail
        testsuites.append({
            "name": suite_name, "tests": len(tests), "failures": n_fail, "disabled": 0, "errors": 0,
            "timestamp": "2026-12-12T00:00:00Z", "time": "0.1s", "testsuite": tests,
        })
    data = {
        "tests": total, "failures": failures, "disabled": 0, "errors": 0,
        "timestamp": "2026-12-12T00:00:00Z", "time": "1.5s", "name": "AllTests", "testsuites": testsuites,
    }
    if binary:
        data["binary"] = binary
    return data


def full_unit_report(drop: str = "") -> dict:
    """Unit binary covering REQ-3.1..3.4 and INV-1..4, INV-6, INV-7."""
    tests = [
        case("AssemblerAcceptsTwoMsBoundary", "REQ-3.2", "INV-4", title="2 ms 경계 | 정확히 통과",
             metrics={"offset_ns": "2000000"}),
        case("SourcesAreSubstitutable", "REQ-3.1", ""),
        case("WriterCommitsWholeSegments", "REQ-3.3", "INV-1,INV-2"),
        case("AccountingIdentityHolds", "REQ-3.2", "INV-3"),
        case("QueueCloseWakesEveryone", "REQ-3.2", "INV-6"),
        case("HundredRestartsAreClean", "REQ-3.2", "INV-7", metrics={"cycles": "100"}),
        case("ReporterPostsOnGrid", "REQ-3.4", ""),
    ]
    tests = [test for test in tests if drop not in (test.get("spec_req", "") + "," + test.get("spec_inv", ""))
             or not drop]
    return report({"CoreSpec": tests})


def full_integration_report(failing: bool = False, drop: str = "") -> dict:
    """Integration binary covering REQ-3.5..3.7 and INV-5."""
    e2e_failures = ["test_core_pipeline_e2e.cpp:340\nExpected equality of these values:\n  sets.size()\n    Which is: 149\n  150U"] \
        if failing else None
    tests = [
        case("ParseCommandStartStop", "REQ-3.5,REQ-3.6", ""),
        case("ThreeChannelSessionCommits", "REQ-3.2,REQ-3.7", "INV-5,INV-1",
             failures=e2e_failures, time="6.230s", metrics={"accepted_sets": "148", "max_offset_ms": "0.75"}),
    ]
    if drop:
        tests = [test for test in tests if drop not in test["spec_req"]]
    return report({"IntegrationSpec": tests})


class GeneratorHarness(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="gtest_docs_")
        self.tmp = Path(self._tmp.name)
        self.release = self.tmp / "release"
        self.tsan = self.tmp / "tsan"
        self.asan = self.tmp / "asan"
        for directory in (self.release, self.tsan, self.asan):
            directory.mkdir()
        self.out_md = self.tmp / "out" / "TEST_SPECIFICATION.md"
        self.out_json = self.tmp / "out" / "reports" / "gtest_summary.json"

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def write(self, directory: Path, name: str, data: dict) -> None:
        (directory / f"{name}.json").write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")

    def run_generator(self, *extra: str, tsan: bool = False, asan: bool = False) -> subprocess.CompletedProcess:
        cmd = [sys.executable, "-I", str(GENERATOR), "--json-dir", str(self.release),
               "--out-md", str(self.out_md), "--out-json", str(self.out_json),
               "--generated-at", "2026-12-12T00:00:00Z", "--env", "preset=unit-test", *extra]
        if tsan:
            cmd += ["--tsan-json-dir", str(self.tsan)]
        if asan:
            cmd += ["--asan-json-dir", str(self.asan)]
        return subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", timeout=60, check=False)

    def markdown(self) -> str:
        return self.out_md.read_text(encoding="utf-8")

    def summary(self) -> dict:
        return json.loads(self.out_json.read_text(encoding="utf-8"))

    @staticmethod
    def row(markdown: str, item_id: str) -> str:
        match = re.search(rf"^\| \*\*{re.escape(item_id)}\*\* \|.*$", markdown, re.MULTILINE)
        assert match is not None, f"no table row for {item_id}"
        return match.group(0)

    def write_full_coverage(self, *, failing: bool = False) -> None:
        self.write(self.release, "sv_unit_core", full_unit_report())
        self.write(self.release, "sv_integration_core", full_integration_report(failing=failing))


class RendersSpecification(GeneratorHarness):
    def test_full_report_contains_rtm_invariants_gwt_metrics_and_mermaid(self) -> None:
        self.write_full_coverage()
        # TSan only runs the core unit binary (the tsan preset is sv_core only).
        self.write(self.tsan, "sv_unit_core", full_unit_report())
        proc = self.run_generator("--strict-coverage", tsan=True)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        md = self.markdown()

        # 1. header and execution matrix
        self.assertIn("실행 가능한 테스트 명세서", md)
        self.assertIn("`2026-12-12T00:00:00Z`", md)
        self.assertIn("| preset | unit-test |", md)
        self.assertRegex(md, r"\| Release \| 2 \| 9 \| 9 \| 0 \| 0 \| 0 \| [0-9.]+ \| ✅ GREEN \|")
        self.assertRegex(md, r"\| Clang TSan \| 1 \| 7 \| 7 \| 0 \|")
        self.assertIn("| ASan+UBSan | — | — |", md)

        # 2. requirement traceability matrix: every REQ is covered
        self.assertIn("요구사항 추적표 (Requirement Traceability Matrix)", md)
        for req in ALL_REQ:
            self.assertIn("✅ COVERED", self.row(md, req), req)
        self.assertIn("`IntegrationSpec.ParseCommandStartStop`", self.row(md, "REQ-3.5"))
        self.assertRegex(self.row(md, "REQ-3.2"), r"\| 5 / 5 \|")

        # 3. invariants with per-variant results
        self.assertIn("7대 설계 불변식 추적표", md)
        for inv in ALL_INV:
            self.assertIn("✅ COVERED", self.row(md, inv), inv)
        self.assertRegex(self.row(md, "INV-7"), r"\| ✅ 1/1 \| — \| ✅ 1/1 \|")
        self.assertRegex(self.row(md, "INV-5"), r"\| ✅ 1/1 \| — \| — \|", "INV-5 is not run under TSan")

        # 4. mermaid architecture diagram
        self.assertIn("```mermaid\nflowchart TB", md)
        self.assertIn('subgraph UNIT["', md)
        self.assertIn('B_sv_unit_core["sv_unit_core<br/>7 cases · 7 pass"]', md)

        # 5. executable BDD specification
        self.assertIn("실행 가능한 BDD 명세서", md)
        for text in ("Given-QueueCloseWakesEveryone", "When-QueueCloseWakesEveryone", "Then-QueueCloseWakesEveryone"):
            self.assertIn(text, md)
        self.assertIn("| **Given** | Given-ThreeChannelSessionCommits |", md)
        self.assertIn("`accepted_sets` = **148**", md)
        self.assertIn("`max_offset_ms` = **0.75**", md)
        self.assertIn("`cycles` = **100**", md)
        self.assertIn("Release ✅ PASS (6,230 ms)", md)
        self.assertIn("Clang TSan ✅ PASS", md)
        self.assertIn("2 ms 경계 \\| 정확히 통과", md, "pipes in titles are escaped for tables")

        # 6. TDD workflow
        self.assertIn("TDD 개발 워크플로우", md)
        self.assertIn("tools/tdd_loop.sh", md)
        self.assertIn("tools/run_gtest_docs.sh", md)

        summary = self.summary()
        self.assertEqual(summary["exit_code"], 0)
        self.assertEqual(summary["variants"]["release"]["totals"]["passed"], 9)
        self.assertEqual(summary["variants"]["tsan"]["totals"]["total"], 7)
        self.assertTrue(summary["strict_coverage"]["ok"])
        self.assertEqual({k: v["state"] for k, v in summary["requirements"].items()}, {r: "COVERED" for r in ALL_REQ})
        self.assertEqual({k: v["state"] for k, v in summary["invariants"].items()}, {i: "COVERED" for i in ALL_INV})
        e2e = next(test for test in summary["tests"] if test["name"] == "ThreeChannelSessionCommits")
        self.assertEqual(e2e["metrics"]["accepted_sets"], "148")
        self.assertEqual(e2e["spec"]["given"], "Given-ThreeChannelSessionCommits")
        self.assertAlmostEqual(e2e["runs"]["release"]["time_ms"], 6230.0)

    def test_mermaid_labels_are_quoted(self) -> None:
        self.write_full_coverage()
        self.assertEqual(self.run_generator().returncode, 0)
        md = self.markdown()
        blocks = re.findall(r"```mermaid\n(.*?)```", md, re.DOTALL)
        self.assertGreaterEqual(len(blocks), 2)
        for block in blocks:
            for line in block.splitlines():
                for match in re.finditer(r"\b[A-Za-z_][A-Za-z0-9_]*\[", line):
                    following = line[match.end():match.end() + 1]
                    self.assertEqual(following, '"', f"unquoted mermaid label: {line.strip()}")

    def test_unannotated_and_unknown_ids_are_linted(self) -> None:
        self.write_full_coverage()
        self.write(self.release, "sv_unit_extra", report({"Extra": [
            case("NoSpec", "", spec=False),
            case("Typo", "REQ-3.9", "INV-8"),
        ]}))
        proc = self.run_generator()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        md = self.markdown()
        self.assertIn("| `SV_SPEC` 미부착 케이스 | 1 |", md)
        self.assertIn("| 알 수 없는 REQ/INV ID | 2 |", md)
        self.assertIn("_(명세 미부착)_", md)


class StrictCoverage(GeneratorHarness):
    def test_missing_requirement_fails_strict_coverage(self) -> None:
        self.write(self.release, "sv_unit_core", full_unit_report())
        self.write(self.release, "sv_integration_core", full_integration_report(drop="REQ-3.5"))
        proc = self.run_generator("--strict-coverage")
        self.assertEqual(proc.returncode, 2, proc.stdout + proc.stderr)
        self.assertIn("REQ-3.5", proc.stderr)
        md = self.markdown()
        self.assertIn("⛔ NOT COVERED", self.row(md, "REQ-3.5"))
        self.assertIn("`--strict-coverage`", md)
        summary = self.summary()
        self.assertFalse(summary["strict_coverage"]["ok"])
        self.assertIn("REQ-3.5", summary["strict_coverage"]["missing"])
        self.assertEqual(summary["exit_code"], 2)

    def test_missing_invariant_fails_strict_coverage(self) -> None:
        self.write(self.release, "sv_unit_core", full_unit_report(drop="INV-7"))
        self.write(self.release, "sv_integration_core", full_integration_report())
        self.assertEqual(self.run_generator("--strict-coverage").returncode, 2)
        self.assertIn("⛔ NOT COVERED", self.row(self.markdown(), "INV-7"))

    def test_gap_without_strict_flag_is_reported_but_not_fatal(self) -> None:
        self.write(self.release, "sv_unit_core", full_unit_report())
        self.write(self.release, "sv_integration_core", full_integration_report(drop="REQ-3.5"))
        self.assertEqual(self.run_generator().returncode, 0)
        self.assertIn("⛔ NOT COVERED", self.row(self.markdown(), "REQ-3.5"))

    def test_requirement_mapped_only_to_failing_tests_is_not_covered(self) -> None:
        self.write(self.release, "sv_unit_core", full_unit_report())
        self.write(self.release, "sv_integration_core", full_integration_report(failing=True))
        # INV-5 and REQ-3.7 are mapped only to the failing E2E case.
        proc = self.run_generator("--strict-coverage")
        self.assertEqual(proc.returncode, 3, "test failure (1) and coverage gap (2)")
        md = self.markdown()
        self.assertIn("❌ FAILING", self.row(md, "INV-5"))
        self.assertIn("❌ FAILING", self.row(md, "REQ-3.7"))
        self.assertEqual(set(self.summary()["strict_coverage"]["missing"]), {"REQ-3.7", "INV-5"})


class FailureReporting(GeneratorHarness):
    def test_failing_case_is_marked_fail_and_exits_nonzero(self) -> None:
        self.write_full_coverage(failing=True)
        proc = self.run_generator()
        self.assertEqual(proc.returncode, 1, proc.stdout + proc.stderr)
        self.assertIn("FAIL sv_integration_core:IntegrationSpec.ThreeChannelSessionCommits", proc.stderr)
        md = self.markdown()
        self.assertIn("> [!CAUTION]", md)
        self.assertIn("### 실패 목록", md)
        self.assertIn("##### ❌ `IntegrationSpec.ThreeChannelSessionCommits`", md)
        self.assertIn("Release ❌ FAIL", md)
        self.assertIn("Which is: 149", md)
        self.assertRegex(md, r"\| Release \| 2 \| 9 \| 8 \| 1 \| 0 \| 0 \| [0-9.]+ \| ❌ RED \|")
        self.assertIn("⚠️ PARTIAL", self.row(md, "REQ-3.2"))
        self.assertIn("❌ FAILING", self.row(md, "INV-5"))
        summary = self.summary()
        self.assertEqual(summary["exit_code"], 1)
        self.assertEqual(summary["variants"]["release"]["totals"]["failed"], 1)
        e2e = next(test for test in summary["tests"] if test["name"] == "ThreeChannelSessionCommits")
        self.assertEqual(e2e["status"], "FAIL")

    def test_tsan_only_failure_is_cross_marked(self) -> None:
        self.write_full_coverage()
        tsan = full_unit_report()
        restart = next(t for t in tsan["testsuites"][0]["testsuite"] if t["name"] == "HundredRestartsAreClean")
        restart["failures"] = [{"failure": "WARNING: ThreadSanitizer: data race", "type": ""}]
        self.write(self.tsan, "sv_unit_core", tsan)
        proc = self.run_generator(tsan=True)
        self.assertEqual(proc.returncode, 1)
        md = self.markdown()
        self.assertRegex(self.row(md, "INV-7"), r"\| ✅ 1/1 \| — \| ❌ 0/1 \| ⚠️ PARTIAL \|")
        self.assertIn("Clang TSan ❌ FAIL", md)
        self.assertIn("ThreadSanitizer: data race", md)
        self.assertRegex(md, r"\| Clang TSan \| 1 \| 7 \| 6 \| 1 \|.*❌ RED \|")

    def test_asan_variant_is_cross_marked(self) -> None:
        self.write_full_coverage()
        self.write(self.asan, "sv_unit_core", full_unit_report())
        self.assertEqual(self.run_generator(asan=True).returncode, 0)
        md = self.markdown()
        self.assertRegex(md, r"\| ASan\+UBSan \| 1 \| 7 \| 7 \| 0 \|")
        self.assertRegex(self.row(md, "INV-6"), r"\| ✅ 1/1 \| ✅ 1/1 \| — \|")

    def test_synthesized_crash_report_names_its_binary(self) -> None:
        self.write_full_coverage()
        crash = report({"ProcessExit": [case("NoReport", "", spec=False,
                                             failures=["sv_unit_queue exited with code 134 without a valid JSON report"])]},
                       binary="sv_unit_queue")
        self.write(self.release, "sv_unit_queue__crash", crash)
        self.assertEqual(self.run_generator().returncode, 1)
        md = self.markdown()
        self.assertIn("| `sv_unit_queue` |", md)
        self.assertIn("exited with code 134", md)

    def test_skipped_and_disabled_cases_are_counted_separately(self) -> None:
        self.write_full_coverage()
        self.write(self.release, "sv_integration_media", report({"Media": [
            case("NeedsMjpgWriter", "REQ-3.1", result="SKIPPED"),
            case("DISABLED_Slow", "REQ-3.1", status="NOTRUN", result="SUPPRESSED", spec=False),
        ]}))
        self.assertEqual(self.run_generator().returncode, 0)
        md = self.markdown()
        self.assertIn("⏭️ SKIP 1 · ⏸️ DISABLED 1", md)
        self.assertRegex(md, r"\| Release \| 3 \| 11 \| 9 \| 0 \| 1 \| 1 \|")


class InputHandling(GeneratorHarness):
    def test_empty_json_dir_is_an_input_error(self) -> None:
        proc = self.run_generator()
        self.assertEqual(proc.returncode, 4)
        self.assertFalse(self.out_md.exists())

    def test_missing_json_dir_is_an_input_error(self) -> None:
        self.release.rmdir()
        self.assertEqual(self.run_generator().returncode, 4)

    def test_non_gtest_json_is_skipped_with_warning(self) -> None:
        self.write_full_coverage()
        (self.release / "notes.json").write_text('{"hello": "world"}', encoding="utf-8")
        (self.release / "broken.json").write_text("{not json", encoding="utf-8")
        proc = self.run_generator("--strict-coverage")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("notes.json is not a GoogleTest JSON report", proc.stderr)
        self.assertEqual(len(self.summary()["warnings"]), 2)

    def test_gtest_byte_escaped_utf8_is_repaired(self) -> None:
        # GoogleTest 1.11 escapes each UTF-8 byte as \u00XX: "상태" -> "ì\u0083\u0081í\u0083\u009C".
        def gtest_escape(text: str) -> str:
            return text.encode("utf-8").decode("latin-1")

        data = full_unit_report()
        first = data["testsuites"][0]["testsuite"][0]
        first["spec_title"] = gtest_escape("상태 JSON이 계약과 일치")
        first["spec_given"] = gtest_escape("Given — 3채널·25 fps")
        first["failures"] = [{"failure": gtest_escape("기대값 불일치"), "type": ""}]
        # ensure_ascii=True writes the \u00XX escapes exactly as GoogleTest does.
        (self.release / "sv_unit_core.json").write_text(json.dumps(data, indent=2), encoding="utf-8")
        self.write(self.release, "sv_integration_core", full_integration_report())
        raw = (self.release / "sv_unit_core.json").read_text(encoding="utf-8")
        self.assertIn("\\u00ec", raw.lower(), "fixture must look like GoogleTest output")
        self.assertEqual(self.run_generator().returncode, 1)
        md = self.markdown()
        self.assertIn("상태 JSON이 계약과 일치", md)
        self.assertIn("| **Given** | Given — 3채널·25 fps |", md)
        self.assertIn("기대값 불일치", md)
        self.assertNotIn("ì", md)

    def test_properties_list_format_is_accepted(self) -> None:
        # Some GoogleTest versions may group properties instead of inlining them.
        data = full_unit_report()
        for test in data["testsuites"][0]["testsuite"]:
            props = {k: test.pop(k) for k in list(test) if k.startswith(("spec_", "metric_"))}
            test["properties"] = [{"name": k, "value": v} for k, v in props.items()]
        self.write(self.release, "sv_unit_core", data)
        self.write(self.release, "sv_integration_core", full_integration_report())
        self.assertEqual(self.run_generator("--strict-coverage").returncode, 0)
        self.assertIn("`cycles` = **100**", self.markdown())


if __name__ == "__main__":
    unittest.main()
