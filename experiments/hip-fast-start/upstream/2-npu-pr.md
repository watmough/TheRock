# Pull request 2 — ROCm/rocm-systems, base `develop`

**Branch:** `users/watmough/rocr-xdna-lazy-device-init` (one commit)

**Title:** perf(rocr): do not resume the NPU when the runtime initializes

Replace `#NNN` with the number of issue 2, and `#MMM` with the number of issue 4, before opening.

---

## Motivation

On a machine with an XDNA NPU, `hsa_init()` queries the driver version, creates and maps the
64 MB device heap and queries the AIE array geometry. An idle NPU is runtime suspended, and the
first `DRM_IOCTL_AMDXDNA_GET_INFO` resumes it. Every process that initializes the runtime pays
for that, including HIP and OpenCL programs that never use the NPU: on a Ryzen AI Max+ 395,
`hipInit()` takes 150 ms when the NPU was suspended, against 7.5 ms with this change.

## Technical Details

Discovery now recognizes the device from sysfs (AMD's PCI vendor ID and a supported device ID),
and the device work moves to the first real use of the AIE agent:

- `AieAgent::GetGeometry()` queries the driver version and the array geometry the first time a
  queue or the code object loader needs them. It replaces `num_cols()` and `num_core_rows()`,
  returns a status, and asks again after a failed query.
- `XdnaDriver::EnsureDeviceHeap()` creates the device heap for the first `BO_DEV` allocation or
  kernel mode queue. The heap address becomes atomic, because it is read without the heap lock
  when memory is freed.
- `XdnaDriver::CreateKernelModeQueue()` is no longer `const`, so that it can create the heap
  without the heap members being `mutable`. `GetGeometry()`, `GetAieGeometry()` and
  `EnsureDeviceHeap()` are `[[nodiscard]]`.
- `XdnaDriver::GetNodeProperties()` reads sysfs only, and `BuildTopology()` creates the AIE agent
  for every XDNA node instead of keying on `NumNeuralCores`.

Behavior changes:

- **An AIE agent no longer implies that the device has answered.** On `develop`, a device that
  does not answer the driver version query (firmware not loaded, interface mismatch, wedged
  device) gets no AIE agent. With this change the agent is listed, because the device is
  recognized from sysfs, and the failure shows at the first queue creation or code object load on
  it; the next attempt asks again. This is intended: finding out needs the device to be resumed,
  which is the cost this change removes. The first failed query is reported once with
  `log_warning_n()`, in release builds too.
- If the geometry query or the device heap creation fails, `develop` fails `hsa_init()` for
  every agent, GPU included (from reading the code; I did not provoke it on `develop`). With this
  change only the AIE operation that needed it fails, and the next one tries again.
- An accel device with an unrecognized vendor or device ID is skipped instead of failing
  `hsa_init()`.
- The first queue creation or device-heap allocation on the AIE agent takes longer, by what
  `hsa_init()` no longer does.

There is no flag: I could not think of a caller that wants the NPU resumed at `hsa_init()`. I can
put the old behavior behind an environment variable if you prefer.

Files: 9 under `projects/rocr-runtime/runtime/hsa-runtime` and `libhsakmt/include`, plus the new
test and its CMake entry (+474 −83).

## Issue Tracking

Fixes #NNN

## Test Plan

Ryzen AI Max+ 395 (Radeon 8060S, gfx1151; NPU 1022:17f0), Fedora 42, kernel 6.19, amdxdna with
its default 5 s autosuspend. `develop` at 5c7464188b against the same commit plus this change. The last follow-up commit (the release-build warning) was tested after the machine was upgraded to Fedora 45, kernel 7.3: items 1, 2 and 4 and the `rocminfo` comparison.

1. New test, `rocrtst/suites/aie/test_discovery.cc` (self-contained, no AIE kernel toolchain
   needed; skips when there is no NPU, when runtime PM is off, or when the NPU does not suspend):
   - `Discovery.InitAndShutDownLeaveDeviceSuspended`: `hsa_init()` and `hsa_shut_down()` leave a
     suspended NPU suspended.
   - `Discovery.InitDoesNotResumeDevice`: so does enumerating the AIE agent, its properties and
     its memory pools; a queue can then be created.
2. The suite's other self-contained programs: `test_error_callback`, `test_memory`,
   `test_pointer_info` (52 tests).
3. `rocminfo` output, and a walk of the AIE agent's properties, pools, an allocation and a queue,
   compared between the two builds.
4. Fault injection with an `LD_PRELOAD` shim: the first driver version query fails; the first
   geometry query fails; the device reports another vendor's ID.
5. rocrtst functional and negative suites (`rocrtst.*:rocrtstFunc.*:rocrtstNeg.*`), without
   `rocrtstFunc.Memory_Max_Mem`, which I left out because the machine was shared.
6. Start-up time of a minimal HIP program, with the NPU suspended and with it awake.

## Test Result

| | `develop` | this change |
|---|---|---|
| `test_discovery` | 0 of 2 (NPU "active" after `hsa_init()`) | 2 of 2 |
| `test_error_callback`, `test_memory`, `test_pointer_info` | 52 of 52 | 52 of 52 |
| `rocminfo`, AIE agent walk | — | identical to `develop` |
| First version query fails | — | first queue creation fails, the next succeeds |
| First geometry query fails | — | first queue creation fails, the next succeeds |
| Device reports vendor 0x8086 | — | no AIE agent; CPU and GPU agents as before |
| Functional and negative suites | 130 of 131 | 129 of 131 |
| `hipInit()`, NPU suspended (median of 7) | 149.6 ms | 7.5 ms |
| Wall time, NPU suspended (median of 7) | 208.3 ms | 62.3 ms |
| `hipInit()`, NPU awake (median of 30) | 19.8 ms | 7.8 ms |
| NPU state after a HIP program | active | suspended |

Suite failures:

- `rocrtstFunc.VirtMemory_Imported_Handle_Pointer_Info_Test` fails on both builds.
- `rocrtstFunc.Counted_Queue_Multithreaded_Dispatch_Test` failed in the run with this change. Run
  alone repeatedly it failed 9 of 185 times with this change and 0 of 185 on `develop`. The test
  depends on thread timing (issue #MMM): it fails on unmodified `develop` as well when the second
  thread's acquire is delayed by 200–400 µs, and the code under test is not touched here. I have
  not established why this change makes the unlucky timing more likely on this machine.

Not tested:

- The 91 dispatch tests of the AIE suite, which need the AIE kernel toolchain. The loader path
  (`loader/executable.cpp`) that reads the geometry is therefore compiled but not exercised.
- User mode queues (`AieUmqQueue`): this NPU uses kernel mode queues.
- Other NPU generations.

Analysis, measurements and the change were done with Claude (AI, via Claude Code); I reviewed them.

## Submission Checklist

- [x] Look over the contributing guidelines at https://github.com/ROCm/rocm-systems/blob/develop/CONTRIBUTING.md.
