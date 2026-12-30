"""touch.py DEVICE APP SNAPSHOT : where do taps land on an iPad? From a `home` snapshot (portrait), opens Safari on a page that
writes down each touch, taps eleven points and takes shots/touch-<device>.png (about 55 s). Prints what the page should say, if every tap
is on its aim: a page with no viewport is 980 wide, and starts under Safari's bars (SAFARI). Off by a constant or a slope: the board's
MTSensorProfile (frame_* in the engine's ipod_touch_multitouch.c)."""
import json, os, re, subprocess, sys
tools = os.path.dirname(os.path.abspath(__file__))
work = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tools))), "EXTERNAL", "build", "a5-work")
device, app, snapshot = sys.argv[1:4]
lock = open(os.path.join(work, "data", "library", "records", device.ljust(32, "0"), "base", "device.lock.json")).read()
major = int(re.search(r'"version"\s*:\s*"(\d+)\.', lock).group(1))
SAFARI = {6: ((120, 958), 96), 7: ((471, 958), 98), 8: ((297, 958), 98)}      # by iOS version: its icon in the dock, the height of its bars
icon, bars = SAFARI[min(major, max(SAFARI))]
# No quotes in the page: typed into the address field, a quoted handler never runs.
page = ("data:text/html,<body style=font-size:32px;height:1180px ontouchstart=this.innerHTML=this.innerHTML.concat("
        "event.touches[0].clientX,String.fromCharCode(44),event.touches[0].clientY,String.fromCharCode(32,32))>go<br>")
aims = [(60, 200), (384, 200), (708, 200), (60, 560), (384, 560), (708, 560), (60, 980), (384, 980), (708, 980), (20, 400), (748, 800)]
panel = lambda x, y: (y / 1024, 1 - x / 768)          # the panel scans a quarter turn round
hold = lambda x, y, t: ["--swipe", "%.4f,%.4f,%.4f,%.4f,%s,0.1" % (*panel(x, y), *panel(x, y), t)]
shot = lambda t, name: ["--shot", str(t), os.path.join(work, "shots", name)]
args = [os.path.join(work, app, "iOS-Emulator.exe"), "--run", device.ljust(32, "0"), "--snapshot", snapshot, "--seconds", "46",
        *hold(*icon, 8), *hold(300, 42, 14), "--send", "17", json.dumps({"cmd": "type", "text": page})]
# Go stays grey until a key is pressed: "-", delete, Go
for point, t in (((442, 990), 19.5), ((731, 796), 20.7), ((710, 861), 22.5)): args += hold(*point, t)
for i, aim in enumerate(aims): args += ["--tap", "%.4f,%.4f,%s" % (*panel(*aim), 26 + 1.4 * i)]
args += shot(43, "touch-%s.png" % device)
run = subprocess.run(args, env=dict(os.environ, IOS_EMULATOR_DATA=os.path.join(work, "data")), capture_output=True, text=True, errors="replace", timeout=110)
print("exit", run.returncode); print("  ".join("%.0f,%.0f" % (x * 980 / 768, (y - bars) * 980 / 768) for x, y in aims))
