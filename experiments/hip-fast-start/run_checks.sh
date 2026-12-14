#!/usr/bin/env bash
# Runs the functional checks on one or more variants and prints one line per check.
#
#   run_checks.sh NAME [NAME ...]          NAME: develop, clock, npu, cache or fast (see env.sh)
#   QUICK=1 run_checks.sh ...              leaves out the two long suites
#
# Checks: copy/fill kernels, signal wait accuracy, the NPU tests, NPU fault injection, the blit
# cache tests, and (unless QUICK) the rocrtst functional and negative suites and the HIP memcpy
# and memset tests. Full output goes to $BUILD/checks/NAME/.
#
# rocrtstFunc.Memory_Max_Mem is never run: it takes all the machine's memory through the GPU
# driver, where the kernel's out-of-memory killer cannot see it, and other programs get killed.
# rocrtstFunc.Memory_Available fails whenever another program holds GPU memory.
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "$here/env.sh"
tools="$BUILD/tools"
card="$(ls -d /sys/class/drm/card*/device/mem_info_gtt_used 2>/dev/null | head -1)"
gtt() { [ -n "$card" ] && awk '{printf "%.1f", $1/2^30}' "$card" || echo "?"; }
busy() { cat "$(dirname "$card")/gpu_busy_percent" 2>/dev/null || echo "?"; }
sleep 3   # let a run that has just ended drop out of the busy figure
echo "GPU before: $(gtt) GiB of GPU memory in use, $(busy)% busy (other programs; they affect Memory_Available and timings)"

for name in "$@"; do
  libs="$(variant_libs "$name")"; out="$BUILD/checks/$name"; mkdir -p "$out"
  run() { LD_LIBRARY_PATH="$libs" "$@"; }
  line() { printf '%-8s %-34s %s\n' "$name" "$1" "$2"; }

  line "copy and fill kernels" "$(run "$tools/blittest" 2>&1 | tee "$out/blittest.txt" | tail -1)"
  line "signal wait accuracy" "$(run "$tools/timertest" 2>&1 | tee "$out/timertest.txt" | grep -E 'PASSED|FAILED' | head -1)"

  for t in test_discovery test_error_callback test_memory test_pointer_info; do
    (cd "$BUILD/aie-tests" && run timeout 300 ./$t > "$out/$t.txt" 2>&1)
    line "NPU $t" "$(grep -E '^\[  PASSED  \]|^\[  FAILED  \] [0-9]' "$out/$t.txt" | tr '\n' ' ')"
  done
  # Prints the status of three attempts to create an NPU queue, then the agent counts. A runtime
  # that asks the NPU for its geometry while initializing never gets as far as an attempt.
  fault() { LD_LIBRARY_PATH="$libs" LD_PRELOAD="$tools/failgeo.so" env "$@" "$tools/geotest" > "$out/fault.txt" 2>&1
            r="$(grep -E 'attempt|agents:' "$out/fault.txt" | sed -E 's/queue create attempt ([0-9]): status=(0x[0-9a-f]+).*/\1:\2/; s/agents: /agents /' | tr '\n' ' ')"
            echo "${r:-no queue attempted: $(tail -1 "$out/fault.txt" | cut -c1-70)}"; }
  line "NPU first geometry query fails" "$(fault FAIL_GEOMETRY_COUNT=1)"

  (cd "$BUILD/hip-tests/catch_tests/unit/memory" && run timeout 300 ./MemoryTest1 "Unit_BlitProgramCache*" > "$out/blit-cache.txt" 2>&1)
  line "blit cache tests" "$(grep -E '^All tests passed|^test cases:' "$out/blit-cache.txt" | tr -s ' ' | tail -1)"

  if [ -z "${QUICK:-}" ]; then
    (cd "$BUILD/rocrtst/$GFX" && run timeout 900 ./rocrtst64 \
       --gtest_filter='rocrtst.*:rocrtstFunc.*:rocrtstNeg.*-rocrtstFunc.Memory_Max_Mem' > "$out/rocrtst.txt" 2>&1
     rm -f gpucore.*.gpu)
    failed="$(grep -E '^\[  FAILED  \] rocrtst' "$out/rocrtst.txt" | sed -E 's/ \([0-9]+ ms\)//; s/\[  FAILED  \] //; s/rocrtst(Func|Neg)?\.//' | sort -u | tr '\n' ' ')"
    line "rocrtst functional + negative" "$(grep -E '^\[  PASSED  \]' "$out/rocrtst.txt" | sed 's/\[  PASSED  \] //') of $(grep -E '^\[==========\].*ran' "$out/rocrtst.txt" | grep -o -E '[0-9]+ tests' | head -1)${failed:+; failed: $failed}"
    (cd "$BUILD/hip-tests/catch_tests/unit/memory" && run timeout 900 ./MemoryTest1 "Unit_hipMemcpy*,Unit_hipMemset*" > "$out/hip-memory.txt" 2>&1)
    hfailed="$(grep -B12 -E 'FAILED:' "$out/hip-memory.txt" | grep -E '^Unit_' | sort -u | tr '\n' ' ')"
    line "HIP memcpy and memset tests" "$(grep -E '^test cases:' "$out/hip-memory.txt" | tail -1 | tr -s ' ')${hfailed:+; failed: $hfailed}"
  fi
done
echo "GPU after: $(gtt) GiB of GPU memory in use"
