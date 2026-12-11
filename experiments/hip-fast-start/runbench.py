#!/usr/bin/env python3
"""Run hipbench repeatedly and report medians of the startup / first-use costs.

  runbench.py --libs DIR[:DIR...] [--runs N] [--cold] [--evict PATH ...] [--label NAME]
              [--env K=V ...] [--json FILE --key NAME] BINARY

Three kinds of start are measured:

  warm       runs 250 ms apart. The pause matters: opening /dev/kfd waits for the kernel to
             finish tearing down the previous HIP process, so back-to-back runs measure that.
  idle-cold  (--cold) 6 s idle before each run, which lets the NPU (amdxdna, 5 s autosuspend)
             go back to runtime suspend. This is what a one-off process meets.
  disk-cold  (--cold --evict ...) additionally drops the page cache of the given files and
             directories with posix_fadvise(DONTNEED), approximating a start after boot.
"""
import argparse, json, os, re, statistics, subprocess, sys, time

NPU_STATUS = "/sys/class/accel/accel0/device/power/runtime_status"


def npu_status():
    try:
        return open(NPU_STATUS).read().strip()
    except OSError:
        return "absent"


def wait_npu_suspended(timeout=30.0):
    t0 = time.time()
    while npu_status() not in ("suspended", "absent"):
        if time.time() - t0 > timeout:
            return False
        time.sleep(0.25)
    return True


def evict(paths):
    """Drop the page cache for every regular file under the given paths (no root needed)."""
    n = 0
    for root in paths:
        walk = os.walk(root) if os.path.isdir(root) else [(os.path.dirname(root), [], [os.path.basename(root)])]
        for d, _, files in walk:
            for f in files:
                p = os.path.join(d, f)
                if os.path.islink(p) or not os.path.isfile(p):
                    continue
                try:
                    fd = os.open(p, os.O_RDONLY)
                    os.fsync(fd)
                    os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED)
                    os.close(fd)
                    n += 1
                except OSError:
                    pass
    return n


def run_once(binary, env, sections):
    t0 = time.time_ns()
    e = dict(env, T0NS=str(t0))
    p = subprocess.run([binary] + sections, env=e, capture_output=True, text=True)
    wall = (time.time_ns() - t0) / 1e6
    out = p.stdout
    r = {"wall": wall, "rc": p.returncode}
    m = re.search(r"exec->main ([\d.]+) ms \| hipInit ([\d.]+)", out)
    if m:
        r["exec_to_main"], r["hipInit"] = float(m.group(1)), float(m.group(2))
    m = re.search(r"\[first\] malloc ([\d.]+) / ([\d.]+) \| h2d ([\d.]+) / ([\d.]+) \| kernel ([\d.]+) / ([\d.]+) \| d2h ([\d.]+)", out)
    if m:
        r["first_malloc"], r["first_h2d"], r["first_kernel"], r["first_d2h"] = (
            float(m.group(1)), float(m.group(3)), float(m.group(5)), float(m.group(7)))
    m = re.search(r"exec->first result ([\d.]+)", out)
    if m:
        r["exec_to_first_result"] = float(m.group(1))
    m = re.search(r"exec->end of main ([\d.]+)", out)
    if m:
        r["teardown"] = wall - float(m.group(1))
    m = re.search(r"result=(\S+) \(expect 5\)", out)
    r["correct"] = bool(m and m.group(1) == "5")
    return r, out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("--libs", required=True)
    ap.add_argument("--runs", type=int, default=15)
    ap.add_argument("--cold", action="store_true")
    ap.add_argument("--label", default="")
    ap.add_argument("--env", action="append", default=[])
    ap.add_argument("--sections", default="first")
    ap.add_argument("--show", action="store_true", help="print raw output of the last run")
    ap.add_argument("--gap-ms", type=float, default=250.0,
                    help="pause between warm runs, so the kernel has finished tearing down the "
                         "previous process (opening /dev/kfd otherwise waits for that)")
    ap.add_argument("--evict", action="append", default=[],
                    help="file or directory whose page cache is dropped before every run (disk-cold)")
    ap.add_argument("--json", help="append the medians of this configuration to a JSON-lines file")
    ap.add_argument("--key", default="", help="short identifier stored with --json, e.g. upstream")
    ap.add_argument("--idle-s", type=float, default=6.0, help="idle time before each cold run")
    a = ap.parse_args()

    env = dict(os.environ, LD_LIBRARY_PATH=a.libs)
    for kv in a.env:
        k, v = kv.split("=", 1)
        env[k] = v
    sections = a.sections.split(",") if a.sections else []
    rows, out = [], ""
    if not a.cold:
        run_once(a.binary, env, sections)  # one discarded warm-up
    for _ in range(a.runs):
        st = "n/a"
        if not a.cold:
            time.sleep(a.gap_ms / 1e3)
        if a.cold:
            time.sleep(a.idle_s)      # longer than the NPU's 5 s autosuspend delay
            wait_npu_suspended()
            st = npu_status()
        if a.evict:
            evict(a.evict + [a.binary])
        r, out = run_once(a.binary, env, sections)
        r["npu_before"] = st
        rows.append(r)
    keys = ["wall", "exec_to_main", "hipInit", "first_malloc", "first_h2d", "first_kernel", "first_d2h",
            "exec_to_first_result", "teardown"]
    ok = all(r["rc"] == 0 and r.get("correct") for r in rows)
    if a.evict:
        a.label += " + page cache evicted"
    mode = f"idle-cold ({a.idle_s:g} s idle, NPU suspended)" if a.cold else "warm"
    print(f"== {a.label or a.libs.split(':')[0]}  [{mode}, {a.runs} runs, results {'OK' if ok else 'BAD'}]")
    print("   " + "  ".join(f"{k:>20s}" for k in ["metric", "median ms", "min ms", "max ms"]))
    for k in keys:
        v = [r[k] for r in rows if k in r]
        if v:
            print("   " + "  ".join([f"{k:>20s}", f"{statistics.median(v):20.2f}", f"{min(v):20.2f}", f"{max(v):20.2f}"]))
    if a.json:
        rec = {"key": a.key or a.label, "label": a.label, "runs": a.runs, "ok": ok,
               "mode": "disk-cold" if a.evict else ("idle-cold" if a.cold else "warm"),
               "median": {k: statistics.median([r[k] for r in rows if k in r]) for k in keys
                          if any(k in r for r in rows)},
               "min": {k: min(r[k] for r in rows if k in r) for k in keys if any(k in r for r in rows)},
               "max": {k: max(r[k] for r in rows if k in r) for k in keys if any(k in r for r in rows)}}
        with open(a.json, "a") as f:
            f.write(json.dumps(rec) + "\n")
    if a.show:
        print(out)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
