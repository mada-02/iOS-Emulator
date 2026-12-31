"""dtedit.py KBOOT.bin EDIT... : changes the device tree inside a prepared device's kboot.bin, to try something iBoot does without
preparing again (KBOOT.bin.orig keeps the original, and every run starts from it). Edits: NODE:PROP=~ hides a property,
NODE:PROP=TEXT and NODE:PROP=0xHEX,... fill its slot (hex words). Nodes as dt.py prints them, without /device-tree/."""
import os, shutil, struct, sys
path = sys.argv[1]; kept = path + ".orig"
if not os.path.exists(kept): shutil.copyfile(path, kept)
b = bytearray(open(kept, "rb").read()); at = {}
def node(o, parent):
    count, children = struct.unpack_from("<II", b, o); o += 8; props = {}
    for _ in range(count):
        size = struct.unpack_from("<I", b, o + 32)[0] & 0x7fffffff
        props[bytes(b[o:o+32]).split(b"\0")[0].decode("latin1")] = (o, size); o += 36 + (size + 3 & ~3)
    p, n = props["name"]; here = (parent + "/" if parent else "") + bytes(b[p+36:p+36+n]).split(b"\0")[0].decode("latin1")
    here = "" if here == "device-tree" else here; at[here] = props
    for _ in range(children): o = node(o, here)
    return o
i = b.rfind(b"\0\0\0device-tree\0"); start = None     # the root's name property lies a little after the root
for o in range(i & ~3, max(0, i - 0x4000), -4):
    c, k = struct.unpack_from("<II", b, o)
    if 5 < c < 60 and 5 < k < 40 and all(32 <= x < 127 or x == 0 for x in b[o+8:o+40]) and b[o+8] > 32:
        try: at.clear(); node(o, ""); start = o; break
        except Exception: pass
if start is None: sys.exit("no device tree found")
for e in sys.argv[2:]:
    where, value = e.split("=", 1); n, prop = where.rsplit(":", 1); o, size = at[n][prop]
    if value == "~": b[o:o+1] = b"~"; continue
    v = b"".join(struct.pack("<I", int(x, 16)) for x in value.split(",")) if value.startswith("0x") else value.encode() + b"\0"
    if len(v) > size: sys.exit("%s holds %d bytes" % (where, size))
    b[o+36:o+36+size] = v.ljust(size, b"\0") if not value.startswith("0x") else v + b[o+36+len(v):o+36+size]
open(path, "wb").write(b); print("%d edits, tree at 0x%x" % (len(sys.argv) - 2, start))
