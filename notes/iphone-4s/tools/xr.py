"""xr.py KERNEL TEXT... : code that makes the address of each string holding TEXT (or of a hex address, =ADDR).
The kernel's references are gathered once, into KERNEL.refs."""
import os, pickle, re, struct, sys
p = sys.argv[1]; b = open(p, "rb").read(); o = 28; segs = []
for _ in range(struct.unpack_from("<I", b, 16)[0]):
    c, s = struct.unpack_from("<II", b, o)
    if c == 1: segs.append((b[o+8:o+24].rstrip(b"\0").decode(),) + struct.unpack_from("<4I", b, o + 24))
    o += s
def build():
    refs = {}; imm = lambda a, c: (a & 15) << 12 | ((a >> 10) & 1) << 11 | ((c >> 12) & 7) << 8 | (c & 255)
    for n, va, vs, fo, fs in segs:
        if n not in ("__TEXT", "__PRELINK_TEXT"): continue
        h = struct.unpack_from("<%dH" % (fs // 2), b, fo); reg = {}
        for i, x in enumerate(h):
            if x >> 11 == 9: reg[(x >> 8) & 7] = (i, ((va + 2*i + 4) & ~3) + 4 * (x & 255), None)
            elif x == 0xf8df and i + 1 < len(h): reg[h[i+1] >> 12] = (i, ((va + 2*i + 4) & ~3) + (h[i+1] & 4095), None)
            elif x & 0xfbf0 == 0xf240 and i + 1 < len(h): reg[(h[i+1] >> 8) & 15] = (i, None, imm(x, h[i+1]))
            elif x & 0xfbf0 == 0xf2c0 and i + 1 < len(h):
                r = (h[i+1] >> 8) & 15; q = reg.get(r)
                if q and q[2] is not None: reg[r] = (i, None, q[2] & 0xffff | imm(x, h[i+1]) << 16)
            elif x & 0xff78 == 0x4478:
                r = x & 7 | (x >> 4) & 8; q = reg.pop(r, None)
                if q and i - q[0] < 60:
                    v = q[2]
                    if v is None:
                        f = q[1] - va + fo
                        if not fo <= f < fo + fs - 3: continue
                        v = struct.unpack_from("<I", b, f)[0]
                    refs.setdefault((v + va + 2*i + 4) & 0xffffffff, []).append(va + 2*i)
    pickle.dump(refs, open(p + ".refs", "wb")); return refs
refs = pickle.load(open(p + ".refs", "rb")) if os.path.exists(p + ".refs") else build()
at = lambda f: next((f - fo + va for n, va, vs, fo, fs in segs if fo <= f < fo + fs), 0)
for w in sys.argv[2:]:
    if w[0] == "=": hits = [(int(w[1:], 16), w)]
    else:
        hits = []; i = b.find(w.encode())   # each string holding the text (not a regular expression: the kernel's XML makes one crawl)
        while i >= 0 and len(hits) < 12:
            z = b.find(b"\0", i); a = b.rfind(b"\0", 0, i) + 1; hits.append((at(a), b[a:z].decode("latin1"))); i = b.find(w.encode(), z)
    for a, t in hits: print("%x %r <- %s" % (a, t[:90], " ".join("%x" % r for r in refs.get(a, []))))
