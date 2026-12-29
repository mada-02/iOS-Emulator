"""sel.py CACHE IMAGE LOADED_AT ADDR... : the selectors used just before each address of a crash report, for aborts from an
unrecognized selector. All in hex as the report prints them; LOADED_AT is the image's base there (IMAGE e.g. CoreImage)."""
import re, struct, sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
sys.dont_write_bytecode = True
args = sys.argv; sys.argv = ["dsc", args[1], "list", "^$"]; import dsc
c = dsc.c; slide = int(args[3], 16) - next(a for n, a in c.images.items() if n.endswith("/" + args[2]))
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB); md.skipdata = True
for arg in args[4:]:
    a = int(arg, 16) - slide; lo = (a - 0xa0) & ~1; reg = {}; print("---", arg, "(%x in the cache)" % a)
    for i in md.disasm(c.b[c.off(lo):c.off(lo) + 0xa4], lo):
        q = i.op_str.split(", "); note = ""
        try:
            if i.mnemonic == "movw": reg[q[0]] = int(q[1][1:], 0)
            elif i.mnemonic == "movt": reg[q[0]] = reg.get(q[0], 0) & 0xffff | int(q[1][1:], 0) << 16
            elif i.mnemonic == "add" and q[-1] == "pc": reg[q[0]] = reg[q[0]] + i.address + 4 & 0xffffffff
            elif i.mnemonic.startswith("ldr") and re.fullmatch(r"\[r\d+\]", q[1]) and q[1][1:-1] in reg:
                note = c.cstr(c.word(reg[q[1][1:-1]])); reg.pop(q[0], None)
        except Exception: pass
        if note or i.mnemonic in ("bl", "blx"): print("%x: %-6s %-24s %s" % (i.address, i.mnemonic, i.op_str, note or ""))
