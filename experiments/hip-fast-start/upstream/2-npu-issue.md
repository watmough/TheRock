# Issue 2 — file in ROCm/rocm-systems

**Title:** [rocr] hsa_init() resumes a suspended NPU: about 140 ms added to every HIP process on Ryzen AI machines

## Summary

On a machine with an XDNA NPU, `hsa_init()` talks to the NPU even when the process only uses the
GPU. In `projects/rocr-runtime/runtime/hsa-runtime/core/driver/xdna/amd_xdna_driver.cpp`:

- `XdnaDriver::DiscoverDriver()` queries the driver version,
- `XdnaDriver::Init()` creates and maps the 64 MB device heap (`InitDeviceHeap()`),
- `XdnaDriver::GetNodeProperties()` queries the AIE array geometry.

An idle NPU is runtime suspended (the amdxdna driver autosuspends it after 5 s), and
`DRM_IOCTL_AMDXDNA_GET_INFO` resumes it. So a HIP or OpenCL program that never touches the NPU
waits for the NPU to power up, and then keeps it powered for another 5 s.

## How to see it

```
cat /sys/class/accel/accel0/device/power/runtime_status    # suspended
rocminfo > /dev/null                                       # or any HIP program
cat /sys/class/accel/accel0/device/power/runtime_status    # active
```

A minimal HIP program (initialize, one small host-to-device copy, one kernel, read the result
back), started after the machine has been idle for 6 s so that the NPU is suspended:

| median of 7 runs | `develop` (5c7464188b) | device work deferred to first NPU use |
|---|---:|---:|
| `hipInit()` | 149.6 ms | 7.5 ms |
| exec to first result | 188.2 ms | 47.9 ms |
| wall time | 208.3 ms | 62.3 ms |
| NPU state afterwards | active | suspended |

When the NPU happens to be awake already, `hipInit()` still takes 19.8 ms against 7.8 ms, mostly
for the device heap.

Machine: Ryzen AI Max+ 395 (Radeon 8060S, gfx1151; NPU 1022:17f0, "RyzenAI-npu5"), Fedora 42,
kernel 6.19.

## Proposal

Recognize the NPU from sysfs when the runtime initializes, and do the device work when the AIE
agent is first used: the driver version and array geometry when a queue or the loader needs
them, the device heap at the first allocation from it or the first kernel mode queue.

I have a patch for this, with a test, and will open a pull request that references this issue.

Analysis, measurements and the patch were done with Claude (AI, via Claude Code); I reviewed them.
