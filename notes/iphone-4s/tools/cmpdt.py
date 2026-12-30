"""cmpdt.py REFERENCE OTHER... : how device trees differ from a reference one (the 4S's, dec/10B329/DeviceTree.bin): nodes gone,
nodes new, and the chips, addresses, interrupts and pins that changed. Get another board's tree with a5fw.py dt."""
import struct, sys
SHOWN = ("compatible", "reg", "interrupts", "orientation", "ae2-version", "sac-version", "dma-channels")

def load(path):
    b = open(path, "rb").read(); tree = {}
    def node(o, parent):
        count, children = struct.unpack_from("<II", b, o); o += 8; props = {}
        for _ in range(count):
            size = struct.unpack_from("<I", b, o + 32)[0] & 0x7fffffff
            props[b[o:o+32].split(b"\0")[0].decode()] = b[o+36:o+36+size]; o += 36 + (size + 3 & ~3)
        here = parent + "/" + props.get("name", b"?").split(b"\0")[0].decode(); tree[here] = props
        for _ in range(children): o = node(o, here)
        return o
    node(0, ""); return {k.replace("/device-tree", "", 1): v for k, v in tree.items()}

def show(name, v):
    text = v.rstrip(b"\0")
    if name == "compatible": return text.decode().replace("\0", "|")
    if len(v) % 4 == 0 and len(v) <= 48: return " ".join("%x" % x for x in struct.unpack("<%dI" % (len(v) // 4), v)) or "-"
    return "[%d bytes]" % len(v)

ref = load(sys.argv[1])
for path in sys.argv[2:]:
    t = load(path); print("=====", path, show("compatible", t[""].get("compatible", b"")))
    print("gone:", ", ".join(k for k in ref if k not in t and k.rsplit("/", 1)[0] in t))
    for k, v in t.items():
        if k not in ref: print("new  ", k, {n: show(n, v[n]) for n in SHOWN if n in v}); continue
        names = [n for n in {**ref[k], **v} if n in SHOWN or n.startswith("function-") and "GPIO"[::-1].encode() in v.get(n, b"")]
        diff = ["%s: %s -> %s" % (n, show(n, ref[k].get(n, b"")), show(n, v.get(n, b""))) for n in names if ref[k].get(n) != v.get(n)]
        if k and diff: print("other", k, "; ".join(diff))
