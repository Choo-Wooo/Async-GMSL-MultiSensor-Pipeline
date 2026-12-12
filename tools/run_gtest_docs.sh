#!/usr/bin/env bash
# Living Documentation runner: executes every GTest binary of the WSL ext4 build
# trees with --gtest_output=json and regenerates the executable specification.
#
#   bash tools/run_gtest_docs.sh [options]
#
#   --variants LIST     comma list of presets to run: release, asan-ubsan, tsan
#                       (default: release plus every other preset already built)
#   --gtest-filter F    pass --gtest_filter=F to every binary (default: all tests)
#   --build             incremental `cmake --build --preset <v> --parallel 8` first
#   --strict            fail unless every REQ-3.1..3.7 / INV-1..7 has a PASS test
#                       (same as SV_DOCS_STRICT=1)
#   --out-md FILE       default docs/TEST_SPECIFICATION.md
#   --out-json FILE     default docs/reports/gtest/gtest_summary.json
#   --keep-json DIR     also copy the raw GTest JSON reports to DIR/<variant>/
#   --timeout SEC       per-binary timeout (default 900)
#   -h, --help          show this help
#
# Build trees: $SV_BUILD_ROOT/<preset> (default $HOME/build/sv-recorder/<preset>).
# Binaries run one at a time (the integration suites are wall-clock sensitive and
# are RUN_SERIAL under CTest). TSan binaries run under `setarch x86_64 -R` so the
# WSL2 kernel's address layout does not break the TSan runtime. A binary that
# crashes or exits nonzero after a clean report gets a synthesized FAIL report,
# so the specification never hides a failure. Never calls sudo.
#
# Exit: the generator's exit code (0 green, 1 test failure, 2 coverage gap with
# --strict, 3 both, 4 no usable report or build tree).

set -uo pipefail
shopt -s nullglob

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd -P)"
SV_BUILD_ROOT="${SV_BUILD_ROOT:-${HOME}/build/sv-recorder}"
export PYTHONDONTWRITEBYTECODE=1

VARIANTS=""
GTEST_FILTER=""
DO_BUILD=0
STRICT="${SV_DOCS_STRICT:-0}"
OUT_MD="${REPO_ROOT}/docs/TEST_SPECIFICATION.md"
OUT_JSON="${REPO_ROOT}/docs/reports/gtest/gtest_summary.json"
KEEP_JSON=""
TIMEOUT_SEC=900

usage() { sed -n '2,29p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; }

need_value() {
    if [[ $# -lt 2 || -z "$2" ]]; then
        echo "run_gtest_docs: $1 needs a value" >&2
        exit 4
    fi
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --variants) need_value "$@"; VARIANTS="$2"; shift ;;
        --gtest-filter) need_value "$@"; GTEST_FILTER="$2"; shift ;;
        --build) DO_BUILD=1 ;;
        --strict) STRICT=1 ;;
        --out-md) need_value "$@"; OUT_MD="$2"; shift ;;
        --out-json) need_value "$@"; OUT_JSON="$2"; shift ;;
        --keep-json) need_value "$@"; KEEP_JSON="$2"; shift ;;
        --timeout) need_value "$@"; TIMEOUT_SEC="$2"; shift ;;
        -h | --help) usage; exit 0 ;;
        *) echo "run_gtest_docs: unknown option: $1" >&2; usage >&2; exit 4 ;;
    esac
    shift
done

if [[ -t 1 ]]; then
    C_RED=$'\033[1;31m'; C_GREEN=$'\033[1;32m'; C_YELLOW=$'\033[1;33m'; C_BOLD=$'\033[1m'; C_OFF=$'\033[0m'
else
    C_RED=""; C_GREEN=""; C_YELLOW=""; C_BOLD=""; C_OFF=""
fi
log() { printf '%s[docs]%s %s\n' "${C_BOLD}" "${C_OFF}" "$*"; }
warn() { printf '%s[docs] warning:%s %s\n' "${C_YELLOW}" "${C_OFF}" "$*" >&2; }

if ! command -v python3 >/dev/null 2>&1; then
    echo "run_gtest_docs: python3 not found" >&2
    exit 4
fi

# ---------------------------------------------------------------- variants
if [[ -z "${VARIANTS}" ]]; then
    VARIANTS="release"
    for preset in asan-ubsan tsan; do
        if [[ -f "${SV_BUILD_ROOT}/${preset}/CMakeCache.txt" ]]; then
            VARIANTS="${VARIANTS},${preset}"
        fi
    done
fi
IFS=',' read -r -a VARIANT_LIST <<<"${VARIANTS}"
for variant in "${VARIANT_LIST[@]}"; do
    case "${variant}" in
        release | asan-ubsan | tsan) ;;
        *) echo "run_gtest_docs: unknown variant '${variant}' (release, asan-ubsan, tsan)" >&2; exit 4 ;;
    esac
done

WORK="$(mktemp -d "${TMPDIR:-/tmp}/sv-gtest-docs.XXXXXX")" || { echo "run_gtest_docs: mktemp failed" >&2; exit 4; }
cleanup() { rm -rf -- "${WORK}"; }
trap cleanup EXIT

SETARCH=()
if command -v setarch >/dev/null 2>&1; then
    SETARCH=(setarch "$(uname -m)" -R)
fi

# ---------------------------------------------------------------- helpers

# A minimal GoogleTest-shaped report with one failing test.
write_failure_report() {
    local file="$1" binary="$2" suite="$3" name="$4" message="$5"
    message="${message//\\/\\\\}"
    message="${message//\"/\\\"}"
    cat >"${file}" <<EOF
{
  "binary": "${binary}",
  "tests": 1, "failures": 1, "disabled": 0, "errors": 0, "time": "0s", "name": "AllTests",
  "testsuites": [
    {
      "name": "${suite}", "tests": 1, "failures": 1, "disabled": 0, "errors": 0, "time": "0s",
      "testsuite": [
        {
          "name": "${name}", "status": "RUN", "result": "COMPLETED", "time": "0s", "classname": "${suite}",
          "spec_title": "GTest 바이너리가 정상 종료하지 않음",
          "failures": [ { "failure": "${message}", "type": "" } ]
        }
      ]
    }
  ]
}
EOF
}

# Number of failures recorded in a report, or -1 when it is not valid JSON.
report_failures() {
    python3 -I -c 'import json,sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
    print(int(data.get("failures", 0)))
except Exception:
    print(-1)' "$1"
}

run_binary() {
    local variant="$1" binary_path="$2" json_dir="$3" log_dir="$4"
    local name rc failures
    name="$(basename -- "${binary_path}")"
    local json="${json_dir}/${name}.json"
    local log_file="${log_dir}/${name}.log"
    local -a cmd=("${binary_path}" "--gtest_output=json:${json}" "--gtest_color=no")
    if [[ -n "${GTEST_FILTER}" ]]; then
        cmd+=("--gtest_filter=${GTEST_FILTER}")
    fi
    if [[ "${variant}" == "tsan" && ${#SETARCH[@]} -gt 0 ]]; then
        cmd=("${SETARCH[@]}" "${cmd[@]}")
    fi
    local start end
    start="$(date +%s)"
    (
        cd -- "$(dirname -- "${binary_path}")" || exit 125
        case "${variant}" in
            tsan) export TSAN_OPTIONS="${TSAN_OPTIONS:-halt_on_error=1:second_deadlock_stack=1}" ;;
            asan-ubsan)
                export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=1:abort_on_error=1}"
                export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1:halt_on_error=1}"
                ;;
        esac
        exec timeout --kill-after=10 "${TIMEOUT_SEC}" "${cmd[@]}"
    ) >"${log_file}" 2>&1
    rc=$?
    end="$(date +%s)"

    if [[ ! -s "${json}" ]]; then
        failures=-1
    else
        failures="$(report_failures "${json}")"
    fi
    if [[ "${failures}" -lt 0 ]]; then
        rm -f -- "${json}"
        write_failure_report "${json_dir}/${name}__crash.json" "${name}" "ProcessExit" "NoReport" \
            "${name} exited with code ${rc} without a valid JSON report (crash, sanitizer abort or timeout). Log: ${name}.log"
    elif [[ ${rc} -ne 0 && "${failures}" -eq 0 ]]; then
        write_failure_report "${json_dir}/${name}__exit.json" "${name}" "ProcessExit" "NonZeroExit" \
            "${name} exited with code ${rc} after a clean test report (sanitizer report at exit?). Log: ${name}.log"
        failures=1
    fi

    if [[ ${rc} -eq 0 ]]; then
        printf '  %sPASS%s %-36s %4ss\n' "${C_GREEN}" "${C_OFF}" "${name}" "$((end - start))"
    else
        printf '  %sFAIL%s %-36s %4ss (exit %s)\n' "${C_RED}" "${C_OFF}" "${name}" "$((end - start))" "${rc}"
        tail -n 25 -- "${log_file}" | sed 's/^/      | /'
    fi
    return 0
}

compiler_of() {
    local cache="$1/CMakeCache.txt" cxx
    cxx="$(sed -n 's/^CMAKE_CXX_COMPILER:[A-Z]*=//p' "${cache}" 2>/dev/null | head -n 1)"
    if [[ -n "${cxx}" ]] && command -v "${cxx}" >/dev/null 2>&1; then
        "${cxx}" --version 2>/dev/null | head -n 1
    else
        echo "${cxx:-unknown}"
    fi
}

# ---------------------------------------------------------------- run
declare -a GEN_ARGS=()
declare -a ENV_ARGS=("--env" "build_root=${SV_BUILD_ROOT}")
if [[ -n "${GTEST_FILTER}" ]]; then
    ENV_ARGS+=("--env" "gtest_filter=${GTEST_FILTER}")
fi
ran_any=0

for variant in "${VARIANT_LIST[@]}"; do
    build_dir="${SV_BUILD_ROOT}/${variant}"
    if [[ ! -f "${build_dir}/CMakeCache.txt" ]]; then
        if [[ "${variant}" == "release" ]]; then
            echo "run_gtest_docs: ${build_dir} is not configured; run: cmake --preset release && cmake --build --preset release" >&2
            exit 4
        fi
        warn "${build_dir} is not configured; ${variant} skipped"
        continue
    fi
    if [[ ${DO_BUILD} -eq 1 ]]; then
        log "building ${variant}"
        if ! (cd -- "${REPO_ROOT}" && cmake --build --preset "${variant}" --parallel 8); then
            echo "run_gtest_docs: build of ${variant} failed" >&2
            exit 4
        fi
    fi
    binaries=()
    for candidate in "${build_dir}"/tests/unit/sv_unit_* "${build_dir}"/tests/integration/sv_integration_*; do
        if [[ -f "${candidate}" && -x "${candidate}" ]]; then
            binaries+=("${candidate}")
        fi
    done
    if [[ ${#binaries[@]} -eq 0 ]]; then
        warn "no sv_unit_* or sv_integration_* binaries in ${build_dir}; ${variant} skipped"
        continue
    fi
    json_dir="${WORK}/${variant}/json"
    log_dir="${WORK}/${variant}/logs"
    mkdir -p -- "${json_dir}" "${log_dir}"
    log "${variant}: ${#binaries[@]} GTest binaries from ${build_dir}"
    for binary_path in "${binaries[@]}"; do
        run_binary "${variant}" "${binary_path}" "${json_dir}" "${log_dir}"
    done
    ran_any=1
    ENV_ARGS+=("--env" "${variant} compiler=$(compiler_of "${build_dir}")")
    case "${variant}" in
        release) GEN_ARGS+=("--json-dir" "${json_dir}") ;;
        asan-ubsan) GEN_ARGS+=("--asan-json-dir" "${json_dir}") ;;
        tsan) GEN_ARGS+=("--tsan-json-dir" "${json_dir}") ;;
    esac
    if [[ -n "${KEEP_JSON}" ]]; then
        mkdir -p -- "${KEEP_JSON}/${variant}"
        cp -- "${json_dir}"/*.json "${KEEP_JSON}/${variant}/" 2>/dev/null || true
        cp -- "${log_dir}"/*.log "${KEEP_JSON}/${variant}/" 2>/dev/null || true
    fi
done

if [[ ${ran_any} -eq 0 ]]; then
    echo "run_gtest_docs: no GTest binary was run" >&2
    exit 4
fi
if [[ "${STRICT}" == "1" ]]; then
    GEN_ARGS+=("--strict-coverage")
fi

log "generating ${OUT_MD}"
python3 "${REPO_ROOT}/tools/gen_gtest_docs.py" "${GEN_ARGS[@]}" "${ENV_ARGS[@]}" \
    --repo "${REPO_ROOT}" --out-md "${OUT_MD}" --out-json "${OUT_JSON}"
rc=$?
case ${rc} in
    0) printf '%s[docs] GREEN%s specification is up to date and every test passed\n' "${C_GREEN}" "${C_OFF}" ;;
    4) printf '%s[docs] ERROR%s generator input error\n' "${C_RED}" "${C_OFF}" >&2 ;;
    *) printf '%s[docs] RED%s generator exit %s (1 test failure, 2 coverage gap, 3 both)\n' "${C_RED}" "${C_OFF}" "${rc}" >&2 ;;
esac
exit "${rc}"
