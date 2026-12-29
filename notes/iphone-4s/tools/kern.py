"""kern.py KERNEL dis ADDR [N] | str TEXT | xref ADDR | bytes ADDR N : a look inside a decrypted 32-bit kernelcache."""
import struct, sys
class Kernel:
    def __init__(self, path):
        self.b = b = open(path, "rb").read()
        self.segs = []; o = 28
        for _ in range(struct.unpack_from("<I", b, 16)[0]):
            cmd, size = struct.unpack_from("<II", b, o)
            if cmd == 1:
                va, vs, fo, fs = struct.unpack_from("<4I", b, o + 24)
                self.segs.append((b[o+8:o+24].rstrip(b"\0").decode(), va, vs, fo, fs))
            o += size
    def off(self, va):
        for n, v, vs, fo, fs in self.segs:
            if v <= va < v + fs: return va - v + fo
    def va(self, off):
        for n, v, vs, fo, fs in self.segs:
            if fo <= off < fo + fs: return off - fo + v
def main():
    k = Kernel(sys.argv[1]); what = sys.argv[2]
    if what == "bytes":
        a, n = int(sys.argv[3], 16), int(sys.argv[4], 0); o = k.off(a)
        for i in range(0, n, 16): print("%08x: %s" % (a + i, k.b[o+i:o+i+16].hex(" ", 2)))
    elif what == "str":
        t = sys.argv[3].encode(); at = -1
        while (at := k.b.find(t, at + 1)) >= 0:
            s = k.b.rfind(b"\0", 0, at) + 1; print("%08x: %r" % (k.va(s) or 0, k.b[s:k.b.find(b"\0", at)][:200]))
    elif what == "dis":
        from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_ARM
        a = int(sys.argv[3], 16); n = int(sys.argv[4]) if len(sys.argv) > 4 else 60
        md = Cs(CS_ARCH_ARM, CS_MODE_THUMB if "arm" not in sys.argv[5:] else CS_MODE_ARM); md.skipdata = True
        o = k.off(a)
        for i in list(md.disasm(k.b[o:o+4*n], a))[:n]: print("%08x: %-10s %s %s" % (i.address, i.bytes.hex(), i.mnemonic, i.op_str))
    elif what == "xref":
        # Thumb movw/movt/add pc pairs and literal words that name ADDR
        t = int(sys.argv[3], 16); b = k.b; w = struct.pack("<I", t); at = -1
        while (at := b.find(w, at + 1)) >= 0: print("literal at %08x" % (k.va(at) or 0))
        imm = lambda a, c: (a & 15) << 12 | ((a >> 10) & 1) << 11 | ((c >> 12) & 7) << 8 | (c & 255)
        for n, v, vs, fo, fs in k.segs:
            if n not in ("__TEXT", "__PRELINK_TEXT"): continue
            h = struct.unpack_from("<%dH" % (fs // 2), b, fo)
            for i in range(len(h) - 12):
                if h[i] & 0xfbf0 != 0xf240: continue
                rd = (h[i+1] >> 8) & 15; lo = imm(h[i], h[i+1])
                for j in range(i + 2, min(i + 12, len(h) - 1)):
                    if h[j] & 0xfbf0 == 0xf2c0 and (h[j+1] >> 8) & 15 == rd:
                        val = imm(h[j], h[j+1]) << 16 | lo
                        for m in range(j + 2, min(j + 14, len(h))):
                            if h[m] == 0x4478 | (rd & 7) | (rd & 8) << 4:
                                if (val + v + 2*m + 4) & 0xffffffff == t: print("movw/movt at %08x" % (v + 2*i))
                                break
                        if val == t: print("absolute movw/movt at %08x" % (v + 2*i))
                        break
main()
