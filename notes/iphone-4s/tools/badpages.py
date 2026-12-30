"""badpages.py PORT SECONDS : each page that costs a 9.3.6 process its code signature's standing (and so its entitlements): the
process, the address and the page's flags, by a breakpoint where vm_fault_enter does cs_invalid_page's work (80076f58: r0 the
process). Start the guest with IOS_EMULATOR_ENGINE_ARGS="-gdb tcp:127.0.0.1:PORT -S"."""
import os, re, socket, struct, sys, time
sys.dont_write_bytecode = True; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gdb import G
port, limit = int(sys.argv[1]), float(sys.argv[2]); end = time.time() + limit; BP = 0x80076f58; seen = {}
while True:
    try: g = G(port); break
    except OSError:
        if time.time() > end: sys.exit("no gdbstub")
        time.sleep(0.2)
print("bp", g.cmd("Z0,%x,2" % BP).decode(), flush=True)
start = time.time()
while time.time() < end:
    g.k.settimeout(max(1, end - time.time())); g.go()
    try: g.recv()
    except (socket.timeout, TimeoutError): g.k.settimeout(10); g.stop(); break
    except (EOFError, ConnectionError): break
    g.k.settimeout(10)
    r = g.regs(); va = g.word(r[13] + 0x30); p = g.mem(r[0], 0x300) or b""
    names = re.findall(rb"[A-Za-z][A-Za-z0-9._-]{3,31}", p[0x1d0:0x300]); flags = struct.unpack_from("<I", p, 0x1c8)[0] if len(p) > 0x1cc else 0
    pid = struct.unpack_from("<I", p, 8)[0] if p else 0
    key = (pid, va and va & ~0xfff)
    if key not in seen:
        print("%6.1f s pid %d %s va %08x csflags %08x" % (time.time() - start, pid, b"/".join(names[:3]).decode(), va or 0, flags), flush=True)
    seen[key] = seen.get(key, 0) + 1
    g.cmd("z0,%x,2" % BP); g.cmd("s"); g.cmd("Z0,%x,2" % BP)
try: g.cmd("z0,%x,2" % BP); g.send("D"); time.sleep(0.2)
except Exception: pass
print(len(seen), "pages in", len({k[0] for k in seen}), "processes")
