"""montage.py OUT IN... : screenshots side by side at 320 px wide (no imaging library: PNG in, PNG out)."""
import struct, sys, zlib
def read(p):
    b = open(p, "rb").read(); at = 8; data = b""
    while at < len(b):
        n, t = struct.unpack(">I4s", b[at:at+8]); c = b[at+8:at+8+n]; at += 12 + n
        if t == b"IHDR": w, h, d, ct = struct.unpack(">IIBB", c[:10])
        elif t == b"IDAT": data += c
    k = {2: 3, 6: 4, 0: 1}[ct]; raw = zlib.decompress(data); s = w * k; rows = []; prev = bytearray(s)
    for y in range(h):
        f = raw[y*(s+1)]; r = bytearray(raw[y*(s+1)+1:(y+1)*(s+1)])
        for x in range(s):
            a = r[x-k] if x >= k else 0; u = prev[x]; c = prev[x-k] if x >= k else 0
            if f == 1: r[x] = r[x] + a & 255
            elif f == 2: r[x] = r[x] + u & 255
            elif f == 3: r[x] = r[x] + (a + u) // 2 & 255
            elif f == 4:
                q = a + u - c; pa, pb, pc = abs(q-a), abs(q-u), abs(q-c); r[x] = r[x] + (a if pa <= pb and pa <= pc else u if pb <= pc else c) & 255
        rows.append(r); prev = r
    step = max(1, w // 320)
    return [bytes(b"".join(bytes(r[x*k:x*k+3]) for x in range(0, w, step))) for r in rows[::step]]
ims = [read(p) for p in sys.argv[2:]]; h = max(len(i) for i in ims)
rows = [b"\0" + b"\x40\x40\x40".join((i[y] if y < len(i) else bytes(len(i[0]))) for i in ims) for y in range(h)]
w = (len(rows[0]) - 1) // 3; z = lambda t, c: struct.pack(">I", len(c)) + t + c + struct.pack(">I", zlib.crc32(t + c))
open(sys.argv[1], "wb").write(b"\x89PNG\r\n\x1a\n" + z(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + z(b"IDAT", zlib.compress(b"".join(rows), 6)) + z(b"IEND", b""))
