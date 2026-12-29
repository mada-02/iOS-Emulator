"""bp.py PORT HITS SECONDS ADDR... : stops at each address (Thumb code) and prints the arguments, the stack and the callers.
Start the guest with IOS_EMULATOR_ENGINE_ARGS="-gdb tcp:127.0.0.1:PORT -S", so that it waits for this."""
import socket, struct, sys, time
sys.dont_write_bytecode = True
from gdb import G, chain
port, hits, limit = int(sys.argv[1]), int(sys.argv[2]), float(sys.argv[3]); at = [int(a, 16) for a in sys.argv[4:]]
end = time.time() + limit
while True:
    try: g = G(port); break
    except OSError:
        if time.time() > end: sys.exit("no gdbstub")
        time.sleep(0.2)
for a in at: print("bp %08x %s" % (a, g.cmd("Z0,%x,2" % a).decode()))
g.k.settimeout(max(1, end - time.time()))
for n in range(hits):
    g.go()
    try: g.recv()
    except (socket.timeout, TimeoutError): print("no more hits"); g.k.settimeout(10); g.stop(); break
    r = g.regs(); st = g.mem(r[13], 48); st = struct.unpack("<12I", st) if st else ()
    print("pc=%08x lr=%08x r0=%x r1=%x r2=%x r3=%x r4=%x r5=%x r6=%x" % (r[15], r[14], *r[0:7]))
    print("   stack", " ".join("%x" % x for x in st)); print("   chain", " ".join("%08x" % x for x in chain(g, r)))
    print("   [r0..] %s  [r1..] %s" % ((g.mem(r[0], 32) or b"").hex(" ", 4), (g.mem(r[1], 32) or b"").hex(" ", 4)))
    a = r[15]; g.cmd("z0,%x,2" % a); g.cmd("s"); g.cmd("Z0,%x,2" % a)
for a in at: g.cmd("z0,%x,2" % a)
g.send("D"); time.sleep(0.2)
