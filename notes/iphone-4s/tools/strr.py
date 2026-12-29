import re, sys
b = open(sys.argv[1], "rb").read(); lo, hi = int(sys.argv[2], 16), int(sys.argv[3], 16)
for m in re.finditer(rb"[\x20-\x7e\t\n]{4,}", b[lo:hi]):
    print("%x %s" % (lo + m.start(), m.group().decode().replace("\n", "\\n")[:200]))
