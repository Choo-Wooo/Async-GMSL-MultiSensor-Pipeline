#!/usr/bin/env bash
# BM-A stage 1: offline codec characterisation with the ffmpeg CLI (no product code).
# See docs/design.md §10 for the benchmark suite.
#
#   bash tools/offline_codec_bench.sh --out DIR [--quick] [--size 1920x1080] [--seconds 10]
#        [--fps 30] [--channels 4] [--contents L,H] [--threads 1] [--repeat 1] [--keep-src]
#
# Per content (L = low entropy testsrc2, H = testsrc2 + fixed-seed temporal noise), each
# channel with its own start phase, fixed I420 (yuv420p) raw input - never a BGR round trip:
#   1. speed      single job (ch0) and 4 concurrent jobs released by one common start
#                 signal (FIFO), x264 vs x265 at 6 Mbit/s/ch, ultrafast, B=0,
#                 lookahead=0, GOP=fps, 8-bit, explicit threads / WPP.  Aggregate fps uses
#                 the longest completion; CPU = sum of children utime+stime.
#   2. bitrate    equal-bitrate validity: measured within +-5 % of target and the two
#                 codecs within 5 % of each other, else "동일 목표, 실측 불일치".
#   3. quality    psnr and ssim filters in SEPARATE runs (shortest=1:repeatlast=0:
#                 stats_file=...), row counts checked against the frame count; global
#                 PSNR-Y from mean MSE-Y plus min / p05 distribution.
#   4. ssim-match x264 CRF 23 SSIM-Y as target, x265 CRF bisection to +-0.002; saving
#                 100*(1-bytes_x265/bytes_x264) only when matched, otherwise the bracketing
#                 points (+PSNR-Y) with match = saturated|non_monotonic|bracket.
#   5. rate ctrl  x264 CRF 23 vs ABR 6M vs ABR 6M + VBV (maxrate 6M, bufsize 12M): CV of
#                 1 s window sizes, peak 1 s / 10 s bitrate, IDR peak bytes.
#
# Output (appended, header written once): DIR/runs.csv, DIR/quality.csv; work files under
# DIR/offline/.  Schemas are shared with tools/bench_suite.sh and tools/make_report.py.
# Raw sources are deleted per content unless --keep-src (10 s 1080p30 4ch = 3.73 GB).

set -uo pipefail

OUT=""
WIDTH=1920
HEIGHT=1080
SECONDS_LEN=10
FPS=30
CHANNELS=4
CONTENTS="L,H"
THREADS=1
REPEAT=1
KEEP_SRC=0
TARGET_KBPS=6000
SSIM_TOL=0.002

usage() { sed -n '2,30p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --out) OUT="$2"; shift ;;
        --quick) WIDTH=640; HEIGHT=360; SECONDS_LEN=4 ;;
        --size) WIDTH="${2%x*}"; HEIGHT="${2#*x}"; shift ;;
        --seconds) SECONDS_LEN="$2"; shift ;;
        --fps) FPS="$2"; shift ;;
        --channels) CHANNELS="$2"; shift ;;
        --contents) CONTENTS="$2"; shift ;;
        --threads) THREADS="$2"; shift ;;
        --repeat) REPEAT="$2"; shift ;;
        --keep-src) KEEP_SRC=1 ;;
        -h | --help) usage; exit 0 ;;
        *) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done
[[ -n "${OUT}" ]] || { echo "--out DIR is required" >&2; exit 2; }

for tool in ffmpeg ffprobe python3; do
    command -v "${tool}" >/dev/null 2>&1 || { echo "BLOCKED: ${tool} not installed" >&2; exit 2; }
done
ENCODERS="$(ffmpeg -hide_banner -encoders 2>/dev/null)"   # captured: grep -q + pipefail would SIGPIPE ffmpeg
for enc in libx264 libx265; do
    grep -q " ${enc} " <<<"${ENCODERS}" || { echo "BLOCKED: ffmpeg lacks ${enc}" >&2; exit 2; }
done

FRAMES=$((SECONDS_LEN * FPS))
WORK="${OUT}/offline"
SRC="${WORK}/src"
ENC="${WORK}/enc"
STATS="${WORK}/stats"
LOGS="${WORK}/logs"
mkdir -p "${SRC}" "${ENC}" "${STATS}" "${LOGS}"
RUNS_CSV="${OUT}/runs.csv"
QUALITY_CSV="${OUT}/quality.csv"
RUNS_HEADER="run_id,bm,condition,content,source,codec,rc,channels,fps,repeat,order,cpuset,threads,target_kbps,warmup_s,measure_s,frames,wall_s,cpu_s,cores_used,core_ms_per_frame,fps_total,written_fps_min,dropped_overload,sync_success_rate,p99_offset_ms,bytes,bitrate_kbps,eff_mb_s,rss_max_kb,verify,valid,notes"
QUALITY_HEADER="bm,content,codec,rc,param,frames,bytes,bitrate_kbps,target_kbps,bitrate_err_pct,ssim_y,psnr_y,psnr_y_min,psnr_y_p05,ssim_rows,psnr_rows,cv_1s,peak_1s_kbps,peak_10s_kbps,idr_peak_bytes,match,notes"
[[ -s "${RUNS_CSV}" ]] || echo "${RUNS_HEADER}" >"${RUNS_CSV}"
[[ -s "${QUALITY_CSV}" ]] || echo "${QUALITY_HEADER}" >"${QUALITY_CSV}"

log() { printf '[bm-a %s] %s\n' "$(date -u +%H:%M:%S)" "$*" >&2; }

frame_bytes=$((WIDTH * HEIGHT * 3 / 2))
need_kb=$((frame_bytes * FRAMES * CHANNELS * 12 / 10 / 1024))
avail_kb="$(df -Pk "${OUT}" | awk 'NR==2 {print $4}')"
if ((avail_kb < need_kb)); then
    echo "BLOCKED: need ~$((need_kb / 1024)) MiB free for raw sources, have $((avail_kb / 1024)) MiB" >&2
    exit 2
fi

# Child timer: runs CMD, writes JSON {start,end,wall,cpu,maxrss_kb,rc} (epoch seconds).
TIMER_PY='
import json, resource, subprocess, sys, time
out, cmd = sys.argv[1], sys.argv[3:]
t0, m0 = time.time(), time.monotonic()
rc = subprocess.call(cmd, stdin=subprocess.DEVNULL)
wall = time.monotonic() - m0
ru = resource.getrusage(resource.RUSAGE_CHILDREN)
json.dump({"start": t0, "end": t0 + wall, "wall": wall, "cpu": ru.ru_utime + ru.ru_stime,
           "maxrss_kb": ru.ru_maxrss, "rc": rc}, open(out, "w"))
sys.exit(rc)
'

timed() {
    local json="$1"
    shift
    python3 -c "${TIMER_PY}" "${json}" -- "$@"
}

gen_source() {
    local content="$1" ch="$2" dst="$3" graph
    local phase=$((ch * 37))
    case "${content}" in
        L) graph="testsrc2=size=${WIDTH}x${HEIGHT}:rate=${FPS}" ;;
        H) graph="testsrc2=size=${WIDTH}x${HEIGHT}:rate=${FPS},noise=alls=60:allf=t+u:all_seed=$((20261212 + ch))" ;;
        *) echo "unknown content ${content}" >&2; return 2 ;;
    esac
    graph+=",trim=start_frame=${phase},setpts=PTS-STARTPTS,format=yuv420p"
    ffmpeg -nostdin -hide_banner -v error -y -f lavfi -i "${graph}" -frames:v "${FRAMES}" \
        -f rawvideo -pix_fmt yuv420p "${dst}"
}

# codec_args CODEC RC PARAM : prints ffmpeg encoder arguments, one per line
codec_args() {
    local codec="$1" rc="$2" param="$3"
    case "${codec}" in
        x264)
            printf '%s\n' -c:v libx264 -preset ultrafast -bf 0 -g "${FPS}" -keyint_min "${FPS}" -sc_threshold 0 \
                -threads "${THREADS}" -x264-params "rc-lookahead=0:sliced-threads=0"
            ;;
        x265)
            printf '%s\n' -c:v libx265 -preset ultrafast \
                -x265-params "bframes=0:rc-lookahead=0:keyint=${FPS}:min-keyint=${FPS}:scenecut=0:pools=${THREADS}:frame-threads=1:wpp=1:log-level=error"
            ;;
    esac
    case "${rc}" in
        crf) printf '%s\n' -crf "${param}" ;;
        abr) printf '%s\n' -b:v "${TARGET_KBPS}k" ;;
        vbv) printf '%s\n' -b:v "${TARGET_KBPS}k" -maxrate "${TARGET_KBPS}k" -bufsize "$((TARGET_KBPS * 2))k" ;;
    esac
    case "${codec}" in
        x264) printf '%s\n' -f h264 ;;
        x265) printf '%s\n' -f hevc ;;
    esac
}

# encode_cmd CODEC RC PARAM SRC DST : fills global ENC_CMD array
encode_cmd() {
    local codec="$1" rc="$2" param="$3" src="$4" dst="$5" args=()
    mapfile -t args < <(codec_args "${codec}" "${rc}" "${param}")
    ENC_CMD=(ffmpeg -nostdin -hide_banner -v error -y -f rawvideo -pix_fmt yuv420p -s "${WIDTH}x${HEIGHT}"
        -framerate "${FPS}" -i "${src}" "${args[@]}" "${dst}")
}

demux_of() { [[ "$1" == *.hevc ]] && echo hevc || echo h264; }

# quality ENC REF TAG -> prints "ssim_y psnr_y psnr_min psnr_p05 ssim_rows psnr_rows"
quality() {
    local enc="$1" ref="$2" tag="$3" fmt
    fmt="$(demux_of "${enc}")"
    local base=(ffmpeg -nostdin -hide_banner -v error -f "${fmt}" -framerate "${FPS}" -i "${enc}"
        -f rawvideo -pix_fmt yuv420p -s "${WIDTH}x${HEIGHT}" -framerate "${FPS}" -i "${ref}")
    (cd "${STATS}" && "${base[@]}" -lavfi "[0:v]format=yuv420p[d];[d][1:v]psnr=stats_file=${tag}.psnr:shortest=1:repeatlast=0" \
        -f null - >"${LOGS}/${tag}.psnr.log" 2>&1)
    (cd "${STATS}" && "${base[@]}" -lavfi "[0:v]format=yuv420p[d];[d][1:v]ssim=stats_file=${tag}.ssim:shortest=1:repeatlast=0" \
        -f null - >"${LOGS}/${tag}.ssim.log" 2>&1)
    python3 - "${STATS}/${tag}.ssim" "${STATS}/${tag}.psnr" <<'PY'
import math, re, sys
def rows(path):
    try:
        return [dict(kv.split(":", 1) for kv in re.findall(r"(\w+:[^\s]+)", line)) for line in open(path) if line.strip()]
    except OSError:
        return []
s, p = rows(sys.argv[1]), rows(sys.argv[2])
ssim_y = sum(float(r["Y"]) for r in s) / len(s) if s else float("nan")
mse = [float(r["mse_y"]) for r in p]
if mse:
    mean = sum(mse) / len(mse)
    psnr = 10 * math.log10(255.0 ** 2 / mean) if mean > 0 else 100.0
    per = sorted(float(r["psnr_y"]) if r["psnr_y"] != "inf" else 100.0 for r in p)
    pmin, p05 = per[0], per[max(0, int(0.05 * (len(per) - 1)))]
else:
    psnr = pmin = p05 = float("nan")
print(f"{ssim_y:.6f} {psnr:.4f} {pmin:.4f} {p05:.4f} {len(s)} {len(p)}")
PY
}

# ratestats ENC -> prints "frames bytes kbps cv_1s peak1s_kbps peak10s_kbps idr_peak"
ratestats() {
    local enc="$1" fmt
    fmt="$(demux_of "${enc}")"
    ffprobe -v error -f "${fmt}" -framerate "${FPS}" -i "${enc}" -show_entries packet=size,flags -of csv=p=0 |
        python3 -c '
import statistics, sys
fps = int(sys.argv[1])
sizes, idr = [], 0
for line in sys.stdin:
    parts = line.strip().split(",")
    if not parts or not parts[0].isdigit():
        continue
    size = int(parts[0]); sizes.append(size)
    if len(parts) > 1 and "K" in parts[1]:
        idr = max(idr, size)
n = len(sizes)
total = sum(sizes)
kbps = total * 8 / (n / fps) / 1000 if n else 0.0
w1 = [sum(sizes[i:i + fps]) for i in range(0, n - fps + 1, fps)] or [total]
cv = statistics.pstdev(w1) / statistics.mean(w1) if len(w1) > 1 and statistics.mean(w1) else 0.0
peak1 = max(sum(sizes[i:i + fps]) for i in range(0, max(1, n - fps + 1))) * 8 / 1000
win10 = min(n, 10 * fps)
peak10 = max(sum(sizes[i:i + win10]) for i in range(0, max(1, n - win10 + 1))) * 8 / (win10 / fps) / 1000 if n else 0
print(f"{n} {total} {kbps:.1f} {cv:.4f} {peak1:.1f} {peak10:.1f} {idr}")
' "${FPS}"
}

# quality_row CONTENT CODEC RC PARAM ENC REF MATCH NOTES -> appends quality.csv, echoes ssim_y
quality_row() {
    local content="$1" codec="$2" rc="$3" param="$4" enc="$5" ref="$6" match="$7" notes="$8"
    local q r tag="${content}_${codec}_${rc}_${param}"
    read -r -a q <<<"$(quality "${enc}" "${ref}" "${tag}")"
    read -r -a r <<<"$(ratestats "${enc}")"
    local target="" err=""
    if [[ "${rc}" != "crf" ]]; then
        target="${TARGET_KBPS}"
        err="$(awk -v m="${r[2]}" -v t="${TARGET_KBPS}" 'BEGIN { printf "%.2f", 100 * (m - t) / t }')"
    fi
    [[ "${q[4]}" == "${FRAMES}" && "${q[5]}" == "${FRAMES}" ]] || notes+=" row_count_mismatch(ssim=${q[4]};psnr=${q[5]};expected=${FRAMES})"
    echo "BM-A-offline,${content},${codec},${rc},${param},${r[0]},${r[1]},${r[2]},${target},${err},${q[0]},${q[1]},${q[2]},${q[3]},${q[4]},${q[5]},${r[3]},${r[4]},${r[5]},${r[6]},${match},${notes}" \
        >>"${QUALITY_CSV}"
    echo "${q[0]} ${q[1]} ${r[1]} ${r[2]}"
}

# runs_row ID CONDITION CONTENT CODEC RC CHANNELS REPEAT FRAMES WALL CPU BYTES RSS VALID NOTES
runs_row() {
    local id="$1" cond="$2" content="$3" codec="$4" rc="$5" ch="$6" rep="$7" frames="$8" wall="$9" cpu="${10}"
    local bytes="${11}" rss="${12}" valid="${13}" notes="${14}"
    # Keep appends compatible with existing runs.csv files, including standalone --size runs.
    notes="size=${WIDTH}x${HEIGHT};${notes}"
    awk -v id="${id}" -v cond="${cond}" -v content="${content}" -v codec="${codec}" -v rc="${rc}" -v ch="${ch}" \
        -v rep="${rep}" -v fps="${FPS}" -v thr="${THREADS}" -v tk="${TARGET_KBPS}" -v frames="${frames}" \
        -v wall="${wall}" -v cpu="${cpu}" -v bytes="${bytes}" -v rss="${rss}" -v valid="${valid}" -v notes="${notes}" \
        -v secs="${SECONDS_LEN}" 'BEGIN {
            cores = (wall > 0) ? cpu / wall : 0; cmpf = (frames > 0) ? 1000 * cpu / frames : 0
            fpst = (wall > 0) ? frames / wall : 0; kbps = (secs > 0 && ch > 0) ? bytes * 8 / secs / ch / 1000 : 0
            printf "%s,BM-A-offline,%s,%s,raw-i420,%s,%s,%d,%s,%d,,,%s,%s,0,%s,%d,%.3f,%.3f,%.3f,%.3f,%.2f,,,,,%d,%.1f,,%d,,%s,%s\n",
                id, cond, content, codec, rc, ch, fps, rep, thr, tk, secs, frames, wall, cpu, cores, cmpf, fpst,
                bytes, kbps, rss, valid, notes }' >>"${RUNS_CSV}"
}

json_field() { python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))[sys.argv[2]])' "$1" "$2"; }

# speed_single CONTENT CODEC REPEAT
speed_single() {
    local content="$1" codec="$2" rep="$3" ext id t
    ext=$([[ "${codec}" == x265 ]] && echo hevc || echo h264)
    id="bma-${content}-${codec}-single-r${rep}"
    encode_cmd "${codec}" abr "${TARGET_KBPS}" "${SRC}/${content}_ch0.yuv" "${ENC}/${id}.${ext}"
    t="${LOGS}/${id}.time.json"
    timed "${t}" "${ENC_CMD[@]}" 2>"${LOGS}/${id}.log"
    local rc=$?
    runs_row "${id}" single "${content}" "${codec}" abr 1 "${rep}" "${FRAMES}" "$(json_field "${t}" wall)" \
        "$(json_field "${t}" cpu)" "$(stat -c %s "${ENC}/${id}.${ext}" 2>/dev/null || echo 0)" \
        "$(json_field "${t}" maxrss_kb)" "$([[ ${rc} == 0 ]] && echo 1 || echo 0)" "ultrafast B=0 lookahead=0"
}

# speed_concurrent CONTENT CODEC REPEAT : N jobs released by one FIFO close
speed_concurrent() {
    local content="$1" codec="$2" rep="$3" ext id go ch pids=() t0
    ext=$([[ "${codec}" == x265 ]] && echo hevc || echo h264)
    id="bma-${content}-${codec}-concurrent${CHANNELS}-r${rep}"
    go="${WORK}/go.${id}"
    rm -f "${go}"
    mkfifo "${go}"
    for ((ch = 0; ch < CHANNELS; ch++)); do
        encode_cmd "${codec}" abr "${TARGET_KBPS}" "${SRC}/${content}_ch${ch}.yuv" "${ENC}/${id}_ch${ch}.${ext}"
        (
            read -r _ <"${go}" || true
            exec python3 -c "${TIMER_PY}" "${LOGS}/${id}_ch${ch}.time.json" -- "${ENC_CMD[@]}"
        ) 2>"${LOGS}/${id}_ch${ch}.log" &
        pids+=($!)
    done
    exec 9>"${go}"
    t0="$(date +%s.%N)"
    exec 9>&-
    local failed=0
    for pid in "${pids[@]}"; do wait "${pid}" || failed=1; done
    rm -f "${go}"
    python3 - "${LOGS}" "${id}" "${CHANNELS}" "${t0}" >"${WORK}/${id}.agg" <<'PY'
import json, sys
logs, rid, n, t0 = sys.argv[1], sys.argv[2], int(sys.argv[3]), float(sys.argv[4])
docs = [json.load(open(f"{logs}/{rid}_ch{c}.time.json")) for c in range(n)]
wall = max(d["end"] for d in docs) - t0
print(f"{wall:.3f} {sum(d['cpu'] for d in docs):.3f} {max(d['maxrss_kb'] for d in docs)}")
PY
    local agg bytes=0 f
    read -r -a agg <"${WORK}/${id}.agg"
    for f in "${ENC}/${id}"_ch*."${ext}"; do bytes=$((bytes + $(stat -c %s "${f}"))); done
    runs_row "${id}" "concurrent${CHANNELS}" "${content}" "${codec}" abr "${CHANNELS}" "${rep}" \
        "$((FRAMES * CHANNELS))" "${agg[0]}" "${agg[1]}" "${bytes}" "${agg[2]}" "$((1 - failed))" \
        "common start; wall=longest completion; cpu=sum"
}

# x265 CRF bisection for SSIM-Y matching against x264 CRF 23
ssim_match() {
    local content="$1" ref="${SRC}/${1}_ch0.yuv" target x264_bytes
    local base_enc="${ENC}/q-${content}-x264-crf23.h264" q
    encode_cmd x264 crf 23 "${ref}" "${base_enc}"
    "${ENC_CMD[@]}" 2>>"${LOGS}/ssim_match.log"
    read -r -a q <<<"$(quality_row "${content}" x264 crf 23 "${base_enc}" "${ref}" reference "x264 CRF 23 = SSIM-Y target")"
    target="${q[0]}"
    x264_bytes="${q[2]}"
    log "${content}: x264 CRF23 SSIM-Y=${target}, bytes=${x264_bytes}; bisecting x265 CRF"

    local -A pts_ssim=() pts_bytes=() pts_psnr=()
    eval_crf() {
        local crf="$1" enc="${ENC}/q-${content}-x265-crf${1}.hevc" r
        encode_cmd x265 crf "${crf}" "${ref}" "${enc}"
        "${ENC_CMD[@]}" 2>>"${LOGS}/ssim_match.log"
        read -r -a r <<<"$(quality_row "${content}" x265 crf "${crf}" "${enc}" "${ref}" probe "bisection point")"
        pts_ssim[${crf}]="${r[0]}"
        pts_psnr[${crf}]="${r[1]}"
        pts_bytes[${crf}]="${r[2]}"
    }
    within() { awk -v a="$1" -v b="$2" -v tol="${SSIM_TOL}" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(d <= tol) }'; }
    above() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a > b) }'; }

    local lo=10 hi=40 mid matched="" status="bracket" i
    eval_crf "${lo}"
    eval_crf "${hi}"
    if ! above "${pts_ssim[${lo}]}" "$(awk -v t="${target}" -v e="${SSIM_TOL}" 'BEGIN{print t - e}')"; then
        status="saturated"
    elif above "${pts_ssim[${hi}]}" "$(awk -v t="${target}" -v e="${SSIM_TOL}" 'BEGIN{print t + e}')"; then
        status="saturated"
    else
        for ((i = 0; i < 8; i++)); do
            mid="$(awk -v a="${lo}" -v b="${hi}" 'BEGIN { printf "%.2f", (a + b) / 2 }')"
            eval_crf "${mid}"
            if within "${pts_ssim[${mid}]}" "${target}"; then
                matched="${mid}"
                status="matched"
                break
            elif above "${pts_ssim[${mid}]}" "${target}"; then
                lo="${mid}"
            else
                hi="${mid}"
            fi
        done
    fi
    # monotonicity over all evaluated points (higher CRF must not raise SSIM-Y beyond tolerance)
    local sorted prev="" mono=1 c
    sorted="$(printf '%s\n' "${!pts_ssim[@]}" | sort -g)"
    for c in ${sorted}; do
        if [[ -n "${prev}" ]] && above "${pts_ssim[${c}]}" "$(awk -v p="${pts_ssim[${prev}]}" -v e="${SSIM_TOL}" 'BEGIN{print p + e}')"; then
            mono=0
        fi
        prev="${c}"
    done
    ((mono)) || status="non_monotonic"
    if [[ "${status}" == "matched" && "${mono}" == 1 ]]; then
        local saving
        saving="$(awk -v b5="${pts_bytes[${matched}]}" -v b4="${x264_bytes}" 'BEGIN { printf "%.2f", 100 * (1 - b5 / b4) }')"
        echo "BM-A-offline,${content},x265,crf-match,${matched},${FRAMES},${pts_bytes[${matched}]},,,,${pts_ssim[${matched}]},${pts_psnr[${matched}]},,,,,,,,,matched,saving_pct=${saving} vs x264 CRF23 (target SSIM-Y ${target})" \
            >>"${QUALITY_CSV}"
    else
        echo "BM-A-offline,${content},x265,crf-match,${lo}..${hi},${FRAMES},,,,,${pts_ssim[${lo}]}..${pts_ssim[${hi}]},${pts_psnr[${lo}]}..${pts_psnr[${hi}]},,,,,,,,,${status},no saving claimed; neighbours CRF ${lo}/${hi} with PSNR-Y (target SSIM-Y ${target})" \
            >>"${QUALITY_CSV}"
    fi
}

equal_bitrate() {
    local content="$1" ref="${SRC}/${1}_ch0.yuv" a b ok diff
    read -r -a a <<<"$(quality_row "${content}" x264 abr 6M "${ENC}/bma-${content}-x264-single-r1.h264" "${ref}" equal_bitrate_probe "")"
    read -r -a b <<<"$(quality_row "${content}" x265 abr 6M "${ENC}/bma-${content}-x265-single-r1.hevc" "${ref}" equal_bitrate_probe "")"
    diff="$(awk -v x="${a[3]}" -v y="${b[3]}" 'BEGIN { m = (x + y) / 2; d = x - y; if (d < 0) d = -d; printf "%.2f", m ? 100 * d / m : 0 }')"
    ok="$(awk -v x="${a[3]}" -v y="${b[3]}" -v t="${TARGET_KBPS}" -v d="${diff}" 'BEGIN {
        ex = x - t; if (ex < 0) ex = -ex; ey = y - t; if (ey < 0) ey = -ey
        print (ex <= 0.05 * t && ey <= 0.05 * t && d <= 5) ? "equal_bitrate_ok" : "동일 목표, 실측 불일치" }')"
    echo "BM-A-offline,${content},x264|x265,abr-pair,6M,${FRAMES},,${a[3]}|${b[3]},${TARGET_KBPS},${diff},${a[0]}|${b[0]},${a[1]}|${b[1]},,,,,,,,,${ok},pairwise bitrate diff ${diff}%" \
        >>"${QUALITY_CSV}"
}

rate_control() {
    local content="$1" ref="${SRC}/${1}_ch0.yuv" rc param enc
    for spec in "crf 23" "abr 6M" "vbv 6M"; do
        read -r rc param <<<"${spec}"
        enc="${ENC}/rc-${content}-x264-${rc}.h264"
        encode_cmd x264 "${rc}" 23 "${ref}" "${enc}"
        "${ENC_CMD[@]}" 2>>"${LOGS}/rate_control.log"
        quality_row "${content}" x264 "${rc}" "${param}" "${enc}" "${ref}" rate_control \
            "fps=${FPS};storage predictability (maxrate/bufsize 6M/12M for vbv)" >/dev/null
    done
}

main() {
    local IFS_SAVE="${IFS}" content ch rep
    IFS=',' read -r -a contents <<<"${CONTENTS}"
    IFS="${IFS_SAVE}"
    log "BM-A offline: ${WIDTH}x${HEIGHT}@${FPS} ${SECONDS_LEN}s x ${CHANNELS}ch, contents=${CONTENTS}, threads=${THREADS}"
    for content in "${contents[@]}"; do
        log "${content}: generating ${CHANNELS} raw I420 channel(s)"
        for ((ch = 0; ch < CHANNELS; ch++)); do
            gen_source "${content}" "${ch}" "${SRC}/${content}_ch${ch}.yuv" || { echo "source generation failed" >&2; exit 1; }
        done
        for ((rep = 1; rep <= REPEAT; rep++)); do
            for codec in x264 x265; do
                log "${content}: speed ${codec} single + concurrent (rep ${rep})"
                speed_single "${content}" "${codec}" "${rep}"
                speed_concurrent "${content}" "${codec}" "${rep}"
            done
        done
        equal_bitrate "${content}"
        ssim_match "${content}"
        rate_control "${content}"
        if ((KEEP_SRC == 0)); then
            rm -f "${SRC}/${content}"_ch*.yuv
        fi
    done
    log "done: ${RUNS_CSV}, ${QUALITY_CSV}"
}

main
