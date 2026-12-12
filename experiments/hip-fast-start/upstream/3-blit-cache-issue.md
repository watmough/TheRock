# Issue 3 — file in ROCm/rocm-systems

**Title:** [clr] Every HIP process rebuilds the runtime's blit kernels: about 8 ms at first queue creation

## Summary

The HIP runtime compiles its internal copy and fill (blit) kernels from OpenCL C source when a
process creates its first queue (`Device::BlitProgram::create()` in
`projects/clr/rocclr/device/device.cpp`). The source, the options and the device are the same in
every process on a machine, so the result is too, yet each process builds it again. Comgr's own
cache removes the compile itself, but compiler set-up, linking and loading the result still cost
about 8 ms per process.

## Measurement

A minimal HIP program (initialize, one small host-to-device copy, one kernel, read the result
back), 30 interleaved runs, Comgr's cache warm:

| median | `develop` (5c7464188b) | blit code object cached on disk |
|---|---:|---:|
| first host-to-device copy (creates the queue) | 22.3 ms | 14.3 ms |
| wall time | 76.9 ms | 68.8 ms |

Machine: Ryzen AI Max+ 395 (Radeon 8060S, gfx1151), Fedora 42, kernel 6.19.

## Proposal

Keep the built code object in a per-user on-disk cache, keyed on everything that determines it,
and create the program from it in later processes. Fall back to building from source whenever an
entry is missing, damaged or does not load.

I have a patch for this, with tests and a documentation entry, and will open a pull request that
references this issue. It is the largest of three start-up changes I am proposing and saves the
least, so I would welcome a view on whether you want it before you spend time on the review.

Analysis, measurements and the patch were done with Claude (AI, via Claude Code); I reviewed them.
