# Issue 1 — file in ROCm/rocm-systems

**Title:** [rocr] Loading libhsa-runtime64 costs every process 10 ms: fast_clock is calibrated in a static initializer

## Summary

`fast_clock` calibrates the TSC in a static initializer (`fast_clock::init::init()` in
`projects/rocr-runtime/runtime/hsa-runtime/core/util/timer.cpp`). It spins for ten 1 ms windows
and keeps the best one. Because it is a static initializer, it runs when the library is loaded:
every process that links libhsa-runtime64 spends about 10 ms of CPU before `main()`, whether or
not it ever uses the clock. That covers every HIP and OpenCL program and tools such as `rocminfo`.

## How to see it

Link a program whose `main()` returns immediately against libhsa-runtime64 (with
`-Wl,--no-as-needed`, so the library is loaded) and time it.

| | exec to exit, median of 60 runs |
|---|---:|
| `develop` (5c7464188b) | 11.1 ms |
| calibration moved to first use | 1.1 ms |

For a minimal HIP program (initialize, one small host-to-device copy, one kernel, read the result
back), the time before `main()` drops from 15.3 ms to 5.3 ms.

Machine: Ryzen AI Max+ 395 (Radeon 8060S, gfx1151), Fedora 42, kernel 6.19, `nonstop_tsc`.

## Proposal

Calibrate on first use: the first caller that needs the tick period measures it, and callers that
arrive meanwhile wait for the result. A process that never reads the clock then pays nothing. One
that initializes the runtime pays about 1 ms once, on the async events thread that `hsa_init()`
starts, instead of 10 ms on the main thread before `main()`.

I have a patch for this and will open a pull request that references this issue.

Analysis, measurements and the patch were done with Claude (AI, via Claude Code); I reviewed them.
