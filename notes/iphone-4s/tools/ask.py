"""ask.py DEVICE APP SNAPSHOT [@T] REQUEST... : sends developer requests to a snapshot of a test device and prints the answers.
A REQUEST is JSON ({"cmd":"info"}), or a program with arguments, run as root without a shell (a stock device has none).
They go out from T seconds on (8), 1.5 s apart. Python quotes the JSON right, which Start-Process and .cmd files don't."""
import json, os, re, subprocess, sys
tools = os.path.dirname(os.path.abspath(__file__))
work = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tools))), "EXTERNAL", "build", "a5-work")
device, app, snapshot = sys.argv[1:4]; rest = sys.argv[4:]
at = float(rest.pop(0)[1:]) if rest and rest[0].startswith("@") else 8
asks = [json.loads(r) if r.startswith("{") else {"cmd": "shell", "command": r, "sh": False} for r in rest]
args = [os.path.join(work, app, "iOS-Emulator.exe"), "--run", device.ljust(32, "0"), "--snapshot", snapshot,
        "--seconds", str(int(at + 1.5 * len(asks) + 6))]
for i, a in enumerate(asks): args += ["--request", str(at + 1.5 * i), json.dumps(a)]
env = dict(os.environ, IOS_EMULATOR_DATA=os.path.join(work, "data"))
out = subprocess.run(args, env=env, capture_output=True, text=True, errors="replace").stdout
for reply in re.findall(r"^\{.*?^\}", out, re.S | re.M):
    r = json.loads(reply); n = r.get("id", 0)
    print("$", rest[n - 1] if 0 < n <= len(rest) else n); v = r.get("result"); print((v.get("output", v) if isinstance(v, dict) else v) if r.get("ok") else r)
if not re.search(r"^\{", out, re.M): print(out[-800:])
