#!/usr/bin/env bash
# TDD loop helper: Build -> Red/Green -> (optional) Living Documentation.
#
#   bash tools/tdd_loop.sh [preset=release] [gtest_filter=*] [--docs] [--no-build]
#
#   preset        release | asan-ubsan | tsan | coverage   (also accepts preset=NAME)
#   gtest_filter  GoogleTest filter, e.g. 'CorePipelineE2E.*:-*FourChannels*'
#                 (also accepts filter=PATTERN)
#   --docs        afterwards run tools/run_gtest_docs.sh to resync
#                 docs/TEST_SPECIFICATION.md with the measured results
#   --no-build    skip step 1
#
# 1. Build      incremental `cmake --build --preset "$PRESET" --parallel 8`
#               (configures the preset first when its build tree is missing)
# 2. Red/Green  runs every sv_unit_* / sv_integration_* binary that has tests
#               matching the filter with --gtest_color=yes --gtest_brief=1, one
#               binary at a time. On failure the failing cases are re-run with
#               full output (assertion messages, sanitizer stacks) and a RED
#               banner is printed; otherwise a GREEN banner. TSan runs under
#               `setarch x86_64 -R` (WSL2 address layout).
# 3. Docs       with --docs, tools/run_gtest_docs.sh
#
# Exit: 0 GREEN, 1 RED (or no test matched), 2 build failure, 4 usage error;
# with --docs a GREEN run returns the docs runner's exit code. Never calls sudo.

set -uo pipefail
shopt -s nullglob

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd -P)"
SV_BUILD_ROOT="${SV_BUILD_ROOT:-${HOME}/build/sv-recorder}"
export PYTHONDONTWRITEBYTECODE=1

PRESET=""
FILTER=""
DOCS=0
BUILD=1

usage() { sed -n '2,25p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --docs) DOCS=1 ;;
        --no-build) BUILD=0 ;;
        -h | --help) usage; exit 0 ;;
        preset=*) PRESET="${1#preset=}" ;;
        filter=* | gtest_filter=*) FILTER="${1#*=}" ;;
        --*) echo "tdd_loop: unknown option: $1" >&2; usage >&2; exit 4 ;;
        *)
            if [[ -z "${PRESET}" ]]; then
                PRESET="$1"
            elif [[ -z "${FILTER}" ]]; then
                FILTER="$1"
            else
                echo "tdd_loop: unexpected argument: $1" >&2
                exit 4
            fi
            ;;
    esac
    shift
done
PRESET="${PRESET:-release}"
FILTER="${FILTER:-*}"
case "${PRESET}" in
    release | asan-ubsan | tsan | coverage) ;;
    *) echo "tdd_loop: unknown preset '${PRESET}' (release, asan-ubsan, tsan, coverage)" >&2; exit 4 ;;
esac
BUILD_DIR="${SV_BUILD_ROOT}/${PRESET}"

if [[ -t 1 ]]; then
    C_RED=$'\033[1;37;41m'; C_GREEN=$'\033[1;30;42m'; C_YELLOW=$'\033[1;33m'; C_BOLD=$'\033[1m'; C_OFF=$'\033[0m'
else
    C_RED=""; C_GREEN=""; C_YELLOW=""; C_BOLD=""; C_OFF=""
fi
step() { printf '\n%s==> %s%s\n' "${C_BOLD}" "$*" "${C_OFF}"; }

PREFIX=()
if [[ "${PRESET}" == "tsan" ]] && command -v setarch >/dev/null 2>&1; then
    PREFIX=(setarch "$(uname -m)" -R)
fi

banner() {
    local color="$1" title="$2" detail="$3"
    local line="                                                                        "
    printf '\n%s%s%s\n' "${color}" "${line}" "${C_OFF}"
    printf '%s  %-70s%s\n' "${color}" "${title}" "${C_OFF}"
    printf '%s  %-70s%s\n' "${color}" "${detail}" "${C_OFF}"
    printf '%s%s%s\n\n' "${color}" "${line}" "${C_OFF}"
}

WORK="$(mktemp -d "${TMPDIR:-/tmp}/sv-tdd.XXXXXX")" || { echo "tdd_loop: mktemp failed" >&2; exit 4; }
cleanup() { rm -rf -- "${WORK}"; }
trap cleanup EXIT

# ---------------------------------------------------------------- 1. build
if [[ ${BUILD} -eq 1 ]]; then
    step "1/3 Build (${PRESET})"
    cd -- "${REPO_ROOT}" || exit 4
    if [[ ! -f "${BUILD_DIR}/CMakeCache.txt" ]]; then
        if ! "${PREFIX[@]}" cmake --preset "${PRESET}"; then
            banner "${C_RED}" "BUILD FAILED" "cmake --preset ${PRESET}"
            exit 2
        fi
    fi
    if ! "${PREFIX[@]}" cmake --build --preset "${PRESET}" --parallel 8; then
        banner "${C_RED}" "BUILD FAILED" "cmake --build --preset ${PRESET} --parallel 8"
        exit 2
    fi
elif [[ ! -d "${BUILD_DIR}" ]]; then
    echo "tdd_loop: ${BUILD_DIR} does not exist; drop --no-build" >&2
    exit 4
fi

# ---------------------------------------------------------------- 2. red / green
step "2/3 Red/Green  filter='${FILTER}'"

case "${PRESET}" in
    tsan) export TSAN_OPTIONS="${TSAN_OPTIONS:-halt_on_error=1:second_deadlock_stack=1}" ;;
    asan-ubsan)
        export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=1:abort_on_error=1}"
        export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1:halt_on_error=1}"
        ;;
esac

# Prints Suite.Case names of failed tests in a GTest JSON report.
failed_cases() {
    python3 -I -c 'import json,sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    sys.exit(0)
for suite in data.get("testsuites", []):
    for test in suite.get("testsuite", []):
        if test.get("failures"):
            print(suite.get("name", "") + "." + test.get("name", ""))' "$1"
}

binaries=()
for candidate in "${BUILD_DIR}"/tests/unit/sv_unit_* "${BUILD_DIR}"/tests/integration/sv_integration_*; do
    if [[ -f "${candidate}" && -x "${candidate}" ]]; then
        binaries+=("${candidate}")
    fi
done
if [[ ${#binaries[@]} -eq 0 ]]; then
    echo "tdd_loop: no sv_unit_* or sv_integration_* binaries under ${BUILD_DIR}" >&2
    exit 4
fi

matched_binaries=0
matched_tests=0
failed_binaries=()
failed_tests=()
start_all="$(date +%s)"
for binary in "${binaries[@]}"; do
    name="$(basename -- "${binary}")"
    count="$(cd -- "$(dirname -- "${binary}")" && "${PREFIX[@]}" "${binary}" --gtest_list_tests "--gtest_filter=${FILTER}" 2>/dev/null |
        grep -c '^  ')"
    if [[ "${count:-0}" -eq 0 ]]; then
        continue
    fi
    matched_binaries=$((matched_binaries + 1))
    matched_tests=$((matched_tests + count))
    printf '%s-- %s (%s tests)%s\n' "${C_BOLD}" "${name}" "${count}" "${C_OFF}"
    json="${WORK}/${name}.json"
    (
        cd -- "$(dirname -- "${binary}")" || exit 125
        exec "${PREFIX[@]}" "${binary}" "--gtest_filter=${FILTER}" --gtest_color=yes --gtest_brief=1 \
            "--gtest_output=json:${json}"
    )
    rc=$?
    if [[ ${rc} -ne 0 ]]; then
        failed_binaries+=("${name}")
        mapfile -t cases < <(failed_cases "${json}")
        if [[ ${#cases[@]} -eq 0 ]]; then
            failed_tests+=("${name}: exit ${rc} (crash, sanitizer report or timeout)")
            continue
        fi
        for test_name in "${cases[@]}"; do
            failed_tests+=("${name}: ${test_name}")
        done
        rerun_filter="$(IFS=:; echo "${cases[*]}")"
        printf '%s   re-running failed cases with full output%s\n' "${C_YELLOW}" "${C_OFF}"
        (
            cd -- "$(dirname -- "${binary}")" || exit 125
            exec "${PREFIX[@]}" "${binary}" "--gtest_filter=${rerun_filter}" --gtest_color=yes --gtest_print_time=1
        )
    fi
done
elapsed=$(($(date +%s) - start_all))

if [[ ${matched_tests} -eq 0 ]]; then
    banner "${C_RED}" "RED  no test matches '${FILTER}'" "write the failing test first (Red), then implement (Green)"
    exit 1
fi

status=0
if [[ ${#failed_binaries[@]} -gt 0 ]]; then
    banner "${C_RED}" "RED  ${#failed_tests[@]} failing test(s) in ${#failed_binaries[@]} binary(ies)" \
        "preset=${PRESET} filter='${FILTER}' ${matched_tests} tests in ${elapsed}s"
    for failed in "${failed_tests[@]}"; do
        printf '  %s✗%s %s\n' "${C_YELLOW}" "${C_OFF}" "${failed}"
    done
    status=1
else
    banner "${C_GREEN}" "GREEN  ${matched_tests} test(s) passed in ${matched_binaries} binary(ies)" \
        "preset=${PRESET} filter='${FILTER}' ${elapsed}s -- now refactor"
fi

# ---------------------------------------------------------------- 3. living doc
if [[ ${DOCS} -eq 1 ]]; then
    step "3/3 Living Documentation"
    bash "${SCRIPT_DIR}/run_gtest_docs.sh"
    docs_rc=$?
    if [[ ${status} -eq 0 ]]; then
        status=${docs_rc}
    fi
else
    printf 'tip: add --docs to resync docs/TEST_SPECIFICATION.md\n'
fi
exit "${status}"
