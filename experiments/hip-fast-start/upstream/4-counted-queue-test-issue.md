# Issue 4 (optional, but referenced by the pull requests) — file in ROCm/rocm-systems

**Title:** [rocrtst] Counted_Queue_Multithreaded_Dispatch_Test depends on thread timing

## Summary

`rocrtstFunc.Counted_Queue_Multithreaded_Dispatch_Test`
(`projects/rocr-runtime/rocrtst/suites/functional/counted_queues.cc`) starts two threads that each
acquire a counted queue, dispatch `num_iteration() * 5` kernels and release it, and then expects
the largest use count seen to be 2. Nothing makes the two threads hold the queue at the same
time, so the result depends on scheduling.

## What happens in a failing run

Times in ms from the first thread's call to `hsa_amd_counted_queue_acquire`, on `develop`-based
builds on a Ryzen AI Max+ 395 (gfx1151):

| Event | Typical passing run | Failing run |
|---|---:|---:|
| Thread 1 acquire returns (it created the hardware queue) | 2.95 | 3.67 |
| Thread 2 acquire returns | 2.96 | 4.03 |
| Thread 1 releases | 3.72 | 3.88 |

The second thread sleeps on the pool manager's mutex while the first creates the hardware queue,
which takes 3–4 ms. The first thread then finishes all its dispatches and releases about 0.2 ms
after acquiring. If the second thread takes longer than that to wake up and take the mutex, it
acquires after the release and reads a use count of 1:

```
counted_queues.cc:692: Failure
Value of: kThreads
  Actual: 2
Expected: maxUseCount.load()
Which is: 1
```

## Reproduction

On unmodified `develop` (5c7464188b) the test passed 185 of 185 runs on this machine. Delaying
the second thread's call to `hsa_amd_counted_queue_acquire` by 200 µs or 400 µs (an `LD_PRELOAD`
shim that sleeps before forwarding the call) made it fail 1 run in 20 at each delay. With two
start-up changes I am proposing separately it fails about 1 run in 20 without any shim.

## Suggestion

Have each thread wait, after acquiring, until both have acquired (a barrier or a latch) before it
reads the use count and dispatches.

Analysis and measurements were done with Claude (AI, via Claude Code); I reviewed them.
