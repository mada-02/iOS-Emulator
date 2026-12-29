import struct, sys, plistlib, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); path = sys.argv[1]; sys.argv = ["dsc", path, "list", "^$"]
import dsc
c = dsc.c; base = c.images["/System/Library/Caches/com.apple.xpcd/xpcd_cache.dylib"]; h = c.off(base); b = c.b; o = h + 28
print("maps", [(hex(a), hex(z), hex(f)) for a, z, f in c.maps])
for _ in range(struct.unpack_from("<I", b, h + 16)[0]):
    k, s = struct.unpack_from("<II", b, o)
    if k == 1:
        n = b[o+8:o+24].rstrip(b"\0").decode(); va, vs, fo, fs = struct.unpack_from("<4I", b, o+24); print("SEG", n, hex(va), hex(vs), hex(fo), hex(fs))
        for i in range(struct.unpack_from("<I", b, o+48)[0]):
            q = o + 56 + 68*i; sn = b[q:q+16].rstrip(b"\0").decode(); a, z, f = struct.unpack_from("<3I", b, q+32); print("   ", sn, hex(a), hex(z), hex(f), b[c.off(a):c.off(a)+12])
            if sn == "__xpcd_cache": data = b[c.off(a):c.off(a)+z]; after = b[c.off(a)+z:c.off(a)+z+64]
    else: print("cmd", hex(k), s)
    o += s
open(path + ".xpcd", "wb").write(data); print("after the section:", after[:32])
p = plistlib.loads(data); print({k: (type(v).__name__, len(v) if hasattr(v, "__len__") else v) for k, v in p.items()})
d = p["LaunchDaemons"]; print(list(d)[:2], len(d)); print(d.get("/System/Library/LaunchDaemons/com.apple.SpringBoard.plist"))
for k, v in p.items():
    if k != "LaunchDaemons": print(k, str(v)[:200])
