#!/usr/bin/env bash
# 4-channel storage/encoding benchmark suite (docs/INTEGRATED_DESIGN.md section 7).
#
#   bash tools/bench_suite.sh --profile quick|must|stretch --out DIR
#        [--report docs/reports/perf_report.md] [--e2e-events FILE] [--no-offline] [--dry-run]
#
# Profiles
#   quick    ~5 min self-check of the suite (1 repeat, 2 s warm-up + 10 s, offline --quick)
#   must     Must-Run (~132 min):
#              BM-B  M1(3x20) M2(3x30) M3(4x20) M4(4x30) x {file, preloaded} x 3, content H,
#                    AB/BA/AB order with 10 s rest
#              BM-C  x264 threads 2, OpenCV threads 1, queue depth 1/8 (3 = baseline),
#                    stress-ng --cpu 8 background load (x3)
#              BM-D  taskset on distinct guest cores (lscpu): 4 vCPU (e.g. 0,2,4,6) and
#                    2 vCPU (e.g. 0,2) (x3)
#              BM-A  realtime raw I420 vs x264, L/H, 2 s + 10 s, fdatasync included (x3);
#                    offline codec characterisation (tools/offline_codec_bench.sh)
#              BM-E  30 min soak M4 file H, D = 180 s (54,000 ticks, 9 internal rotations)
#              BM-F  verify_run.py on every run + tools/make_report.py
#   stretch  must + SMT-contiguous cpusets (0-3, 0-1), x264 threads 0/4
#
# Every real-time run: warm-up excluded (5 s) + 60 s measured, independent process per
# repeat.  A 1 Hz sampler reads /proc/<pid>/{stat,status,fd,io} and /proc/meminfo;
# pidstat -t -u -r -d -w 1 runs alongside when available.  CPU = d(utime+stime)/CLK_TCK/
# d(wall) ("cores used", 1 logical CPU = 1.0); core_ms_per_frame = 1000 x CPU s / frames.
#
# Output in DIR: bench_manifest.json, runs.csv, samples.csv, events.csv, quality.csv,
# runs/<id>/ (recordings; raw .yuv deleted right after measurement), logs/.
# Never sudo; never writes outside DIR except the final report.

set -uo pipefail
shopt -s nullglob

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd -P)"
SV_BUILD_ROOT="${SV_BUILD_ROOT:-${HOME}/build/sv-recorder}"
SV_DATA_ROOT="${SV_DATA_ROOT:-${HOME}/sv-data}"
RECORDER="${SV_RECORDER_BIN:-${SV_BUILD_ROOT}/release/sv_recorder}"
SAMPLES="${SV_DATA_ROOT}/samples"
MAKE_REPORT="${REPO_ROOT}/tools/make_report.py"
export PYTHONDONTWRITEBYTECODE=1

PROFILE="must"
OUT=""
REPORT="${REPO_ROOT}/docs/reports/perf_report.md"
E2E_EVENTS=""
RUN_OFFLINE=1
DRY_RUN=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --profile) PROFILE="$2"; shift ;;
        --out) OUT="$2"; shift ;;
        --report) REPORT="$2"; shift ;;
        --e2e-events) E2E_EVENTS="$2"; shift ;;
        --no-offline) RUN_OFFLINE=0 ;;
        --dry-run) DRY_RUN=1 ;;
        -h | --help) sed -n '2,32p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
case "${PROFILE}" in quick | must | stretch) ;; *) echo "--profile quick|must|stretch" >&2; exit 2 ;; esac
OUT="${OUT:-${SV_DATA_ROOT}/bench/$(date -u +%Y%m%dT%H%M%SZ)-${PROFILE}}"

if [[ "${PROFILE}" == "quick" ]]; then
    WARMUP_S=2; MEASURE_S=10; REPS=1; REST_S=2
else
    WARMUP_S=5; MEASURE_S=60; REPS=3; REST_S=10
fi
SEGMENT_S=10

mkdir -p "${OUT}/runs" "${OUT}/logs" "${OUT}/.bench" || exit 2
RUNS_CSV="${OUT}/runs.csv"
SAMPLES_CSV="${OUT}/samples.csv"
EVENTS_CSV="${OUT}/events.csv"
MANIFEST="${OUT}/bench_manifest.json"
PLAN="${OUT}/.bench/plan.tsv"
SAMPLER="${OUT}/.bench/sampler.py"
: >"${PLAN}"

log() { printf '[bench %s] %s\n' "$(date -u +%H:%M:%S)" "$*" >&2; }
die() { echo "BLOCKED: $*" >&2; exit 2; }

declare -a OWNED=()
cleanup() {
    local pid
    for pid in "${OWNED[@]}"; do
        kill -TERM "${pid}" 2>/dev/null || true
    done
    for pid in "${OWNED[@]}"; do
        wait "${pid}" 2>/dev/null || true
    done
}
trap cleanup EXIT
trap 'log "interrupted"; exit 130' INT TERM

# ---------------------------------------------------------------------------
# Preflight
# ---------------------------------------------------------------------------
[[ -x "${RECORDER}" ]] || die "recorder binary ${RECORDER} missing (bash tools/smoke_test.sh --prepare)"
command -v python3 >/dev/null || die "python3 missing"
[[ -f "${SAMPLES}/H/channel_0.mp4" ]] || die "samples missing in ${SAMPLES} (bash tools/gen_samples.sh)"
fstype="$(findmnt -n -o FSTYPE -T "${OUT}" 2>/dev/null | head -n1)"
case "${fstype}" in 9p | v9fs | drvfs | fuse.drvfs) die "OUT is on ${fstype}; benchmarks must write to WSL ext4" ;; esac
HAVE_PIDSTAT=0; command -v pidstat >/dev/null && HAVE_PIDSTAT=1
HAVE_STRESS=0; command -v stress-ng >/dev/null && HAVE_STRESS=1

python3 "${MAKE_REPORT}" header runs >"${OUT}/.bench/runs.header"
[[ -s "${RUNS_CSV}" ]] || cp "${OUT}/.bench/runs.header" "${RUNS_CSV}"
[[ -s "${SAMPLES_CSV}" ]] || python3 "${MAKE_REPORT}" header samples >"${SAMPLES_CSV}"
[[ -s "${EVENTS_CSV}" ]] || python3 "${MAKE_REPORT}" header events >"${EVENTS_CSV}"

# Distinct guest cores from `lscpu -p=CPU,CORE` (first logical CPU of each core).
distinct_cores() {
    local n="$1"
    lscpu -p=CPU,CORE 2>/dev/null | awk -F, -v n="${n}" '
        /^#/ { next }
        !($2 in seen) { seen[$2] = 1; out = out (k ? "," : "") $1; k++; if (k == n) { print out; exit } }'
}
CPUSET4="$(distinct_cores 4)"
CPUSET2="$(distinct_cores 2)"
[[ -n "${CPUSET4}" && -n "${CPUSET2}" ]] || die "cannot derive distinct-core cpusets from lscpu"

cat >"${SAMPLER}" <<'PY'
"""1 Hz /proc sampler: python3 sampler.py PID RUN_ID OUT_CSV (absolute schedule, monotonic)."""
import os, sys, time
pid, run_id, out = int(sys.argv[1]), sys.argv[2], sys.argv[3]
tck = os.sysconf("SC_CLK_TCK")
def kv(path):
    d = {}
    try:
        for line in open(path):
            k, _, v = line.partition(":")
            d[k.strip()] = v.split()[0] if v.split() else ""
    except OSError:
        pass
    return d
t0 = time.monotonic()
prev = None
with open(out, "w") as fh:
    i = 0
    while True:
        try:
            stat = open(f"/proc/{pid}/stat").read()
        except OSError:
            break
        fields = stat.rsplit(")", 1)[1].split()
        if fields[0] == "Z":
            break
        ut, st = int(fields[11]), int(fields[12])
        now = time.monotonic() - t0
        status, io, mem = kv(f"/proc/{pid}/status"), kv(f"/proc/{pid}/io"), kv("/proc/meminfo")
        try:
            fds = len(os.listdir(f"/proc/{pid}/fd"))
        except OSError:
            fds = ""
        cores = ""
        if prev is not None and now > prev[0]:
            cores = f"{(ut + st - prev[1]) / tck / (now - prev[0]):.3f}"
        prev = (now, ut + st)
        fh.write(",".join(map(str, [run_id, f"{now:.3f}", ut, st, cores, status.get("VmRSS", ""),
                                    status.get("Threads", ""), fds, io.get("read_bytes", ""),
                                    io.get("write_bytes", ""), mem.get("Dirty", ""), mem.get("Writeback", ""),
                                    status.get("voluntary_ctxt_switches", ""),
                                    status.get("nonvoluntary_ctxt_switches", "")])) + "\n")
        fh.flush()
        i += 1
        delay = t0 + i - time.monotonic()
        if delay > 0:
            time.sleep(delay)
PY

# ---------------------------------------------------------------------------
# One measured run
# ---------------------------------------------------------------------------
# bench_run ID BM CONDITION CONTENT SOURCE CHANNELS FPS REPEAT ORDER CPUSET CODEC WARMUP MEASURE SEG [-- extra args]
bench_run() {
    local id="$1" bm="$2" cond="$3" content="$4" source="$5" ch="$6" fps="$7" rep="$8" order="$9"
    local cpuset="${10}" codec="${11}" warmup="${12}" measure="${13}" seg="${14}"
    shift 14
    [[ "${1:-}" == "--" ]] && shift
    local extra=("$@") stress=0 a
    for a in "${extra[@]}"; do [[ "${a}" == "__stress__" ]] && stress=1; done
    local clean=()
    for a in "${extra[@]}"; do [[ "${a}" != "__stress__" ]] && clean+=("${a}"); done
    local max_sets=$(((warmup + measure) * fps))
    local dir="${OUT}/runs/${id}"
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "${id}" "${bm}" "${cond}" "${content}" "${source}" "${ch}" "${fps}" \
        "${cpuset}" "${codec}" >>"${PLAN}"
    if ((DRY_RUN)); then
        log "[dry-run] ${id}: ${bm}/${cond} ${content} ${source} ${ch}x${fps} cpuset=${cpuset:-all} codec=${codec} ${clean[*]}"
        return 0
    fi
    rm -rf "${dir}"
    mkdir -p "${dir}"
    local inputs=() c
    case "${source}" in
        file | preloaded)
            for ((c = 0; c < ch; c++)); do inputs+=(--input "${SAMPLES}/${content}/channel_${c}.mp4"); done
            inputs+=(--loop)
            ;;
        synthetic) ;;
    esac
    local cmd=("${RECORDER}" --no-network --out "${dir}" --max-sets "${max_sets}" --segment-sec "${seg}"
        --channels "${ch}" --fps "${fps}" --source-mode "${source}" --codec "${codec}" "${inputs[@]}" "${clean[@]}")
    [[ -n "${cpuset}" ]] && cmd=(taskset -c "${cpuset}" "${cmd[@]}")

    local spid=""
    if ((stress)); then
        if ((HAVE_STRESS)); then
            stress-ng --cpu 8 --timeout "$((warmup + measure + 30))s" --quiet >"${OUT}/logs/${id}.stress.log" 2>&1 &
            spid=$!
            OWNED+=("${spid}")
        else
            log "${id}: stress-ng missing; run marked INVALID"
        fi
    fi
    log "${id}: ${cmd[*]}"
    local t0 t_end rc pid
    # monotonic seconds: the WSL2 wall clock was observed to jump by ~13 s and back
    t0="$(cut -d" " -f1 /proc/uptime)"
    "${cmd[@]}" >"${OUT}/logs/${id}.log" 2>&1 &
    pid=$!
    OWNED+=("${pid}")
    python3 "${SAMPLER}" "${pid}" "${id}" "${OUT}/.bench/${id}.samples" &
    local sampler_pid=$!
    local pidstat_pid=""
    if ((HAVE_PIDSTAT)); then
        pidstat -p "${pid}" -t -u -r -d -w 1 >"${OUT}/logs/${id}.pidstat" 2>&1 &
        pidstat_pid=$!
    fi
    wait "${pid}"
    rc=$?
    t_end="$(cut -d" " -f1 /proc/uptime)"
    local sync_s=0
    if [[ "${codec}" == "raw" ]]; then
        local s0
        s0="$(cut -d" " -f1 /proc/uptime)"
        sync -f "${dir}" 2>/dev/null || sync
        sync_s="$(awk -v a="${s0}" -v b="$(cut -d" " -f1 /proc/uptime)" 'BEGIN { printf "%.3f", b - a }')"
    fi
    wait "${sampler_pid}" 2>/dev/null
    [[ -n "${pidstat_pid}" ]] && { kill -INT "${pidstat_pid}" 2>/dev/null; wait "${pidstat_pid}" 2>/dev/null; }
    [[ -n "${spid}" ]] && { kill -TERM "${spid}" 2>/dev/null; wait "${spid}" 2>/dev/null; }
    cat "${OUT}/.bench/${id}.samples" >>"${SAMPLES_CSV}" 2>/dev/null

    local vjson="${OUT}/runs/${id}.verify.json" run_dir
    run_dir="$(find "${dir}" -mindepth 1 -maxdepth 1 -type d -name 'run_*' | sort | tail -n1)"
    if [[ "${codec}" != "null" && -n "${run_dir}" ]]; then
        local vargs=(--segment-sec "${seg}")
        [[ "${codec}" == "raw" ]] && vargs+=(--raw-mode)
        [[ "${source}" != "synthetic" && -f "${SAMPLES}/${content}/ground_truth.csv" ]] &&
            vargs+=(--ground-truth "${SAMPLES}/${content}/ground_truth.csv" --gt-wrap)
        python3 "${REPO_ROOT}/tools/verify_run.py" "${run_dir}" --json-out "${vjson}" "${vargs[@]}" \
            >"${OUT}/logs/${id}.verify.log" 2>&1
    fi
    local notes="rc=${rc}"
    ((stress && !HAVE_STRESS)) && notes+=";stress-ng-missing"
    python3 "${MAKE_REPORT}" summarize-run --run-dir "${run_dir:-${dir}}" --samples "${OUT}/.bench/${id}.samples" \
        --verify-json "${vjson}" --meta run_id="${id}" bm="${bm}" condition="${cond}" content="${content}" \
        source="${source}" codec="${codec}" channels="${ch}" fps="${fps}" repeat="${rep}" order="${order}" \
        cpuset="${cpuset:-all}" warmup_s="${warmup}" measure_s="${measure}" t_start="${t0}" t_end="${t_end}" \
        sync_s="${sync_s}" rc="${rc}" notes="${notes}" \
        "extra=${clean[*]}" >>"${RUNS_CSV}" 2>>"${OUT}/logs/${id}.summary.log"
    printf '%s,%s,run_end,%s,%s\n' "${id}" "$(awk -v a="${t0}" -v b="${t_end}" 'BEGIN{printf "%.3f", b - a}')" \
        "rc=${rc}" "${codec}" >>"${EVENTS_CSV}"
    if [[ "${codec}" == "raw" ]]; then
        find "${dir}" -name '*.yuv' -type f -delete
    fi
    OWNED=()
    if ((REST_S > 0)); then
        sleep "${REST_S}"   # inter-run rest (thermal/page-cache settling), part of the method
    fi
}

# ---------------------------------------------------------------------------
# Experiment blocks
# ---------------------------------------------------------------------------
M_SPECS=("M1 3 20" "M2 3 30" "M3 4 20" "M4 4 30")

bm_b() {
    local spec m ch fps rep order a b
    for spec in "${M_SPECS[@]}"; do
        read -r m ch fps <<<"${spec}"
        [[ "${PROFILE}" == "quick" && "${m}" != "M4" ]] && continue
        for ((rep = 1; rep <= REPS; rep++)); do
            if ((rep % 2 == 1)); then a="file"; b="preloaded"; order="AB"; else a="preloaded"; b="file"; order="BA"; fi
            bench_run "B-${m}-${a}-H-r${rep}" BM-B "${m}" H "${a}" "${ch}" "${fps}" "${rep}" "${order}:1" "" x264 \
                "${WARMUP_S}" "${MEASURE_S}" "${SEGMENT_S}"
            bench_run "B-${m}-${b}-H-r${rep}" BM-B "${m}" H "${b}" "${ch}" "${fps}" "${rep}" "${order}:2" "" x264 \
                "${WARMUP_S}" "${MEASURE_S}" "${SEGMENT_S}"
        done
    done
}

# BM-C / BM-D variants vs the M4 file H control (reused from BM-B); variants rotate
# forward / backward / forward across repeats (AB-BA-AB spirit for many arms).
bm_cd() {
    local variants=(
        "C-x264t2|BM-C|x264_threads=2||--x264-threads 2"
        "C-cv1|BM-C|opencv_threads=1||--opencv-threads 1"
        "C-stress|BM-C|stress-ng_cpu8||__stress__"
        "D-vcpu4|BM-D|taskset_${CPUSET4//,/_}|${CPUSET4}|"
        "D-vcpu2|BM-D|taskset_${CPUSET2//,/_}|${CPUSET2}|"
    )
    if [[ "${PROFILE}" == "stretch" ]]; then
        variants+=("D-smt4|BM-D|taskset_0-3|0-3|" "D-smt2|BM-D|taskset_0-1|0-1|"
            "C-x264t0|BM-C|x264_threads=0||--x264-threads 0" "C-x264t4|BM-C|x264_threads=4||--x264-threads 4")
    fi
    [[ "${PROFILE}" == "quick" ]] && variants=("${variants[0]}" "${variants[4]}")
    local rep i n=${#variants[@]} idx name bm cond cpuset args extra
    for ((rep = 1; rep <= REPS; rep++)); do
        for ((i = 0; i < n; i++)); do
            if ((rep % 2 == 1)); then idx=${i}; else idx=$((n - 1 - i)); fi
            IFS='|' read -r name bm cond cpuset args <<<"${variants[${idx}]}"
            read -r -a extra <<<"${args}"
            bench_run "${name}-r${rep}" "${bm}" "${cond}" H file 4 30 "${rep}" "$((rep % 2 == 1 ? 1 : 2)):${i}" \
                "${cpuset}" x264 "${WARMUP_S}" "${MEASURE_S}" "${SEGMENT_S}" -- "${extra[@]}"
        done
    done
    # queue depth 1 / 8 (3 is the baseline); single repeat each in must, 3 in stretch
    if [[ "${PROFILE}" != "quick" ]]; then
        local qreps=1 q
        [[ "${PROFILE}" == "stretch" ]] && qreps=3
        for ((rep = 1; rep <= qreps; rep++)); do
            for q in 1 8; do
                bench_run "C-queue${q}-r${rep}" BM-C "queue_depth=${q}" H file 4 30 "${rep}" "1:0" "" x264 \
                    "${WARMUP_S}" "${MEASURE_S}" "${SEGMENT_S}" -- --queue-depth "${q}"
            done
        done
    fi
}

bm_a_realtime() {
    local avail_kb content rep codec order
    avail_kb="$(df -Pk "${OUT}" | awk 'NR==2 {print $4}')"
    if ((avail_kb < 6 * 1024 * 1024)); then
        log "BM-A realtime skipped: < 6 GiB free for raw I420 (VHDX growth guard)"
        printf '%s,0,skip,BM-A-rt,insufficient_space\n' "BM-A-rt" >>"${EVENTS_CSV}"
        return 0
    fi
    local contents=(L H)
    [[ "${PROFILE}" == "quick" ]] && contents=(L)
    for content in "${contents[@]}"; do
        for ((rep = 1; rep <= REPS; rep++)); do
            local pair=(raw x264)
            ((rep % 2 == 0)) && pair=(x264 raw)
            order=1
            for codec in "${pair[@]}"; do
                bench_run "A-rt-${content}-${codec}-r${rep}" BM-A-rt "${codec}" "${content}" preloaded 4 30 "${rep}" \
                    "$((rep % 2 == 1 ? 1 : 2)):${order}" "" "${codec}" 2 10 "${SEGMENT_S}"
                order=$((order + 1))
            done
        done
    done
}

bm_e_soak() {
    if [[ "${PROFILE}" == "quick" ]]; then
        bench_run "E-soak-mini" BM-E soak_mini H file 4 30 1 "1:0" "" x264 5 55 10
    else
        bench_run "E-soak-30min" BM-E soak_30min H file 4 30 1 "1:0" "" x264 0 1800 180
    fi
}

bm_a_offline() {
    ((RUN_OFFLINE)) || return 0
    local args=(--out "${OUT}")
    [[ "${PROFILE}" == "quick" ]] && args+=(--quick)
    if ((DRY_RUN)); then
        log "[dry-run] offline_codec_bench.sh ${args[*]}"
        return 0
    fi
    bash "${REPO_ROOT}/tools/offline_codec_bench.sh" "${args[@]}" >"${OUT}/logs/offline_codec_bench.log" 2>&1 ||
        log "offline codec bench failed (logs/offline_codec_bench.log)"
}

write_manifest() {
    local phase="$1"
    python3 - "${MANIFEST}" "${phase}" <<PY
import hashlib, json, os, platform, subprocess, sys, time
path, phase = sys.argv[1], sys.argv[2]
def sh(*cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=20).stdout.strip()
    except Exception:
        return ""
doc = json.load(open(path)) if os.path.exists(path) else {}
if phase == "start":
    rec = "${RECORDER}"
    doc.update({
        "schema": "sv-bench-manifest/1", "profile": "${PROFILE}", "out": "${OUT}",
        "started_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "params": {"warmup_s": ${WARMUP_S}, "measure_s": ${MEASURE_S}, "repeats": ${REPS}, "rest_s": ${REST_S},
                   "segment_s": ${SEGMENT_S}, "cpuset4": "${CPUSET4}", "cpuset2": "${CPUSET2}",
                   "pidstat": ${HAVE_PIDSTAT}, "stress_ng": ${HAVE_STRESS}},
        "host": {"uname": " ".join(platform.uname()), "nproc": os.cpu_count(),
                 "lscpu": sh("lscpu"), "lscpu_topology": sh("lscpu", "-p=CPU,CORE,SOCKET"),
                 "meminfo_total": sh("grep", "MemTotal", "/proc/meminfo"),
                 "ffmpeg": sh("ffmpeg", "-hide_banner", "-version").splitlines()[:1],
                 "wsl": "microsoft" in platform.release().lower()},
        "git": {"commit": sh("git", "-C", "${REPO_ROOT}", "rev-parse", "HEAD") or "nogit",
                "dirty": bool(sh("git", "-C", "${REPO_ROOT}", "status", "--porcelain"))},
        "recorder": {"path": rec, "sha256": hashlib.sha256(open(rec, "rb").read()).hexdigest() if os.path.exists(rec) else None},
        "method": "warm-up excluded; independent process per repeat; AB/BA/AB ordering; /proc sampler 1 Hz",
    })
else:
    doc["finished_at"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    doc["plan"] = [dict(zip(["run_id", "bm", "condition", "content", "source", "channels", "fps", "cpuset", "codec"],
                            line.rstrip("\n").split("\t"))) for line in open("${PLAN}") if line.strip()]
with open(path + ".tmp", "w") as fh:
    json.dump(doc, fh, indent=2)
os.replace(path + ".tmp", path)
PY
}

main() {
    log "profile=${PROFILE} out=${OUT} cpuset4=${CPUSET4} cpuset2=${CPUSET2} warmup=${WARMUP_S}s measure=${MEASURE_S}s reps=${REPS}"
    write_manifest start
    bm_b
    bm_cd
    bm_a_realtime
    bm_a_offline
    bm_e_soak
    if [[ -n "${E2E_EVENTS}" && -f "${E2E_EVENTS}" ]]; then
        tail -n +2 "${E2E_EVENTS}" >>"${EVENTS_CSV}"
    fi
    write_manifest end
    if ((DRY_RUN)); then
        log "dry run: $(wc -l <"${PLAN}") planned runs"
        return 0
    fi
    mkdir -p "$(dirname "${REPORT}")"
    python3 "${MAKE_REPORT}" report --bench-dir "${OUT}" --output "${REPORT}"
}

main
