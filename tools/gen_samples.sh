#!/usr/bin/env bash
# Generate the barcode-stamped L/H sample videos, ground-truth tables and sensor
# CSV fixtures (INTEGRATED_DESIGN.md §6.2-3, §7.1-2, docs/CONTRACTS.md barcode).
#
# Usage: bash tools/gen_samples.sh [--out DIR] [--quick] [extra gen_barcode_samples.py args]
#
#   --out DIR   output directory (default: ${SV_DATA_ROOT:-$HOME/sv-data}/samples)
#   --quick     small, fast set: 320x240, 2 s, both contents and formats
#
# Every other argument is passed to tools/gen_barcode_samples.py (e.g.
# --width 1280 --height 720 --duration 5 --channels 3 --fps 30000/1001).
# The script never calls sudo; it needs python3 (>= 3.9) and ffmpeg on PATH
# (or PYTHON / FFMPEG environment variables). Generated videos are decoded
# again and compared to ground_truth.csv, then checksums are verified.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="${SV_DATA_ROOT:-${HOME}/sv-data}/samples"
EXTRA_ARGS=()

while [ "$#" -gt 0 ]; do
  case "$1" in
    --out)
      [ "$#" -ge 2 ] || { echo "error: --out needs a directory" >&2; exit 2; }
      OUT_DIR="$2"
      shift 2
      ;;
    --out=*)
      OUT_DIR="${1#--out=}"
      shift
      ;;
    --quick)
      EXTRA_ARGS+=(--width 320 --height 240 --duration 2 --sensor-seconds 10)
      shift
      ;;
    -h|--help)
      sed -n '2,16p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
      exit 0
      ;;
    *)
      EXTRA_ARGS+=("$1")
      shift
      ;;
  esac
done

find_python() {
  local cand
  for cand in "${PYTHON:-}" python3 python; do
    [ -n "${cand}" ] || continue
    if command -v "${cand}" >/dev/null 2>&1 \
      && "${cand}" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 9) else 1)' >/dev/null 2>&1; then
      printf '%s\n' "${cand}"
      return 0
    fi
  done
  return 1
}

PY="$(find_python)" || { echo "error: python3 >= 3.9 not found (set PYTHON)" >&2; exit 2; }
if [ -z "${FFMPEG:-}" ] && ! command -v ffmpeg >/dev/null 2>&1; then
  echo "error: ffmpeg not found on PATH (set FFMPEG)" >&2
  exit 2
fi

mkdir -p "${OUT_DIR}"
echo "[gen_samples] output: ${OUT_DIR}"
"${PY}" "${SCRIPT_DIR}/gen_barcode_samples.py" --out "${OUT_DIR}" --verify "${EXTRA_ARGS[@]+"${EXTRA_ARGS[@]}"}"

if command -v sha256sum >/dev/null 2>&1; then
  (cd "${OUT_DIR}" && sha256sum --quiet -c checksums.sha256)
  echo "[gen_samples] checksums verified"
else
  echo "[gen_samples] sha256sum not available; skipped checksum verification" >&2
fi
echo "[gen_samples] done"
