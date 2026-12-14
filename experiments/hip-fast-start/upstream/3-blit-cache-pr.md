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
- **Key:** a hash of the runtime library and the Comgr library, the Comgr version, the device's
  ISA name, the wave size, WGP mode, the build options and the kernel source. The entry is named
  after the hash. Each library is identified by its file (path, size and modification time) and
  by its GNU build ID when it has one. If the runtime or Comgr cannot be identified among the
  loaded objects, the cache is not used, so that an entry cannot outlive the compiler that built
  it.
- **Validation:** an entry has a header with a magic, a second hash of the key, and the size and
  hash of the payload. It is opened with `O_NOFOLLOW` and must be a regular file owned by the
  caller. An entry that fails a check, or from which the program cannot be created, is not
  used: the kernels are built from source, which writes the entry again. It is not deleted
  first, so a failure that has nothing to do with the entry cannot lose a good one.
- **Writing:** to a temporary file created with `O_EXCL` and mode 0600, then renamed into place,
  so a reader never sees a partial entry.
- **Pruning:** a write also removes entries not used for 30 days and temporary files more than an
  hour old. A hit refreshes an entry's time stamp at most once a day.
- **Control:** `ROC_BLIT_PROGRAM_CACHE=0` turns the cache off. So do `AMD_COMGR_CACHE=0`, on the
  reasoning that someone who turned off Comgr's cache does not want this one either, and
  `GPU_DUMP_BLIT_KERNELS`.

On a hit the program is created from the binary and built once; there is no second build.

Known limits:

- The key identifies the compiler by the Comgr library. That is sufficient when Comgr links
  LLVM statically, as it does in the builds I have. A Comgr that loads LLVM from separate shared
  libraries could change code generation without changing the key.
- Comgr is found by a loaded library whose name contains `amd_comgr`. A Comgr linked statically
  into the runtime, or loaded under another name, leaves the cache off.
- The directory is checked and then used by path, not through a directory handle.

Files: `projects/clr/rocclr/device/device.cpp`, `utils/flags.hpp`; two hip-tests sources with
their CMake and test list entries; `projects/hip/docs/reference/env_variables/miscellaneous_hip_env.rst`;
`projects/clr/CHANGELOG.md` (+741 −10, of which product code +377 −9).

## Issue Tracking

Fixes #NNN

## Test Plan

Ryzen AI Max+ 395 (Radeon 8060S, gfx1151). `develop` at 5c7464188b against the same commit plus
this change. The timings (item 4) and item 5 are from the first commit on Fedora 42, kernel 6.19.
The machine has since been upgraded, so items 1 to 3 and 6 were run again on both commits
together on Fedora 45, kernel 7.3, GCC 16; the timings were not taken again.

1. New hip-tests cases in `catch/unit/memory/hipBlitProgramCache.cc`. Each runs a helper process
   (`hipBlitProgramCache_Exe`) with `XDG_CACHE_HOME` pointing at a directory of its own; the
   helper does a host-to-device copy, a device-to-device copy and a fill, and checks the results.
   - `Unit_BlitProgramCache_ReusedAcrossProcesses`: the first run writes an entry; the second
     gives correct results and leaves the entry's contents, inode and modification time
     unchanged, which a rebuild from source would not; after the entry is truncated, the third
     run still gives correct results and the entry is written again.
   - `Unit_BlitProgramCache_UnusableCodeObject`: an entry with a valid header and hash whose
     payload is not a code object. The run gives correct results and the entry is replaced.
   - `Unit_BlitProgramCache_Disabled`: with `ROC_BLIT_PROGRAM_CACHE=0`, and with
     `AMD_COMGR_CACHE=0`, results are correct and nothing is written.
2. Existing hip-tests `Unit_hipMemcpy*` and `Unit_hipMemset*` (273 cases).
3. A separate copy/fill check: 81 comparisons over 12 sizes from 1 byte to 64 MiB, on a miss and
   on a hit; and the same with Comgr hidden from the runtime's scan of loaded libraries by an
   `LD_PRELOAD` shim.
4. Start-up time of a minimal HIP program, 30 interleaved runs.
5. Done on the first commit's `device.cpp` on an earlier base (be2d0cfbda), not repeated since:
   - entries that were truncated, had a flipped byte, were garbage, or were forged with a valid
     header around a non-ELF or junk ELF payload;
   - an entry that was a symlink or group-writable; a world-writable or read-only cache
     directory; no `HOME` and no `XDG_CACHE_HOME`;
   - `GPU_ENABLE_WAVE32_MODE=0` and `GPU_ENABLE_WGP_MODE=0`, which must give separate entries;
   - pruning, with entries and temporary files of various ages.
6. Changed lines checked with clang-format 18.1.4.
7. A mutation check of the new tests: a build in which the entry is never read.
8. The build ID reader, against `readelf -n` for every library loaded in a HIP process.

## Test Result

| | `develop` | this change |
|---|---|---|
| `Unit_BlitProgramCache_*` | 1 of 3 (no entry is written) | 3 of 3, in 5 of 5 runs |
| Same tests, entry never read (item 7) | — | `ReusedAcrossProcesses` fails on the inode and time check; the contents check alone passes |
| `Unit_hipMemcpy*`, `Unit_hipMemset*` | 231 passed, 1 failed, 41 skipped | 231 passed, 1 failed, 41 skipped |
| Copy/fill check, miss and hit | 81 of 81 | 81 of 81 |
| Copy/fill check, Comgr hidden | — | 81 of 81, no entry written |
| Build IDs read, against `readelf` | — | 20 of 20 match; 1 library has none |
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
