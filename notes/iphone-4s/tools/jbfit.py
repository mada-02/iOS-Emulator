"""jbfit.py KERNEL... : do the jailbreak's kernel patches fit a decrypted kernel? Finds __mac_mount's root remount check by its
shape (clear MNT_UPDATE 0x10000, test MNT_UNION 0x20, then test MNT_RDONLY and leave with EPERM), whatever the registers."""
import re, struct, sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
STOCK = bytes.fromhex("24f4803514f0200f4ff0010a08bf44f4803515f0010f")   # rootfs_patch.rs's PATTERN (7.1.2)
def segments(b):
    o = 28
    for _ in range(struct.unpack_from("<I", b, 16)[0]):
        c, s = struct.unpack_from("<II", b, o)
        if c == 1: yield (b[o + 8:o + 24].rstrip(b"\0").decode(),) + struct.unpack_from("<4I", b, o + 24)
        o += s
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB); md.skipdata = True
for path in sys.argv[1:]:
    b = open(path, "rb").read(); name, va, vs, fo, fs = next(s for s in segments(b) if s[0] == "__TEXT")
    print("==", path, "| 7.1.2's pattern:", b.count(STOCK), "| 'bad opcode':", b.count(b"bad opcode\0"), "| __TEXT %x" % va)
    for m in re.finditer(rb"[\x20-\x2f]\xf4\x80[\x30-\x3f]", b[fo:fo + fs]):   # bic rD, rN, #0x10000
        if m.start() & 1: continue
        at = fo + m.start(); near = list(md.disasm(b[at:at + 48], va + m.start()))
        text = " ".join(i.mnemonic + " " + i.op_str for i in near)
        if "#0x20" in text and re.search(r"(tst\S* \w+, #1\b|lsls \w+, \w+, #0x1f)", text):
            lead = list(md.disasm(b[at - 24:at], va + m.start() - 24))
            for i in lead + near: print("  %08x: %-10s %-8s %s" % (i.address, i.bytes.hex(), i.mnemonic, i.op_str))
            print("  --")
