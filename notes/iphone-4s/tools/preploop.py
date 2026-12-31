"""preploop.py ID RESOURCES[,RESOURCES] TIMES [LOAD] : prepares a firmware again and again, one lane per resources folder (a5-work/<name>, or
"release" for the repository's), and stops each as soon as the first real boot has SpringBoard running. Says whether that boot loaded its
keybag, and keeps the folder of one that stopped (no new serial output for 40 s): prep/<id>-loop-<resources>-<n>. LOAD busy processes (3) disturb the timing."""
import json, os, shutil, subprocess, sys, threading, time
import ctypes; ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)
tools = os.path.dirname(os.path.abspath(__file__)); root = os.path.dirname(os.path.dirname(os.path.dirname(tools))); work = os.path.join(root, "EXTERNAL", "build", "a5-work")
ident, lanes, times = sys.argv[1], sys.argv[2].split(","), int(sys.argv[3]); load = int(sys.argv[4]) if len(sys.argv) > 4 else 3

def lane(name, k):
    r = os.path.join(root, "resources") if name == "release" else os.path.join(work, name); bad = 0
    e = next(x for x in json.load(open(os.path.join(r, "firmware-catalog.json"), encoding="utf-8"))["entries"] if x["id"] == ident)
    for n in range(1, times + 1):
        out = os.path.join(work, "prep", "%s-loop-%s%d-%d" % (ident, name, k, n)); os.makedirs(out)       # a new name: never over an old folder
        args = [os.path.join(r, "firmwarekit.exe"), "create", "--catalog", os.path.join(r, "firmware-catalog.json"), "--id", ident, "--ipsw",
                os.path.join(work, "ipsw", "%s_%s_%s_Restore.ipsw" % (e["product_type"], e["version"], e["build"])), "--out", out, "--guest-tools", os.path.join(r, "guest-tools"),
                "--cache", os.path.join(work, "cache", ident), "--language", "en-US", "--skip-setup"]
        log = open(out + ".log", "w"); begin = time.time()
        p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=log, env=dict(os.environ, LTM_QEMU_DYLIB=os.path.join(r, "libqemu-arm.dll"), LT_KEEP_WORK="1"))
        serial = os.path.join(out, "work", "seal.log"); size, since, verdict, text = -1, time.time(), None, ""
        while not verdict:
            time.sleep(1); text = open(serial, errors="replace").read() if os.path.exists(serial) else ""
            if len(text) != size or not text: size, since = len(text), time.time()
            if "SpringBoard[" in text: verdict = "ok"
            elif time.time() - since > 40: verdict = "STOPPED"
            elif p.poll() is not None: verdict = "ENDED %s" % p.returncode
            elif time.time() - begin > 400: verdict = "TOO LONG"
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], capture_output=True); p.wait(); log.close()
        print("%s #%d %s after %d s%s" % (name, n, verdict, time.time() - begin, "; keybag failed (sel 7)" if "sel: 7 " in text else ""), flush=True)
        if verdict == "ok": time.sleep(1); shutil.rmtree(out, ignore_errors=True); os.remove(out + ".log")
        else: bad += 1
    print("%s: %d of %d bad" % (name, bad, times), flush=True)

busy = [subprocess.Popen([sys.executable, "-c", "while True: pass"]) for _ in range(load)]
try:
    threads = [threading.Thread(target=lane, args=(l, k)) for k, l in enumerate(lanes)]
    for t in threads: t.start()
    for t in threads: t.join()
finally:
    for b in busy: b.kill()
