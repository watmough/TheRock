# Filed: copy and kernel profiling return zero times after a resume from suspend

Filed on 14 December 2026 as ROCm/rocm-systems#18330, with the text below from "Summary" on.
Found while re-running the tests after the machine was reinstalled. It has nothing to do with the
three start-up changes: unmodified `develop` and AMD's prebuilt runtime behave the same. It names
ROCm/rocm-systems#16487 (invalid copy times on gfx1151 test machines, cause "not determined") as
possibly related.

**Title:** [rocr] Async copy and dispatch profiling return zero times after a resume from s2idle (gfx1151)

## Summary

After the machine has resumed from suspend (s2idle) at least once since boot,
`hsa_amd_profiling_get_async_copy_time()` returns `start = 0, end = 0` for every copy, and
`rocrtstFunc.MemoryCopyEngine_Profiling` fails every time:

```
memory_copy_engine.cc:352: Failure
Expected: (time.start) != (0u), actual: 0 vs 0
  async copy: 0 ticks
  async copy on engine: 0 ticks
```

The time stamps are there and are plausible. The runtime throws them away because they are in a
different epoch from the GPU clock the kernel reports.

## Mechanism

- With profiling on, the SDMA blit puts a `SDMA_OP_TIMESTAMP` / `GET_GLOBAL` packet before and
  after the copy, and the firmware writes its clock into the signal's `start_ts` and `end_ts`
  (`amd_blit_sdma.cpp`).
- `GpuAgent::TranslateTime()` returns zeros when `RawTsValid()` fails, and that fails when a tick
  is below `t0_.GPUClockCounter` (`amd_gpu_agent.cpp`).
- `t0_` is read once when the agent is created, with `AMDKFD_IOC_GET_CLOCK_COUNTERS`.
- On native Linux `KfdDriver::GetTimestampEpochOffset()` returns 0; its comment says packet time
  stamps and `GetClockCounters` share an epoch. Here they do not.

## Before and after one suspend

One boot, one kernel, one firmware. The same program and test were run 90 s after boot, then
again after a single suspend (s2idle, 08:05:13 to 08:06:40):

| | After boot, no suspend | After one suspend |
|---|---|---|
| Kernel GPU clock before the copy | 13,302,118,599 ticks | 26,530,581,121 ticks |
| Firmware start time stamp | 13,302,535,462 | 2,837,080,135 |
| Start inside the kernel's before and after readings | yes | no |
| Kernel minus firmware | under 5 ms | 23,693,500,986 ticks = 237.4 s, the same in every round |
| `hsa_amd_profiling_get_async_copy_time` | start 90445337194, end 90445426561 | start 0, end 0 |
| `rocrtstFunc.MemoryCopyEngine_Profiling` | OK (`async copy: 228239 ticks`) | FAILED (`0 ticks`) |
| `rocrtstFunc.BarrierPkt_TimeStamp` | non-zero start and end | start 0, end 0 (and still "OK") |

Both clocks run at 99.81 MHz throughout. After the suspend the firmware's clock reads 28.4 s at
08:07:06, which puts its zero within about two seconds of the resume. The kernel's value is
`CLOCK_BOOTTIME` plus 42.8 s before and after: it counts from power-on and runs through the
suspend. So the firmware's clock restarts at resume and the kernel's does not.

The program is [gpuclock.cpp](https://github.com/watmough/TheRock/blob/fast-start/experiments/hip-fast-start/tools/gpuclock.cpp): it reads the kernel's GPU clock just before and after one profiled copy,
and the raw time stamps from the copy's signal.

## Other observations

- The offset grows with every suspend: after six, on the previous boot, it was 47,473 s, again
  the time from boot to the last resume.
- With `HSA_ENABLE_SDMA=0` the copy goes through the shader blit and the time stamps written by
  the CP firmware carry the same offset, so kernel dispatch profiling is affected too.
- For this chip (SMUIO 14.0.1) the kernel reads the same register in 7.3 as in 6.19, so this is
  not new in 7.3; a machine that never suspends does not show it.

## System

Ryzen AI Max+ 395, Radeon 8060S (gfx1151), Fedora 45, kernel 7.3.8-300.fc45,
amd-gpu-firmware 20261124. On Fedora 42 with kernel 6.19.14 and amd-gpu-firmware 20260410, in
boots without a suspend, the test passed as well.

## Not known

Which hardware counter the SDMA and CP firmware read, and whether other GPUs behave the same way.
Whether ROCm/rocm-systems#16487 has this cause: that issue describes failures that come and go
within a job, which a constant offset does not explain, unless its test machines suspend.

## Possible fixes

- Runtime: let native Linux use the epoch offset that `RawTsValid()` and `TranslateTime()`
  already support, measured when the agent is created or when profiling is enabled.
- Kernel: have `AMDKFD_IOC_GET_CLOCK_COUNTERS` return a value in the firmware's epoch, or bring
  the two back in line at resume.
- Test: make `BarrierPkt_TimeStamp` assert that the times are not zero.

Analysis and measurements were done with Claude (AI, via Claude Code); I reviewed them.
