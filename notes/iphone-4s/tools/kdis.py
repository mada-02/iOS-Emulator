"""kdis.py KERNEL FROM COUNT : a decrypted kernel's Thumb code from an address on, calls and symbols named where they have a name."""
import bisect, struct, sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
b = open(sys.argv[1], "rb").read(); at, count = int(sys.argv[2], 16) & ~1, int(sys.argv[3]); o = 28; segs = []; names = {}
for _ in range(struct.unpack_from("<I", b, 16)[0]):
    c, s = struct.unpack_from("<II", b, o)
    if c == 1: segs.append(struct.unpack_from("<4I", b, o + 24))
    if c == 2:
        so, n, st, _ = struct.unpack_from("<4I", b, o + 8)
        for i in range(n):
            x, t, se, d, v = struct.unpack_from("<IBBHI", b, so + 12 * i)
            if v: names[v & ~1] = b[st + x:b.find(b"\0", st + x)].decode("latin1")
    o += s
off = next(at - a + f for a, z, f, n in segs if a <= at < a + z)
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB); md.skipdata = True
for i in list(md.disasm(b[off:off + 4 * count], at))[:count]:
    note = names.get(int(i.op_str[1:], 0) & ~1, "") if i.mnemonic in ("bl", "blx", "b.w") and i.op_str.startswith("#") else ""
    print("%08x: %-8s %-28s %s" % (i.address, i.mnemonic, i.op_str, note))
