# Upstream submission: three pull requests for ROCm/rocm-systems

Texts for the issues and pull requests that propose the three start-up changes to
`ROCm/rocm-systems`. They were filed on 12 December 2026 (table below). Each change is one commit on its own branch,
based on `develop` at 5c7464188b (12 December 2026).

| # | Change | Branch | Commit | Saves per process (gfx1151) | Diff |
|---|---|---|---|---|---|
| 1 | Calibrate `fast_clock` on first use | `users/watmough/rocr-fast-clock-lazy-calibration` | 55630a094c | 10 ms at library load | 2 files, +97 −59 |
| 2 | Do not resume the NPU at `hsa_init()` | `users/watmough/rocr-xdna-lazy-device-init` | 63f10d7430 | 12 ms, or about 140 ms when the NPU was suspended | 11 files, +469 −86 |
| 3 | Cache the blit program's code object | `users/watmough/clr-blit-program-cache` | 7f2bc2a050 | 8 ms at first queue | 8 files, +572 −10 |

The product code on the three branches is file-for-file identical to the reviewed `fast-start`
branch. Branches 2 and 3 add tests, and 3 adds a documentation and a changelog entry.

## Filed

| Change | Issue | Pull request |
|---|---|---|
| 1 Clock | ROCm/rocm-systems#18266 | ROCm/rocm-systems#18271 |
| 2 NPU | ROCm/rocm-systems#18269 | ROCm/rocm-systems#18272 |
| 3 Blit cache | ROCm/rocm-systems#18270 | ROCm/rocm-systems#18273 |
| Test race (issue 4) | ROCm/rocm-systems#18265 | — |
| Profiling after suspend (unrelated to the changes) | ROCm/rocm-systems#18330 | — |

## Files here

| File | Use |
|---|---|
| `1-clock-issue.md`, `1-clock-pr.md` | Issue and pull request for change 1 |
| `2-npu-issue.md`, `2-npu-pr.md` | Issue and pull request for change 2 |
| `3-blit-cache-issue.md`, `3-blit-cache-pr.md` | Issue and pull request for change 3 |
| `4-counted-queue-test-issue.md` | Issue for a timing-dependent rocrtst test that pull requests 1 and 2 refer to |
| `review-1-responses.md` | First review round: verdict on each comment, reply drafts, and the follow-up commits |
| `review-2-responses.md` | Second review round (#18272 and #18273): the same, for four more comments |
| `note-profiling-after-suspend.md` | Filed as ROCm/rocm-systems#18330: profiling times are zero after a resume from suspend. Unrelated to the three changes; found while re-running the tests |

In each file, the title is on the `**Title:**` line and the body is everything below it (for the
pull requests, below the `---`).

## Steps

1. **Fork: done.** `watmough/rocm-systems` is a fork of `ROCm/rocm-systems` (made on 12 December
   2026; the earlier standalone repository is now `watmough/rocm-systems-old`). The three branches
   and `fast-start` are on it, each one commit ahead of the fork's `develop`.

2. **File the issues** in `ROCm/rocm-systems`: 4 first (1 and 2 cite it), then 1, 2 and 3. Note
   the numbers.
3. **Open the pull requests** against `develop`, as drafts, one per branch. These links open the
   form with the branch selected:

   - https://github.com/ROCm/rocm-systems/compare/develop...watmough:users/watmough/rocr-fast-clock-lazy-calibration?expand=1
   - https://github.com/ROCm/rocm-systems/compare/develop...watmough:users/watmough/rocr-xdna-lazy-device-init?expand=1
   - https://github.com/ROCm/rocm-systems/compare/develop...watmough:users/watmough/clr-blit-program-cache?expand=1

   Replace `#NNN` with the matching issue number, and `#MMM` in pull requests 1 and 2 with the
   number of issue 4. The ROCm PR bot rejects a description without a tracking reference.
4. **Order.** 1 is the smallest and has one owner group. 2 has the largest effect. 3 saves the
   least for the most code and is the one most likely to be questioned; issue 3 asks whether it
   is wanted before anyone reviews it.

## After filing

- `fix-18932-test.md`: AMD's fix for issue #18330 (pull request #18932), how it was built and
  tested here, and the results.

## What to expect

- Recent outside contributions to these components took 26 to 68 days and 8 to 28 comments.
- The closest precedent (#11170) was asked to be opt-in behind an environment variable. Pull
  request 2 offers to add one.
- Upstream squash-merges, so the pull request description becomes the commit message.
- The descriptions disclose AI assistance, as TheRock's contribution policy asks.

## Known when these were written

- `rocrtstFunc.Counted_Queue_Multithreaded_Dispatch_Test` fails about 1 run in 20 with change 1 or
  change 2 and passed 185 of 185 on `develop`. It is a race in the test (issue 4), reproducible
  on unmodified `develop` by delaying one thread. Why the changes make it more likely here is not
  established. Upstream CI may show it.
- Not run: the 91 NPU dispatch tests (they need AMD's AIE kernel toolchain), the rest of
  hip-tests, Windows, other GPUs and NPUs.
- The measurements in the texts were taken on 12 December 2026 on `develop` at 5c7464188b. If the
  branches are rebased much later, re-measure before quoting them.
