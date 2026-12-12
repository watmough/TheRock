# Pull request 3 — ROCm/rocm-systems, base `develop`

**Branch:** `users/watmough/clr-blit-program-cache` (one commit)

**Title:** perf(clr): cache the built blit program's code object on disk

Replace `#NNN` with the number of issue 3 before opening.

---

## Motivation

The HIP runtime builds its internal copy and fill (blit) kernels from OpenCL C source when a
process creates its first queue. The result is the same in every process on a machine. With
Comgr's own cache warm, the build still costs about 8 ms per process on a Ryzen AI Max+ 395, for
compiler set-up, linking and code object handling.

## Technical Details

`Device::BlitProgram::create()` now looks for the built code object in an on-disk cache first,
and saves it there after building from source. HIP on Linux only; the OpenCL runtime and other
platforms build from source as before.

- **Location:** `$XDG_CACHE_HOME/rocclr`, or `~/.cache/rocclr`. The directory is created with mode
  0700 and is used only if the caller owns it and it is not writable by group or others.
- **Key:** a hash of the runtime library and the Comgr library (path, size and modification time
  of each), the Comgr version, the device's ISA name, the wave size, WGP mode, the build options
  and the kernel source. The entry is named after the hash.
- **Validation:** an entry has a header with a magic, a second hash of the key, and the size and
  hash of the payload. It is opened with `O_NOFOLLOW` and must be a regular file owned by the
  caller. An entry that fails a check, or from which the program cannot be built and loaded, is
  deleted and the kernels are built from source.
- **Writing:** to a temporary file created with `O_EXCL` and mode 0600, then renamed into place,
  so a reader never sees a partial entry.
- **Pruning:** a write also removes entries not used for 30 days and temporary files more than an
  hour old. A hit refreshes an entry's time stamp at most once a day.
- **Control:** `ROC_BLIT_PROGRAM_CACHE=0` turns the cache off. So do `AMD_COMGR_CACHE=0`, on the
  reasoning that someone who turned off Comgr's cache does not want this one either, and
  `GPU_DUMP_BLIT_KERNELS`.

On a hit the program is created from the binary and built once; there is no second build.

Known limits:

- The key identifies the compiler by the Comgr library file. That is sufficient when Comgr links
  LLVM statically, as it does in the builds I have. A Comgr that loads LLVM from separate shared
  libraries could change code generation without changing the key.
- The directory is checked and then used by path, not through a directory handle.

Files: `projects/clr/rocclr/device/device.cpp`, `utils/flags.hpp`; two hip-tests sources with
their CMake and test list entries; `projects/hip/docs/reference/env_variables/miscellaneous_hip_env.rst`;
`projects/clr/CHANGELOG.md` (+572 −10, of which product code +301 −9).

## Issue Tracking

Fixes #NNN

## Test Plan

Ryzen AI Max+ 395 (Radeon 8060S, gfx1151), Fedora 42, kernel 6.19. `develop` at 5c7464188b
against the same commit plus this change.

1. New hip-tests cases in `catch/unit/memory/hipBlitProgramCache.cc`. Each runs a helper process
   (`hipBlitProgramCache_Exe`) with `XDG_CACHE_HOME` pointing at a directory of its own; the
   helper does a host-to-device copy, a device-to-device copy and a fill, and checks the results.
   - `Unit_BlitProgramCache_ReusedAcrossProcesses`: the first run writes an entry; the second
     uses it and leaves it unchanged; after the entry is truncated, the third run still gives
     correct results and the entry is whole again.
   - `Unit_BlitProgramCache_Disabled`: with `ROC_BLIT_PROGRAM_CACHE=0`, and with
     `AMD_COMGR_CACHE=0`, results are correct and nothing is written.
2. Existing hip-tests `Unit_hipMemcpy*` and `Unit_hipMemset*` (273 cases).
3. A separate copy/fill check: 81 comparisons over 12 sizes from 1 byte to 64 MiB, on a miss and
   on a hit.
4. Start-up time of a minimal HIP program, 30 interleaved runs.
5. Done on the same `device.cpp` on an earlier base (be2d0cfbda), not repeated on 5c7464188b:
   - entries that were truncated, had a flipped byte, were garbage, or were forged with a valid
     header around a non-ELF or junk ELF payload;
   - an entry that was a symlink or group-writable; a world-writable or read-only cache
     directory; no `HOME` and no `XDG_CACHE_HOME`;
   - `GPU_ENABLE_WAVE32_MODE=0` and `GPU_ENABLE_WGP_MODE=0`, which must give separate entries;
   - pruning, with entries and temporary files of various ages.
6. Changed lines checked with clang-format 18.1.4.

## Test Result

| | `develop` | this change |
|---|---|---|
| `Unit_BlitProgramCache_*` | 1 of 2 (no entry is written) | 2 of 2, in 6 of 6 runs |
| `Unit_hipMemcpy*`, `Unit_hipMemset*` | 231 passed, 1 failed, 41 skipped | 231 passed, 1 failed, 41 skipped |
| Copy/fill check, miss and hit | 81 of 81 | 81 of 81 |
| First host-to-device copy (median of 30) | 22.3 ms | 14.3 ms |
| Wall time (median of 30) | 76.9 ms | 68.8 ms |

The one existing failure is the same on both builds:
`Unit_hipMemcpy3DBatchAsync_DuringApiCall_IgnoresSourceWritesAfterReturn`.

From item 5: every damaged or forged entry was rejected and replaced, with correct results; the
unsafe directories were not used; the three mode combinations produced three distinct entries,
each byte-identical to a build made in isolation; a write removed a 40-day-old entry and a
2-hour-old temporary file and kept newer ones, an unrelated file, a symlink and a directory.

Not tested:

- The rest of hip-tests.
- The OpenCL runtime (the cache is not used there) and Windows (the code is inside
  `#if defined(__linux__)`; I have not built on Windows).
- More than one GPU, and GPUs other than gfx1151.
- The documentation build.

Analysis, measurements and the change were done with Claude (AI, via Claude Code); I reviewed them.

## Submission Checklist

- [x] Look over the contributing guidelines at https://github.com/ROCm/rocm-systems/blob/develop/CONTRIBUTING.md.
