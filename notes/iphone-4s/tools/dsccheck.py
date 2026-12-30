"""dsccheck.py CACHE... : are the page hashes in a dyld shared cache's own signature right? Names the image of each bad page."""
import bisect, hashlib, mmap, struct, sys
for path in sys.argv[1:]:
    f = open(path, "rb"); b = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    mo, mc, io, ic = struct.unpack_from("<4I", b, 16); at, size = struct.unpack_from("<QQ", b, 0x28)
    maps = [struct.unpack_from("<QQQ", b, mo + 32 * i) for i in range(mc)]
    images = sorted((struct.unpack_from("<Q", b, io + 32 * i)[0], b[(p := struct.unpack_from("<I", b, io + 32 * i + 24)[0]):b.find(b"\0", p)].decode()) for i in range(ic))
    print(path, "size %x, signature at %x + %x" % (len(b), at, size), "maps", ["%x+%x@%x" % m for m in maps])
    magic, length, count = struct.unpack_from(">III", b, at)
    for i in range(count):
        kind, off = struct.unpack_from(">II", b, at + 12 + 8 * i); cd = at + off; m, n = struct.unpack_from(">II", b, cd)
        print("  slot %x: %x, %d bytes" % (kind, m, n))
        if m != 0xfade0c02: continue
        ver, flags, hoff, ioff, nsp, ncode, limit = struct.unpack_from(">7I", b, cd + 8); hs, ht, pl, pg = b[cd + 36:cd + 40]; ps = 1 << pg
        h = {1: hashlib.sha1, 2: hashlib.sha256}[ht]
        bad = [k for k in range(ncode) if h(b[k * ps:min(limit, (k + 1) * ps)]).digest() != b[cd + hoff + k * hs:cd + hoff + (k + 1) * hs]]
        print("    version %x flags %x id %s %s, %d pages of %d, limit %x, %d bad" % (ver, flags, b[cd + ioff:cd + ioff + 40].split(b"\0")[0], h().name, ncode, ps, limit, len(bad)))
        for k in bad[:12]:
            va = next((a + k * ps - o for a, z, o in maps if o <= k * ps < o + z), 0); j = bisect.bisect(images, (va, "~")) - 1
            print("    page %x va %x = %s + %x" % (k, va, images[j][1], va - images[j][0]))
