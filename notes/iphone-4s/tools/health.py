"""health.py DEVICE APP SNAPSHOT : is a build all right? Wakes a snapshot, takes shots/health-<device>.png and lists the services that
matter, with their PIDs and exit codes (about 40 s). Two devices may run side by side."""
import json, os, re, subprocess, sys
tools = os.path.dirname(os.path.abspath(__file__))
work = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tools))), "EXTERNAL", "build", "a5-work")
device, app, snapshot = sys.argv[1:4]
home = lambda t, down: ["--send", str(t), json.dumps({"cmd": "button", "button": 0, "down": down})]
args = [os.path.join(work, app, "iOS-Emulator.exe"), "--run", device.ljust(32, "0"), "--snapshot", snapshot, "--seconds", "34", *home(9, True),
        *home(9.2, False), "--shot", "14", os.path.join(work, "shots", "health-%s.png" % device),
        "--request", "25", json.dumps({"cmd": "shell", "command": "/bin/launchctl list", "sh": False})]
run = subprocess.run(args, env=dict(os.environ, IOS_EMULATOR_DATA=os.path.join(work, "data")), capture_output=True, text=True, errors="replace", timeout=90)
out = run.stdout.replace("\\n", "\n").replace("\\t", "\t"); print(device, "exit", run.returncode)
rows = [l for l in out.splitlines() if re.search(r"SpringBoard$|backboardd|mediaserverd|com\.qemu|wifid|BTServer$|lockdownd", l)]
print("\n".join(rows) if rows else out[-800:] + run.stderr[-300:])
