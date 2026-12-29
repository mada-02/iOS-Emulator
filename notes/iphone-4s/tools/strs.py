import re, sys
b = open(sys.argv[1], "rb").read(); pat = re.compile(sys.argv[2].encode())
for m in re.finditer(rb"[\x20-\x7e\t\n]{5,}", b):
    if pat.search(m.group()): print("%x %s" % (m.start(), m.group().decode().replace("\n", "\\n")[:230]))
