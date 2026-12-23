#!/usr/bin/env bash
# Records whether GPU profiling times are valid before and after a resume from suspend
# (ROCm/rocm-systems#18330), on the baseline and on the fix proposed in ROCm/rocm-systems#18932.
#
#   suspend_check.sh LABEL            fresh processes: run it after a boot, and again after each
#                                     suspend and resume, with a label such as after-suspend-1
#   suspend_check.sh across-suspend   one process per build that lives through a suspend: start it,
#                                     suspend and wake the machine once, and it finishes by itself,
#                                     then runs the fresh-process checks as "after-suspend"
#   suspend_check.sh window           after a resume: tests how late a process may first read a
#                                     profiling time and still get one from the fix
#
# The builds checked are the variants named in CHECK_VARIANTS (default: develop, and prof-base and
# prof-fix when they are built: the parent commit of the fix and the fix). Each run does a few
# small copies, some barrier packets and two short named tests per build; nothing heavy. Results
# are saved under $BUILD/results-suspend/.
set -uo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "$here/env.sh"
label="${1:-check}"; out="$BUILD/results-suspend"; mkdir -p "$out"
stamp="$(date +%Y%m%d-%H%M%S)"
if [ -z "${CHECK_VARIANTS:-}" ]; then
  CHECK_VARIANTS=develop
  for v in prof-base prof-fix; do [ -e "$(variant_prefix $v)/lib/libhsa-runtime64.so" ] && CHECK_VARIANTS="$CHECK_VARIANTS $v"; done
fi
count() { cat /sys/power/suspend_stats/success 2>/dev/null; }
head_of() { git -C "$(variant_tree "$1")" rev-parse --short=10 HEAD 2>/dev/null; }

# One line per query and build from a profcheck log: how many rounds were ok, zero or misplaced.
tally() {  # LOG
  for q in copy dispatch; do
    printf "%s: %s ok, %s zero, %s misplaced; " "$q" "$(grep -c -E "^  $q +ok" "$1")" \
      "$(grep -c -E "^  $q +ZERO" "$1")" "$(grep -c -E "^  $q +MISPLACED" "$1")"
  done
}

fresh() {  # LABEL
  local label="$1" v log
  echo "suspends since boot: $(count)"
  for v in $CHECK_VARIANTS; do
    log="$out/$stamp-$label-$v.txt"
    {
      echo "label: $label    build: $v ($(head_of $v))    date: $(date '+%Y-%m-%d %H:%M:%S')"
      echo "kernel: $(uname -r)    firmware: $(rpm -q amd-gpu-firmware 2>/dev/null)"
      echo "booted: $(uptime -s)    suspends since boot: $(count)"
      echo "== gpuclock"
      LD_LIBRARY_PATH="$(variant_libs $v)" "$BUILD/tools/gpuclock" 2 5
      echo "== profcheck"
      LD_LIBRARY_PATH="$(variant_libs $v)" "$BUILD/tools/profcheck" --rounds 3
      echo "== tests"
      (cd "$BUILD/rocrtst/$GFX" && LD_LIBRARY_PATH="$(variant_libs $v)" timeout 120 ./rocrtst64 \
         --gtest_filter='rocrtstFunc.MemoryCopyEngine_Profiling:rocrtstFunc.BarrierPkt_TimeStamp'; rm -f gpucore.*.gpu)
    } > "$log" 2>&1
    printf "%-10s %s MemoryCopyEngine_Profiling: %s; kernel clock minus firmware clock: %s\n" "$v" \
      "$(sed -n '/== profcheck/,/== tests/p' "$log" > "$log.tmp"; tally "$log.tmp"; rm -f "$log.tmp")" \
      "$(grep -E '^\[ +(OK|FAILED) +\] rocrtstFunc.MemoryCopyEngine_Profiling' "$log" | head -1 | grep -o -E 'OK|FAILED')" \
      "$(grep -m1 -o -E 'KFD_before - SDMA_start = -?[0-9]+ ticks' "$log" | grep -o -E '\-?[0-9]+ ticks')"
  done
  echo "saved: $out/$stamp-$label-*.txt"
}

case "$label" in
  across-suspend)
    pids=()
    for v in $CHECK_VARIANTS; do
      LD_LIBRARY_PATH="$(variant_libs $v)" "$BUILD/tools/profcheck" --rounds 3 --across-suspend \
        > "$out/$stamp-across-suspend-$v.txt" 2>&1 &
      pids+=($!)
    done
    sleep 6
    echo "suspends since boot: $(count). The test processes have run their first phase and are waiting."
    echo "Now suspend the machine, leave it asleep for at least a minute, and wake it. Do not close this terminal."
    wait "${pids[@]}"
    echo "resumed: suspends since boot $(count)"
    for v in $CHECK_VARIANTS; do
      log="$out/$stamp-across-suspend-$v.txt"
      sed -n '/^phase 0/,/^waiting/p' "$log" > "$log.a"; sed -n '/^resumed/,$p' "$log" > "$log.b"
      printf "%-10s before the suspend  %s\n" "$v" "$(tally "$log.a")"
      printf "%-10s after the resume    %s\n" "$v" "$(tally "$log.b")"
      rm -f "$log.a" "$log.b"
    done
    echo "-- fresh processes after the resume"
    fresh after-suspend
    ;;
  window)
    v="${WINDOW_VARIANT:-prof-fix}"; log="$out/$stamp-window-$v"
    LD_LIBRARY_PATH="$(variant_libs $v)" "$BUILD/tools/profcheck" --rounds 1 > "$log-probe.txt" 2>&1
    lag="$(grep -m1 -o -E 'lag -?[0-9]+' "$log-probe.txt" | grep -o -E '\-?[0-9]+')"
    echo "suspends since boot: $(count); the firmware clock lags the kernel's by ${lag:-?} s"
    if [ -z "$lag" ] || [ "$lag" -lt 20 ]; then echo "no lag to test: the machine has not suspended since boot"; exit 0; fi
    if [ "$lag" -gt 1200 ]; then
      echo "the lag is the up-time at the last resume, and the test has to wait longer than it:"
      echo "too long here. Reboot, suspend within a few minutes of the boot, wake, and run this again."
      exit 0
    fi
    early=$((lag / 4)); mid=$((lag * 6 / 10)); late=$((lag + lag / 10))
    echo "starting three processes that first read a profiling time $early, $mid and $late s after start-up; takes $late s"
    for idle in $early $mid $late; do
      LD_LIBRARY_PATH="$(variant_libs $v)" "$BUILD/tools/profcheck" --rounds 2 --idle "$idle" > "$log-idle$idle.txt" 2>&1 &
    done
    wait
    for idle in $early $mid $late; do printf "first read after %5s s (lag %s s)  %s\n" "$idle" "$lag" "$(tally "$log-idle$idle.txt")"; done
    echo "saved: $log-*.txt"
    ;;
  *) fresh "$label" ;;
esac
