# Pull request 1 — ROCm/rocm-systems, base `develop`

**Branch:** `users/watmough/rocr-fast-clock-lazy-calibration` (one commit)

**Title:** perf(rocr): calibrate fast_clock on first use instead of at library load

Replace `#NNN` with the number of issue 1 before opening.

---

## Motivation

`fast_clock`'s static initializer calibrates the TSC by spinning for ten 1 ms windows. Every
process that loads libhsa-runtime64 pays those 10 ms before reaching `main()`, whether or not it
ever uses the clock. On a machine where a minimal HIP program takes about 75 ms in total, that is
a noticeable share of start-up.

## Technical Details

- The tick period is now measured by the first caller that needs it (`fast_clock::tick_period_ps()`),
  under a mutex, so that a thread arriving meanwhile waits for the result rather than measuring
  again. Later calls are one relaxed atomic load.
- The measurement takes one interval of 1 ms. It is accepted only if the brackets around the two
  fast clock readings are together no wider than 0.1% of the interval and the interval spans at
  least 1000 ticks; otherwise it is repeated over twice the interval. Each reading is the best of
  five (narrowest bracket of accurate-clock reads around it).
- The static initializer (`fast_clock::init`) and the separate `freq` variable are removed;
  `raw_freq()` derives the frequency from the period.
- The measurement is made in one go, not from library load to first use: that span can include a
  system suspend, during which `CLOCK_MONOTONIC_RAW` stops and a nonstop TSC does not.

- On targets other than x86-64, where `raw_now()` already counts nanoseconds, the period is a
  constant and nothing is measured. `calibrate()` is cold and out of line, because `now()` is
  inlined into the signal wait loops.

Behavior change: the 10 ms before `main()` become about 1 ms of measurement in the first thread
that reads the clock. Every signal wait reads the clock on entry, and so does the async events
thread that `hsa_init()` starts. In a process that initializes the runtime, the measurement
therefore runs on that thread right after `hsa_init()`, in parallel with the caller. A signal
wait made within about 1 ms of `hsa_init()` returning waits for it to finish; later waits are
unaffected, and a HIP process does not see it, because creating a queue takes longer than the
measurement. A process that loads the library without initializing the runtime measures nothing.

Files: `projects/rocr-runtime/runtime/hsa-runtime/core/util/timer.cpp`, `timer.h` (+109 −58).

## Issue Tracking

Fixes #NNN

## Test Plan

Ryzen AI Max+ 395 (Radeon 8060S, gfx1151), Fedora 42, kernel 6.19. `develop` at 5c7464188b
against the same commit plus this change; ROCR built RelWithDebInfo both times.

1. Start-up: a program that only loads the library, and a minimal HIP program, runs interleaved.
2. Wait accuracy: `hsa_signal_wait_scacquire` with timeouts from 0.2 ms to 1 s, active and
   blocked, measured against `steady_clock`, 12 runs per build; and the first use of the clock
   made by eight threads at once.
3. rocrtst `rocrtstFunc.Signal_*` (22 tests, including the timeout tests such as
   `Signal_Yielding_Poll_Nap_Honors_Timeout`).
4. rocrtst functional and negative suites (`rocrtst.*:rocrtstFunc.*:rocrtstNeg.*`), without
   `rocrtstFunc.Memory_Max_Mem`, which I left out because the machine was shared.

No test is added: the existing signal timeout tests already cover what the calibration is for,
and I did not find a robust way to assert "no work at library load" in a unit test.

## Test Result

| | `develop` | this change |
|---|---:|---:|
| Load-only program, exec to exit (median of 60) | 11.1 ms | 1.1 ms |
| Minimal HIP program, time before `main()` (median of 30) | 15.3 ms | 5.3 ms |
| Minimal HIP program, wall time (median of 30) | 75.9 ms | 70.4 ms |
| Active wait, largest overrun at 0.2 / 1 / 5 / 50 ms | 0.83 / 0.15 / 0.02 / 0.005 % | 0.72 / 0.10 / 0.03 / 0.005 % |
| Earliest return of any wait | 0.001 % early | 0.001 % early |
| First use by 8 threads, 20 ms blocked wait | 20.26–22.21 ms | 20.25–22.34 ms |
| First `hsa_signal_wait_scacquire`, right after `hsa_init()` (median / max of 25) | 1.6 / 2.1 µs | 320 / 706 µs |
| Same, 5 ms after `hsa_init()` | 1.8 / 2.3 µs | 1.8 / 2.6 µs |
| Same, after `hsa_queue_create()` | 2.2 / 3.0 µs | 2.4 / 3.2 µs |
| Initialize, wait once, shut down: wall / CPU time (median of 30) | 35.8 / 30.7 ms | 28.2 / 24.0 ms |
| `rocrtstFunc.Signal_*` | 22 of 22 | 22 of 22 |
| Functional and negative suites | 130 of 131 | 130 of 131 |

The one suite failure is the same on both builds:
`rocrtstFunc.VirtMemory_Imported_Handle_Pointer_Info_Test`.

One thing to know about: `rocrtstFunc.Counted_Queue_Multithreaded_Dispatch_Test` passed in the
suite runs above, but when I ran it alone repeatedly it failed 8 of 185 times with this change
and 0 of 185 on `develop`. The test depends on thread timing (issue #MMM): it fails on unmodified
`develop` as well when the second thread's acquire is delayed by 200–400 µs. I have not
established why this change makes the unlucky timing more likely on this machine.

Not tested: Windows, machines without an invariant TSC, and a non-x86 machine. The non-x86 path
was exercised on this machine by forcing it at build time: the wait accuracy checks pass and the
first wait takes 2 µs.

Analysis, measurements and the change were done with Claude (AI, via Claude Code); I reviewed them.

## Submission Checklist

- [x] Look over the contributing guidelines at https://github.com/ROCm/rocm-systems/blob/develop/CONTRIBUTING.md.
