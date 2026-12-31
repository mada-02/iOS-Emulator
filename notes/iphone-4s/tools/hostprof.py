"""hostprof.py PID|auto SECONDS [DELAY] [DLL] [FUNCTION,...] [KERNEL] : where the engine's own threads spend their time, by sampling their program counters from outside.
Per busy thread: its CPU use, the share in translated guest code (jit), in the engine (by function) and in other DLLs (by module), and
the callers of a wait in the engine. It costs the engine about 5%, so compare shares, not frame rates. `auto` is the newest worker.
DLL: the engine with symbols (default EXTERNAL/build/dll/libqemu-arm.dll, the file the worker loads must be the same build).
FUNCTION: prints who called these engine functions, instead of the waits (- for none).
KERNEL: a decrypted kernelcache (a5-work/dec/...) names the guest functions that were running, read from the engine's copy of the registers."""
import bisect, collections, ctypes, os, subprocess, sys, time
from ctypes import wintypes as w

root = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
pid, seconds = sys.argv[1], float(sys.argv[2])
time.sleep(float(sys.argv[3]) if len(sys.argv) > 3 else 0)
dll = sys.argv[4] if len(sys.argv) > 4 else os.path.join(root, "EXTERNAL", "build", "dll", "libqemu-arm.dll")
if pid == "auto":
    out = subprocess.run(["powershell", "-NoProfile", "-Command", "Get-CimInstance Win32_Process -Filter \"Name='iOS-Emulator.exe'\" | "
                          "Where-Object { $_.CommandLine -match '--worker' } | Sort-Object CreationDate | Select-Object -Last 1 -ExpandProperty ProcessId"],
                         capture_output=True, text=True).stdout.strip()
    pid = out or sys.exit("no worker is running")
pid = int(pid)

k = ctypes.WinDLL("kernel32", use_last_error=True); psapi = ctypes.WinDLL("psapi")
k.OpenProcess.restype = k.OpenThread.restype = k.CreateToolhelp32Snapshot.restype = w.HANDLE
for f in (k.SuspendThread, k.ResumeThread): f.argtypes = [w.HANDLE]
k.GetThreadContext.argtypes = [w.HANDLE, ctypes.c_void_p]
k.ReadProcessMemory.argtypes = [w.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
k.GetThreadDescription.argtypes = [w.HANDLE, ctypes.POINTER(ctypes.c_wchar_p)]
k.GetThreadTimes.argtypes = [w.HANDLE] + [ctypes.POINTER(ctypes.c_uint64)] * 4
psapi.EnumProcessModulesEx.argtypes = [w.HANDLE, ctypes.c_void_p, w.DWORD, ctypes.c_void_p, w.DWORD]
psapi.GetModuleBaseNameW.argtypes = [w.HANDLE, ctypes.c_void_p, ctypes.c_wchar_p, w.DWORD]
class MODINFO(ctypes.Structure): _fields_ = [("base", ctypes.c_void_p), ("size", w.DWORD), ("entry", ctypes.c_void_p)]
psapi.GetModuleInformation.argtypes = [w.HANDLE, ctypes.c_void_p, ctypes.POINTER(MODINFO), w.DWORD]
class THREADENTRY(ctypes.Structure): _fields_ = [(n, w.DWORD) for n in ("size", "usage", "tid", "pid", "pri", "dpri", "flags")]

process = k.OpenProcess(0x0410, False, pid) or sys.exit("can't open %d" % pid)
modules = []
handles = (ctypes.c_void_p * 1024)(); needed = w.DWORD()
psapi.EnumProcessModulesEx(process, handles, ctypes.sizeof(handles), ctypes.byref(needed), 3)
for h in handles[:needed.value // 8]:
    name = ctypes.create_unicode_buffer(260); info = MODINFO()
    psapi.GetModuleBaseNameW(process, h, name, 260); psapi.GetModuleInformation(process, h, ctypes.byref(info), ctypes.sizeof(info))
    modules.append((info.base, info.size, name.value))
modules.sort(); starts = [m[0] for m in modules]

nm = os.path.join(root, "EXTERNAL", "msys64", "ucrt64", "bin", "nm.exe")
engine = next((m for m in modules if m[2].lower() == "libqemu-arm.dll"), None) or sys.exit("no engine in %d" % pid)
symbols = []
for line in subprocess.run([nm, "--defined-only", dll], capture_output=True, text=True).stdout.splitlines():
    a, t, n = line.split(None, 2)
    if t in "tT": symbols.append((int(a, 16), n))
symbols.sort(); addresses = [s[0] for s in symbols]
image_base = int(subprocess.run([nm.replace("nm.exe", "objdump.exe"), "-p", dll], capture_output=True, text=True).stdout.split("ImageBase")[1].split()[0], 16)

code = ctypes.create_string_buffer(engine[1]); page = 0
while page < engine[1]:                         # the loaded engine, to tell return addresses from other numbers on a stack
    k.ReadProcessMemory(process, engine[0] + page, ctypes.byref(code, page), min(4096, engine[1] - page), None); page += 4096
code = code.raw
def returns(v):
    o = v - engine[0]
    return 8 < o < engine[1] and (code[o - 5] == 0xe8 or any(code[o - n] == 0xff and code[o - n + 1] >> 3 & 7 == 2 for n in (2, 3, 4, 6, 7)))
asked = set(sys.argv[5].split(",")) - {"-"} if len(sys.argv) > 5 else set()
guest = []
if len(sys.argv) > 6:                           # the kernel's symbol table, as in prof.py
    import struct
    b = open(sys.argv[6], "rb").read(); o = 28
    for _ in range(struct.unpack_from("<I", b, 16)[0]):
        c, s = struct.unpack_from("<II", b, o)
        if c == 2:
            so, n, st, _ = struct.unpack_from("<4I", b, o + 8)
            for i in range(n):
                x, t, se, d, v = struct.unpack_from("<IBBHI", b, so + 12 * i)
                if v and not t & 0xe0: guest.append((v & ~1, b[st + x:b.find(b"\0", st + x)].decode("latin1")))
        o += s
    guest.sort()
guest_at = [g[0] for g in guest]
def guest_name(pc):
    if pc < 0x80000000: return "(user)"
    i = bisect.bisect(guest_at, pc) - 1
    return guest[i][1] if i >= 0 and pc - guest_at[i] < 0x4000 else "kext %x" % (pc & ~0xfff)

def where(pc):
    i = bisect.bisect(starts, pc) - 1
    if i < 0 or pc >= modules[i][0] + modules[i][1]: return "jit", None
    if modules[i] is not engine and modules[i] != engine: return modules[i][2], None
    j = bisect.bisect(addresses, pc - engine[0] + image_base) - 1
    return "engine", symbols[j][1] if j >= 0 else "?"

entry = THREADENTRY(); entry.size = ctypes.sizeof(entry); snap = k.CreateToolhelp32Snapshot(4, 0); tids = []
more = k.Thread32First(w.HANDLE(snap), ctypes.byref(entry))
while more:
    if entry.pid == pid: tids.append(entry.tid)
    more = k.Thread32Next(w.HANDLE(snap), ctypes.byref(entry))

def cpu(h):
    t = [ctypes.c_uint64() for _ in range(4)]; k.GetThreadTimes(h, *map(ctypes.byref, t)); return (t[2].value + t[3].value) / 1e7
threads = []
for tid in tids:
    h = k.OpenThread(0x004a, False, tid)        # suspend, context, query
    if not h: continue
    h = w.HANDLE(h); d = ctypes.c_wchar_p(); k.GetThreadDescription(h, ctypes.byref(d)); threads.append([h, d.value or "tid %d" % tid, cpu(h)])
time.sleep(0.25)
busy = [t for t in threads if cpu(t[0]) - t[2] > 0.004]
for t in busy: t[2] = cpu(t[0])

raw = ctypes.create_string_buffer(1232 + 16); context = (ctypes.addressof(raw) + 15) & ~15
flags = ctypes.c_uint32.from_address(context + 0x30); rip = ctypes.c_uint64.from_address(context + 0xf8); rsp = ctypes.c_uint64.from_address(context + 0x98); rbp = ctypes.c_uint64.from_address(context + 0xa0)
stack = (ctypes.c_uint64 * 96)()
hot = [collections.Counter() for _ in busy]; kind = [collections.Counter() for _ in busy]; waits = [collections.Counter() for _ in busy]
env = [0] * len(busy); regs = (ctypes.c_uint32 * 16)(); ran = [collections.Counter() for _ in busy]     # env: in rbp while generated code runs, its registers first
count = 0; begin = time.time()
ctypes.windll.winmm.timeBeginPeriod(1)
while time.time() - begin < seconds:
    for i, (h, _, _) in enumerate(busy):
        flags.value = 0x100003                  # control and integer registers
        if k.SuspendThread(h) == 0xffffffff: continue
        ok = k.GetThreadContext(h, context); pc, sp = rip.value, rsp.value
        got = ok and k.ReadProcessMemory(process, sp, stack, ctypes.sizeof(stack), None)
        seen = guest and env[i] and k.ReadProcessMemory(process, env[i], regs, 64, None)
        base = rbp.value; k.ResumeThread(h)
        if not ok: continue
        m, f = where(pc); kind[i][m] += 1
        if m == "jit" and "TCG" in busy[i][1] and where(base)[0] == "jit": env[i] = base
        if seen: g = guest_name(regs[15]); ran[i][g + (" < " + guest_name(regs[14]) if g != "(user)" else "")] += 1
        if f: hot[i][f] += 1
        if (f in asked if asked else m not in ("jit", "engine")) and got:
            names = [where(v)[1] for v in stack if returns(v)]
            waits[i][(f or m) + " < " + " < ".join(list(dict.fromkeys(names))[:6])] += 1
    count += 1; time.sleep(0.001)
wall = time.time() - begin
print("%d rounds in %.1f s" % (count, wall))
for i, (h, name, before) in sorted(enumerate(busy), key=lambda t: -(cpu(t[1][0]) - t[1][2])):
    n = sum(kind[i].values()) or 1; used = 100 * (cpu(h) - before) / wall
    if used < 2: continue
    print("\n== %s: %.0f%% of a core; %s" % (name, used, ", ".join("%s %.1f%%" % (m, 100 * c / n) for m, c in kind[i].most_common(7))))
    for f, c in hot[i].most_common(22): print("   %5.1f%% %s" % (100 * c / n, f))
    for f, c in waits[i].most_common(10): print("   %5.1f%% [%s]" % (100 * c / n, f[:240]))
    if ran[i]: print("   -- the guest, function < its return address")
    for f, c in ran[i].most_common(28): print("   %5.1f%% {%s}" % (100 * c / n, f))
