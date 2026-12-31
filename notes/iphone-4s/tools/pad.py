"""pad.py DEVICE APP SNAPSHOT|boot[=SECONDS] : an iPad's checks in one run of a minute, from a `home` snapshot (portrait, unlocked) or a
real boot, unlocked after SECONDS (70), which the web page needs on iOS 7 and later: a snapshot saved offline stays offline there. It opens a web page
in Safari (Wi-Fi, with the internet on), turns the iPad on its side, and asks for lockdown's info, the files, and the services that
matter with their PIDs and exit codes. shots/pad-<device>.png shows home, the page, and the page on its side. touch.py measures taps."""
import ctypes, json, os, re, subprocess, sys
ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)      # the PC doesn't fall asleep during this run: that ruins it
tools = os.path.dirname(os.path.abspath(__file__))
work = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tools))), "EXTERNAL", "build", "a5-work")
device, app, snapshot = sys.argv[1:4]
lock = open(os.path.join(work, "data", "library", "records", device.ljust(32, "0"), "base", "device.lock.json")).read()
major = int(re.search(r'"version"\s*:\s*"(\d+)\.', lock).group(1))
icon = {6: (120, 958), 7: (471, 958)}.get(major, (297, 958))      # Safari in the dock, as in touch.py
panel = lambda x, y: (y / 1024, 1 - x / 768)
hold = lambda x, y, t: ["--swipe", "%.4f,%.4f,%.4f,%.4f,%s,0.1" % (*panel(x, y), *panel(x, y), t)]
send = lambda t, **command: ["--send", str(t), json.dumps(command)]
boot = float((snapshot.split("=") + ["70"])[1]) + 8 if snapshot.startswith("boot") else 0      # what a boot adds to every time
slow = 8 if major >= 9 else 0      # 9.x takes longer to open Safari
shots = [os.path.join(work, "shots", "pad-%s-%s.png" % (device, n)) for n in "abc"]
for s in shots:
    if os.path.exists(s): os.remove(s)
asks = [{"cmd": "shell", "command": "/bin/launchctl list", "sh": False}, {"cmd": "info"}, {"cmd": "files.list", "path": "/"}]
args = [os.path.join(work, app, "iOS-Emulator.exe"), "--run", device.ljust(32, "0"), "--seconds", str(60 + boot + slow), "--internet"]
if boot:
    slide = [*panel(290, 960), *panel(540, 960)] if major < 7 else [*panel(60, 930), *panel(700, 930)]
    args += [*send(boot - 8, cmd="button", button=0, down=True), *send(boot - 7.8, cmd="button", button=0, down=False)]
    if major >= 8:                                              # "Trust This Computer?", whenever it comes up
        for t in (boot + 5, boot + 34): args += hold(324, 555, t)
    # twice, as a busy PC can miss one; the second is quick, or on an unlocked iPad it holds an icon until they all shake
    for t, takes in ((boot - 5, 0.6), (boot - 1, 0.2)): args += ["--swipe", "%.4f,%.4f,%.4f,%.4f,%s,%s" % (*slide, t, takes)]
else: args += ["--snapshot", snapshot]
args += ["--shot", str(7 + boot), shots[0], *hold(*icon, 8 + boot)]
boot += slow
# the field needs a moment: on a busy new device it selects its text late, and what was typed before that is lost
args += [*hold(300, 42, 14 + boot), *send(20 + boot, cmd="type", text="http://example.com/")]
# Go stays grey until a key is pressed: "-", then Go
for point, t in (((442, 990), 23), ((710, 861), 25)): args += hold(*point, t + boot)
args += ["--shot", str(38 + boot), shots[1], *send(39 + boot, cmd="motion", x=9.8, y=0, z=0), "--shot", str(44 + boot), shots[2]]
for i, ask in enumerate(asks): args += ["--request", str(45 + i + boot), json.dumps(ask)]
run = subprocess.run(args, env=dict(os.environ, IOS_EMULATOR_DATA=os.path.join(work, "data")), capture_output=True, text=True, errors="replace", timeout=140 + boot)
print(device, "exit", run.returncode)
for reply in re.findall(r"^\{.*?^\}", run.stdout, re.S | re.M):
    r = json.loads(reply); v = r.get("result"); n = r.get("id", 0)
    if not r.get("ok"): print(asks[n - 1]["cmd"], "failed:", r.get("error"))
    elif n == 1: print("\n".join(l for l in v["output"].splitlines() if re.search(r"SpringBoard$|backboardd|mediaserverd|com\.qemu|wifid|BTServer$|lockdownd", l)))
    elif n == 2: print({k: v.get(k) for k in ("ProductType", "ProductVersion", "WiFiAddress", "BatteryCurrentCapacity", "ActivationState")})
    else: print("files:", [f["name"] for f in v])
subprocess.run([sys.executable, os.path.join(tools, "montage.py"), os.path.join(work, "shots", "pad-%s.png" % device), *[s for s in shots if os.path.exists(s)]])
