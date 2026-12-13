#!/usr/bin/env bash
# SV Recorder smoke tests (docs/design.md §10, docs/CONTRACTS.md).
#
#   bash tools/smoke_test.sh               evaluator one-click: prepare if needed, then --full
#   bash tools/smoke_test.sh --prepare     Release build, sample generation + hashes, images
#   bash tools/smoke_test.sh --fast        < 60 s, no Docker / network
#   bash tools/smoke_test.sh --full        < 180 s, Fast + Compose E2E single timeline
#   options: --with-network (ST-08 MediaMTX RTSP/HLS), --with-webcam (ST-09 hardware),
#            --out DIR (report directory; default docs/reports/smoke/<commit>-<invocation>)
#
# Case states: PASS FAIL WARN SKIP BLOCKED TIMEOUT.  Exit codes: 0 all required
# integrity checks passed (WARN / optional SKIP allowed), 1 FAIL, 2 BLOCKED
# (required environment or evidence missing), 3 TIMEOUT.
#
# Environment: SV_BUILD_ROOT (default $HOME/build/sv-recorder), SV_DATA_ROOT
# (default $HOME/sv-data), SV_RECORDER_BIN, SV_PYTHON (python with fastapi +
# pytest; default $HOME/.venvs/sv-recorder/bin/python, else python3),
# SV_MEDIAMTX_IMAGE (default bluenviron/mediamtx:1-ffmpeg).
#
# C++ evidence selection: a CTest label wins when it exists (ST-03 "unit",
# ST-06 "st06", ST-09 "st09", ST-12 "st12"); otherwise the gtest filters below
# are run directly on the built test executables (the repo labels only
# unit/smoke/integration). Zero matching tests is BLOCKED, never PASS.
#
# Rules: never sudo, no fixed sleeps (wait_until polls every 200 ms under a
# deadline), no automatic retries, one Compose project per invocation
# (sv-smoke-$$) with project-scoped volumes, cleanup only of what this run owns.

set -uo pipefail
shopt -s nullglob

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd -P)"
SV_BUILD_ROOT="${SV_BUILD_ROOT:-${HOME}/build/sv-recorder}"
SV_DATA_ROOT="${SV_DATA_ROOT:-${HOME}/sv-data}"
export SV_BUILD_ROOT SV_DATA_ROOT
BUILD_DIR="${SV_BUILD_ROOT}/release"
RECORDER="${SV_RECORDER_BIN:-${BUILD_DIR}/sv_recorder}"
SAMPLES_DIR="${SV_DATA_ROOT}/samples"
SOURCE_STAMP="${BUILD_DIR}/.sv_source_hash"
MEDIAMTX_IMAGE="${SV_MEDIAMTX_IMAGE:-bluenviron/mediamtx:1-ffmpeg}"
export PYTHONDONTWRITEBYTECODE=1

MODE="default"
WITH_NETWORK=0
WITH_WEBCAM=0
REPORT_DIR_OVERRIDE=""

usage() {
    sed -n '2,25p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --prepare) MODE="prepare" ;;
        --fast) MODE="fast" ;;
        --full) MODE="full" ;;
        --with-network) WITH_NETWORK=1 ;;
        --with-webcam) WITH_WEBCAM=1 ;;
        --out)
            [[ $# -ge 2 ]] || { echo "--out needs a directory" >&2; exit 2; }
            REPORT_DIR_OVERRIDE="$2"
            shift
            ;;
        --out=*) REPORT_DIR_OVERRIDE="${1#--out=}" ;;
        -h | --help) usage; exit 0 ;;
        *) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

INVOCATION="$(date -u +%Y%m%dT%H%M%SZ)-$$"
RAW_DIR="${SV_DATA_ROOT}/smoke/${INVOCATION}"
LOG_DIR="${RAW_DIR}/logs"
RESULTS_TSV="${RAW_DIR}/results.tsv"
PROJECT="sv-smoke-$$"
MEDIAMTX_NAME="sv-smoke-$$-mediamtx"
mkdir -p "${LOG_DIR}" || { echo "cannot create ${LOG_DIR}" >&2; exit 2; }
: >"${RESULTS_TSV}"

if [[ -x "${SV_PYTHON:-}" ]]; then
    PY="${SV_PYTHON}"
elif [[ -x "${HOME}/.venvs/sv-recorder/bin/python" ]]; then
    PY="${HOME}/.venvs/sv-recorder/bin/python"
else
    PY="python3"
fi

declare -a OWNED_PIDS=()
COMPOSE_TOUCHED=0
MEDIAMTX_STARTED=0
FINALIZED=0
T_START_MS=0
PREPARE_MS=0
TEST_START_MS=0
DEADLINE_MS=0
TARGET_S=0

# Durations use /proc/uptime (monotonic): the WSL2 wall clock was observed to
# jump by ~13 s and back during runs, which corrupts date-based timings.
now_ms() {
    local up _
    read -r up _ </proc/uptime
    echo $((${up%.*} * 1000 + 10#${up#*.} * 10))
}
T_START_MS="$(now_ms)"

log() { printf '[smoke %s] %s\n' "$(date -u +%H:%M:%S)" "$*" >&2; }

# record ID SUB STATUS REQUIRED(1/0) NAME MESSAGE [DURATION_MS]
record() {
    local id="$1" sub="$2" status="$3" required="$4" name="$5" msg="$6" dur="${7:-0}"
    msg="${msg//$'\t'/ }"
    msg="${msg//$'\n'/ | }"
    name="${name//$'\t'/ }"
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "${id}" "${sub}" "${status}" "${required}" "${dur}" "${name}" "${msg}" \
        >>"${RESULTS_TSV}"
    printf '[smoke] %-7s %-24s %s\n' "${status}" "${sub}" "${msg}" >&2
}

remaining_s() {
    local rem=$(((DEADLINE_MS - $(now_ms)) / 1000))
    ((rem < 0)) && rem=0
    echo "${rem}"
}

# budget_or_timeout ID SUB NAME : record TIMEOUT and return 1 when the hard budget is gone
budget_or_timeout() {
    if (($(remaining_s) <= 0)); then
        record "$1" "$2" TIMEOUT 1 "$3" "global smoke budget exhausted before this step"
        return 1
    fi
    return 0
}

# step_timeout WANTED_S : min(wanted, remaining budget), at least 1
step_timeout() {
    local want="$1" rem
    rem="$(remaining_s)"
    ((rem < want)) && want="${rem}"
    ((want < 1)) && want=1
    echo "${want}"
}

# wait_until TIMEOUT_S CMD... : poll every 200 ms until CMD succeeds; 1 on timeout
wait_until() {
    local timeout_s="$1"
    shift
    local end=$(($(now_ms) + timeout_s * 1000))
    while true; do
        if "$@"; then
            return 0
        fi
        (($(now_ms) >= end)) && return 1
        sleep 0.2
    done
}

# run_logged NAME TIMEOUT_S CMD... : output to LOG_DIR/NAME.log, returns rc (124 = timeout)
run_logged() {
    local name="$1" t="$2"
    shift 2
    timeout --kill-after=5 "${t}" "$@" >"${LOG_DIR}/${name}.log" 2>&1
}

compose() {
    docker compose -p "${PROJECT}" -f "${REPO_ROOT}/compose.yaml" --project-directory "${REPO_ROOT}" "$@"
}

# pid_exited PID : true once PID is gone or a zombie. `kill -0` alone succeeds
# on an unreaped child of this shell, which made exits look ~15 s late.
pid_exited() {
    local st
    st="$(sed -E 's/^.*\) ([A-Za-z]).*$/\1/' "/proc/$1/stat" 2>/dev/null)" || return 0
    [[ -z "${st}" || "${st}" == "Z" || "${st}" == "X" ]]
}

kill_owned() {
    local pid
    for pid in "${OWNED_PIDS[@]}"; do
        if kill -0 "${pid}" 2>/dev/null; then
            kill -TERM "${pid}" 2>/dev/null || true
        fi
    done
    for pid in "${OWNED_PIDS[@]}"; do
        if kill -0 "${pid}" 2>/dev/null; then
            wait_until 3 pid_exited "${pid}" || kill -KILL "${pid}" 2>/dev/null || true
        fi
    done
}

cleanup() {
    local rc=$?
    trap - EXIT INT TERM
    kill_owned
    if ((COMPOSE_TOUCHED)) && command -v docker >/dev/null 2>&1; then
        compose logs --no-color --timestamps >"${LOG_DIR}/compose_final.log" 2>&1 || true
        compose down -v --remove-orphans -t 3 >>"${LOG_DIR}/compose_final.log" 2>&1 || true
    fi
    if ((MEDIAMTX_STARTED)); then
        docker logs "${MEDIAMTX_NAME}" >"${LOG_DIR}/mediamtx.log" 2>&1 || true
        docker rm -f "${MEDIAMTX_NAME}" >/dev/null 2>&1 || true
    fi
    if ((FINALIZED == 0)) && [[ "${MODE}" != "prepare" ]]; then
        finalize || rc=$?
    fi
    exit "${rc}"
}

on_signal() {
    record "SMOKE" "SMOKE.interrupted" TIMEOUT 1 "interrupted" "received SIG$1; owned processes and project ${PROJECT} cleaned up"
    exit 3
}

trap cleanup EXIT
trap 'on_signal INT' INT
trap 'on_signal TERM' TERM

# ---------------------------------------------------------------------------
# Hashes and preparation state
# ---------------------------------------------------------------------------
source_hash() {
    (
        cd "${REPO_ROOT}" || exit 1
        find CMakeLists.txt CMakePresets.json include src tests/unit tests/integration config \
            -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name 'CMakeLists.txt' \
            -o -name '*.cmake' -o -name '*.json' \) -print0 2>/dev/null |
            LC_ALL=C sort -z | xargs -0 -r sha256sum | sha256sum | cut -d' ' -f1
    )
}

cache_home_ok() {
    local cache="${BUILD_DIR}/CMakeCache.txt" home
    [[ -f "${cache}" ]] || return 0
    home="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "${cache}")"
    [[ -z "${home}" ]] && return 0
    [[ "$(cd "${home}" 2>/dev/null && pwd -P)" == "${REPO_ROOT}" ]]
}

samples_ok() {
    [[ -f "${SAMPLES_DIR}/checksums.sha256" ]] || return 1
    (cd "${SAMPLES_DIR}" && sha256sum --quiet -c checksums.sha256) >/dev/null 2>&1
}

is_prepared() {
    [[ -x "${RECORDER}" ]] || return 1
    [[ -f "${SOURCE_STAMP}" ]] || return 1
    [[ "$(cat "${SOURCE_STAMP}")" == "$(source_hash)" ]] || return 1
    cache_home_ok || return 1
    samples_ok
}

do_prepare() {
    local t0 rc
    t0="$(now_ms)"
    log "prepare: Release build in ${BUILD_DIR}"
    if ! cache_home_ok; then
        record "ST-02" "ST-02.prepare-cache" BLOCKED 1 "build dir ownership" \
            "${BUILD_DIR} was configured for another source tree (CMAKE_HOME_DIRECTORY); use a different SV_BUILD_ROOT"
        return 2
    fi
    for tool in cmake ninja ffmpeg ffprobe python3; do
        if ! command -v "${tool}" >/dev/null 2>&1; then
            record "ST-01" "ST-01.prepare-tools" BLOCKED 1 "prepare tools" \
                "${tool} not installed (see README.md §1.1; this script never runs apt/sudo)"
            return 2
        fi
    done
    (cd "${REPO_ROOT}" && cmake --preset release -B "${BUILD_DIR}") >"${LOG_DIR}/prepare_configure.log" 2>&1
    rc=$?
    if ((rc == 0)); then
        cmake --build "${BUILD_DIR}" -j "$(nproc)" >"${LOG_DIR}/prepare_build.log" 2>&1
        rc=$?
    fi
    if ((rc != 0)); then
        record "ST-02" "ST-02.prepare-build" FAIL 1 "Release build" "configure/build failed rc=${rc} (logs/prepare_*.log)"
        return 1
    fi
    source_hash >"${SOURCE_STAMP}"
    record "ST-02" "ST-02.prepare-build" PASS 1 "Release build" "built ${RECORDER##*/}, source hash $(cut -c1-12 "${SOURCE_STAMP}")"

    if samples_ok; then
        record "ST-01" "ST-01.prepare-samples" PASS 1 "samples" "existing samples verified by checksums.sha256"
    else
        log "prepare: generating samples in ${SAMPLES_DIR}"
        if bash "${REPO_ROOT}/tools/gen_samples.sh" >"${LOG_DIR}/prepare_samples.log" 2>&1 && samples_ok; then
            record "ST-01" "ST-01.prepare-samples" PASS 1 "samples" "generated and hash-verified in ${SAMPLES_DIR}"
        else
            record "ST-01" "ST-01.prepare-samples" FAIL 1 "samples" "gen_samples.sh failed or checksums mismatch (logs/prepare_samples.log)"
            return 1
        fi
    fi

    if [[ -x "${HOME}/.venvs/sv-recorder/bin/pip" && -f "${REPO_ROOT}/server/requirements.txt" ]]; then
        if "${HOME}/.venvs/sv-recorder/bin/pip" install -q -r "${REPO_ROOT}/server/requirements.txt" pytest httpx \
            >"${LOG_DIR}/prepare_venv.log" 2>&1; then
            record "ST-01" "ST-01.prepare-venv" PASS 0 "python venv" "server requirements + pytest installed in ~/.venvs/sv-recorder"
        else
            record "ST-01" "ST-01.prepare-venv" WARN 0 "python venv" "pip install failed (logs/prepare_venv.log)"
        fi
    else
        record "ST-01" "ST-01.prepare-venv" WARN 0 "python venv" \
            "${HOME}/.venvs/sv-recorder missing: python3 -m venv ${HOME}/.venvs/sv-recorder && pip install -r server/requirements.txt pytest httpx"
    fi

    if command -v docker >/dev/null 2>&1 && docker info >/dev/null 2>&1; then
        if docker compose -p "sv-smoke-prepare" -f "${REPO_ROOT}/compose.yaml" --project-directory "${REPO_ROOT}" \
            build >"${LOG_DIR}/prepare_images.log" 2>&1; then
            record "ST-01" "ST-01.prepare-images" PASS 0 "images" "compose images built (layer cache primed)"
        else
            record "ST-01" "ST-01.prepare-images" FAIL 1 "images" "docker compose build failed (logs/prepare_images.log)"
            return 1
        fi
        if ((WITH_NETWORK)); then
            docker pull -q "${MEDIAMTX_IMAGE}" >>"${LOG_DIR}/prepare_images.log" 2>&1 ||
                record "ST-08" "ST-08.prepare-image" WARN 0 "mediamtx image" "pull ${MEDIAMTX_IMAGE} failed"
        fi
    else
        record "ST-01" "ST-01.prepare-images" WARN 0 "images" "docker daemon unavailable: Full E2E will be BLOCKED"
    fi
    PREPARE_MS=$(($(now_ms) - t0))
    return 0
}

# ---------------------------------------------------------------------------
# F0 preflight (ST-01 / ST-02 F)
# ---------------------------------------------------------------------------
version_of() { "$@" 2>&1 | head -n1 | tr -s ' ' | cut -c1-80; }

preflight() {
    local t0 missing=() tool versions=() fstype avail_kb crlf
    t0="$(now_ms)"
    local need=(bash python3 ffmpeg ffprobe sha256sum timeout findmnt)
    [[ "${MODE}" == "full" ]] && need+=(docker)
    for tool in "${need[@]}"; do
        command -v "${tool}" >/dev/null 2>&1 || missing+=("${tool}")
    done
    if ((${#missing[@]})); then
        record "ST-01" "ST-01.tools" BLOCKED 1 "tool versions" "missing: ${missing[*]}"
    else
        versions+=("bash ${BASH_VERSION}" "$(version_of python3 --version)" "$(version_of ffmpeg -version)")
        command -v cmake >/dev/null 2>&1 && versions+=("$(version_of cmake --version)")
        record "ST-01" "ST-01.tools" PASS 1 "tool versions" "$(IFS=';'; echo "${versions[*]}")"
    fi

    crlf="$(cd "${REPO_ROOT}" && grep -rlI --exclude-dir=.git --exclude-dir=__pycache__ \
        --include='*.sh' --include='*.py' --include='*.yaml' --include='*.yml' --include='*.conf' \
        --include='Dockerfile*' --include='CMakeLists.txt' --include='*.cmake' --include='*.json' \
        --include='*.cpp' --include='*.hpp' --include='*.csv' $'\r' . 2>/dev/null | head -n 20)"
    if [[ -n "${crlf}" ]]; then
        record "ST-01" "ST-01.crlf" FAIL 1 "LF line endings" "CRLF in: $(echo "${crlf}" | tr '\n' ' ')"
    else
        record "ST-01" "ST-01.crlf" PASS 1 "LF line endings" "no CRLF in tracked text types"
    fi

    mkdir -p "${SV_DATA_ROOT}" "${SV_BUILD_ROOT}"
    local bad_fs=()
    for path in "${SV_DATA_ROOT}" "${SV_BUILD_ROOT}"; do
        fstype="$(findmnt -n -o FSTYPE -T "${path}" 2>/dev/null | head -n1)"
        case "${fstype}" in
            9p | v9fs | drvfs | fuse.drvfs | cifs | smb3) bad_fs+=("${path}=${fstype}") ;;
        esac
    done
    if ((${#bad_fs[@]})); then
        record "ST-01" "ST-01.ext4" BLOCKED 1 "data/build on ext4" "rejected 9P/network FS: ${bad_fs[*]} (use WSL ext4 paths)"
    else
        record "ST-01" "ST-01.ext4" PASS 1 "data/build on ext4" \
            "SV_DATA_ROOT fs=$(findmnt -n -o FSTYPE -T "${SV_DATA_ROOT}" | head -n1)"
    fi

    avail_kb="$(df -Pk "${SV_DATA_ROOT}" | awk 'NR==2 {print $4}')"
    if ((avail_kb < 2 * 1024 * 1024)); then
        record "ST-01" "ST-01.space" BLOCKED 1 "free space" "only $((avail_kb / 1024)) MiB free under SV_DATA_ROOT (need >= 2 GiB)"
    elif ((avail_kb < 10 * 1024 * 1024)); then
        record "ST-01" "ST-01.space" WARN 0 "free space" "$((avail_kb / 1024)) MiB free (< 10 GiB)"
    else
        record "ST-01" "ST-01.space" PASS 1 "free space" "$((avail_kb / 1024 / 1024)) GiB free"
    fi

    if [[ ! -x "${RECORDER}" ]]; then
        record "ST-02" "ST-02.build-hash" BLOCKED 1 "Release build matches source" \
            "${RECORDER} missing: run bash tools/smoke_test.sh --prepare"
    elif ! cache_home_ok; then
        record "ST-02" "ST-02.build-hash" BLOCKED 1 "Release build matches source" \
            "${BUILD_DIR} belongs to another source tree (CMAKE_HOME_DIRECTORY mismatch)"
    elif [[ ! -f "${SOURCE_STAMP}" || "$(cat "${SOURCE_STAMP}")" != "$(source_hash)" ]]; then
        record "ST-02" "ST-02.build-hash" BLOCKED 1 "Release build matches source" \
            "source changed since last --prepare (stale binary refused)"
    else
        record "ST-02" "ST-02.build-hash" PASS 1 "Release build matches source" "source hash $(cut -c1-12 "${SOURCE_STAMP}")"
    fi

    if samples_ok; then
        record "ST-01" "ST-01.samples" PASS 1 "sample hashes" "checksums.sha256 verified"
    else
        record "ST-01" "ST-01.samples" BLOCKED 1 "sample hashes" "${SAMPLES_DIR} missing or modified: run --prepare"
    fi

    if [[ "${MODE}" == "full" ]]; then
        if ! docker info >/dev/null 2>&1; then
            record "ST-01" "ST-01.docker" BLOCKED 1 "Docker daemon" "docker info failed (daemon down or no permission; no sudo here)"
        elif ! docker compose version >/dev/null 2>&1; then
            record "ST-01" "ST-01.docker" BLOCKED 1 "Docker daemon" "docker compose v2 plugin missing"
        else
            record "ST-01" "ST-01.docker" PASS 1 "Docker daemon" "$(docker compose version --short 2>/dev/null), project ${PROJECT}"
        fi
    fi
    log "preflight done in $(($(now_ms) - t0)) ms"
}

prereq_blocked() {
    awk -F'\t' '$3 == "BLOCKED" && $4 == 1 && ($2 ~ /^ST-02.build-hash|^ST-01.tools|^ST-01.ext4|^ST-01.space/) {f=1} END {exit !f}' \
        "${RESULTS_TSV}"
}

# ---------------------------------------------------------------------------
# CTest evidence
# ---------------------------------------------------------------------------
# gtest_case ID SUB NAME KEY TIMEOUT EXE=FILTER... : runs each test executable
# (path relative to BUILD_DIR) with --gtest_filter; all must match >= 1 test.
gtest_case() {
    local id="$1" sub="$2" name="$3" key="$4" t="$5" spec exe filter n total=0 rc=0 r t0 log
    shift 5
    budget_or_timeout "${id}" "${sub}" "${name}" || return 0
    t0="$(now_ms)"
    log="${LOG_DIR}/gtest_${key}.log"
    : >"${log}"
    for spec in "$@"; do
        exe="${BUILD_DIR}/${spec%%=*}"
        filter="${spec#*=}"
        if [[ ! -x "${exe}" ]]; then
            record "${id}" "${sub}" BLOCKED 1 "${name}" "test executable ${spec%%=*} not built (required evidence missing)"
            return 0
        fi
        n="$("${exe}" --gtest_list_tests --gtest_filter="${filter}" 2>/dev/null | grep -c '^  ')"
        if [[ "${n:-0}" -eq 0 ]]; then
            record "${id}" "${sub}" BLOCKED 1 "${name}" "no gtest matches ${spec} (required evidence missing)"
            return 0
        fi
        total=$((total + n))
        echo "== ${spec} (${n} tests)" >>"${log}"
        timeout -k 5 "$(step_timeout "${t}")" "${exe}" --gtest_filter="${filter}" \
            --gtest_output="xml:${RAW_DIR}/gtest_${key}_$(basename "${exe}").xml" >>"${log}" 2>&1
        r=$?
        if [[ ${r} -ne 0 && ${rc} -eq 0 ]]; then rc=${r}; fi
    done
    case "${rc}" in
        0) record "${id}" "${sub}" PASS 1 "${name}" "${total} gtest(s) passed via filters (logs/gtest_${key}.log)" "$(($(now_ms) - t0))" ;;
        124 | 137) record "${id}" "${sub}" TIMEOUT 1 "${name}" "gtest exceeded ${t}s" "$(($(now_ms) - t0))" ;;
        *) record "${id}" "${sub}" FAIL 1 "${name}" "$(grep -c '^\[  FAILED  \] [A-Za-z]' "${log}") failing gtest(s) (logs/gtest_${key}.log)" "$(($(now_ms) - t0))" ;;
    esac
}

# evidence_case ID SUB NAME LABEL TIMEOUT EXE=FILTER... : CTest label if present, else gtest filters
evidence_case() {
    local count
    count="$(ctest --test-dir "${BUILD_DIR}" -N -L "^${4}\$" 2>/dev/null | sed -n 's/^Total Tests: //p')"
    if [[ "${count:-0}" -gt 0 ]]; then
        ctest_case "$1" "$2" "$3" "$4" "$5"
    else
        gtest_case "$@"
    fi
}

# ctest_case ID SUB NAME LABEL [TIMEOUT]
ctest_case() {
    local id="$1" sub="$2" name="$3" label="$4" t="${5:-40}" sel=() count rc t0
    budget_or_timeout "${id}" "${sub}" "${name}" || return 0
    t0="$(now_ms)"
    count="$(ctest --test-dir "${BUILD_DIR}" -N -L "^${label}\$" 2>/dev/null | sed -n 's/^Total Tests: //p')"
    if [[ "${count:-0}" -gt 0 ]]; then
        sel=(-L "^${label}\$")
    else
        count="$(ctest --test-dir "${BUILD_DIR}" -N -R "${label}" 2>/dev/null | sed -n 's/^Total Tests: //p')"
        sel=(-R "${label}")
    fi
    if [[ "${count:-0}" -eq 0 ]]; then
        record "${id}" "${sub}" BLOCKED 1 "${name}" "no CTest test labelled/named '${label}' (required evidence missing)"
        return 0
    fi
    run_logged "ctest_${label}" "$(step_timeout "${t}")" \
        ctest --test-dir "${BUILD_DIR}" "${sel[@]}" --no-tests=error --output-on-failure \
        -j "$(nproc)" --timeout "${t}" --output-junit "${RAW_DIR}/ctest_${label}.xml"
    rc=$?
    local summary
    summary="$(grep -E 'tests passed|tests failed' "${LOG_DIR}/ctest_${label}.log" | tail -n1)"
    case "${rc}" in
        0) record "${id}" "${sub}" PASS 1 "${name}" "${count} test(s): ${summary}" "$(($(now_ms) - t0))" ;;
        124 | 137) record "${id}" "${sub}" TIMEOUT 1 "${name}" "ctest exceeded ${t}s" "$(($(now_ms) - t0))" ;;
        *) record "${id}" "${sub}" FAIL 1 "${name}" "${summary:-rc=${rc}} (logs/ctest_${label}.log)" "$(($(now_ms) - t0))" ;;
    esac
}

# ---------------------------------------------------------------------------
# Recorder runs + independent verification
# ---------------------------------------------------------------------------
REC_BASE=(--no-network --source-mode synthetic)

# start_recorder NAME OUT ARGS... : background run, PID in LAST_PID
start_recorder() {
    local name="$1" out="$2"
    shift 2
    mkdir -p "${out}"
    "${RECORDER}" --out "${out}" "$@" >"${LOG_DIR}/rec_${name}.log" 2>&1 &
    LAST_PID=$!
    OWNED_PIDS+=("${LAST_PID}")
}

# wait_pid PID TIMEOUT_S : sets WAIT_RC (124 on timeout, process killed)
wait_pid() {
    local pid="$1" t="$2"
    if wait_until "${t}" pid_exited "${pid}"; then
        wait "${pid}"
        WAIT_RC=$?
    else
        kill -KILL "${pid}" 2>/dev/null || true
        wait "${pid}" 2>/dev/null
        WAIT_RC=124
    fi
}

# verify RUN_PARENT NAME [verify args...] : sets VERIFY_STATUS / VERIFY_MSG
verify() {
    local parent="$1" name="$2"
    shift 2
    local run_dir
    run_dir="$(find "${parent}" -mindepth 1 -maxdepth 1 -type d -name 'run_*' | sort | tail -n1)"
    if [[ -z "${run_dir}" ]]; then
        VERIFY_STATUS="FAIL"
        VERIFY_MSG="no run_* directory under ${parent##*/}"
        return
    fi
    timeout --kill-after=5 "$(step_timeout 60)" python3 "${REPO_ROOT}/tools/verify_run.py" "${run_dir}" \
        --json-out "${RAW_DIR}/verify_${name}.json" "$@" >"${LOG_DIR}/verify_${name}.log" 2>&1
    local rc=$?
    VERIFY_STATUS="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["status"])' \
        "${RAW_DIR}/verify_${name}.json" 2>/dev/null || echo FAIL)"
    VERIFY_MSG="verify_run ${VERIFY_STATUS} (rc=${rc})"
    if [[ "${VERIFY_STATUS}" != "PASS" ]]; then
        VERIFY_MSG+=": $(python3 - "${RAW_DIR}/verify_${name}.json" <<'PY' 2>/dev/null
import json, sys
r = json.load(open(sys.argv[1]))
items = r.get("hard_failures") or r.get("warnings") or []
print("; ".join(f"{i.get('check')}: {i.get('message')}" for i in items[:3]))
PY
)"
    fi
    ((rc == 124)) && VERIFY_STATUS="TIMEOUT"
}

# segment_counts RUN_PARENT : "seg:frames_per_channel ..." from committed frames.csv
segment_counts() {
    python3 - "$1" <<'PY'
import csv, collections, pathlib, sys
root = pathlib.Path(sys.argv[1])
runs = sorted(p for p in root.glob("run_*") if p.is_dir())
if not runs:
    print("NO_RUN"); sys.exit(0)
run = runs[-1]
parts = sorted(p.name for p in run.glob("*.part"))
out = []
for seg in sorted(p for p in run.glob("segment_*") if p.is_dir() and not p.name.endswith(".part")):
    per = collections.Counter()
    f = seg / "frames.csv"
    if f.exists():
        with open(f, newline="") as fh:
            for row in csv.DictReader(fh):
                per[int(row["channel"])] += 1
    vals = sorted(set(per.values())) or [0]
    out.append(f"{seg.name.split('_')[-1]}:{'/'.join(map(str, vals))}")
print(" ".join(out) + (f" PART={','.join(parts)}" if parts else ""))
PY
}

# Compare actual "000:N 001:M ..." segment counts against expected "000:50 001:50 002:50".
# Exact match -> PASS; all segments present, positive, <=expected, and total >=95% -> WARN (soft real-clock jitter); else FAIL.
classify_segment_counts() {
    "${PY}" - "$1" "$2" <<'PY'
import sys
actual = dict(p.split(":", 1) for p in sys.argv[1].split() if ":" in p)
expect = dict(p.split(":", 1) for p in sys.argv[2].split() if ":" in p)
if actual == expect:
    print("PASS")
    sys.exit(0)
if list(actual.keys()) != list(expect.keys()):
    print("FAIL")
    sys.exit(0)
tot_a = tot_e = 0
for k, ev_s in expect.items():
    av, ev = int(actual[k]), int(ev_s)
    if av <= 0 or av > ev:
        print("FAIL")
        sys.exit(0)
    tot_a += av
    tot_e += ev
print("WARN" if tot_e > 0 and (tot_a / tot_e) >= 0.95 else "FAIL")
PY
}

fast_recorder_cases() {
    local base="${RAW_DIR}/runs"
    local p04 p05 p06 t0 counts s
    budget_or_timeout "ST-04" "ST-04.split" "3ch 25fps split" || return 0
    t0="$(now_ms)"
    # Three independent short runs in parallel (planned tick count, not wall clock).
    start_recorder st04 "${base}/st04" "${REC_BASE[@]}" --channels 3 --fps 25 --max-sets 150 --segment-sec 2
    p04="${LAST_PID}"
    start_recorder st05 "${base}/st05" "${REC_BASE[@]}" --channels 4 --fps 30 --max-sets 120 --segment-sec 2 --seed 42
    p05="${LAST_PID}"
    start_recorder st06 "${base}/st06" "${REC_BASE[@]}" --channels 3 --fps 25 --max-sets 125 --segment-sec 2
    p06="${LAST_PID}"

    wait_pid "${p04}" "$(step_timeout 30)"
    local rc04="${WAIT_RC}"
    wait_pid "${p05}" "$(step_timeout 30)"
    local rc05="${WAIT_RC}"
    wait_pid "${p06}" "$(step_timeout 30)"
    local rc06="${WAIT_RC}"

    # ST-04 / ST-13: 150 ticks -> 50/50/50, Annex-B + byte index via verify_run
    counts="$(segment_counts "${base}/st04")"
    if ((rc04 == 124)); then
        record "ST-04" "ST-04.split" TIMEOUT 1 "3ch 25fps 150 ticks -> 50/50/50" "recorder did not finish in time"
    elif ((rc04 != 0)); then
        record "ST-04" "ST-04.split" FAIL 1 "3ch 25fps 150 ticks -> 50/50/50" "recorder rc=${rc04} (logs/rec_st04.log)"
    else
        s="$(classify_segment_counts "${counts}" "000:50 001:50 002:50")"
        record "ST-04" "ST-04.split" "${s}" 1 "3ch 25fps 150 ticks -> 50/50/50" "segments ${counts}" "$(($(now_ms) - t0))"
        verify "${base}/st04" st04 --segment-sec 2
        record "ST-04" "ST-04.verify" "${VERIFY_STATUS}" 1 "verify_run all hard checks" "${VERIFY_MSG}"
        record "ST-13" "ST-13.annex" "${VERIFY_STATUS}" 1 "ST-04.annex: SPS/PPS->IDR, AU byte ranges, strict decode" \
            "alias of ST-04.verify (h264_inspect + ffprobe/ffmpeg -xerror)"
    fi

    # ST-05: 4ch 30fps barcode three-way match + raw publish_ns recomputation + sensor join
    if ((rc05 != 0)); then
        record "ST-05" "ST-05.barcode" "$([[ ${rc05} == 124 ]] && echo TIMEOUT || echo FAIL)" 1 \
            "4ch 30fps barcode/sync/sensor" "recorder rc=${rc05} (logs/rec_st05.log)"
    else
        verify "${base}/st05" st05 --segment-sec 2 --soft-sync-rate 0.95 --soft-fps-ratio 0.95
        record "ST-05" "ST-05.barcode" "${VERIFY_STATUS}" 1 "4ch 30fps barcode/sync/sensor" "${VERIFY_MSG}"
    fi

    # ST-06: 125 ticks -> 50/50/25 (short last segment committed)
    counts="$(segment_counts "${base}/st06")"
    if ((rc06 != 0)); then
        record "ST-06" "ST-06.short-last" "$([[ ${rc06} == 124 ]] && echo TIMEOUT || echo FAIL)" 1 \
            "125 ticks -> 50/50/25" "recorder rc=${rc06}"
    else
        s="$(classify_segment_counts "${counts}" "000:50 001:50 002:25")"
        record "ST-06" "ST-06.short-last" "${s}" 1 "125 ticks -> 50/50/25" "segments ${counts}"
        verify "${base}/st06" st06 --segment-sec 2
        record "ST-06" "ST-06.verify" "${VERIFY_STATUS}" 1 "verify_run short-last run" "${VERIFY_MSG}"
    fi
}

st07_cases() {
    local base="${RAW_DIR}/runs/st07" rc t0
    budget_or_timeout "ST-07" "ST-07.containers" "MP4/AVI inputs" || return 0
    t0="$(now_ms)"
    local mp4="${SAMPLES_DIR}/L/channel_0.mp4" mp4b="${SAMPLES_DIR}/L/channel_1.mp4" avi="${SAMPLES_DIR}/L/channel_2.avi"
    if [[ ! -f "${mp4}" || ! -f "${mp4b}" || ! -f "${avi}" ]]; then
        record "ST-07" "ST-07.containers" BLOCKED 1 "MP4 2ch + AVI 1ch" "samples missing under ${SAMPLES_DIR}/L (run --prepare)"
    else
        start_recorder st07 "${base}" --no-network --source-mode file --input "${mp4}" --input "${mp4b}" \
            --input "${avi}" --channels 3 --fps 30 --max-sets 60 --segment-sec 2 \
            --sensor-csv "${SAMPLES_DIR}/sensor_malformed.csv"
        wait_pid "${LAST_PID}" "$(step_timeout 30)"
        rc="${WAIT_RC}"
        if ((rc != 0)); then
            record "ST-07" "ST-07.containers" "$([[ ${rc} == 124 ]] && echo TIMEOUT || echo FAIL)" 1 \
                "MP4 2ch + AVI 1ch" "recorder rc=${rc} (logs/rec_st07.log)" "$(($(now_ms) - t0))"
        else
            local gt=()
            [[ -f "${SAMPLES_DIR}/L/ground_truth.csv" ]] && gt=(--ground-truth "${SAMPLES_DIR}/L/ground_truth.csv")
            verify "${base}" st07 --segment-sec 2 "${gt[@]}"
            record "ST-07" "ST-07.containers" "${VERIFY_STATUS}" 1 "MP4 2ch + AVI 1ch 1080p" "${VERIFY_MSG}" "$(($(now_ms) - t0))"
            if grep -Eiq 'line[ :#=]*[0-9]+' "${LOG_DIR}/rec_st07.log"; then
                record "ST-07" "ST-07.csv-recovery" PASS 1 "CSV broken row diagnostics" \
                    "$(grep -Eim1 'line[ :#=]*[0-9]+' "${LOG_DIR}/rec_st07.log" | cut -c1-120)"
            else
                record "ST-07" "ST-07.csv-recovery" FAIL 1 "CSV broken row diagnostics" \
                    "no line-numbered diagnostic for sensor_malformed.csv in recorder log"
            fi
        fi
    fi
    local bad=0 msg=""
    for args in "--channels 17" "--fps 0" "--width 1921" "--segment-sec 0"; do
        # shellcheck disable=SC2086 # intentional word splitting of the option pair
        if timeout 10 "${RECORDER}" --validate-only ${args} >>"${LOG_DIR}/st07_invalid.log" 2>&1; then
            bad=1
            msg+="'${args}' accepted; "
        fi
    done
    if ((bad)); then
        record "ST-07" "ST-07.invalid-config" FAIL 1 "invalid settings exit nonzero" "${msg}"
    else
        record "ST-07" "ST-07.invalid-config" PASS 1 "invalid settings exit nonzero" "4/4 invalid configurations rejected"
    fi
}

st12_sigterm_case() {
    local out="${RAW_DIR}/runs/st12_sigterm" t0 t_sig dt rc parts
    budget_or_timeout "ST-16" "ST-16.sigterm-fast" "SIGTERM drain" || return 0
    start_recorder st12_sigterm "${out}" "${REC_BASE[@]}" --channels 3 --fps 25 --max-sets 100000 --segment-sec 2
    local pid="${LAST_PID}"
    t0="$(now_ms)"
    if ! wait_until "$(step_timeout 15)" bash -c "compgen -G '${out}/run_*/segment_[0-9][0-9][0-9]' >/dev/null"; then
        record "ST-16" "ST-16.sigterm-fast" FAIL 1 "SIGTERM drain" "no committed segment within 15 s (logs/rec_st12_sigterm.log)"
        kill -KILL "${pid}" 2>/dev/null
        return 0
    fi
    t_sig="$(now_ms)"
    kill -TERM "${pid}"
    wait_pid "${pid}" 15
    rc="${WAIT_RC}"
    dt=$(($(now_ms) - t_sig))
    parts="$(find "${out}" -maxdepth 2 -type d -name '*.part' | wc -l)"
    if ((rc != 0)); then
        record "ST-16" "ST-16.sigterm-fast" "$([[ ${rc} == 124 ]] && echo TIMEOUT || echo FAIL)" 1 \
            "SIGTERM drain" "exit rc=${rc} after ${dt} ms" "$((t_sig - t0))"
    elif ((parts > 0)); then
        record "ST-16" "ST-16.sigterm-fast" FAIL 1 "SIGTERM drain" "${parts} .part dir(s) left after graceful stop"
    elif grep -Eq 'AddressSanitizer|ThreadSanitizer|runtime error:|terminate called' "${LOG_DIR}/rec_st12_sigterm.log"; then
        record "ST-16" "ST-16.sigterm-fast" FAIL 1 "SIGTERM drain" "log not clean (logs/rec_st12_sigterm.log)"
    elif ((dt > 2000)); then
        record "ST-16" "ST-16.sigterm-fast" WARN 1 "SIGTERM drain" "exit 0 but took ${dt} ms (> 2 s)"
    else
        verify "${out}" st12_sigterm --segment-sec 2
        local s="PASS"
        [[ "${VERIFY_STATUS}" == "FAIL" ]] && s="FAIL"
        record "ST-16" "ST-16.sigterm-fast" "${s}" 1 "SIGTERM drain" "exit 0 in ${dt} ms, last segment committed; ${VERIFY_MSG}"
    fi
}

pytest_case() {
    local t0 rc
    budget_or_timeout "ST-10" "ST-10.pytest" "FastAPI contract" || return 0
    t0="$(now_ms)"
    if ! "${PY}" -c 'import fastapi, pytest, httpx' >/dev/null 2>&1; then
        record "ST-10" "ST-10.pytest" BLOCKED 1 "FastAPI TestClient contract" \
            "${PY} lacks fastapi/pytest/httpx (run --prepare with ~/.venvs/sv-recorder)"
        return 0
    fi
    (cd "${REPO_ROOT}" && timeout --kill-after=5 "$(step_timeout 40)" "${PY}" -m pytest -p no:cacheprovider -q \
        --junitxml "${RAW_DIR}/pytest_server.xml" server/tests) >"${LOG_DIR}/pytest_server.log" 2>&1
    rc=$?
    local summary
    summary="$(tail -n1 "${LOG_DIR}/pytest_server.log")"
    case "${rc}" in
        0) record "ST-10" "ST-10.pytest" PASS 1 "FastAPI TestClient contract (ST-10/11/14)" "${summary}" "$(($(now_ms) - t0))"
           record "ST-14" "ST-14.order-unit" PASS 1 "ST-10.order unit level" "out-of-order 200, last_http_at only (pytest)"
           record "ST-11" "ST-11.api-unit" PASS 1 "202/409/422/503 unit level" "pytest server/tests" ;;
        124 | 137) record "ST-10" "ST-10.pytest" TIMEOUT 1 "FastAPI TestClient contract" "pytest exceeded budget" ;;
        *) record "ST-10" "ST-10.pytest" FAIL 1 "FastAPI TestClient contract (ST-10/11/14)" "${summary} (logs/pytest_server.log)" "$(($(now_ms) - t0))" ;;
    esac
}

run_fast() {
    preflight
    if prereq_blocked; then
        log "required prerequisites missing; skipping execution steps"
        return 0
    fi
    ctest_case "ST-03" "ST-03.unit" "deterministic core + concurrency units" "unit" 40
    fast_recorder_cases
    st07_cases
    evidence_case "ST-06" "ST-06.ctest" "first-frame drop IDR / empty segment" "st06" 60 \
        "tests/integration/sv_integration_core=CorePipelineE2E.*BoundaryDropForcesIdr:CorePipelineE2E.MiddleSegmentOffsetViolationsCommitEmptyVideoAndReIdr" \
        "tests/unit/sv_unit_segment_writer_and_sensors=SegmentWriterTest.FinishCommitsShortLastSegment:SegmentWriterTest.EmptyVideoSegmentHasNoChannelFiles"
    evidence_case "ST-09" "ST-09.grabber" "LatestFrameGrabber fake device" "st09" 30 \
        "tests/integration/sv_integration_media=LatestFrameGrabberIntegration.*"
    evidence_case "ST-12" "ST-12.sink-faults" "FailingSegmentSink write/flush/close/rename" "st12" 60 \
        "tests/unit/sv_unit_segment_writer_and_sensors=*SegmentWriterFailure.*:SegmentWriterTest.AbortNeverPublishesOpenSegment:SegmentWriterTest.TickListMismatchBlocksRename" \
        "tests/unit/sv_unit_session_and_controller=*SessionFailure.*:*ControllerFaultMatrix.*"
    st12_sigterm_case
    pytest_case
}

# ---------------------------------------------------------------------------
# Full E2E
# ---------------------------------------------------------------------------
run_e2e() {
    local t0 rc
    budget_or_timeout "ST-10" "ST-10.e2e" "Compose E2E timeline" || return 0
    if awk -F'\t' '$2=="ST-01.docker" && $3!="PASS"{f=1} END{exit !f}' "${RESULTS_TSV}"; then
        record "ST-10" "ST-10.e2e" BLOCKED 1 "Compose E2E timeline" "Docker unavailable"
        return 0
    fi
    t0="$(now_ms)"
    COMPOSE_TOUCHED=1
    timeout --kill-after=10 "$(step_timeout 200)" python3 "${REPO_ROOT}/tests/e2e/run_e2e_timeline.py" run \
        --out-dir "${RAW_DIR}/e2e" --json-out "${RAW_DIR}/e2e/e2e_results.json" --project "${PROJECT}" \
        --recorder-bin "${RECORDER}" --budget-s "$(($(step_timeout 200) - 10))" \
        >"${LOG_DIR}/e2e.log" 2>&1
    rc=$?
    if [[ -f "${RAW_DIR}/e2e/e2e_results.json" ]]; then
        python3 - "${RAW_DIR}/e2e/e2e_results.json" >>"${RESULTS_TSV}" <<'PY'
import json, sys
doc = json.load(open(sys.argv[1]))
for c in doc.get("cases", []):
    msg = str(c.get("message", "")).replace("\t", " ").replace("\n", " | ")
    print("\t".join([c["id"], c["sub"], c["status"], "1" if c.get("required", True) else "0",
                     str(int(float(c.get("duration_s", 0)) * 1000)), c.get("name", ""), msg]))
PY
        record "ST-10" "ST-10.e2e" "$([[ ${rc} == 0 ]] && echo PASS || echo FAIL)" 0 "Compose E2E timeline" \
            "orchestrator rc=${rc} in $((($(now_ms) - t0) / 1000)) s" "$(($(now_ms) - t0))"
    elif ((rc == 124 || rc == 137)); then
        record "ST-10" "ST-10.e2e" TIMEOUT 1 "Compose E2E timeline" "orchestrator killed at budget"
    else
        record "ST-10" "ST-10.e2e" FAIL 1 "Compose E2E timeline" "orchestrator rc=${rc} without results (logs/e2e.log)"
    fi
}

# ---------------------------------------------------------------------------
# Extended: ST-08 network (MediaMTX) and ST-09 hardware webcam
# ---------------------------------------------------------------------------
pick_port() { python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])'; }

run_network() {
    local t0 rtsp_port hls_port out="${RAW_DIR}/runs/st08" rc
    budget_or_timeout "ST-08" "ST-08.rtsp" "RTSP/HLS ingest + recovery" || return 0
    t0="$(now_ms)"
    if ! docker info >/dev/null 2>&1; then
        record "ST-08" "ST-08.rtsp" BLOCKED 1 "RTSP/HLS ingest" "Docker unavailable for MediaMTX"
        return 0
    fi
    rtsp_port="$(pick_port)"
    hls_port="$(pick_port)"
    if ! docker run -d --name "${MEDIAMTX_NAME}" \
        -v "${REPO_ROOT}/tests/e2e/mediamtx.yml:/mediamtx.yml:ro" \
        -p "127.0.0.1:${rtsp_port}:8554" -p "127.0.0.1:${hls_port}:8888" \
        "${MEDIAMTX_IMAGE}" >"${LOG_DIR}/mediamtx_run.log" 2>&1; then
        record "ST-08" "ST-08.rtsp" BLOCKED 1 "RTSP/HLS ingest" "cannot start ${MEDIAMTX_IMAGE} (logs/mediamtx_run.log)"
        return 0
    fi
    MEDIAMTX_STARTED=1
    local cam0="rtsp://127.0.0.1:${rtsp_port}/cam0" cam1="rtsp://127.0.0.1:${rtsp_port}/cam1"
    local hls="http://127.0.0.1:${hls_port}/cam0/index.m3u8"
    if ! wait_until "$(step_timeout 30)" bash -c "ffprobe -v error -rtsp_transport tcp -i '${cam1}' -show_entries stream=codec_name -of csv=p=0 >/dev/null 2>&1"; then
        record "ST-08" "ST-08.rtsp" BLOCKED 1 "RTSP/HLS ingest" "MediaMTX feeds not ready within 30 s"
        return 0
    fi
    start_recorder st08 "${out}" --no-network --source-mode network --input "${cam0}" --input "${cam1}" \
        --input "${hls}" --channels 3 --fps 25 --max-sets 600 --segment-sec 2
    local pid="${LAST_PID}"
    if wait_until "$(step_timeout 20)" bash -c "compgen -G '${out}/run_*/segment_[0-9][0-9][0-9]' >/dev/null"; then
        docker restart -t 1 "${MEDIAMTX_NAME}" >>"${LOG_DIR}/mediamtx_run.log" 2>&1
    fi
    wait_pid "${pid}" "$(step_timeout 60)"
    rc="${WAIT_RC}"
    if ((rc != 0)); then
        record "ST-08" "ST-08.rtsp" "$([[ ${rc} == 124 ]] && echo TIMEOUT || echo FAIL)" 1 "RTSP/HLS ingest" \
            "recorder rc=${rc} (logs/rec_st08.log)" "$(($(now_ms) - t0))"
        return 0
    fi
    python3 - "${out}" >"${RAW_DIR}/st08_epochs.txt" 2>&1 <<'PY'
import csv, collections, pathlib, sys
run = sorted(pathlib.Path(sys.argv[1]).glob("run_*"))[-1]
frames = collections.defaultdict(list)
for f in sorted(run.glob("segment_[0-9]*/frames.csv")):
    if ".part" in str(f):
        continue
    with open(f, newline="") as fh:
        for r in csv.DictReader(fh):
            frames[int(r["channel"])].append((int(r["source_epoch"]), int(r["source_seq"])))
missing = 0
for f in sorted(run.glob("segment_[0-9]*/sets.csv")):
    with open(f, newline="") as fh:
        missing += sum(1 for r in csv.DictReader(fh) if r["drop_reason"] in ("missing", "timeout"))
for ch in sorted(frames):
    seq = frames[ch]
    epochs = sorted({e for e, _ in seq})
    dup = len(seq) - len(set(seq))
    new = sum(1 for e, _ in seq if e == epochs[-1]) if len(epochs) > 1 else 0
    print(f"ch{ch} epochs={','.join(map(str, epochs))} new_epoch_frames={new} duplicates={dup}")
print(f"missing_or_timeout_sets={missing}")
PY
    local rtsp_ok hls_ok
    rtsp_ok="$(awk '/^ch[01] / { split($2,a,"="); n=split(a[2],e,","); split($3,b,"="); split($4,d,"=");
        if (n>=2 && b[2]>=3 && d[2]==0) ok++ } END { print (ok==2) ? 1 : 0 }' "${RAW_DIR}/st08_epochs.txt")"
    hls_ok="$(awk '/^ch2 / { split($2,a,"="); n=split(a[2],e,","); split($3,b,"="); split($4,d,"=");
        if (n>=2 && b[2]>=3 && d[2]==0) ok=1 } END { print ok+0 }' "${RAW_DIR}/st08_epochs.txt")"
    local miss
    miss="$(sed -n 's/^missing_or_timeout_sets=//p' "${RAW_DIR}/st08_epochs.txt")"
    if ((rtsp_ok == 1 && ${miss:-0} > 0)); then
        record "ST-08" "ST-08.rtsp" PASS 1 "RTSP outage -> Missing -> new source_epoch" \
            "$(tr '\n' ' ' <"${RAW_DIR}/st08_epochs.txt")" "$(($(now_ms) - t0))"
    else
        record "ST-08" "ST-08.rtsp" FAIL 1 "RTSP outage -> Missing -> new source_epoch" \
            "$(tr '\n' ' ' <"${RAW_DIR}/st08_epochs.txt")" "$(($(now_ms) - t0))"
    fi
    if ((hls_ok == 1)); then
        record "ST-08" "ST-08.hls" PASS 0 "HLS recovery" "new epoch observed on HLS channel"
    else
        record "ST-08" "ST-08.hls" WARN 0 "HLS recovery" "HLS did not recover within this short run; attach the Extended HLS run before submission"
    fi
    verify "${out}" st08 --no-barcode --segment-sec 2
    local s="${VERIFY_STATUS}"
    [[ "${s}" == "BLOCKED" ]] && s="FAIL"
    record "ST-08" "ST-08.verify" "${s}" 1 "verify_run on network run (no barcode)" "${VERIFY_MSG}"
    if grep -q '"exposure_verified": *true' "${out}"/run_*/segment_*/manifest.json 2>/dev/null; then
        record "ST-08" "ST-08.basis" FAIL 1 "host_observation honesty" "exposure_verified=true for OpenCV live input"
    fi

    # Seeded mt19937 sensor reproducibility
    local a="${RAW_DIR}/runs/st08_seed_a" b="${RAW_DIR}/runs/st08_seed_b"
    start_recorder st08_seed_a "${a}" "${REC_BASE[@]}" --channels 3 --fps 25 --max-sets 50 --segment-sec 2 --seed 7 \
        --width 640 --height 360
    local pa="${LAST_PID}"
    start_recorder st08_seed_b "${b}" "${REC_BASE[@]}" --channels 3 --fps 25 --max-sets 50 --segment-sec 2 --seed 7 \
        --width 640 --height 360
    wait_pid "${pa}" 20
    wait_pid "${LAST_PID}" 20
    if python3 - "${a}" "${b}" <<'PY'
import csv, pathlib, sys
def vals(root):
    run = sorted(pathlib.Path(root).glob("run_*"))[-1]
    out = []
    for f in sorted(run.glob("segment_[0-9]*/sensors.csv")):
        with open(f, newline="") as fh:
            out += [(r["temperature_c"], r["humidity_pct"], r["acceleration_m_s2"]) for r in csv.DictReader(fh)]
    return out
va, vb = vals(sys.argv[1]), vals(sys.argv[2])
n = min(len(va), len(vb))
sys.exit(0 if n >= 10 and va[:n] == vb[:n] else 1)
PY
    then
        record "ST-08" "ST-08.seed" PASS 1 "mt19937 sensor seed reproducible" "same --seed 7 -> identical sensor values"
    else
        record "ST-08" "ST-08.seed" FAIL 1 "mt19937 sensor seed reproducible" "sensor sequences differ for the same seed"
    fi
}

run_webcam() {
    local devs=(/dev/video*)
    budget_or_timeout "ST-09" "ST-09.hw" "physical webcam" || return 0
    if ((${#devs[@]} == 0)); then
        record "ST-09" "ST-09.hw" SKIP 0 "physical USB webcam" \
            "no /dev/video* (attach with usbipd-win; RTSP substitution is not accepted as ST-09 evidence)"
        return 0
    fi
    local count
    count="$(ctest --test-dir "${BUILD_DIR}" -N -L '^st09_hw$' 2>/dev/null | sed -n 's/^Total Tests: //p')"
    if [[ "${count:-0}" -gt 0 ]]; then
        ctest_case "ST-09" "ST-09.hw" "physical webcam negotiate/stop" "st09_hw" 60
        return 0
    fi
    if ((${#devs[@]} < 3)); then
        record "ST-09" "ST-09.hw" SKIP 0 "physical USB webcam" \
            "${#devs[@]} V4L2 node(s); the app needs 3 channels and no 'st09_hw' CTest exists"
        return 0
    fi
    local out="${RAW_DIR}/runs/st09_hw" t_sig dt
    start_recorder st09_hw "${out}" --no-network --source-mode webcam --input "${devs[0]#/dev/video}" \
        --input "${devs[1]#/dev/video}" --input "${devs[2]#/dev/video}" --channels 3 --fps 25 --max-sets 100000 --segment-sec 2
    local pid="${LAST_PID}"
    if wait_until 20 bash -c "compgen -G '${out}/run_*/segment_[0-9][0-9][0-9]' >/dev/null"; then
        t_sig="$(now_ms)"
        kill -TERM "${pid}"
        wait_pid "${pid}" 15
        dt=$(($(now_ms) - t_sig))
        if ((WAIT_RC == 0)); then
            local s="PASS"
            ((dt > 2000)) && s="WARN"
            record "ST-09" "ST-09.hw" "${s}" 1 "physical webcam" "segment committed, SIGTERM exit 0 in ${dt} ms"
        else
            record "ST-09" "ST-09.hw" FAIL 1 "physical webcam" "exit rc=${WAIT_RC} after SIGTERM"
        fi
    else
        kill -KILL "${pid}" 2>/dev/null
        record "ST-09" "ST-09.hw" FAIL 1 "physical webcam" "no committed segment within 20 s (logs/rec_st09_hw.log)"
    fi
}

# ---------------------------------------------------------------------------
# Reports: smoke_results.json, smoke_report.md, junit.xml, evidence/ (<= 2 MB)
# ---------------------------------------------------------------------------
finalize() {
    FINALIZED=1
    local commit="nogit" dirty="unknown" report_dir
    if git -C "${REPO_ROOT}" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
        commit="$(git -C "${REPO_ROOT}" rev-parse --short=12 HEAD 2>/dev/null || echo nocommit)"
        if [[ -n "$(git -C "${REPO_ROOT}" status --porcelain 2>/dev/null)" ]]; then dirty="true"; else dirty="false"; fi
    fi
    report_dir="${REPORT_DIR_OVERRIDE:-${REPO_ROOT}/docs/reports/smoke/${commit}-${INVOCATION}}"
    mkdir -p "${report_dir}"
    local end_ms test_ms=0
    end_ms="$(now_ms)"
    ((TEST_START_MS > 0)) && test_ms=$((end_ms - TEST_START_MS))
    SMOKE_MODE="${MODE}" SMOKE_INVOCATION="${INVOCATION}" SMOKE_COMMIT="${commit}" SMOKE_DIRTY="${dirty}" \
        SMOKE_RAW="${RAW_DIR}" SMOKE_REPORT="${report_dir}" SMOKE_RESULTS="${RESULTS_TSV}" \
        SMOKE_PREPARE_MS="${PREPARE_MS}" SMOKE_TEST_MS="${test_ms}" \
        SMOKE_TOTAL_MS="$((end_ms - T_START_MS))" SMOKE_TARGET_S="${TARGET_S}" SMOKE_REPO="${REPO_ROOT}" \
        SMOKE_PROJECT="${PROJECT}" SMOKE_NETWORK="${WITH_NETWORK}" SMOKE_WEBCAM="${WITH_WEBCAM}" \
        python3 - <<'PY'
import datetime, hashlib, json, os, re, shutil, sys
from pathlib import Path
from xml.sax.saxutils import escape, quoteattr

E = os.environ
raw, rep = Path(E["SMOKE_RAW"]), Path(E["SMOKE_REPORT"])
home, repo, data = os.path.expanduser("~"), E["SMOKE_REPO"], os.environ.get("SV_DATA_ROOT", "")
CATALOG = {
    "ST-01": ("F/E", "environment, ext4, Docker, paths"),
    "ST-02": ("F/Q", "presets, static analysis, SV_CORE_ONLY, build hash"),
    "ST-03": ("F/Q", "deterministic core + concurrency units"),
    "ST-04": ("F/E", "3ch 25fps split + Annex-B/index"),
    "ST-05": ("F/E", "4ch 30fps barcode three-way, sync, sensors"),
    "ST-06": ("F", "short last segment, first-frame drop IDR, empty segment"),
    "ST-07": ("F", "MP4/AVI + CSV recovery + invalid config"),
    "ST-08": ("E/Ext", "RTSP/HLS ingest, outage, recovery, seeded sensor"),
    "ST-09": ("F/H", "webcam: fake grabber / physical device"),
    "ST-10": ("F/E", "Compose E2E, OpenAPI, 404, stale, saved_files"),
    "ST-11": ("F/E", "command idempotency, 409/422, 3 restarts"),
    "ST-12": ("F/E", "fault isolation H0-H3, broker restart, sink faults"),
    "ST-13": ("F/E", "alias ST-04.annex"),
    "ST-14": ("F/E", "alias ST-10.order"),
    "ST-15": ("E", "alias ST-12.crash (SIGKILL/LWT/incomplete)"),
    "ST-16": ("F/E", "alias ST-12.shutdown (SIGTERM)"),
}
TIER_NOTE = {"ST-02": "Gate (tools/gate.sh) covers -Werror/clang-tidy/shellcheck/SV_CORE_ONLY",
             "ST-08": "requires --with-network", "ST-15": "requires --full"}
SEV = {"FAIL": 5, "TIMEOUT": 4, "BLOCKED": 3, "WARN": 2, "PASS": 1, "SKIP": 0}

cases = []
for line in Path(E["SMOKE_RESULTS"]).read_text(encoding="utf-8").splitlines():
    parts = line.split("\t")
    if len(parts) < 7:
        continue
    cid, sub, status, req, dur, name, msg = parts[:7]
    cases.append({"id": cid, "sub": sub, "status": status, "required": req == "1",
                  "duration_ms": int(float(dur or 0)), "name": name, "message": msg})

def mask(text: str) -> str:
    for prefix, label in ((repo, "<repo>"), (data, "<data>"), (home, "~")):
        if prefix:
            text = text.replace(prefix, label)
    text = re.sub(r"(?i)\b(password|passwd|token|secret|api[_-]?key|authorization)(\s*[:=]\s*|\"\s*:\s*\")([^\s\",]+)",
                  r"\1\2***", text)
    return re.sub(r"://[^/\s:@]+:[^/\s@]+@", "://***@", text)

for c in cases:
    c["message"] = mask(c["message"])

req = [c for c in cases if c["required"]]
def worst(items):
    return max((c["status"] for c in items), key=lambda s: SEV.get(s, 0), default=None)
if any(c["status"] == "FAIL" for c in req):
    overall, code = "FAIL", 1
elif any(c["status"] == "TIMEOUT" for c in req):
    overall, code = "TIMEOUT", 3
elif any(c["status"] == "BLOCKED" for c in req):
    overall, code = "BLOCKED", 2
elif not cases:
    overall, code = "BLOCKED", 2
else:
    overall, code = ("WARN" if any(c["status"] in ("WARN", "SKIP") for c in cases) else "PASS"), 0

integrity = [c for c in cases if c["id"].startswith("ST-") and c["sub"] != "ST-09.hw"]
gate_json = Path(data) / "gate" / "latest" / "gate_results.json" if data else None
gate = json.loads(gate_json.read_text()) if gate_json and gate_json.is_file() else None
perf = Path(repo) / "docs" / "reports" / "perf_report.md"
webcam = [c for c in cases if c["sub"] == "ST-09.hw"]
verdict = {
    "integrity": worst(integrity) or "NOT RUN",
    "performance": ("REPORTED (see docs/reports/perf_report.md)" if perf.is_file() else "NOT RUN (tools/bench_suite.sh)"),
    "safety": (f"Gate {gate.get('overall')} ({gate.get('invocation')})" if gate else "NOT RUN (tools/gate.sh)")
              + "; Soak: see perf_report.md BM-E",
    "optional_device": worst(webcam) or "NOT RUN (--with-webcam)",
}
rtm = []
for sid, (tier, title) in CATALOG.items():
    subs = [c for c in cases if c["id"] == sid]
    rtm.append({"id": sid, "tier": tier, "title": title, "status": worst(subs) or "NOT RUN",
                "checks": len(subs), "note": "; ".join(sorted({c["sub"] for c in subs})) or TIER_NOTE.get(sid, f"not in {E['SMOKE_MODE']} tier")})

ms = lambda k: round(int(E.get(k, "0") or 0) / 1000.0, 1)
meta = {
    "schema": "sv-smoke-results/1", "invocation": E["SMOKE_INVOCATION"], "mode": E["SMOKE_MODE"],
    "commit": E["SMOKE_COMMIT"], "git_dirty": E["SMOKE_DIRTY"], "project": E["SMOKE_PROJECT"],
    "generated_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    "with_network": E["SMOKE_NETWORK"] == "1", "with_webcam": E["SMOKE_WEBCAM"] == "1",
    "timing_s": {"prepare": ms("SMOKE_PREPARE_MS"), "test": ms("SMOKE_TEST_MS"), "total": ms("SMOKE_TOTAL_MS"),
                 "target": int(E.get("SMOKE_TARGET_S") or 0)},
    "overall": overall, "exit_code": code, "verdict": verdict,
    "counts": {s: sum(1 for c in cases if c["status"] == s) for s in SEV},
}
(rep / "smoke_results.json").write_text(json.dumps({**meta, "rtm": rtm, "cases": cases}, indent=2) + "\n", encoding="utf-8")

# junit.xml
with open(rep / "junit.xml", "w", encoding="utf-8") as fh:
    fails = sum(1 for c in cases if c["status"] == "FAIL")
    errs = sum(1 for c in cases if c["status"] in ("BLOCKED", "TIMEOUT"))
    skips = sum(1 for c in cases if c["status"] == "SKIP")
    fh.write('<?xml version="1.0" encoding="UTF-8"?>\n')
    fh.write(f'<testsuites><testsuite name="sv-smoke-{escape(meta["mode"])}" tests="{len(cases)}" failures="{fails}" '
             f'errors="{errs}" skipped="{skips}" time="{meta["timing_s"]["test"]}">\n')
    for c in cases:
        fh.write(f'  <testcase classname={quoteattr(c["id"])} name={quoteattr(c["sub"] + " " + c["name"])} '
                 f'time="{c["duration_ms"] / 1000:.3f}">')
        m = quoteattr(c["message"])
        if c["status"] == "FAIL":
            fh.write(f'<failure message={m}/>')
        elif c["status"] in ("BLOCKED", "TIMEOUT"):
            fh.write(f'<error type="{c["status"]}" message={m}/>')
        elif c["status"] == "SKIP":
            fh.write(f'<skipped message={m}/>')
        elif c["status"] == "WARN":
            fh.write(f'<system-out>WARN: {escape(c["message"])}</system-out>')
        fh.write('</testcase>\n')
    fh.write('</testsuite></testsuites>\n')

# evidence (<= 2 MB, masked, relative paths + checksums)
ev = rep / "evidence"
if ev.exists():
    shutil.rmtree(ev)
ev.mkdir()
budget, used, skipped = 2 * 1024 * 1024, 0, []
cands = [raw / "results.tsv"] + sorted(raw.glob("verify_*.json")) + sorted(raw.glob("*.xml")) \
    + sorted((raw / "e2e").glob("*.json")) + sorted((raw / "e2e").glob("*.csv")) + sorted((raw / "e2e").glob("*.diff")) \
    + sorted(raw.glob("*.txt")) + sorted((raw / "logs").glob("*.log")) + sorted((raw / "e2e").glob("*.log"))
for src in cands:
    if not src.is_file():
        continue
    data_bytes = src.read_bytes()
    if b"\x00" in data_bytes[:4096]:
        continue
    text = data_bytes.decode("utf-8", "replace").replace("\r\n", "\n")
    if len(text) > 128 * 1024:
        text = "[... truncated, tail 128 KiB ...]\n" + text[-128 * 1024:]
    text = mask(text)
    size = len(text.encode("utf-8"))
    rel = src.relative_to(raw).as_posix().replace("/", "__")
    if src.suffix == ".log":
        rel += ".txt"  # Git ignores raw *.log files. Publish the masked copy as text.
    if used + size > budget:
        skipped.append(rel)
        continue
    (ev / rel).write_text(text, encoding="utf-8")
    used += size
with open(ev / "checksums.sha256", "w", encoding="utf-8") as fh:
    for f in sorted(ev.iterdir()):
        if f.name != "checksums.sha256":
            fh.write(f"{hashlib.sha256(f.read_bytes()).hexdigest()}  {f.name}\n")

# smoke_report.md
L = []
L.append(f"# Smoke report `{meta['commit']}-{meta['invocation']}`\n")
if meta["git_dirty"] == "true":
    L.append("> [!WARNING]\n> `git_dirty: true` - this report must not be used as the submission report.\n")
L.append("| 정합성 (Hard) | 성능 (BM) | 안전성 (Gate·Soak) | 선택 장치 (Webcam) |")
L.append("|---|---|---|---|")
L.append(f"| **{verdict['integrity']}** | {verdict['performance']} | {verdict['safety']} | {verdict['optional_device']} |\n")
L.append("A short smoke pass proves integrity only; performance, long-run safety and the optional device are judged separately.\n")
L.append("## Summary\n")
L.append(f"- Overall: **{overall}** (exit {code}); mode `{meta['mode']}`, project `{meta['project']}`")
t = meta["timing_s"]
L.append(f"- Time: prepare {t['prepare']} s / tests {t['test']} s / total {t['total']} s (target {t['target']} s)")
L.append("- Counts: " + ", ".join(f"{k} {v}" for k, v in meta["counts"].items() if v))
L.append(f"- Commit `{meta['commit']}`, git_dirty `{meta['git_dirty']}`, generated {meta['generated_at']}\n")
L.append("## Requirement trace (ST-01 ~ ST-16)\n")
L.append("Aliases: ST-13 = ST-04.annex, ST-14 = ST-10.order, ST-15 = ST-12.crash, ST-16 = ST-12.shutdown.\n")
L.append("| ID | Tier | Scenario | Status | Checks | Evidence |")
L.append("|---|---|---|---|---:|---|")
for r in rtm:
    L.append(f"| {r['id']} | {r['tier']} | {r['title']} | {r['status']} | {r['checks']} | {r['note']} |")
attn = [c for c in cases if c["status"] in ("WARN", "SKIP", "BLOCKED", "TIMEOUT", "FAIL")]
L.append("\n## FAIL / BLOCKED / TIMEOUT / WARN / SKIP reasons\n")
if attn:
    for c in sorted(attn, key=lambda c: -SEV.get(c["status"], 0)):
        L.append(f"- **{c['status']}** `{c['sub']}` {c['name']}: {c['message']}")
else:
    L.append("- none")
L.append("\n## All checks\n")
L.append("| Sub-check | Status | Req | Duration (s) | Detail |")
L.append("|---|---|:---:|---:|---|")
for c in cases:
    detail = c["message"].replace("|", "\\|")
    L.append(f"| `{c['sub']}` | {c['status']} | {'Y' if c['required'] else '-'} | {c['duration_ms'] / 1000:.1f} | {detail} |")
L.append("\n## Evidence\n")
L.append(f"`evidence/` holds {len(list(ev.iterdir())) - 1} masked file(s), {used / 1024:.0f} KiB (limit 2 MiB), "
         "verified by `evidence/checksums.sha256`. Raw data stays under `$SV_DATA_ROOT/smoke/" + meta["invocation"] + "/`.")
L.append("Published log copies use `.log.txt` and replace directory separators with `__`.")
if skipped:
    L.append(f"Omitted for size: {', '.join(skipped)}")
(rep / "smoke_report.md").write_text("\n".join(L) + "\n", encoding="utf-8")
print(f"[smoke] report: {mask(str(rep))} -> {overall} (exit {code})", file=sys.stderr)
sys.exit(code)
PY
}

# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
main() {
    case "${MODE}" in
        prepare)
            do_prepare
            local rc=$?
            awk -F'\t' '{printf "[smoke] %-7s %s %s\n", $3, $2, $7}' "${RESULTS_TSV}" >&2
            FINALIZED=1
            return "${rc}"
            ;;
        default)
            if is_prepared; then
                log "prepared state verified (binary/source hash/samples)"
            else
                log "not prepared (or stale): running --prepare first"
                do_prepare || log "prepare reported problems; continuing to record them"
            fi
            MODE="full"
            ;;
    esac
    local hard_s
    case "${MODE}" in
        fast) TARGET_S=60; hard_s=120 ;;
        full) TARGET_S=180; hard_s=330 ;;
    esac
    ((WITH_NETWORK)) && hard_s=$((hard_s + 180)) && TARGET_S=$((TARGET_S + 180))
    ((WITH_WEBCAM)) && hard_s=$((hard_s + 60)) && TARGET_S=$((TARGET_S + 60))
    TEST_START_MS="$(now_ms)"
    DEADLINE_MS=$((TEST_START_MS + hard_s * 1000))
    log "mode=${MODE} invocation=${INVOCATION} raw=${RAW_DIR} target=${TARGET_S}s hard=${hard_s}s"

    run_fast
    if [[ "${MODE}" == "full" ]] && ! prereq_blocked; then
        run_e2e
    fi
    if ((WITH_NETWORK)) && ! prereq_blocked; then
        run_network
    fi
    if ((WITH_WEBCAM)) && ! prereq_blocked; then
        run_webcam
    fi
    local elapsed=$((($(now_ms) - TEST_START_MS) / 1000))
    if ((elapsed > TARGET_S)); then
        record "ST-01" "ST-01.duration" WARN 0 "tier time target" "${MODE} took ${elapsed}s (target < ${TARGET_S}s)"
    else
        record "ST-01" "ST-01.duration" PASS 0 "tier time target" "${MODE} took ${elapsed}s (target < ${TARGET_S}s)"
    fi
    kill_owned
    finalize
}

main
