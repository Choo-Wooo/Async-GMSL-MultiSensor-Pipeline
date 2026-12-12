#!/usr/bin/env bash
# Merge / quality gate (docs/INTEGRATED_DESIGN.md 4.1-8, 6.1 "Gate", ST-02/ST-03 Q).
#
#   bash tools/gate.sh [--repeat N] [--jobs N] [--skip-tidy] [--keep-going]
#
# Steps (each recorded PASS/FAIL/BLOCKED, all run unless a build they need failed):
#   1. preflight          tools present, build dirs not shared with another clone
#                         (CMakeCache CMAKE_HOME_DIRECTORY == this repo), no 9P build root
#   2. release            configure + build (-Werror) + ctest --no-tests=error
#   3. asan-ubsan         configure + build + ctest (halt on first report, leaks on)
#   4. tsan               configure + build + ctest under `setarch <arch> -R` (WSL2 ASLR,
#                         no sudo/sysctl), clang++ per CMakePresets.json
#   5. tsan-repeat        concurrency tests --repeat until-fail:N (default 50)
#   6. tsan-restart100    100x start/stop restart test under TSan
#   7. core-only          SV_CORE_ONLY=ON build + tests, binaries link no OpenCV/x264/curl/mosquitto
#   8. clang-tidy         analyzer/bugprone/performance/concurrency, warnings as errors
#   9. shellcheck         tools/*.sh tests/e2e/*.sh
#
# Output: $SV_DATA_ROOT/gate/<invocation>/{gate_results.json,results.tsv,logs/} and the
# symlink $SV_DATA_ROOT/gate/latest (read by smoke_test.sh for the 4-column verdict).
# Exit: 0 all PASS, 1 any FAIL, 2 any BLOCKED (and no FAIL).  Never calls sudo.
#
# CTest label conventions: "concurrency" (TSan repeat set; falls back to every
# TSan test), "restart100" (falls back to tests whose name matches "restart").

set -uo pipefail
shopt -s nullglob

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd -P)"
SV_BUILD_ROOT="${SV_BUILD_ROOT:-${HOME}/build/sv-recorder}"
SV_DATA_ROOT="${SV_DATA_ROOT:-${HOME}/sv-data}"
export SV_BUILD_ROOT SV_DATA_ROOT
export PYTHONDONTWRITEBYTECODE=1

REPEAT=50
JOBS="$(nproc 2>/dev/null || echo 4)"
SKIP_TIDY=0
KEEP_GOING=1

while [[ $# -gt 0 ]]; do
    case "$1" in
        --repeat) REPEAT="$2"; shift ;;
        --jobs) JOBS="$2"; shift ;;
        --skip-tidy) SKIP_TIDY=1 ;;
        --keep-going) KEEP_GOING=1 ;;
        --fail-fast) KEEP_GOING=0 ;;
        -h | --help) sed -n '2,28p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

INVOCATION="$(date -u +%Y%m%dT%H%M%SZ)-$$"
OUT="${SV_DATA_ROOT}/gate/${INVOCATION}"
LOGS="${OUT}/logs"
RESULTS="${OUT}/results.tsv"
mkdir -p "${LOGS}" || { echo "cannot create ${LOGS}" >&2; exit 2; }
: >"${RESULTS}"
# Durations use /proc/uptime (monotonic): the WSL2 wall clock was observed to
# jump by ~13 s and back during runs, which corrupts date-based timings.
mono_s() {
    local up _
    read -r up _ </proc/uptime
    echo "${up%.*}"
}
T0="$(mono_s)"

declare -A BUILT=()

log() { printf '[gate %s] %s\n' "$(date -u +%H:%M:%S)" "$*" >&2; }

record() {
    local step="$1" status="$2" secs="$3" msg="$4"
    msg="${msg//$'\t'/ }"
    msg="${msg//$'\n'/ | }"
    printf '%s\t%s\t%s\t%s\n' "${step}" "${status}" "${secs}" "${msg}" >>"${RESULTS}"
    printf '[gate] %-7s %-16s %s\n' "${status}" "${step}" "${msg}" >&2
    if [[ "${status}" == "FAIL" && "${KEEP_GOING}" == 0 ]]; then
        finish
    fi
}

# run_step STEP LOGNAME CMD... : returns command rc, output in LOGS/LOGNAME.log
run_step() {
    local logname="$2"
    shift 2
    "$@" >"${LOGS}/${logname}.log" 2>&1
}

tail_hint() { grep -E 'error|Error|FAILED|failed|warning:' "${LOGS}/$1.log" 2>/dev/null | head -n 3 | cut -c1-160 | tr '\n' ' '; }

# --- TSan ASLR workaround (WSL2 kernel 6.x: vm.mmap_rnd_bits > 28) -------------
TSAN_WRAP=()
ARCH="$(uname -m)"
if [[ "${ARCH}" == "x86_64" ]] && command -v setarch >/dev/null 2>&1 && setarch "${ARCH}" -R true 2>/dev/null; then
    TSAN_WRAP=(setarch "${ARCH}" -R)
fi

build_dir() { echo "${SV_BUILD_ROOT}/$1"; }

cache_owner_ok() {
    local cache="$1/CMakeCache.txt" home
    [[ -f "${cache}" ]] || return 0
    home="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "${cache}")"
    [[ -z "${home}" || "$(cd "${home}" 2>/dev/null && pwd -P)" == "${REPO_ROOT}" ]]
}

# ---------------------------------------------------------------------------
preflight() {
    local s0 missing=() t fstype
    s0="$(mono_s)"
    for t in cmake ninja ctest python3; do
        command -v "${t}" >/dev/null 2>&1 || missing+=("${t}")
    done
    command -v clang++ >/dev/null 2>&1 || missing+=("clang++ (tsan preset)")
    if ((${#missing[@]})); then
        record preflight BLOCKED "$(($(mono_s) - s0))" "missing tools: ${missing[*]} (install per INTEGRATED_DESIGN 3.2)"
        return 1
    fi
    mkdir -p "${SV_BUILD_ROOT}"
    fstype="$(findmnt -n -o FSTYPE -T "${SV_BUILD_ROOT}" 2>/dev/null | head -n1)"
    case "${fstype}" in
        9p | v9fs | drvfs | fuse.drvfs | cifs | smb3)
            record preflight BLOCKED "$(($(mono_s) - s0))" "SV_BUILD_ROOT on ${fstype}; use WSL ext4"
            return 1 ;;
    esac
    local p bad=()
    for p in release asan-ubsan tsan core-only; do
        cache_owner_ok "$(build_dir "${p}")" || bad+=("${p}")
    done
    if ((${#bad[@]})); then
        record preflight BLOCKED "$(($(mono_s) - s0))" \
            "build dirs configured for another source tree: ${bad[*]} (CMAKE_HOME_DIRECTORY); set SV_BUILD_ROOT"
        return 1
    fi
    record preflight PASS "$(($(mono_s) - s0))" \
        "$(cmake --version | head -n1); $(clang++ --version | head -n1); tsan wrapper: ${TSAN_WRAP[*]:-none}"
}

# preset_build PRESET [wrapper...]
preset_build() {
    local preset="$1"
    shift
    local wrap=("$@") dir s0 rc
    dir="$(build_dir "${preset}")"
    s0="$(mono_s)"
    log "configure+build ${preset} -> ${dir}"
    (cd "${REPO_ROOT}" && run_step "${preset}" "${preset}_configure" \
        cmake --preset "${preset}" -B "${dir}" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
    rc=$?
    if ((rc == 0)); then
        run_step "${preset}" "${preset}_build" "${wrap[@]}" cmake --build "${dir}" -j "${JOBS}"
        rc=$?
    fi
    if ((rc != 0)); then
        record "${preset}-build" FAIL "$(($(mono_s) - s0))" \
            "rc=${rc} $(tail_hint "${preset}_build") (logs/${preset}_*.log)"
        return 1
    fi
    local warnings
    warnings="$(grep -c 'warning:' "${LOGS}/${preset}_build.log" 2>/dev/null || true)"
    if ((${warnings:-0} > 0)); then
        record "${preset}-build" FAIL "$(($(mono_s) - s0))" "${warnings} compiler warning(s) (policy: 0)"
        return 1
    fi
    BUILT[${preset}]=1
    record "${preset}-build" PASS "$(($(mono_s) - s0))" "configured + built, 0 warnings"
}

# preset_test PRESET STEPNAME [ctest args...] -- [wrapper...]
preset_test() {
    local preset="$1" step="$2"
    shift 2
    local args=() wrap=() dir s0 rc
    while [[ $# -gt 0 && "$1" != "--" ]]; do args+=("$1"); shift; done
    [[ $# -gt 0 ]] && shift
    wrap=("$@")
    dir="$(build_dir "${preset}")"
    s0="$(mono_s)"
    if [[ -z "${BUILT[${preset}]:-}" ]]; then
        record "${step}" BLOCKED 0 "${preset} build not available"
        return 1
    fi
    run_step "${step}" "${step}" "${wrap[@]}" ctest --test-dir "${dir}" --no-tests=error --output-on-failure \
        -j "${JOBS}" --timeout 600 --output-junit "${OUT}/${step}.xml" "${args[@]}"
    rc=$?
    local summary
    summary="$(grep -E 'tests passed|tests failed|No tests were found' "${LOGS}/${step}.log" | tail -n1)"
    if grep -Eq 'WARNING: ThreadSanitizer|ERROR: AddressSanitizer|runtime error:|ERROR: LeakSanitizer' "${LOGS}/${step}.log"; then
        record "${step}" FAIL "$(($(mono_s) - s0))" "sanitizer report in logs/${step}.log; ${summary}"
        return 1
    fi
    if ((rc != 0)); then
        if grep -q 'No tests were found' "${LOGS}/${step}.log"; then
            record "${step}" BLOCKED "$(($(mono_s) - s0))" "no tests matched (required evidence missing)"
        else
            record "${step}" FAIL "$(($(mono_s) - s0))" "rc=${rc} ${summary} (logs/${step}.log)"
        fi
        return 1
    fi
    record "${step}" PASS "$(($(mono_s) - s0))" "${summary}"
}

label_or_regex() {
    local preset="$1" label="$2" regex="$3" dir n
    dir="$(build_dir "${preset}")"
    n="$(ctest --test-dir "${dir}" -N -L "^${label}\$" 2>/dev/null | sed -n 's/^Total Tests: //p')"
    if [[ "${n:-0}" -gt 0 ]]; then
        echo "-L ^${label}\$"
    elif [[ -n "${regex}" ]]; then
        echo "-R ${regex}"
    fi
}

core_only() {
    local dir s0 rc deps linked=()
    dir="$(build_dir core-only)"
    s0="$(mono_s)"
    (cd "${REPO_ROOT}" && run_step core-only core-only_configure \
        cmake --preset release -B "${dir}" -DSV_CORE_ONLY=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
    rc=$?
    if ((rc == 0)); then
        run_step core-only core-only_build cmake --build "${dir}" -j "${JOBS}"
        rc=$?
    fi
    if ((rc != 0)); then
        record core-only FAIL "$(($(mono_s) - s0))" "SV_CORE_ONLY build failed: $(tail_hint core-only_build)"
        return 1
    fi
    BUILT[core-only]=1
    local f
    while IFS= read -r -d '' f; do
        deps="$(ldd "${f}" 2>/dev/null || true)"
        if grep -Eq 'libopencv|libx264|libcurl|libmosquitto' <<<"${deps}"; then
            linked+=("${f##*/}")
        fi
    done < <(find "${dir}" -type f -perm -u+x ! -name '*.so*' ! -path '*/CMakeFiles/*' -print0)
    if ((${#linked[@]})); then
        record core-only FAIL "$(($(mono_s) - s0))" "external media/net libraries linked into: ${linked[*]}"
        return 1
    fi
    record core-only PASS "$(($(mono_s) - s0))" "built without media/net targets; no OpenCV/x264/curl/mosquitto in any binary"
    preset_test core-only core-only-test
}

clang_tidy() {
    local s0 dir rc
    s0="$(mono_s)"
    dir="$(build_dir release)"
    if ((SKIP_TIDY)); then
        record clang-tidy BLOCKED 0 "skipped by --skip-tidy (required for merge)"
        return 1
    fi
    if ! command -v clang-tidy >/dev/null 2>&1; then
        record clang-tidy BLOCKED 0 "clang-tidy not installed"
        return 1
    fi
    if [[ ! -f "${dir}/compile_commands.json" ]]; then
        record clang-tidy BLOCKED 0 "no compile_commands.json in ${dir} (release build failed?)"
        return 1
    fi
    local checks=()
    [[ -f "${REPO_ROOT}/.clang-tidy" ]] ||
        checks=("--checks=-*,clang-analyzer-*,bugprone-*,performance-*,concurrency-*,-bugprone-easily-swappable-parameters")
    local files=()
    while IFS= read -r -d '' f; do files+=("${f}"); done < <(find "${REPO_ROOT}/src" -name '*.cpp' -print0 | sort -z)
    if ((${#files[@]} == 0)); then
        record clang-tidy BLOCKED 0 "no sources under src/"
        return 1
    fi
    printf '%s\0' "${files[@]}" |
        xargs -0 -P "${JOBS}" -n 4 clang-tidy -p "${dir}" --quiet --warnings-as-errors='*' "${checks[@]}" \
            >"${LOGS}/clang-tidy.log" 2>&1
    rc=$?
    local n
    n="$(grep -Ec '(warning|error): ' "${LOGS}/clang-tidy.log" || true)"
    if ((rc != 0 || ${n:-0} > 0)); then
        record clang-tidy FAIL "$(($(mono_s) - s0))" "${n} diagnostic(s) across ${#files[@]} file(s) (logs/clang-tidy.log)"
        return 1
    fi
    record clang-tidy PASS "$(($(mono_s) - s0))" "0 diagnostics in ${#files[@]} translation unit(s)"
}

shell_check() {
    local s0 rc files=()
    s0="$(mono_s)"
    files=("${REPO_ROOT}"/tools/*.sh "${REPO_ROOT}"/tests/e2e/*.sh)
    if ! command -v shellcheck >/dev/null 2>&1; then
        record shellcheck BLOCKED 0 "shellcheck not installed"
        return 1
    fi
    (cd "${REPO_ROOT}" && shellcheck -x -S style "${files[@]}") >"${LOGS}/shellcheck.log" 2>&1
    rc=$?
    if ((rc != 0)); then
        record shellcheck FAIL "$(($(mono_s) - s0))" "$(grep -c '^In ' "${LOGS}/shellcheck.log") finding(s) (logs/shellcheck.log)"
        return 1
    fi
    record shellcheck PASS "$(($(mono_s) - s0))" "${#files[@]} script(s) clean"
}

finish() {
    python3 - "${OUT}" "${RESULTS}" "${INVOCATION}" "$(($(mono_s) - T0))" <<'PY'
import json, os, sys
out, results, inv, secs = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
steps = []
for line in open(results, encoding="utf-8"):
    name, status, dur, msg = (line.rstrip("\n").split("\t") + ["", "", "", ""])[:4]
    steps.append({"step": name, "status": status, "duration_s": int(dur or 0), "message": msg})
statuses = {s["status"] for s in steps}
overall = "FAIL" if "FAIL" in statuses else "BLOCKED" if "BLOCKED" in statuses or not steps else "PASS"
doc = {"schema": "sv-gate-results/1", "invocation": inv, "overall": overall, "duration_s": secs, "steps": steps}
with open(os.path.join(out, "gate_results.json"), "w", encoding="utf-8") as fh:
    json.dump(doc, fh, indent=2)
    fh.write("\n")
print(f"[gate] overall {overall} in {secs}s -> {out}/gate_results.json", file=sys.stderr)
PY
    ln -sfn "${INVOCATION}" "${SV_DATA_ROOT}/gate/latest"
    if grep -q $'\tFAIL\t' "${RESULTS}"; then
        exit 1
    elif grep -q $'\tBLOCKED\t' "${RESULTS}"; then
        exit 2
    fi
    exit 0
}

main() {
    log "repo=${REPO_ROOT} build_root=${SV_BUILD_ROOT} out=${OUT}"
    if ! preflight; then
        finish
    fi

    preset_build release && preset_test release release-test
    shell_check
    clang_tidy

    export ASAN_OPTIONS="detect_leaks=1:abort_on_error=1:strict_string_checks=1:detect_stack_use_after_return=1"
    export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"
    preset_build asan-ubsan && preset_test asan-ubsan asan-ubsan-test

    export TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1:history_size=4"
    if preset_build tsan "${TSAN_WRAP[@]}"; then
        preset_test tsan tsan-test -- "${TSAN_WRAP[@]}"
        local sel restart
        read -r -a sel <<<"$(label_or_regex tsan concurrency '^(bounded_queue|buffer_pool|encode_fanout|gmock_interactions)/')"
        preset_test tsan tsan-repeat "${sel[@]}" --repeat "until-fail:${REPEAT}" -- "${TSAN_WRAP[@]}"
        read -r -a restart <<<"$(label_or_regex tsan restart100 '[Rr]estart')"
        preset_test tsan tsan-restart100 "${restart[@]}" -- "${TSAN_WRAP[@]}"
    else
        record tsan-test BLOCKED 0 "tsan build failed"
    fi

    core_only
    finish
}

main
