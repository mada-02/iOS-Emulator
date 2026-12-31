"""hangs.py DEVICE:APP[,DEVICE:APP] BOOTS [SECONDS] [LOAD] : how often a boot never reaches its graphics, side by side for two app builds.
Each boot runs SECONDS (28) and counts as hung if CoreAnimation hasn't drawn by then; LOAD busy processes (4) disturb the timing.
The last lines of a hung boot's serial log are printed. Devices should be throwaway clones: their state is used as it is."""
import os, re, subprocess, sys, threading, time
import ctypes; ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)
tools = os.path.dirname(os.path.abspath(__file__))
work = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tools))), "EXTERNAL", "build", "a5-work")
lanes = [l.split(":") for l in sys.argv[1].split(",")]; boots = int(sys.argv[2])
seconds = sys.argv[3] if len(sys.argv) > 3 else "28"; load = int(sys.argv[4]) if len(sys.argv) > 4 else 4
busy = [subprocess.Popen([sys.executable, "-c", "while True: pass"]) for _ in range(load)]

def lane(device, app):
    record = device.ljust(32, "0"); hung = 0
    log = os.path.join(work, "data", "logs", "worker-%s.log" % record[:8]); serial = os.path.join(work, "data", "library", "records", record, "state", "serial.log")
    for n in range(boots):
        subprocess.run([os.path.join(work, app, "iOS-Emulator.exe"), "--run", record, "--seconds", seconds], capture_output=True,
                       env=dict(os.environ, IOS_EMULATOR_DATA=os.path.join(work, "data")), timeout=float(seconds) + 90)
        text = open(log, errors="replace").read()
        if "CoreAnimation composites" not in text and "present by readback" not in text:
            hung += 1; tail = open(serial, errors="replace").read().strip().splitlines()[-4:] if os.path.exists(serial) else []
            print("%s %s boot %d HUNG: %s" % (device, app, n + 1, " | ".join(tail)[-400:]), flush=True)
    print("%s %s: %d of %d hung" % (device, app, hung, boots), flush=True)

try:
    threads = [threading.Thread(target=lane, args=l) for l in lanes]
    for t in threads: t.start()
    for t in threads: t.join()
finally:
    for b in busy: b.kill()
