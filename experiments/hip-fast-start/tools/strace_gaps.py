# Reads "strace -f -ttt -T" output and prints the slow system calls and the gaps between calls of
# the main thread:  strace_gaps.py TRACE [THRESHOLD_SECONDS]
import re,sys
rows=[]
for l in open(sys.argv[1]):
    m=re.match(r'(\d+)\s+(\d+\.\d+)\s+(.*)',l)
    if m: rows.append((int(m.group(1)),float(m.group(2)),m.group(3).rstrip()))
t0=rows[0][1]; main=rows[0][0]
thr=float(sys.argv[2]) if len(sys.argv)>2 else 0.001
prev_end=None
for pid,t,s in [r for r in rows if r[0]==main]:
    d=re.search(r'<(\d+\.\d+)>$',s); dur=float(d.group(1)) if d else 0
    if prev_end is not None and t-prev_end>thr:
        print(f"{(prev_end-t0)*1e3:8.2f} ms  ..userland gap {(t-prev_end)*1e3:6.2f} ms.. before: {s[:100]}")
    if dur>thr: print(f"{(t-t0)*1e3:8.2f} ms  SYSCALL {dur*1e3:7.2f} ms  {s[:120]}")
    if any(k in s for k in ('"/dev/kfd"','/dev/accel','write(1','exit_group','/dev/dri/render')): print(f"{(t-t0)*1e3:8.2f} ms  {s[:100]}")
    prev_end=t+dur
import collections
c=collections.Counter(s.split('(')[0] for _,_,s in rows)
print("syscall counts:",c.most_common(8)," threads:",len(set(r[0] for r in rows)))
