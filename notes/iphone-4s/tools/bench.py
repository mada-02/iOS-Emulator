"""bench.py DEVICE APP[,APP...] SNAPSHOT [SCENE...] [-r RUNS] [-p] [-e NAME=VALUE]... : an iPad's speed, A/B between app builds (runs alternate).
From a `home` snapshot (portrait, unlocked), one run per scene:
  pages     drags between home screen pages, back and forth: frames a second and the gaps between them
  settings  opens Settings and scrolls its list the same way
  idle      touches nothing: what a still home screen costs
  launch    opens Settings, then Safari: seconds from each press until the screen is still
  cpu       a loop seven times, then 30 process starts, in bash (jailbroken devices): the loop's median and all times, in seconds
-p samples the engine's threads during the drags (hostprof.py; log/bench-*.prof), which costs speed. The LT_ and IT_ switches go in with -e.
A line per run, then each app's median. Not beside another emulator or a build."""
import json, os, re, statistics, subprocess, sys, time
import ctypes; ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)
tools = os.path.dirname(os.path.abspath(__file__))
work = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tools))), "EXTERNAL", "build", "a5-work")
argv, runs, sample, extra = sys.argv[1:], 1, False, {}
while "-e" in argv: i = argv.index("-e"); n, v = argv[i + 1].split("=", 1); extra[n] = v; del argv[i:i + 2]
if "-r" in argv: i = argv.index("-r"); runs = int(argv[i + 1]); del argv[i:i + 2]
if "-p" in argv: argv.remove("-p"); sample = True
device, apps, snapshot = argv[0], argv[1].split(","), argv[2]; scenes = argv[3:] or ["pages", "settings"]
panel = lambda x, y: (y / 1024, 1 - x / 768)
swipe = lambda a, b, t, takes: ["--swipe", "%.4f,%.4f,%.4f,%.4f,%g,%g" % (*panel(*a), *panel(*b), t, takes)]
button = lambda t: ["--send", "%g" % t, '{"cmd":"button","button":0,"down":true}', "--send", "%g" % (t + .15), '{"cmd":"button","button":0,"down":false}']
SETTINGS, SAFARI = (650, 605), (297, 958)

def frames(path):
    lines = open(path).read().splitlines(); start = int(lines[0].split("begin-ns=")[1])
    return [(int(l.split()[0]) - start) / 1e9 for l in lines[1:] if not l.startswith("#") and l.split()[1] == "publish"]

def run(app, scene, n):
    tag = "bench-%s-%s-%s" % (device, app, scene); trace = os.path.join(work, "log", tag + ".tsv"); shot = os.path.join(work, "shots", tag + ".png")
    for f in (trace, shot):
        if os.path.exists(f): os.remove(f)
    a = []; first, count = {"settings": (10, 8), "idle": (4, 0)}.get(scene, (4, 8))
    if scene == "launch":
        marks = [4, 10, 13]; a += swipe(SETTINGS, SETTINGS, 4, .1) + button(10) + swipe(SAFARI, SAFARI, 13, .1); end = 21
    elif scene == "cpu":
        work_ = "TIMEFORMAT=%%R; for k in 1 2 3 4 5 6 7; do time for ((i=0;i<%s;i++)); do :; done; done; time for ((i=0;i<30;i++)); do /bin/ls / >/dev/null; done" % os.environ.get("BENCH_LOOP", "12000")
        a += ["--request", "20", json.dumps({"cmd": "shell", "command": "/bin/bash -c '%s' 2>&1" % work_})]; end = 34
    else:
        if scene == "settings": a += swipe(SETTINGS, SETTINGS, 4, .1)
        ends = ((700, 236), (68, 236)) if scene == "pages" else ((160, 860), (160, 260))
        for i in range(count): a += swipe(ends[i % 2], ends[1 - i % 2], first + i * .01, 1.0)
        end = first + 1.35 * (count or 6)
    args = [os.path.join(work, app, "iOS-Emulator.exe"), "--run", device.ljust(32, "0"), "--snapshot", snapshot, "--seconds", "%g" % (end + 1.5)] + a + ["--shot", "%g" % (end - .4), shot]
    env = dict(os.environ, IOS_EMULATOR_DATA=os.path.join(work, "data"), LT_FRAME_PATH=trace, **extra)
    p = subprocess.Popen(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    if sample:
        prof = subprocess.Popen([sys.executable, os.path.join(tools, "hostprof.py"), "auto", "8", "%g" % {"launch": 14.5, "cpu": 22}.get(scene, first + 4), os.path.join(work, app, "resources", "libqemu-arm.dll")] + os.environ.get("BENCH_CALLERS", "").split(),
                                stdout=open(os.path.join(work, "log", tag + ".prof"), "w"), stderr=subprocess.STDOUT)
    out = p.communicate(timeout=end + 90)[0]
    if sample: prof.wait()
    if scene == "cpu":
        got = [float(x) for x in re.findall(r"(?<!\d)\d+\.\d{3}(?!\d)", out)]; print("%-8s cpu      loop %.2f s of %s; process starts %.2f s" % (app, statistics.median(got[:-1]), got[:-1], got[-1]) if len(got) > 1 else out[-300:], flush=True); return statistics.median(got[:-1]) if len(got) > 1 else None
    if not os.path.exists(trace): print(app, scene, "no trace:", out[-400:]); return None
    t = frames(trace); zero = t[0] if t else 0
    if scene == "launch":
        def quiet(m, last):                     # the first picture after m that nothing follows for 0.7 s
            x = [v for v in t if m + .3 <= v < last] + [last]; return next((a for a, b in zip(x, x[1:]) if b - a > .7), last) - m
        got = [quiet(m, n) for m, n in zip(marks, marks[1:] + [end])]
        print("%-8s launch   Settings %.1f s, Safari %.1f s" % (app, got[0], got[2]), flush=True); return got[0] + got[2]
    shown = [x for x in t if first + 1 <= x <= end - 1]; gaps = [(b - a) * 1000 for a, b in zip(shown, shown[1:])]
    if len(gaps) < 3: print(app, scene, "nothing moved"); return 0
    q = sorted(gaps); fps = 1000 * len(gaps) / sum(gaps)
    print("%-8s %-8s %5.1f fps; gap median %3.0f ms, 90%% %3.0f, worst %4.0f; %d over 100 ms" % (app, scene, fps, statistics.median(q), q[int(len(q) * .9)], q[-1], sum(g > 100 for g in q)), flush=True)
    return fps

results = {}
for n in range(runs):
    for scene in scenes:
        for app in (apps if n % 2 == 0 else apps[::-1]):
            v = run(app, scene, n)
            if v is not None: results.setdefault((scene, app), []).append(v)
            time.sleep(1)
if runs > 1:
    for (scene, app), v in sorted(results.items()): print("median %-8s %-8s %.2f of %s" % (scene, app, statistics.median(v), " ".join("%.2f" % x for x in v)))
