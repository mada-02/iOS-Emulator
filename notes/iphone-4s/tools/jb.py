"""jb.py DEVICE [APP] [SNAPSHOT] [COMMAND...] : is a jailbroken test device's jailbreak whole? From a lock screen snapshot it
unlocks, shoots the home screen (shots/jb-DEVICE.png) and asks the root shell about Cydia, dpkg, Substrate and the root volume.
With COMMANDs it runs those instead. Python quotes the JSON right, which Start-Process and .cmd files don't."""
import json, os, re, subprocess, sys
tools = os.path.dirname(os.path.abspath(__file__))
work = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tools))), "EXTERNAL", "build", "a5-work")
device = sys.argv[1]; app = sys.argv[2] if len(sys.argv) > 2 else "appr"; snapshot = sys.argv[3] if len(sys.argv) > 3 else "booted"
record = os.path.join(work, "data", "library", "records", device.ljust(32, "0"))
version = re.search(r'"version"\s*:\s*"(\d+)\.', open(os.path.join(record, "base", "device.lock.json")).read())
y = 0.88 if version and int(version.group(1)) < 7 else 0.835          # the slider moved up with 7.x
checks = sys.argv[4:] or [
    "id; mount | grep ' / '; touch /.w && rm /.w && echo root volume writable",
    "ls -ld /Applications/Cydia.app /var/lib/cydia; ls /var/root/Media/Cydia/AutoInstall 2>&1",
    "dpkg -l | grep -c ^ii; dpkg -l | grep -i substrate; dpkg --audit",
    "ls /Library/MobileSubstrate/DynamicLibraries; launchctl list | grep -i -e cydia -e substrate -e BTServer",
]
shot = lambda n: os.path.join(work, "shots", "jb-%s%s" % (device, n))
button = lambda t, down: ["--send", t, json.dumps({"cmd": "button", "button": 0, "down": down})]
args = [os.path.join(work, app, "iOS-Emulator.exe"), "--run", device.ljust(32, "0"), "--snapshot", snapshot,
        "--seconds", str(34 + 3 * len(checks)), *button("9", True), *button("9.2", False),
        "--swipe", "0.15,%g,0.95,%g,12,0.6" % (y, y), "--shot", "17", shot("-a.png"),
        "--swipe", "0.9,0.235,0.1,0.235,18,0.4", "--shot", "22", shot("-b.png")]
for i, c in enumerate(checks): args += ["--request", str(26 + 3 * i), json.dumps({"cmd": "shell", "command": c})]
env = dict(os.environ, IOS_EMULATOR_DATA=os.path.join(work, "data"))
out = subprocess.run(args, env=env, capture_output=True, text=True, errors="replace").stdout
open(shot(".out"), "w", encoding="utf8").write(out)
for reply in re.findall(r"^\{.*?^\}", out, re.S | re.M):
    r = json.loads(reply); n = r.get("id", 0)
    print("$", checks[n - 1] if 0 < n <= len(checks) else n)
    print(r["result"].get("output", r["result"]) if r.get("ok") else r)
subprocess.run([sys.executable, os.path.join(tools, "montage.py"), shot(".png"), shot("-a.png"), shot("-b.png")])
