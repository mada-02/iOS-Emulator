"""cxr.py CACHE IMAGE ADDR... : Thumb code of one image in a shared cache that makes each address (movw, movt, add pc) or calls it (bl)."""
import mmap, struct, sys
f = open(sys.argv[1], "rb"); b = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
mo, mc, io, ic = struct.unpack_from("<4I", b, 16)
maps = [struct.unpack_from("<QQQ", b, mo + 32 * i) for i in range(mc)]
off = lambda va: next((va - a + o for a, z, o in maps if a <= va < a + z), None)
image = None
for i in range(ic):
    a, _, _, p, _ = struct.unpack_from("<QQQII", b, io + 32 * i)
    if b[p:b.find(b"\0", p)].decode().endswith("/" + sys.argv[2]): image = a
h = off(image); o = h + 28; text = None
for _ in range(struct.unpack_from("<I", b, h + 16)[0]):
    c, s = struct.unpack_from("<II", b, o)
    if c == 1 and b[o + 8:o + 24].rstrip(b"\0") == b"__TEXT": text = struct.unpack_from("<4I", b, o + 24)
    o += s
va, vs, fo, fs = text; x = struct.unpack_from("<%dH" % (fs // 2), b, off(va))
want = {int(a, 16): [] for a in sys.argv[3:]}; reg = {}
imm = lambda a, c: (a & 15) << 12 | ((a >> 10) & 1) << 11 | ((c >> 12) & 7) << 8 | (c & 255)
for i in range(len(x) - 1):
    a, c = x[i], x[i + 1]; pc = va + 2 * i + 4
    if a & 0xfbf0 == 0xf240 and not c & 0x8000: reg[(c >> 8) & 15] = (i, imm(a, c))
    elif a & 0xfbf0 == 0xf2c0 and not c & 0x8000:
        r = (c >> 8) & 15
        if r in reg: reg[r] = (i, reg[r][1] & 0xffff | imm(a, c) << 16)
    elif a & 0xff78 == 0x4478:
        q = reg.pop(a & 7 | (a >> 4) & 8, None)
        if q and i - q[0] < 60 and (q[1] + pc) & 0xffffffff in want: want[(q[1] + pc) & 0xffffffff].append("%x" % (pc - 4))
    elif a >> 11 == 0x1e and c >> 14 == 3 or a >> 11 == 0x1e and c & 0xd000 == 0x9000:
        s = (a >> 10) & 1; j1 = 1 ^ s ^ (c >> 13) & 1; j2 = 1 ^ s ^ (c >> 11) & 1
        t = s << 24 | j1 << 23 | j2 << 22 | (a & 1023) << 12 | (c & 2047) << 1; t -= (t & 1 << 24) << 1
        t = pc + t if c & 0x1000 else (pc & ~3) + t
        if t & ~1 in want: want[t & ~1].append("call %x" % (pc - 4))
for a, l in want.items(): print("%x <- %s" % (a, " ".join(l)))
