import re, sys
"""frames.py LOG : the frames the Wi-Fi model traced, one line each."""
cur = None; out = []
for l in open(sys.argv[1], encoding="latin1"):
    m = re.search(r"\[SDIO\] (guest frame|host -> guest) \((\d+) bytes\)", l)
    if m: cur = [m.group(1), int(m.group(2)), []]; out.append(cur); continue
    m = re.match(r"ipod_touch_sdio_log  ([0-9a-f]{2})$", l.strip("\r\n"))
    if m and cur is not None: cur[2].append(int(m.group(1), 16))
    elif "SDIO" in l: cur = None
for w, n, b in out:
    et = b[12] << 8 | b[13]; d = ""
    if et == 0x800 and len(b) >= 34: d = "ip proto %d %s -> %s" % (b[23], ".".join(map(str, b[26:30])), ".".join(map(str, b[30:34]))) + (" ports %d %d" % (b[34] << 8 | b[35], b[36] << 8 | b[37]) if len(b) >= 38 else "")
    elif et == 0x806: d = "arp op %d %s -> %s" % (b[21], ".".join(map(str, b[28:32])), ".".join(map(str, b[38:42])))
    print(w[:5], n, hex(et), d)
