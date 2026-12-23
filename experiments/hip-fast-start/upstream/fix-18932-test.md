# Testing AMD's fix for the profiling-after-suspend fault

AMD answered ROCm/rocm-systems#18330 on 21 December 2026: diagnosis confirmed, fix proposed in
ROCm/rocm-systems#18932 (one commit, 67f127f3eb, on `develop` at 2561e0258f), and a request to
test it here, copy and dispatch profiling, across suspend and resume. This file records that test.
No reply has been posted yet.

## What the fix does

The runtime already had a way to detect that packet time stamps and the kernel's GPU clock are
offset from each other, used only under WSL. The fix removes the WSL condition, so the same
detection runs on native Linux. The first time stamp found to be older than the runtime's
reference is taken as "now", and the difference becomes a fixed offset for the life of the process.

By the code's own comment, with a lag of L between the two clocks, detection works only if the
first profiled operation completes and is read within L of start-up (roughly: read promptly, in
the first L/2). On this fault L is the machine's up-time at its last resume, so it can be
minutes. The `window` test below measures that.

## Builds

| Variant | Commit | What |
|---|---|---|
| `prof-base` | 2561e0258f | parent of the fix |
| `prof-fix` | 67f127f3eb | the fix |

Both are ROCR only: `git fetch origin pull/18932/head:refs/pr/18932`, a detached worktree each
under `$TREES`, then `build_variant.sh prof-base --rocr-only` and the same for `prof-fix`.

## Checks

`tools/profcheck.cpp` does a profiled copy and a batch of profiled barrier packets per round and
checks each returned interval is non-zero and lies inside the system-clock window measured around
the operation (5 ms slack), so it catches wrong absolute times as well as zeros.
`suspend_check.sh` runs it, `gpuclock` and the suite's two time-stamp tests on `develop`,
`prof-base` and `prof-fix`.

| Step | Command | State |
|---|---|---|
| No suspend since boot, fresh processes | `suspend_check.sh no-suspend` | done 23 Dec |
| One process alive through a suspend, then fresh processes after it | `suspend_check.sh across-suspend`, then suspend and wake | to do |
| Fresh processes after a second suspend | suspend and wake, then `suspend_check.sh after-suspend-2` | to do |
| How late the first read may be (optional) | reboot, suspend within a few minutes, wake, `suspend_check.sh window` | to do |

## Results so far (23 December 2026, 0 suspends in 9 days of up-time)

| Build | Copy | Dispatch | `MemoryCopyEngine_Profiling` | ROCR suite (130 tests, no `Memory_Max_Mem`) |
|---|---|---|---|---|
| `develop` (5c7464188b) | 3 of 3 ok | 3 of 3 ok | passes | - |
| `prof-base` | 3 of 3 ok | 3 of 3 ok | passes | 126 pass |
| `prof-fix` | 3 of 3 ok | 3 of 3 ok | passes | 127 pass |

- The fix changes nothing when the clocks agree: same results, and the times it returns sit in
  the measured window to within 0.05 ms, as on the parent.
- Suite failures on both builds: `AgentPropertiesTests`, `Loader_ReservedAddress_Test` and
  `VirtMemory_Imported_Handle_Pointer_Info_Test`. The first two pass on `develop` at 5c7464188b;
  the test binary was built from that older commit, and they were not looked into. The one test
  that differs is `Counted_Queue_Multithreaded_Dispatch_Test`, the known race (#18265), which
  failed in the `prof-base` run.
