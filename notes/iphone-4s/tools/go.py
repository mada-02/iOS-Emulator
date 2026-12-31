"""go.py DEVICE APP SNAPSHOT|boot SECONDS ACTION@TIME... : one run of a test device, its replies readable and its shots in one picture
(shots/go-<device>.png). Actions: home, power, tap:X,Y, hold:X,Y, slide:X,Y,X2,Y2[,TAKES], type:TEXT, turn (landscape), sh:"PROGRAM ARGS"
(no shell: a full path), info, files, shot, volup, voldown, save:NAME (a snapshot to start from; with -i, or it stays offline),
rec and stop (records a video, and prints how loud each tenth of a second was). Points are fractions of the panel; with pt: in front (pt:tap:160,200) they are
iOS's points, on an iPad in portrait too. -i turns the internet on; -t EVENTS traces the engine; -g PATTERN filters the replies."""
import ctypes, json, os, re, subprocess, sys
ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)      # the PC doesn't fall asleep during this run: that ruins it
tools = os.path.dirname(os.path.abspath(__file__))
work = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tools))), "EXTERNAL", "build", "a5-work")
options, rest = {}, sys.argv[1:]
while "-i" in rest: rest.remove("-i"); options["i"] = True
for o in "tg":
    if "-" + o in rest: k = rest.index("-" + o); options[o] = rest[k + 1]; del rest[k:k + 2]
device, app, start, seconds = rest[:4]; record = device.ljust(32, "0")
lock = open(os.path.join(work, "data", "library", "records", record, "base", "device.lock.json")).read()
phone = re.search(r"n78ap|n94ap", lock); wide, tall = (320, 568 if "n78ap" in lock else 480) if phone else (768, 1024)
panel = lambda x, y: (x / wide, y / tall) if phone else (y / tall, 1 - x / wide)
args = [os.path.join(work, app, "iOS-Emulator.exe"), "--run", record, "--seconds", seconds]
if start != "boot": args += ["--snapshot", start]
if "i" in options: args += ["--internet"]
movie, shots, asks, send = None, [], [], lambda t, **c: ["--send", "%g" % t, json.dumps(c)]
for action in rest[4:]:
    what, t = action.rsplit("@", 1); t = float(t); points = what.startswith("pt:"); what = what[3:] if points else what
    name, _, value = what.partition(":")
    if name in ("tap", "hold", "slide"):
        n = [float(v) for v in value.split(",")]; ends = [n[:2], n[2:4] if name == "slide" else n[:2]]
        if points: ends = [panel(*e) for e in ends]
        takes = n[4] if len(n) > 4 else 0.6 if name == "slide" else 0.1
        args += ["--tap", "%.4f,%.4f,%g" % (*ends[0], t)] if name == "tap" else ["--swipe", "%.4f,%.4f,%.4f,%.4f,%g,%g" % (*ends[0], *ends[1], t, takes)]
    elif name in ("home", "power"): args += [*send(t, cmd="button", button=0 if name == "home" else 1, down=True), *send(t + .2, cmd="button", button=0 if name == "home" else 1, down=False)]
    elif name in ("volup", "voldown"): args += [*send(t, cmd="button", button=2 if name == "volup" else 3, down=True), *send(t + .2, cmd="button", button=2 if name == "volup" else 3, down=False)]
    elif name == "rec": movie = os.path.join(work, "shots", "go-%s.mp4" % device); args += send(t, cmd="record", to=movie)
    elif name == "save": args += ["--save-snapshot", "%g" % t, value]
    elif name == "stop": args += send(t, cmd="record")
    elif name == "type": args += send(t, cmd="type", text=value)
    elif name == "turn": args += send(t, cmd="motion", x=9.8, y=0, z=0)
    elif name == "shot": shots.append(os.path.join(work, "shots", "go-%s-%d.png" % (device, len(shots)))); args += ["--shot", "%g" % t, shots[-1]]
    else:
        ask = {"sh": {"cmd": "shell", "command": value, "sh": False}, "info": {"cmd": "info"}, "files": {"cmd": "files.list", "path": "/"}}[name]
        asks.append(what); args += ["--request", "%g" % t, json.dumps(ask)]
for s in shots:
    if os.path.exists(s): os.remove(s)
env = dict(os.environ, IOS_EMULATOR_DATA=os.path.join(work, "data"))
if "t" in options: env["IOS_EMULATOR_ENGINE_ARGS"] = options["t"]
run = subprocess.run(args, env=env, capture_output=True, text=True, errors="replace", timeout=float(seconds) + 90)
print(device, "exit", run.returncode, run.stdout.strip().splitlines()[-1:])
for reply in re.findall(r"^\{.*?^\}", run.stdout, re.S | re.M):
    r = json.loads(reply)
    if not r.get("id"): continue
    v = r.get("result"); text = r.get("error") or (v["output"] if isinstance(v, dict) and "output" in v else ", ".join(f["name"] for f in v) if isinstance(v, list) else json.dumps(v, indent=1))
    print("--", asks[r["id"] - 1] if r["id"] <= len(asks) else r.get("cmd"))
    print("\n".join(l for l in str(text).splitlines() if re.search(options.get("g", ""), l))[:4000])
if movie and os.path.exists(movie):     # AAC spends its bytes on sound: a silent packet has a few, a loud one hundreds
    import struct
    b = open(movie, "rb").read(); at = b.find(b"smhd"); at = b.find(b"stsz", at)
    same, count = struct.unpack_from(">II", b, at + 8); sizes = [same] * count if same else list(struct.unpack_from(">%dI" % count, b, at + 16))
    print("-- sound, bytes per packet:", " ".join(str(max(sizes[i:i + 5])) for i in range(0, count, 5)))
shots = [s for s in shots if os.path.exists(s)]
if shots: subprocess.run([sys.executable, os.path.join(tools, "montage.py"), os.path.join(work, "shots", "go-%s.png" % device), *shots])
