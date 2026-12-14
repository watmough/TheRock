# Draft: copy and kernel profiling return zero times after a resume from suspend

Not filed. Found on 14 December 2026 while re-running the tests after the machine was
reinstalled. It has nothing to do with the three start-up changes: unmodified `develop` and AMD's
prebuilt runtime behave the same. It could go upstream as a comment on ROCm/rocm-systems#16487
(invalid copy times on gfx1151 test machines, cause "not determined") or as an issue of its own.
One experiment is still owed before it is sent: see "Not yet shown".

**Suggested title:** [rocr] Async copy and dispatch profiling return zero times after a resume from s2idle (gfx1151)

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

## Evidence

A program that reads the kernel's GPU clock just before and after one profiled copy and the raw
time stamps from the signal (`tools/gpuclock.cpp` in this folder's parent):

| | Value |
|---|---|
| Kernel GPU clock before the copy | 13,310,218,371,865 ticks |
| Firmware start and end | 8,571,890,500,004 and 8,571,890,504,892 (4,888 ticks apart) |
| Kernel minus firmware | 4,738,327,871,861 ticks = 47,473 s, the same in every round |
| Rate of both clocks | 99.81 MHz |
| Kernel clock expressed as time | `CLOCK_BOOTTIME` + 42.7 s: it has run since power-on |
| Firmware clock's zero | 07:38:00 on 13 December |
| Last resume in the kernel log | `PM: suspend exit` at 07:38:01 on 13 December |

So the firmware's clock restarted at the resume and the kernel's value did not.

- With `HSA_ENABLE_SDMA=0` the copy goes through the shader blit and the time stamps written by
  the CP firmware carry the same offset, so kernel dispatch profiling is affected too.
- `rocrtstFunc.BarrierPkt_TimeStamp` prints `Start: 0, End: 0` for every packet and still passes,
  because it asserts nothing.
- For this chip (SMUIO 14.0.1) the kernel reads the same register in 7.3 as in 6.19.

## System

Ryzen AI Max+ 395, Radeon 8060S (gfx1151), Fedora 45, kernel 7.3.8-300.fc45,
amd-gpu-firmware 20261124, six s2idle suspends since boot. On Fedora 42 with kernel 6.19.14 and
amd-gpu-firmware 20260410, in boots without a suspend, the test passed (for example
`async copy: 234048 ticks`).

## Not yet shown

That the test passes on this system after a reboot and before the first suspend, and fails after
one. Until then a change in the GPU firmware between the two installs cannot be ruled out. The
experiment: reboot, run `gpuclock` and the test, suspend once, run both again.

## Possible fixes

- Runtime: let native Linux use the epoch offset that `RawTsValid()` and `TranslateTime()`
  already support, measured when the agent is created or when profiling is enabled.
- Kernel: have `AMDKFD_IOC_GET_CLOCK_COUNTERS` return a value in the firmware's epoch, or bring
  the two back in line at resume.
- Test: make `BarrierPkt_TimeStamp` assert that the times are not zero.

Analysis and measurements were done with Claude (AI, via Claude Code); I reviewed them.
