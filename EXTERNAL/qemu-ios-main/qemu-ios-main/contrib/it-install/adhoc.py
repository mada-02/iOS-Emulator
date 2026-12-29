"""An ad hoc code signature for a Mach-O, without Apple's tools (build.py beside this file, gles-public/add_names.py)."""
import hashlib
import struct

PAGE = 4096
REQUIREMENTS, ENTITLEMENTS = 2, 5        # slots: a blob's type in the superblob, and its hash before the code's


def entitlements(names):
    """A blob granting each entitlement of `names` (true)."""
    keys = "".join(f"\t<key>{n}</key>\n\t<true/>\n" for n in names)
    xml = ('<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" '
           f'"http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n<plist version="1.0">\n<dict>\n{keys}</dict>\n</plist>\n')
    return struct.pack(">II", 0xFADE7171, 8 + len(xml)) + xml.encode()


def signature(code, identifier, grants=()):
    """The signature of `code` (the Mach-O up to where the signature goes): a superblob of a SHA-1 code directory, an
    empty requirement set and the entitlements `grants`. Its size depends only on the lengths of `code` and
    `identifier`, and on `grants`."""
    blobs = {REQUIREMENTS: struct.pack(">III", 0xFADE0C01, 12, 0)}
    if grants:
        blobs[ENTITLEMENTS] = entitlements(grants)
    special = [hashlib.sha1(blobs[slot]).digest() if slot in blobs else b"\0" * 20
               for slot in range(max(blobs), 0, -1)]
    slots = [hashlib.sha1(code[i:i + PAGE]).digest() for i in range(0, len(code), PAGE)]
    ident = identifier.encode() + b"\0"
    hashes = 44 + len(ident) + 20 * len(special)
    directory = struct.pack(">IIIIIIIIIBBBBI", 0xFADE0C02, hashes + 20 * len(slots), 0x20001, 2, hashes, 44, len(special),
                            len(slots), len(code), 20, 1, 0, 12, 0) + ident + b"".join(special) + b"".join(slots)
    parts = [(0, directory)] + sorted(blobs.items())
    at = 12 + 8 * len(parts)
    index = b""
    for slot, blob in parts:
        index += struct.pack(">II", slot, at)
        at += len(blob)
    return struct.pack(">III", 0xFADE0CC0, at, len(parts)) + index + b"".join(blob for _, blob in parts)
