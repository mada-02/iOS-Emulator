"""objc.py OPENGLES fat | CACHE cache : the EAGL classes' methods in our OpenGLES (its armv7 slice) or in a firmware's own."""
import struct, sys
sys.dont_write_bytecode = True
path, kind = sys.argv[1], sys.argv[2]
def macho(b, at):
    segs = []; secs = {}; q = at + 28
    for _ in range(struct.unpack_from("<I", b, at + 16)[0]):
        c, z = struct.unpack_from("<II", b, q)
        if c == 1:
            n = b[q+8:q+24].rstrip(b"\0").decode(); v = struct.unpack_from("<8I", b, q + 24); segs.append((n, v))
            for k in range(v[6]):
                o = q + 56 + 68 * k; secs[b[o:o+16].rstrip(b"\0").decode()] = struct.unpack_from("<9I", b, o + 32)
        q += z
    return segs, secs
def show(b, secs, off):
    w = lambda a: struct.unpack_from("<I", b, off(a))[0]
    s = lambda a: b[off(a):off(a) + 120].split(b"\0")[0].decode("latin1")
    a, z = secs["__objc_classlist"][:2]
    for i in range(z // 4):
        for sign, c in (("-", w(a + 4 * i)), ("+", w(w(a + 4 * i)))):
            ro = w(c + 16) & ~3; m = w(ro + 20)
            if m:
                e = w(m) & ~3; print("%s%s:" % (sign, s(w(ro + 16))), ", ".join(sorted(s(w(m + 8 + e * k)) for k in range(w(m + 4)))))
if kind == "fat":
    f = open(path, "rb").read(); n = struct.unpack_from(">I", f, 4)[0]; o, z = struct.unpack_from(">2I", f, 8 + 20 * (n - 1) + 8); b = f[o:o + z]
    segs, secs = macho(b, 0); show(b, secs, lambda a: next(a - v[0] + v[2] for g, v in segs if v[0] <= a < v[0] + v[3]))
else:
    sys.argv = ["dsc", path, "list", "^$"]; import dsc
    c = dsc.c; segs, secs = macho(c.b, c.off(c.images["/System/Library/Frameworks/OpenGLES.framework/OpenGLES"])); show(c.b, secs, c.off)
