#!/usr/bin/env python3
"""Interleaved A/B runs of hipbench: one run of each configuration in turn, medians at the end.

  ab.py HIPBENCH RUNS NAME=LD_LIBRARY_PATH [NAME=LD_LIBRARY_PATH ...]

The order of the configurations is reversed on every other round, and runs are 250 ms apart
(see runbench.py for why). Interleaving keeps drift, such as another job starting, from landing
on one configuration only.
"""
import os, re, statistics, subprocess, sys, time
binary, runs = sys.argv[1], int(sys.argv[2])
cfgs = [a.split('=', 1) for a in sys.argv[3:]]        # name=LD_LIBRARY_PATH
def once(libs):
    t0 = time.time_ns(); env = dict(os.environ, LD_LIBRARY_PATH=libs, T0NS=str(t0))
    p = subprocess.run([binary, 'first'], env=env, capture_output=True, text=True)
    wall = (time.time_ns() - t0) / 1e6; o = p.stdout
    m = re.search(r'exec->main ([\d.]+) ms \| hipInit ([\d.]+)', o); f = re.search(r'exec->first result ([\d.]+)', o)
    h = re.search(r'h2d ([\d.]+) /', o); ok = 'result=5 (expect 5)' in o
    return dict(wall=wall, pre=float(m.group(1)), init=float(m.group(2)), first=float(f.group(1)), h2d=float(h.group(1)), ok=ok)
for n, l in cfgs: once(l)
res = {n: [] for n, _ in cfgs}
for i in range(runs):
    for n, l in (cfgs if i % 2 == 0 else cfgs[::-1]):
        time.sleep(0.25); res[n].append(once(l))
print(f"{'config':22s} {'wall':>8s} {'pre-main':>9s} {'hipInit':>8s} {'1st h2d':>8s} {'to result':>10s}   (medians of {runs}, ms)   ok")
for n, _ in cfgs:
    r = res[n]; md = lambda k: statistics.median(x[k] for x in r)
    print(f"{n:22s} {md('wall'):8.2f} {md('pre'):9.2f} {md('init'):8.2f} {md('h2d'):8.2f} {md('first'):10.2f}   min wall {min(x['wall'] for x in r):.1f}   {all(x['ok'] for x in r)}")
