"""fps.py TRACE FROM TO : new pictures on the panel (LT_FRAME_PATH) between two times, in seconds since the engine started."""
import statistics, sys

path, begin, end = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
lines = open(path).read().splitlines()
start = int(lines[0].split("begin-ns=")[1])
events = [l.split() for l in lines[1:] if not l.startswith("#")]
t = {}
for e in events:
    t.setdefault(e[1], []).append((int(e[0]) - start) / 1e9)
if not lines[-1].startswith("# end"): print("INCOMPLETE TRACE")

pub = t.get("publish", [])
series = [sum(1 for x in pub if s <= x < s + 1) for s in range(int(pub[-1]) + 1)] if pub else []
print("per second:", " ".join(map(str, series)))
shown = [x for x in pub if begin <= x <= end]
gaps = [(b - a) * 1000 for a, b in zip(shown, shown[1:])]
if len(gaps) < 2: sys.exit("nothing moved between %g and %g s" % (begin, end))
q = sorted(gaps)
print("%.1f to %.1f s: %d frames, %.1f fps; gap median %.0f ms, 90%% %.0f, worst %.0f; %d over 100 ms" % (
    begin, end, len(shown), 1000 * len(gaps) / sum(gaps), statistics.median(q), q[int(len(q) * .9)], q[-1], sum(g > 100 for g in q)))
for a, b in (("present-begin", "present-end"), ("scan-begin", "scan-end"), ("vsync-begin", "vsync-end")):
    x = [v for v in t.get(a, []) if begin <= v <= end]; y = t.get(b, [])
    if x:
        import bisect
        d = [(y[i] - v) * 1000 for v in x if (i := bisect.bisect(y, v)) < len(y)]
        print("  %-14s %5.1f a second, %.2f ms each, worst %.1f" % (a[:-6], len(x) / (end - begin), statistics.mean(d), max(d)))
