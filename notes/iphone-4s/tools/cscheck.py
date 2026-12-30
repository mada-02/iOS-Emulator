"""cscheck.py FILE... : are the page hashes in a Mach-O's signature right? (Every slice of a fat file.) A process that touches a
page with a wrong hash loses its signature's standing in iOS, and its entitlements with it."""
import hashlib, struct, sys
def check(b, base, name):
    ncmds, = struct.unpack_from("<I", b, base + 16); o = base + 28; sig = None; segs = []
    for _ in range(ncmds):
        c, s = struct.unpack_from("<II", b, o)
        if c == 0x1d: sig = struct.unpack_from("<II", b, o + 8)
        if c == 1: segs.append((b[o + 8:o + 24].rstrip(b"\0").decode(),) + struct.unpack_from("<4I", b, o + 24))
        o += s
    if not sig: return print(name, "UNSIGNED")
    at = base + sig[0]; magic, length, count = struct.unpack_from(">III", b, at)
    for i in range(count):
        kind, off = struct.unpack_from(">II", b, at + 12 + 8 * i); cd = at + off
        if struct.unpack_from(">I", b, cd)[0] != 0xfade0c02: continue
        ver, flags, hoff, ioff, nspecial, ncode, limit = struct.unpack_from(">7I", b, cd + 8)
        hsize, htype, plat, page = b[cd + 36], b[cd + 37], b[cd + 38], b[cd + 39]; psize = 1 << page if page else limit
        h = {1: hashlib.sha1, 2: hashlib.sha256, 3: hashlib.sha256}[htype]
        bad = [n for n in range(ncode) if h(b[base + n * psize:base + min(limit, (n + 1) * psize)]).digest()[:hsize] != b[cd + hoff + n * hsize:cd + hoff + (n + 1) * hsize]]
        where = lambda f: next((n for n, va, vs, fo, fs in segs if fo <= f < fo + fs), "?")
        end = max(fo + fs for n, va, vs, fo, fs in segs if n != "__LINKEDIT")
        print("%s: %s flags %x, %d pages of %d, limit %x (signature at %x, segments end %x)%s%s" % (name, h().name, flags, ncode, psize, limit, sig[0], end,
              "" if limit == sig[0] else " LIMIT IS NOT THE SIGNATURE'S START", "; BAD PAGES " + " ".join("%d(%s)" % (n, where(n * psize)) for n in bad[:12]) if bad else "; all right"))
for path in sys.argv[1:]:
    b = open(path, "rb").read(); name = path.replace("\\", "/").split("/")[-1]
    if b[:4] == b"\xca\xfe\xba\xbe":
        for i in range(struct.unpack_from(">I", b, 4)[0]):
            t, st, off, size, al = struct.unpack_from(">5I", b, 8 + 20 * i); check(b[off:off + size], 0, "%s[%d.%d]" % (name, t, st))
    elif b[:4] == b"\xce\xfa\xed\xfe": check(b, 0, name)
