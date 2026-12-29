"""dt.py DeviceTree.bin [NODE-SUBSTRING] : an Apple flattened device tree as text (path, property, value)."""
import struct, sys
b = open(sys.argv[1], "rb").read(); want = sys.argv[2] if len(sys.argv) > 2 else ""
def show(v):
    t = v.rstrip(b"\0")
    if t and all(32 <= c < 127 or c == 0 for c in t) and len(t) > 1: return repr(t.decode())
    if len(v) % 4 == 0 and len(v) <= 160: return " ".join("%x" % x for x in struct.unpack("<%dI" % (len(v)//4), v)) or "-"
    return "[%d] %s" % (len(v), v[:64].hex())
def node(o, path):
    np, nc = struct.unpack_from("<II", b, o); o += 8; props = []
    for _ in range(np):
        name = b[o:o+32].split(b"\0")[0].decode(); n = struct.unpack_from("<I", b, o+32)[0]
        flag, n = n >> 31, n & 0x7fffffff; props.append((name, b[o+36:o+36+n], flag)); o += 36 + (n + 3 & ~3)
    me = dict((p[0], p[1]) for p in props).get("name", b"?").split(b"\0")[0].decode(); here = path + "/" + me
    if want in here:
        for n, v, f in props: print("%s %s%s = %s" % (here, n, " (iBoot)" if f else "", show(v)))
    for _ in range(nc): o = node(o, here)
    return o
node(0, "")
