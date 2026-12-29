"""gdb.py PORT [SAMPLES] [KERNEL] : samples the guest over QEMU's gdbstub: pc, lr and the r7 frame chain of each CPU."""
import socket, struct, sys, time
class G:
    def __init__(s, port):
        s.k = socket.create_connection(("127.0.0.1", port), 10); s.buf = b""; s.cmd("qSupported")
    def recv(s):
        while True:
            i = s.buf.find(b"$"); j = s.buf.find(b"#", i)
            if i >= 0 and j >= 0 and len(s.buf) >= j + 3:
                r = s.buf[i+1:j]; s.buf = s.buf[j+3:]; s.k.sendall(b"+"); return r
            d = s.k.recv(65536)
            if not d: raise EOFError
            s.buf += d
    def send(s, c): s.k.sendall(b"$" + c.encode() + b"#%02x" % (sum(c.encode()) & 255))
    def cmd(s, c): s.send(c); return s.recv()
    def regs(s): r = bytes.fromhex(s.cmd("g").decode()[:16*8]); return struct.unpack("<16I", r)
    def mem(s, a, n):
        r = s.cmd("m%x,%x" % (a, n)); return None if r.startswith(b"E") or not r else bytes.fromhex(r.decode())
    def word(s, a): m = s.mem(a, 4); return struct.unpack("<I", m)[0] if m else None
    def stop(s): s.k.sendall(b"\x03"); return s.recv()
    def go(s): s.send("c")
def chain(g, r):
    out = []; fp = r[7]
    for _ in range(24):
        m = g.mem(fp, 8) if fp & 3 == 0 and fp > 0x1000 else None
        if not m: break
        n, lr = struct.unpack("<II", m)
        if not lr: break
        out.append(lr)
        if n <= fp: break
        fp = n
    return out
if __name__ == "__main__":
    g = G(int(sys.argv[1]))
    for i in range(int(sys.argv[2]) if len(sys.argv) > 2 else 3):
        if i: g.go(); time.sleep(0.25); g.stop()
        t = g.cmd("qfThreadInfo").decode()[1:].split(","); n = g.cmd("qsThreadInfo").decode(); t += n[1:].split(",") if n.startswith("m") else []
        for c in t:
            g.cmd("Hg" + c); r = g.regs()
            cpsr = int.from_bytes(bytes.fromhex(g.cmd("p19").decode()), "little"); print("cpsr=%x" % cpsr, "cpu%s pc=%08x lr=%08x r0=%x r1=%x r2=%x r3=%x sp=%x | %s" % (c, r[15], r[14], r[0], r[1], r[2], r[3], r[13], " ".join("%08x" % x for x in chain(g, r))))
    g.cmd("Hg1"); g.send("D"); time.sleep(0.1)
