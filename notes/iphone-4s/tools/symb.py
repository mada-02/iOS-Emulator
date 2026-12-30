"""symb.py CACHE REPORT [THREAD...] : an iOS crash report's threads with the nearest exported symbols and unslid addresses (for dsc.py)."""
import bisect, re, sys
cache, report, want = sys.argv[1], sys.argv[2], sys.argv[3:]
sys.argv = ["dsc", cache, "list", "^$"]
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dsc
c = dsc.c; syms = {}; show = False
def name(img, off):
    path = [p for p in c.images if p.endswith("/" + img)]
    if not path: return ""
    if img not in syms: syms[img] = sorted((v & ~1, n) for n, (v, d) in c.symbols(img).items())
    a = c.images[min(path, key=len)] + off; l = syms[img]; i = bisect.bisect(l, (a, "\xff")) - 1
    return "%08x %s+%x" % (a, l[i][1], a - l[i][0]) if i >= 0 else "%08x" % a
for line in open(report, encoding="utf8", errors="replace"):
    line = line.rstrip()
    m = re.match(r"Thread (\d+)", line)
    if m: show = not want or m.group(1) in want
    if line.startswith(("Binary Images", "Thread 0 crashed")): show = False
    if not show: continue
    m = re.match(r"(\d+)\s+(\S+)\s+0x\w+ 0x\w+ \+ (\d+)", line)
    print("%2s %-24s %s" % (m.group(1), m.group(2), name(m.group(2), int(m.group(3))) or "+0x%x" % int(m.group(3))) if m else line)
