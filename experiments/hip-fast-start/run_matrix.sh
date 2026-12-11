#!/usr/bin/env bash
# Measures HIP start-up for the upstream runtime and the patched runtime in the three kinds of
# start runbench.py knows about, and appends the medians to results.jsonl for make_report.py.
#
#   SDK=<prebuilt ROCm SDK>  STAGE=<install prefix of the patched ROCR + CLR build>  ./run_matrix.sh
#
# Nothing else should use the GPU or the NPU while this runs (about five minutes).
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SDK="${SDK:-$HOME/Development/rocm-ci-sdk}"
STAGE="${STAGE:-$HOME/Development/rocm-fast-start-build/stage}"
OUT="${OUT:-$here/results.jsonl}"
WORK="${WORK:-$(mktemp -d)}"

sdk_libs="$SDK/lib:$SDK/lib/rocm_sysdeps/lib:$SDK/lib/llvm/lib"
new_libs="$STAGE/lib:$sdk_libs"

PATH="$SDK/bin:$PATH" ROCM_PATH="$SDK" HIP_PATH="$SDK" LD_LIBRARY_PATH="$SDK/lib" \
  hipcc -O2 -w -fno-builtin-memcpy "$here/hipbench.cpp" -o "$WORK/hipbench"

evict=(--evict "$SDK/lib" --evict "$STAGE/lib" --evict "$HOME/.cache/comgr" --evict "$HOME/.cache/rocclr")
: > "$OUT"

run() {  # key label libs [extra runbench args...]
  local key="$1" label="$2" libs="$3"; shift 3
  python3 "$here/runbench.py" --libs "$libs" --key "$key" --label "$label" --json "$OUT" "$@" "$WORK/hipbench"
}

# One run of each first, so that the Comgr cache and the blit program cache are populated.
run warmup "warm-up" "$sdk_libs" --runs 1 >/dev/null
run warmup "warm-up" "$new_libs" --runs 1 >/dev/null
: > "$OUT"

for mode in warm idle disk; do
  case "$mode" in
    warm) args=(--runs 15) ;;
    idle) args=(--runs 7 --cold) ;;
    disk) args=(--runs 5 --cold "${evict[@]}") ;;
  esac
  run upstream "upstream" "$sdk_libs" "${args[@]}"
  run patched "patched" "$new_libs" "${args[@]}"
  run patched-noscratch "patched, scratch reserve off" "$new_libs" --env HSA_SCRATCH_SINGLE_LIMIT=0 "${args[@]}"
done
echo "wrote $OUT"
