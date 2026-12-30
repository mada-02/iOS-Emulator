"""ksym.py KERNEL NAME... : addresses of a decrypted kernel's symbols that contain NAME."""
import struct, sys
b = open(sys.argv[1], "rb").read(); o = 28
for _ in range(struct.unpack_from("<I", b, 16)[0]):
    c, s = struct.unpack_from("<II", b, o)
    if c == 2:
        so, n, st, _ = struct.unpack_from("<4I", b, o + 8)
        for i in range(n):
            x, t, se, d, v = struct.unpack_from("<IBBHI", b, so + 12 * i); name = b[st + x:b.find(b"\0", st + x)].decode("latin1")
            if v and any(w in name for w in sys.argv[2:]): print("%08x %s%s" % (v, name, " (thumb)" if d & 8 else ""))
    o += s
