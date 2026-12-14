#!/usr/bin/env python3
"""Builds TEST-RECORD.md and test-record.csv: what every test did on the old system and the new.

  make_test_record.py [--build DIR]

Reads the raw logs kept under the build folder (they are not in the repository):

  session-tmp-2026-12-12/   the runs of 11 and 12 December 2026 on Fedora 42, kernel 6.19
  checks/NAME/              the latest run_checks.sh run of each variant on the current system

The CSV has one row per test and one column per run. The Markdown file has the totals, every
test whose result is not the same in all runs, and what is known about each of those.
"""
import argparse, csv, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))

# Tests that did not exist yet in a run of their suite.
NOT_YET = {("blit cache", "Unit_BlitProgramCache_UnusableCodeObject"): {"old cache"}}

# (column name, system, what was run, log files per suite)
OLD = "session-tmp-2026-12-12"
RUNS = [
    ("old develop", "old", "develop 5c7464188b, 12 Dec 07:31",
     dict(rocrtst=f"{OLD}/full_develop.txt", disc=f"{OLD}/disc_develop.txt",
          aie=[f"{OLD}/aie3_test_error_callback_develop.txt", f"{OLD}/aie3_test_memory_develop.txt",
               f"{OLD}/aie3_test_pointer_info_develop.txt"],
          hip=f"{OLD}/mem_develop.txt")),
    ("old clock", "old", "clock change, first commit, 12 Dec 07:33",
     dict(rocrtst=f"{OLD}/full_clock.txt")),
    ("old npu", "old", "NPU change, first commit, 12 Dec 07:39",
     dict(rocrtst=f"{OLD}/full_npu.txt", disc=f"{OLD}/disc_npu.txt",
          aie=[f"{OLD}/aie3_test_error_callback_npu.txt", f"{OLD}/aie3_test_memory_npu.txt",
               f"{OLD}/aie3_test_pointer_info_npu.txt"])),
    ("old cache", "old", "cache change, first commit, 12 Dec 07:52",
     dict(hip=f"{OLD}/mem_cache.txt", cache=f"{OLD}/bc_1.txt")),
    ("old clock 2", "old", "clock change with review follow-up, 12 Dec 11:28; another job held 40 GiB of GPU memory",
     dict(rocrtst=f"{OLD}/full_clock2.txt")),
    ("old npu 2", "old", "NPU change with review follow-up, 12 Dec 11:30; another job held 40 GiB of GPU memory",
     dict(rocrtst=f"{OLD}/full_npu2.txt",
          aie=[f"{OLD}/aie4_test_discovery.txt", f"{OLD}/aie4_test_error_callback.txt",
               f"{OLD}/aie4_test_memory.txt", f"{OLD}/aie4_test_pointer_info.txt"])),
]
for name, what in [("develop", "develop 5c7464188b"), ("clock", "clock change, both commits"),
                   ("npu", "NPU change, all three commits"), ("cache", "cache change, both commits"),
                   ("all", "the three changes together on 5c7464188b"),
                   ("fast", "branch fast-start (older base be2d0cfbda)")]:
    d = f"checks/{name}"
    RUNS.append((f"new {name}", "new", what,
                 dict(rocrtst=f"{d}/rocrtst.txt", hip=f"{d}/hip-memory.txt", cache=f"{d}/blit-cache.txt",
                      aie=[f"{d}/test_discovery.txt", f"{d}/test_error_callback.txt",
                           f"{d}/test_memory.txt", f"{d}/test_pointer_info.txt"])))


def gtest(path):
    """Test name -> pass / FAIL / skipped, from a GoogleTest log."""
    out = {}
    if not os.path.exists(path):
        return out
    for line in open(path, errors="replace"):
        m = re.match(r"\[ +(OK|FAILED|SKIPPED) +\] ([A-Za-z0-9_]+\.[A-Za-z0-9_/]+)(?: \(\d+ ms\))?\s*$", line)
        if m:
            out[m.group(2)] = {"OK": "pass", "FAILED": "FAIL", "SKIPPED": "skipped"}[m.group(1)]
    return out


def catch(path):
    """Totals and the names of failed tests from a Catch2 console log (it names only failures)."""
    if not os.path.exists(path):
        return None
    text = open(path, errors="replace").read()
    # A failing test is announced by its name on a line of its own before "FAILED:".
    failed, last = set(), None
    for line in text.split("\n"):
        if re.match(r"^Unit_[A-Za-z0-9_]+$", line):
            last = line
        elif ": FAILED:" in line and last:
            failed.add(last)
    failed = sorted(failed)
    m = None
    for m in re.finditer(r"^test cases: +(\d+) \|(.*)$", text, re.M):
        pass
    if m:
        parts = dict((k, int(v)) for v, k in re.findall(r"(\d+) (passed|failed|skipped)", m.group(2)))
        return dict(total=int(m.group(1)), passed=parts.get("passed", 0), failed=parts.get("failed", 0),
                    skipped=parts.get("skipped", 0), names=failed)
    m = None
    for m in re.finditer(r"^All tests passed \((\d+) assertions? in (\d+) test cases?\)", text, re.M):
        pass
    if m:
        return dict(total=int(m.group(2)), passed=int(m.group(2)), failed=0, skipped=0, names=[])
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=os.path.expanduser("~/Development/rocm-fast-start-build"))
    a = ap.parse_args()
    p = lambda rel: os.path.join(a.build, rel)

    cols = [r[0] for r in RUNS]
    per_test = {}   # (suite, test) -> {column: result}
    totals = {}     # (suite, column) -> text
    hip_failed = {}
    for col, _system, _what, logs in RUNS:
        if "rocrtst" in logs:
            r = gtest(p(logs["rocrtst"]))
            for t, v in r.items():
                per_test.setdefault(("rocrtst", t), {})[col] = v
            if r:
                totals[("rocrtst", col)] = f"{sum(v == 'pass' for v in r.values())} of {len(r)}"
        npu = {}
        for f in logs.get("aie", []) + ([logs["disc"]] if "disc" in logs else []):
            npu.update(gtest(p(f)))
        for t, v in npu.items():
            per_test.setdefault(("NPU", t), {})[col] = v
        if npu:
            totals[("NPU", col)] = f"{sum(v == 'pass' for v in npu.values())} of {len(npu)}"
        for suite, key in (("HIP memcpy/memset", "hip"), ("blit cache", "cache")):
            if key in logs:
                c = catch(p(logs[key]))
                if c:
                    totals[(suite, col)] = (f"{c['passed']} of {c['total']}" +
                                            (f", {c['failed']} failed" if c["failed"] else "") +
                                            (f", {c['skipped']} skipped" if c["skipped"] else ""))
                    for n in c["names"]:
                        hip_failed.setdefault((suite, n), set()).add(col)

    with open(os.path.join(HERE, "test-record.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["suite", "test"] + cols)
        for (suite, test) in sorted(per_test):
            w.writerow([suite, test] + [per_test[(suite, test)].get(c, "") for c in cols])
        for (suite, test) in sorted(hip_failed):
            w.writerow([suite, test] + [("FAIL" if c in hip_failed[(suite, test)] else
                                         ("" if (suite, c) not in totals or c in NOT_YET.get((suite, test), ())
                                          else "not failed")) for c in cols])

    differing = []
    for (suite, test) in sorted(per_test):
        vals = per_test[(suite, test)]
        in_runs = sum((suite, c) in totals for c in cols)
        if any(v != "pass" for v in vals.values()) or len(vals) < in_runs:
            differing.append((suite, test))

    notes_path = os.path.join(HERE, "test-record-notes.md")
    notes = open(notes_path).read() if os.path.exists(notes_path) else ""
    with open(os.path.join(HERE, "TEST-RECORD.md"), "w") as f:
        f.write(notes.rstrip() + "\n\n" if notes else "# Test record\n\n")
        f.write("## Runs\n\n| Column | System | What was run |\n|---|---|---|\n")
        for col, system, what, _ in RUNS:
            f.write(f"| {col} | {system} | {what} |\n")
        f.write("\n## Totals\n\nPassed of run, per suite. Blank: that suite was not run in that run.\n\n")
        suites = ["rocrtst", "NPU", "HIP memcpy/memset", "blit cache"]
        f.write("| Run | " + " | ".join(suites) + " |\n|---|" + "---|" * len(suites) + "\n")
        for col in cols:
            f.write(f"| {col} | " + " | ".join(totals.get((s, col), "") for s in suites) + " |\n")
        f.write("\n## Tests that did not pass in every run\n\n")
        f.write("`-` : not part of that run. Every test not listed here passed in every run it was "
                "part of; the full table is `test-record.csv`.\n\n")
        f.write("| Suite | Test | " + " | ".join(cols) + " |\n|---|---|" + "---|" * len(cols) + "\n")
        for suite, test in differing:
            f.write(f"| {suite} | `{test}` | " +
                    " | ".join(per_test[(suite, test)].get(c, "-") for c in cols) + " |\n")
        for (suite, test) in sorted(hip_failed):
            f.write(f"| {suite} | `{test}` | " +
                    " | ".join(("FAIL" if c in hip_failed[(suite, test)] else
                                ("-" if (suite, c) not in totals or c in NOT_YET.get((suite, test), ())
                                 else "not failed")) for c in cols) + " |\n")
    print(f"{len(per_test)} tests in {len(cols)} runs; {len(differing) + len(hip_failed)} differ; wrote "
          f"TEST-RECORD.md and test-record.csv")


if __name__ == "__main__":
    main()
