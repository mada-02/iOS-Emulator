import json, struct, sys
b = open(sys.argv[1], "rb").read(); n = struct.unpack_from("<I", b, 8)[0]; j = json.loads(b[12:12+n]); print(json.dumps(j)[:2900])
