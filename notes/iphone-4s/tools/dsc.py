"""dsc.py CACHE list REGEX | sym IMAGE REGEX | fn IMAGE SYMBOL|ADDR [N] | exports IMAGE : functions inside an armv7 dyld shared cache."""
import mmap, re, struct, sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_ARM
class C:
    def __init__(s, path):
        s.f = open(path, "rb"); s.b = b = mmap.mmap(s.f.fileno(), 0, access=mmap.ACCESS_READ)
        mo, mc, io, ic = struct.unpack_from("<4I", b, 16)
        s.maps = [struct.unpack_from("<QQQ", b, mo + 32 * i) for i in range(mc)]
        s.images = {}
        for i in range(ic):
            a, _, _, p, _ = struct.unpack_from("<QQQII", b, io + 32 * i); s.images[b[p:b.find(b"\0", p)].decode()] = a
    def off(s, va):
        for a, z, o in s.maps:
            if a <= va < a + z: return va - a + o
    def word(s, va):
        o = s.off(va); return struct.unpack_from("<I", s.b, o)[0] if o is not None else None
    def cstr(s, va):
        o = s.off(va)
        if o is None: return None
        q = s.b[o:o + 100].split(b"\0")[0]; return q.decode() if len(q) > 1 and all(9 <= c < 127 for c in q) else None
    def image(s, name):
        hits = [p for p in s.images if p.endswith("/" + name)]; return min(hits, key=len)
    def symbols(s, name):
        h = s.off(s.images[s.image(name)]); o = h + 28; out = {}
        for _ in range(struct.unpack_from("<I", s.b, h + 16)[0]):
            cmd, size = struct.unpack_from("<II", s.b, o)
            if cmd == 2:
                so, n, st, _ = struct.unpack_from("<4I", s.b, o + 8)
                for i in range(n):
                    x, t, se, d, v = struct.unpack_from("<IBBHI", s.b, so + 12 * i)
                    if v and t & 0xe == 0xe: out[s.b[st + x:st + x + 200].split(b"\0")[0].decode("latin1")] = (v, d)
            o += size
        return out
    def note(s, v, names):
        if v in names: return names[v]
        if v is None: return ""
        w = s.word(v)
        if w and s.word(v + 4) == 0x7c8: return '@"%s"' % s.cstr(s.word(v + 8))
        t = s.cstr(v)
        if t: return repr(t)
        if w and s.word(w + 4) == 0x7c8: return '&@"%s"' % s.cstr(s.word(w + 8))
        t = s.cstr(w) if w else None; return "&%r" % t if t else "=%x" % v
    def dis(s, a, n, names, arm=False):
        md = Cs(CS_ARCH_ARM, CS_MODE_ARM if arm else CS_MODE_THUMB); md.skipdata = True; o = s.off(a); regs = {}
        for i in list(md.disasm(s.b[o:o + 4 * n], a))[:n]:
            note = ""; m = i.mnemonic; ops = i.op_str.split(", ")
            try:
                if m == "movw": regs[ops[0]] = int(ops[1][1:], 0)
                elif m == "movt" and ops[0] in regs: regs[ops[0]] = regs[ops[0]] & 0xffff | int(ops[1][1:], 0) << 16
                elif m == "add" and ops[-1] == "pc" and ops[0] in regs: regs[ops[0]] = regs[ops[0]] + i.address + 4 & 0xffffffff; note = s.note(regs[ops[0]], names)
                elif m in ("bl", "blx", "b.w", "b") and i.op_str.startswith("#"):
                    t = int(i.op_str[1:], 0); note = names.get(t & ~1, "")
                    if not note and m == "blx":   # a stub: ldr ip,[pc]; add ip,pc,ip; ldr pc,[ip]
                        k = s.word(t) ; note = ""
                        if k == 0xe59fc004: q = t + 4 + 8 + s.word(t + 12) & 0xffffffff; note = names.get(s.word(q) & ~1, "stub -> %x" % s.word(q))
            except Exception: pass
            yield "%08x: %-7s %-30s %s" % (i.address, m, i.op_str, "; " + note if note else "")
c = C(sys.argv[1]); w = sys.argv[2]
if w == "list": print("\n".join(p for p in c.images if re.search(sys.argv[3], p)))
elif w in ("sym", "exports"):
    for n, (v, d) in sorted(c.symbols(sys.argv[3]).items()):
        if w == "exports" or re.search(sys.argv[4], n): print("%08x %s" % (v, n))
elif w == "fn":
    y = c.symbols(sys.argv[3]); names = {v & ~1: n for n, (v, d) in y.items()}
    a = y[sys.argv[4]][0] & ~1 if sys.argv[4] in y else int(sys.argv[4], 16)
    print("\n".join(c.dis(a, int(sys.argv[5]) if len(sys.argv) > 5 else 80, names)))
