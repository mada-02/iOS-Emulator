"""prof.py PORT SECONDS KERNEL CACHE : where the guest's two CPUs spend their time, by sampling over QEMU's gdbstub."""
import bisect, collections, os, struct, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gdb import G, chain

port, seconds, kernel, cache = int(sys.argv[1]), float(sys.argv[2]), sys.argv[3], sys.argv[4]

# kernel symbols
b = open(kernel, "rb").read(); o = 28; ks = []
for _ in range(struct.unpack_from("<I", b, 16)[0]):
    c, s = struct.unpack_from("<II", b, o)
    if c == 2:
        so, n, st, _ = struct.unpack_from("<4I", b, o + 8)
        for i in range(n):
            x, t, se, d, v = struct.unpack_from("<IBBHI", b, so + 12 * i)
            if v and not t & 0xe0: ks.append((v & ~1, b[st + x:b.find(b"\0", st + x)].decode("latin1")))
    o += s
ks.sort(); ka = [a for a, _ in ks]
sys.argv = ["dsc", cache, "list", "^$"]
import dsc
cc = dsc.c; images = sorted((a, p) for p, a in cc.images.items()); ia = [a for a, _ in images]; syms = {}

slide = None
def find_slide(g, pc):
    """The shared cache's random offset: the guest's code at pc, looked up in the cache file."""
    m = g.mem(pc & ~1, 48)
    if not m: return None
    text = cc.maps[0]; f = cc.b.find(m, text[2], text[2] + text[1])
    if f < 0 or cc.b.find(m, f + 1, text[2] + text[1]) >= 0: return None
    d = (pc & ~1) - (f - text[2] + text[0]); return d if d >= 0 and not d & 0xfff else None

def name(pc):
    if pc < 0x80000000 and pc >= 0x20000000: pc -= slide or 0
    if pc >= 0x80000000:
        i = bisect.bisect(ka, pc) - 1
        return "K " + (ks[i][1] if i >= 0 and pc - ka[i] < 0x8000 else "%x" % (pc & ~0xfff))
    i = bisect.bisect(ia, pc) - 1
    if i < 0 or cc.off(pc) is None: return "U %x" % (pc & ~0xfff)
    img = images[i][1].split("/")[-1]
    if img not in syms:
        try: syms[img] = sorted((v[0] & ~1, k) for k, v in cc.symbols(img).items())
        except Exception: syms[img] = []
    l = syms[img]; j = bisect.bisect(l, (pc, "\xff")) - 1
    return "U %s %s" % (img, l[j][1] if j >= 0 else "?")

g = G(port); hot = collections.Counter(); images_hot = collections.Counter(); chains = collections.Counter(); n = 0
end = time.time() + seconds
while time.time() < end:
    t = g.cmd("qfThreadInfo").decode()[1:].split(","); q = g.cmd("qsThreadInfo").decode()
    t += q[1:].split(",") if q.startswith("m") else []
    for c in t:
        g.cmd("Hg" + c); r = g.regs()
        if slide is None and 0x20000000 <= r[15] < 0x40000000: slide = find_slide(g, r[15])
        w = name(r[15])
        hot[w] += 1; images_hot[" ".join(w.split()[:2])] += 1; n += 1
        if w.startswith("U"):
            chains[" < ".join([w] + [name(a & ~1) for a in chain(g, r)[:5]])] += 1
    g.go(); time.sleep(0.12); g.stop()
g.cmd("Hg1"); g.send("D"); time.sleep(0.1)
print(n, "samples, cache slide %x" % (slide or 0))
for title, k in ("by image", images_hot), ("by function", hot), ("user stacks", chains):
    print("--", title)
    for w, v in k.most_common(16): print("%5.1f%% %s" % (100 * v / n, w[:300]))
