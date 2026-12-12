# Review round 1 (12 December 2026): AI-assisted pre-review on #18271 and #18272

Six inline comments, none blocking. #18273 has no review yet. Each point was checked against the
code and, where it asked for numbers, measured. Two of them showed that a sentence in the pull
request description was wrong; the corrected descriptions are in `1-clock-pr.md` and
`2-npu-pr.md`, and the corrected sentence for issue #18266 is in `1-clock-issue.md`.

The code changes below are committed locally on the two branches and are **not pushed**:

| Branch | Follow-up commit | Diff against `develop` afterwards |
|---|---|---|
| `users/watmough/rocr-fast-clock-lazy-calibration` | 40d9115b76 | 2 files, +109 −58 |
| `users/watmough/rocr-xdna-lazy-device-init` | 33a67f030f | 11 files, +474 −83 |

Order: push the two commits, replace the two descriptions and the one sentence in issue #18266,
then post the replies.

## PR #18271 (clock)

### Comment 1, `timer.h` line 169 — question: the cost moves to the first wait; numbers?

Verdict: correct. Every signal wait reads the clock on entry, and so does the async events
thread that `hsa_init()` starts. The description said "the first timed wait", which was wrong.

Reply:

> You are right, and the description had this wrong: it said the first *timed* wait pays. Every
> wait reads the clock on entry, and so does the async events thread that `hsa_init()` starts, so
> in practice the measurement runs on that thread right after `hsa_init()`, in parallel with the
> caller. Measured on `develop` 5c7464188b against this branch (Ryzen AI Max+ 395, gfx1151):
>
> | | `develop` | this change |
> |---|---:|---:|
> | Load-only program, exec to exit | 11.1 ms | 1.1 ms |
> | Minimal HIP program, exec to `main()` | 15.3 ms | 5.3 ms |
> | First `hsa_signal_wait_scacquire`, right after `hsa_init()` (median / max of 25) | 1.6 / 2.1 µs | 320 / 706 µs |
> | Same, 5 ms after `hsa_init()` | 1.8 / 2.3 µs | 1.8 / 2.6 µs |
> | Same, after `hsa_queue_create()` | 2.2 / 3.0 µs | 2.4 / 3.2 µs |
> | Initialize, wait once, shut down: wall / CPU | 35.8 / 30.7 ms | 28.2 / 24.0 ms |
>
> So about 10 ms on the main thread before `main()` becomes about 1 ms on a background thread. A
> wait in the first millisecond after `hsa_init()` waits for it to finish; a HIP process does not
> see it, because creating a queue takes longer. I have corrected the description and the linked
> issue and added these rows to the Test Result table.

### Comment 2, `timer.h` line 171 — optional: constant period on non-x86; mark `calibrate()` cold

Verdict: both sound. Adopted.

Reply:

> Done in 40d9115b76: the period is a constant 1000 ps where `raw_now()` counts nanoseconds, and
> `calibrate()` is cold and noinline. I have no ARM machine, so I exercised the non-x86 path by
> forcing it at build time here: the wait accuracy checks pass and the first wait takes 2 µs.

## PR #18272 (NPU)

### Comment 1, `amd_xdna_driver.cpp` line 1302 — question: an agent is now listed for a device that cannot answer

Verdict: correct, and the description had it wrong. On `develop` a failed version query in
`DiscoverDriver()` means no AIE agent; only a failed geometry query or heap creation fails
`hsa_init()`. The description said all three failed `hsa_init()`.

Reply:

> Yes, that is intended, and the description had it wrong: I wrote that a failed version query
> used to fail `hsa_init()`, when on `develop` it means no AIE agent. With this change the agent
> is listed from sysfs and the failure shows at the first queue creation or code object load;
> the next attempt asks again. Finding out earlier needs the device to be resumed, which is the
> cost the change removes. I have corrected the description to say that an AIE agent no longer
> implies the device has answered. 33a67f030f reports the first failed query once with
> `debug_print()`, like the other AIE messages. If callers that read "an agent exists" as "the
> NPU is usable" matter more than the start-up time, I can add an environment variable that
> restores the query at discovery; tell me which default you would want.

### Comment 2, `amd_xdna_driver.h` line 303 — optional: drop `const` from `CreateKernelModeQueue()`

Verdict: correct. `AllocateMemory()` is not const, so the queue function was the only reason for
the `mutable` members. Adopted.

Reply:

> Done in 33a67f030f. `CreateKernelModeQueue()` is no longer const, and the heap functions and
> members are ordinary again, as they are on `develop`.

### Comment 3, `amd_aie_agent.h` line 124 — optional: `[[nodiscard]]`

Reply:

> Done in 33a67f030f, on `GetGeometry()`, `GetAieGeometry()` and `EnsureDeviceHeap()`.

### Comment 4, `hsakmttypes.h` line 298 — nit: public header names a ROCr class

Reply:

> Done in 33a67f030f, with your wording.

## Checks made on the follow-up commits

- Clock: wait accuracy 6 of 6 runs pass; `rocrtstFunc.Signal_*` 22 of 22; first-wait latencies
  unchanged from the table above; non-x86 path forced at build time passes the accuracy checks.
- NPU: `test_discovery` 2 of 2; `test_error_callback`, `test_memory`, `test_pointer_info` 52 of
  52; fault injection gives the same results as before (first queue creation fails, the next
  succeeds; another vendor's ID gives no AIE agent); `rocminfo` and the AIE agent walk are
  identical to `develop`; changed lines are clang-format clean; the debug message compiles with
  debug output enabled (the build used here is RelWithDebInfo, so the message itself was not
  seen printed).
- rocrtst functional and negative suites (without `rocrtstFunc.Memory_Max_Mem`) on both follow-up
  builds: 129 of 131. The two failures are `VirtMemory_Imported_Handle_Pointer_Info_Test`, which
  fails on `develop` too, and `Memory_Available`, which failed because another job was holding
  40 GiB of GPU memory during the run; it fails the same way on unmodified `develop` under that
  load. `Counted_Queue_Multithreaded_Dispatch_Test` passed in both runs.
- With the GPU free, `rocrtstFunc.Memory_*` without `Memory_Max_Mem` passes 17 of 17 on `develop`
  and on both follow-up builds, `Memory_Available` included.
- `rocrtstFunc.Memory_Max_Mem` is not run on this machine. On unmodified `develop`, with nothing
  else running, it used all 125 GiB and the kernel's out-of-memory killer ended unrelated
  processes.
