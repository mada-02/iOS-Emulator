import struct, sys
b = open(sys.argv[1], "rb").read(); o = 28; S = []
for _ in range(struct.unpack_from("<I", b, 16)[0]):
    c, s = struct.unpack_from("<II", b, o)
    if c == 1: S.append(struct.unpack_from("<4I", b, o + 24))
    o += s
for w in sys.argv[2:]:
    p = struct.pack("<I", int(w, 16)); at = b.find(p)
    while at >= 0:
        print(w, "literal at", " ".join("%x" % (at - fo + va) for va, vs, fo, fs in S if fo <= at < fo + fs)); at = b.find(p, at + 1)
