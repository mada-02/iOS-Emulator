"""plist.py KERNEL TEXT : each kext's Info.plist in a prelinked kernel whose identifier holds TEXT, personalities as text."""
import re, sys
b = open(sys.argv[1], "rb").read()
at = b.find(b"<key>_PrelinkInfoDictionary</key>"); t = b[at:].decode("latin1")
for m in re.finditer(r"<key>CFBundleIdentifier</key><string[^>]*>([^<]+)</string>", t):
    if sys.argv[2] in m.group(1):
        lo = t.rfind("<key>CFBundleName</key>", max(0, m.start() - 6000), m.start()); print("=====", m.group(1), m.start()); 
        print(re.sub(r"\s+", " ", t[m.start() - 1500:m.start() + 5500])); 
        if len(sys.argv) < 4: break
