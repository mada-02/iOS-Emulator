"""kfn.py KERNEL ADDR N : disassembly with kernel symbol names, through the kexts' call stubs."""
import struct, sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
b = open(sys.argv[1], "rb").read(); segs = []; o = 28; sym = {}
for _ in range(struct.unpack_from("<I", b, 16)[0]):
    c, s = struct.unpack_from("<II", b, o)
    if c == 1: segs.append(struct.unpack_from("<4I", b, o + 24))
    if c == 2:
        so, n, st, _ = struct.unpack_from("<4I", b, o + 8)
        for i in range(n):
            x, t, se, d, v = struct.unpack_from("<IBBHI", b, so + 12 * i)
            if v and not t & 0xe0: sym.setdefault(v & ~1, b[st + x:b.find(b"\0", st + x)].decode("latin1"))
    o += s
off = lambda a: next((a - v + f for v, vs, f, fs in segs if v <= a < v + fs), None)
w = lambda a: struct.unpack_from("<I", b, off(a))[0] if off(a) is not None else None
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB); md.skipdata = True
def cstr(a):
    if a is None or off(a) is None: return ""
    q = b[off(a):off(a) + 90].split(b"\0")[0]; return repr(q.decode()) if len(q) > 2 and all(9 <= c < 127 for c in q) else ""
def stub(a):
    # movw/movt ip; add ip,pc; ldr.w pc/ip,[ip]
    r = None
    for i in md.disasm(b[off(a):off(a) + 20], a):
        p = i.op_str.split(", ")
        if i.mnemonic == "movw": r = int(p[1][1:], 0)
        elif i.mnemonic == "movt" and r is not None: r |= int(p[1][1:], 0) << 16
        elif i.mnemonic == "add" and p[-1] == "pc" and r is not None: r = r + i.address + 4 & 0xffffffff
        elif i.mnemonic.startswith("ldr") and r is not None: t = w(r); return t and sym.get(t & ~1, "%x" % t)
a, n = int(sys.argv[2], 16), int(sys.argv[3]); regs = {}
print("%d symbols" % len(sym))
for i in list(md.disasm(b[off(a):off(a) + 4 * n], a))[:n]:
    p = i.op_str.split(", "); note = ""; m = i.mnemonic
    try:
        if m == "movw": regs[p[0]] = int(p[1][1:], 0)
        elif m == "movt": regs[p[0]] = regs.get(p[0], 0) & 0xffff | int(p[1][1:], 0) << 16
        elif m.startswith("ldr") and "[pc" in i.op_str: regs[p[0]] = w(((i.address + 4) & ~3) + int(i.op_str.split("#")[1].rstrip("]"), 0))
        elif m == "add" and p[-1] == "pc": regs[p[0]] = regs[p[0]] + i.address + 4 & 0xffffffff; note = cstr(regs[p[0]]) or "=%x" % regs[p[0]]
        elif m in ("bl", "blx") and p[0][0] == "#": t = int(p[0][1:], 0); note = sym.get(t & ~1) or stub(t & ~1) or ""
    except Exception: pass
    print("%08x: %-7s %-30s %s" % (i.address, m, i.op_str, note and "; " + str(note)))
