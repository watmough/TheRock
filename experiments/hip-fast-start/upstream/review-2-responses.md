# Review round 2 (13 and 14 December 2026): automated reviews on #18272 and #18273

Four inline comments: one on #18272 from a review agent run for one reviewer, three on #18273
from an AI-assisted pre-review run for another. #18271 and the four issues have nothing new.
Each point was checked against the code. All four are correct, and all four are addressed.

The code changes are committed locally on the two branches and are **not pushed**:

| Branch | Follow-up commit | Diff against `develop` afterwards |
|---|---|---|
| `users/watmough/rocr-xdna-lazy-device-init` | be2863c029 | 11 files, +474 −83 |
| `users/watmough/clr-blit-program-cache` | d4830c9e24 | 8 files, +741 −10 |

Order: push the two commits, replace the descriptions of #18272 and #18273 with the updated
`2-npu-pr.md` and `3-blit-cache-pr.md`, then post the replies.

The machine was upgraded between the rounds (Fedora 42 to 45, kernel 6.19 to 7.3, GCC 15 to 16,
CMake 3.31 to 4.3). The follow-up commits were built and tested on the new system. No timings
were taken again, so the timings in the descriptions are still those from the old system.

## PR #18272 (NPU)

### `amd_aie_agent.cpp` line 107 — medium: the once-only report is silent in release builds

Verdict: correct. `debug_print()` is empty under `NDEBUG`; `log_warning_n()` is what the loader
uses for the same failure and what nearly all of the AIE code uses. The reply in round 1 said
`debug_print()` was "like the other AIE messages", which was wrong: one message used it.

Reply:

> You are right, and my earlier reply on this was wrong: I said `debug_print()` matched the other
> AIE messages, when nearly all of them use `log_warning_n()`. Changed in be2863c029, with your
> suggestion as written. Checked on a RelWithDebInfo build with a shim that fails the first
> query: the warning is printed once, and once only when every query fails; the previous commit
> printed nothing. A GPU-only program never reaches this code, so it prints nothing new.

## PR #18273 (blit cache)

### `hipBlitProgramCache.cc` line 120 — important: the test cannot tell a hit from a rebuild

Verdict: correct. The test compared entry contents only, and a rebuild from source writes the
same bytes. Confirmed by building a variant in which the entry is never read: the contents
comparison still passes.

Reply:

> Correct, and thank you: a rebuild writes identical bytes, so the contents comparison proved
> nothing about the hit. Fixed in d4830c9e24:
>
> - The reuse test now also records the entry's inode and modification time and requires them
>   unchanged after the second run. A rebuild replaces the entry by rename, which changes both.
>   The truncated-entry step requires them to have changed.
> - New case `Unit_BlitProgramCache_UnusableCodeObject`: an entry with a valid header and a
>   matching hash whose payload is not a code object, which reaches the branch that truncation
>   did not. The helper must pass and the entry must be replaced. The payload is deliberately not
>   an ELF file; I did not want a half-valid ELF in a test that runs in CI.
>
> To check that the new assertion does what you asked, I built a variant in which
> `ReadBlitCache()` always fails. The contents comparison passes on it and the inode and time
> comparison fails, at `REQUIRE(home.Stamp(name) == saved)`. The three cases pass in 5 of 5 runs
> on the branch.

### `device.cpp` line 931 — suggestion: the key silently omits library identity

Verdict: correct. `AppendFileIdentity()` returned without adding anything when `stat()` failed,
a failed `dladdr()` was skipped, and no match for `amd_comgr` added nothing. Confirmed with a
shim that hides Comgr from `dl_iterate_phdr()`: the commit on the pull request still wrote an
entry.

Reply:

> Agreed, fixed in d4830c9e24. The cache now fails closed: if this runtime or the Comgr library
> cannot be identified among the loaded objects, there is no cache. Each of the two is
> identified by its file (path, size, modification time) and, as you suggested, by its GNU build
> ID when it has one; either is enough, both go into the key when both are there. The runtime is
> found by the address of its own code rather than `dladdr()`.
>
> Checked with a shim that hides Comgr from `dl_iterate_phdr()`: copies and fills are correct
> and no entry is written, where the previous commit wrote one. The build ID reader agrees with
> `readelf -n` for the 21 libraries loaded in a HIP process here (20 IDs, one library without).
>
> One consequence to be aware of: a Comgr linked statically into the runtime, or loaded under a
> name without `amd_comgr`, now leaves the cache off. I have added that to the known limits.

### `device.cpp` line 1159 — suggestion: a failed hit deletes the entry, even for a transient failure

Verdict: correct. Any failure of `addDeviceProgram()`, `build()` or `load()` after a valid read
led to `unlink()`.

Reply:

> Agreed, fixed in d4830c9e24 with your second option: the `unlink()` is gone. The source build
> that follows writes the entry again through `WriteBlitCache()`, so a bad entry is still
> replaced, and a good entry survives a failure that had nothing to do with it. The new
> `UnusableCodeObject` case covers the replacement. The description said such entries are
> deleted; it now says what the code does.

## Checks made on the follow-up commits

- NPU (be2863c029): `test_discovery` 2 of 2; `test_error_callback`, `test_memory`,
  `test_pointer_info` 52 of 52; fault injection as above, and another vendor's ID still gives no
  AIE agent; `rocminfo` identical to `develop`; changed lines clang-format clean.
- Cache (d4830c9e24): `Unit_BlitProgramCache_*` 3 of 3 in 5 of 5 runs, and 1 of 3 on `develop`,
  where no entry is written; `Unit_hipMemcpy*` and `Unit_hipMemset*` identical to `develop` (231
  passed, 1 failed, 41 skipped, the same failure); the copy/fill check 81 of 81 on a miss, on a
  hit and with Comgr hidden; changed lines clang-format clean.
- Not run on the follow-up commits: the rocrtst functional and negative suites (the NPU change
  is one logging call), the rest of hip-tests, and any timing.
- By reading only, not by test: that a transient failure on a hit now leaves the entry in place.
