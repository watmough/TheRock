#!/usr/bin/env bash
# Records whether GPU profiling times are valid, to settle whether a resume from suspend breaks
# them (see upstream/note-profiling-after-suspend.md).
#
#   suspend_check.sh LABEL        for example: suspend_check.sh after-boot
#
# Run it once after a reboot and before the machine has suspended, then suspend and wake the
# machine once and run it again with another label. It runs two short named tests and one copy;
# nothing heavy. Each run is saved under $BUILD/results-suspend/.
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "$here/env.sh"
label="${1:-check}"; out="$BUILD/results-suspend"; mkdir -p "$out"
log="$out/$(date +%Y%m%d-%H%M%S)-$label.txt"
libs="$(variant_libs develop)"
{
  echo "label: $label    date: $(date '+%Y-%m-%d %H:%M:%S')"
  echo "kernel: $(uname -r)    firmware: $(rpm -q amd-gpu-firmware 2>/dev/null)"
  echo "booted: $(uptime -s)    suspends since boot: $(cat /sys/power/suspend_stats/success 2>/dev/null)"
  echo "== gpuclock"
  LD_LIBRARY_PATH="$libs" "$BUILD/tools/gpuclock" 2 5
  echo "== tests"
  (cd "$BUILD/rocrtst/$GFX" && LD_LIBRARY_PATH="$libs" timeout 120 ./rocrtst64 \
     --gtest_filter='rocrtstFunc.MemoryCopyEngine_Profiling:rocrtstFunc.BarrierPkt_TimeStamp'; rm -f gpucore.*.gpu)
} > "$log" 2>&1
echo "suspends since boot: $(cat /sys/power/suspend_stats/success 2>/dev/null)"
echo "kernel clock minus firmware clock: $(grep -m1 -o -E 'KFD_before - SDMA_start = -?[0-9]+ ticks' "$log" | grep -o -E '\-?[0-9]+ ticks')  (about 0 means the two agree)"
echo "copy time returned: $(grep -m1 -o -E 'get_async_copy_time: status [0-9]+ start=[0-9]+ end=[0-9]+' "$log" | sed 's/.*status [0-9]* //')"
echo "MemoryCopyEngine_Profiling: $(grep -E '^\[ +(OK|FAILED) +\] rocrtstFunc.MemoryCopyEngine_Profiling' "$log" | head -1 | grep -o -E 'OK|FAILED')"
echo "saved: $log"
