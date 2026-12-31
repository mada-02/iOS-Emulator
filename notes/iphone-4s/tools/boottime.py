"""boottime.py DEVICE APP[,APP...] ROUNDS [PROFILE_AT] : seconds from the start of the engine until the screen shows more than the
boot logo (a screenshot every 3 s), alternating app builds, one at a time. A run ends there without shutting iOS down, and each starts from the same copy
of the device's state: throwaway clones only. With PROFILE_AT the engine's threads are sampled for 8 s from then on (log/boot-*.prof)."""
import os, shutil, statistics, subprocess, sys, time
import ctypes; ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)
tools = os.path.dirname(os.path.abspath(__file__)); work = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tools))), "EXTERNAL", "build", "a5-work")
device, apps, rounds = sys.argv[1], sys.argv[2].split(","), int(sys.argv[3]); at = sys.argv[4] if len(sys.argv) > 4 else None
record = os.path.join(work, "data", "library", "records", device.ljust(32, "0")); state, kept = os.path.join(record, "state"), os.path.join(record, "state-kept")
shot = os.path.join(work, "shots", "boot-" + device + "-%d.png"); found = {a: [] for a in apps}
if not os.path.exists(kept): shutil.copytree(state, kept)
for n in range(rounds):
    for app in apps if n % 2 == 0 else apps[::-1]:
        shutil.rmtree(state); shutil.copytree(kept, state)
        for s in range(24, 198, 3):
            if os.path.exists(shot % s): os.remove(shot % s)
        begin = time.time()
        p = subprocess.Popen([os.path.join(work, app, "iOS-Emulator.exe"), "--run", device.ljust(32, "0"), "--seconds", "200"] + sum((["--shot", str(s), shot % s] for s in range(24, 198, 3)), []), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                             env=dict(os.environ, IOS_EMULATOR_DATA=os.path.join(work, "data")))
        if at: prof = subprocess.Popen([sys.executable, os.path.join(tools, "hostprof.py"), "auto", "8", at, os.path.join(work, app, "resources", "libqemu-arm.dll")], stdout=open(os.path.join(work, "log", "boot-%s.prof" % app), "w"), stderr=subprocess.STDOUT)
        def drawn(): return next((s for s in range(24, 198, 3) if os.path.exists(shot % s) and os.path.getsize(shot % s) > 60000), None)
        while time.time() - begin < 205 and not drawn(): time.sleep(.5)
        time.sleep(.5); found[app].append(drawn() or 999)
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], capture_output=True); p.wait(); time.sleep(2)
        if at: prof.wait()
        print("%-8s %.1f s" % (app, found[app][-1]), flush=True)
shutil.rmtree(state); os.rename(kept, state)
for a in apps: print("median %-8s %.1f of %s" % (a, statistics.median(found[a]), " ".join("%.1f" % x for x in found[a])))
