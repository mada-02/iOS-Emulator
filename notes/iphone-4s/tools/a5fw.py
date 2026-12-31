"""The other A5 devices' firmware, looked up online (api.ipsw.me, Apple's servers, The Apple Wiki's keys).
a5fw.py keys PRODUCT...         which versions have every key a preparation needs, and what the others lack
a5fw.py entry PRODUCT BUILD...  their entries for resources/firmware-catalog.json, on stdout (status untested)
a5fw.py dt BUILD PRODUCT...     their decrypted device trees into a5-work/dec/<product>-<build>.dt.bin (dt.py, cmpdt.py). Only
                                a few KB of each IPSW are downloaded.
a5fw.py iboot BUILD PRODUCT...  the same for their iBoots (.iboot.bin), which hold the board's product ID"""
import json, os, re, struct, subprocess, sys, time, urllib.parse, urllib.request, zlib
from concurrent.futures import ThreadPoolExecutor
root = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
dec = os.path.join(root, "EXTERNAL", "build", "a5-work", "dec")
openssl = next((p for p in (os.path.join(root, "EXTERNAL", "msys64", d, "bin", "openssl.exe") for d in ("usr", "ucrt64")) if os.path.exists(p)), "openssl")

def get(url, span=None):
    q = urllib.request.Request(url, headers={"User-Agent": "firmware-lookup/1.0", **({"Range": "bytes=%d-%d" % span} if span else {})})
    for left in (2, 1, 0):
        try: return urllib.request.urlopen(q, timeout=25)
        except OSError:
            if not left: raise
            time.sleep(1)

def key_pages(product):
    """{build: (version, page text)} of the wiki's key pages for a product."""
    api = lambda **q: json.load(get("https://theapplewiki.com/api.php?" + urllib.parse.urlencode({"action": "query", "format": "json", **q})))
    space = next(n["id"] for n in api(meta="siteinfo", siprop="namespaces")["query"]["namespaces"].values() if n.get("canonical", n["*"]) == "Keys")
    pages, more = {}, {}
    while True:
        r = api(generator="search", gsrsearch='intitle:"%s"' % product, gsrnamespace=space, gsrlimit=50, prop="revisions", rvprop="content", rvslots="main", **more)
        for p in r.get("query", {}).get("pages", {}).values():
            if "(%s)" % product in p["title"] and "revisions" in p:
                text = p["revisions"][0]["slots"]["main"]["*"]; pages[field(text, "Build")] = (field(text, "Version"), text)
        if "continue" not in r: return pages
        more = r["continue"]

def field(text, name): return (re.search(r"(?i)\|\s*%s\s*=[ \t]*(\S*)" % name, text) or [0, ""])[1]

def keys(product):
    has = lambda t, *names: any(re.fullmatch(r"[0-9a-fA-F]{32,}|(?i:not)", field(t, n + "Key")) for n in names)
    good, bad = [], []
    for build, (version, t) in key_pages(product).items():
        lacks = [n for n, ok in (("rootfs", has(t, "RootFS")), ("kernel", has(t, "Kernelcache")), ("device tree", has(t, "DeviceTree")),
                                 ("ramdisk", has(t, "RestoreRamdisk", "UpdateRamdisk"))) if not ok]
        (bad if lacks else good).append("%s/%s" % (version, build) + (" (%s)" % ", ".join(lacks) if lacks else ""))
    return "%s: %d complete: %s\n   lacking: %s" % (product, len(good), " ".join(sorted(good)), "; ".join(sorted(bad)))

def image(product, build, name, kind):
    """One image of an IPSW, decrypted, into dec/<product>-<build>.<kind>.bin: the DeviceTree or the iBoot."""
    url = next(f["url"] for f in json.load(get("https://api.ipsw.me/v4/device/%s?type=ipsw" % product))["firmwares"] if f["buildid"] == build)
    text = key_pages(product)[build][1]; key, iv = field(text, name + "Key"), field(text, name + "IV")
    part = lambda at, size: get(url, (at, at + size - 1)).read()
    size = int(get(url, (0, 0)).headers["Content-Range"].split("/")[1]); tail = part(size - 65557, 65557)
    length, start = struct.unpack_from("<II", tail, tail.rfind(b"PK\5\6") + 12); names = part(start, length); o = 0
    while o < length:
        method, = struct.unpack_from("<H", names, o + 10); packed, _, n, x, c = struct.unpack_from("<IIHHH", names, o + 20)
        at, = struct.unpack_from("<I", names, o + 42); path = names[o + 46:o + 46 + n].decode(); o += 46 + n + x + c
        if "/%s." % name in path: break
    else: raise RuntimeError("no %s in the IPSW" % name)
    data = part(at + 30 + sum(struct.unpack_from("<HH", part(at, 30), 26)), packed); data = zlib.decompress(data, -15) if method == 8 else data
    o = 20   # an img3's tags follow its header
    while data[o:o + 4] != b"ATAD": o += struct.unpack_from("<I", data, o + 4)[0]
    body = data[o + 12:o + 12 + struct.unpack_from("<I", data, o + 8)[0]]; whole = len(body) & ~15
    plain = subprocess.run([openssl, "enc", "-d", "-aes-%d-cbc" % (len(key) * 4), "-K", key, "-iv", iv, "-nopad"], input=body[:whole], capture_output=True, check=True).stdout + body[whole:]
    if {"dt": b"compatible", "iboot": b"iBoot-"}[kind] not in plain: raise RuntimeError("decrypted to junk: wrong key?")
    file = os.path.join(dec, "%s-%s.%s.bin" % (product, build, kind)); open(file, "wb").write(plain); return file

def entry(product, build):
    device = json.load(get("https://api.ipsw.me/v4/device/%s?type=ipsw" % product)); fw = next(f for f in device["firmwares"] if f["buildid"] == build)
    text = key_pages(product)[build][1]; board = device["boardconfig"].lower(); known = {}
    names = "RootFS UpdateRamdisk RestoreRamdisk AppleLogo BatteryCharging0 BatteryCharging1 BatteryFull BatteryLow0 BatteryLow1 DeviceTree GlyphCharging GlyphPlugin iBEC iBoot iBSS Kernelcache LLB RecoveryMode"
    for n in names.split():
        file, key, iv = (field(text, n + part) for part in ("", "Key", "IV"))
        if not file or not re.fullmatch(r"[0-9a-fA-F]{32,}", key): continue
        disk = n == "RootFS" or "Ramdisk" in n
        known[{"RootFS": "rootfs", "Kernelcache": "kernelcache"}.get(n, n.replace("disk", "Disk"))] = {"file": file + ".dmg" * (disk and not file.endswith(".dmg")), "key": key, **({"iv": iv} if n != "RootFS" else {})}
    key_lines = ",\n".join("   %s: %s" % (json.dumps(n), json.dumps(k)) for n, k in known.items())
    released = (fw["releasedate"] or fw["uploaddate"])[:10]
    return """ {
  "id": "%s-%s",
  "board": "%s",
  "product_type": "%s",
  "version": "%s",
  "build": "%s",
  "released": "%s",
  "status": "untested",
  "source": %s,
  "keys": {
%s
  },
  "recipe": {"name": "%s", "version": 1, "storage": "16g", "system_mib": 1280, "data_size": "partition", "boot": "kboot", "options": {"ca_ogl": true, "appsync": true, "web_proxy": true}},
  "emulator": {"min_protocol": 1},
  "estimates": {"prepared_bytes": 4500000000, "peak_bytes": 8000000000, "seconds": 300}
 },""" % (board, build, board, product, fw["version"], build, released, json.dumps({"kind": "ipsw", "url": fw["url"], "sha1": fw["sha1sum"], "bytes": fw["filesize"]}), key_lines, board[:-2])

def safely(work):
    try: return work()
    except Exception as e: return "failed: %r" % e

if len(sys.argv) < 3 or sys.argv[1] not in ("keys", "dt", "iboot", "entry"): sys.exit(__doc__)
if sys.argv[1] == "entry": [print(entry(sys.argv[2], b)) for b in sys.argv[3:]]; sys.exit()
jobs = [(p, (lambda p=p: keys(p))) for p in sys.argv[2:]] if sys.argv[1] == "keys" else [(p, (lambda p=p: image(p, sys.argv[2], {"dt": "DeviceTree", "iboot": "iBoot"}[sys.argv[1]], sys.argv[1]))) for p in sys.argv[3:]]
with ThreadPoolExecutor(4) as pool:
    for (p, _), r in zip(jobs, pool.map(lambda j: safely(j[1]), jobs)): print(p, "->", r)
