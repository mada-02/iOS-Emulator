"""mkcat.py OUT_DIR : crashcat.c as an armv7 program, with contrib/it-install/build.py's compiler and Mach-O writer (agentapp.ps1)."""
import os, pathlib, sys
sys.dont_write_bytecode = True
here = pathlib.Path(__file__).resolve().parent; out = sys.argv[1]
sys.path.insert(0, str(here.parents[2] / "EXTERNAL/qemu-ios-main/qemu-ios-main/contrib/it-install"))
import build as b
b.HERE = str(here); elf = b.compile_link("crashcat", b.LINKER_SCRIPT, out); entry, segs, _ = b.elf_segments(elf)
end = max(v + m for v, _, _, m in segs); image = bytearray(end - b.CODE_VM)
for v, _, d, _ in segs: image[v - b.CODE_VM:v - b.CODE_VM + len(d)] = d
with open(os.path.join(out, "crashcat"), "wb") as f: f.write(b.dyld_macho(bytes(image), entry, b"", b.page_round(end), 0, [], "crashcat"))
os.remove(elf); print("crashcat built")
