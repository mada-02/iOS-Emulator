#!/usr/bin/env python3
"""Adds exported names to a built OpenGLES (build.sh's), as aliases of one it has, without Apple's linker.

    add_names.py OPENGLES EXISTING NEW...      (names without the leading _; the file is edited in place)

build.sh needs a Mac, and lld has no armv7 Mach-O. A new firmware's export that needs no code of its own (iOS 9's
kEAGLColorFormat..._XR10 strings, which nothing on an armv7 device asks for) can go into the existing binary instead:

    add_names.py OpenGLES kEAGLColorFormatRGBA8 kEAGLColorFormatRGBA_XR10_64BPP ...

opengles.exports and opengles.c carry the same names, so the next full build has them as well. Only the armv7 slice,
the last in the file, is edited: its firmwares are the ones with new names. dyld binds by a binary search of the
exported symbols, so each name goes in its sorted place; the symbol numbers past it (the indirect symbol table and the
external relocations) move up, and the slice gets a new ad hoc signature.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "it-install"))
from adhoc import signature  # noqa: E402

LC_SEGMENT, LC_SYMTAB, LC_DYSYMTAB, LC_CODE_SIGNATURE, LC_DYLD_INFO = 1, 2, 0xb, 0x1d, 0x22
INDIRECT_SPECIAL = 0xC0000000        # INDIRECT_SYMBOL_LOCAL and _ABS: not symbol numbers


def commands(image):
    """{command: offset} of a Mach-O's load commands, and [(name, offset)] of its segments."""
    found, segments, at = {}, [], 28
    for _ in range(struct.unpack_from("<I", image, 16)[0]):
        cmd, size = struct.unpack_from("<II", image, at)
        found[cmd & 0x7fffffff] = at
        if cmd == LC_SEGMENT:
            segments.append((image[at + 8:at + 24].rstrip(b"\0").decode(), at))
        at += size
    return found, dict(segments)


def add_names(image, existing, new):
    """The thin Mach-O `image` with each of `new` exported at the address of `existing`."""
    lc, segments = commands(image)
    if LC_DYLD_INFO in lc:
        raise SystemExit("this binary exports through LC_DYLD_INFO: only a legacy-linked one can be edited")
    symoff, nsyms, stroff, strsize = struct.unpack_from("<4I", image, lc[LC_SYMTAB] + 8)
    dy = list(struct.unpack_from("<18I", image, lc[LC_DYSYMTAB] + 8))
    first, count, indirect, nindirect, extrel, nextrel = dy[2], dy[3], dy[12], dy[13], dy[14], dy[15]
    linkedit = struct.unpack_from("<I", image, segments["__LINKEDIT"] + 32)[0]
    symbols = [image[symoff + 12 * i:symoff + 12 * i + 12] for i in range(nsyms)]
    strings = bytearray(image[stroff:stroff + strsize].rstrip(b"\0") + b"\0")

    def name(symbol):
        at = struct.unpack_from("<I", symbol)[0]
        return bytes(strings[at:strings.index(b"\0", at)])

    exported = symbols[first:first + count]
    names = [name(s) for s in exported]
    if names != sorted(names):
        raise SystemExit("the exported symbols aren't sorted: dyld's binary search would miss names")
    target = exported[names.index(b"_" + existing.encode())]
    added = []
    for n in new:
        n = b"_" + n.encode()
        if n not in names:
            added.append(struct.pack("<I", len(strings)) + target[4:])
            strings += n + b"\0"
    if not added:
        return image
    merged = sorted([(name(s), i, s) for i, s in enumerate(exported)] + [(name(s), None, s) for s in added],
                    key=lambda x: x[0])
    moved = {first + old: first + at for at, (_, old, _) in enumerate(merged) if old is not None}

    def renumber(n):
        return moved.get(n, n + len(added) if n >= first + count else n)

    out = bytearray(image[:linkedit])
    # __LINKEDIT again: the relocations where they were, then the symbols, the indirect table and the strings
    out += image[linkedit:symoff]
    for i in range(nextrel):
        address, info = struct.unpack_from("<II", out, extrel + 8 * i)
        struct.pack_into("<II", out, extrel + 8 * i, address, info & 0xff000000 | renumber(info & 0xffffff))
    new_symoff = len(out)
    out += b"".join(symbols[:first] + [s for _, _, s in merged] + symbols[first + count:])
    new_indirect = len(out)
    for i in range(nindirect):
        n = struct.unpack_from("<I", image, indirect + 4 * i)[0]
        out += struct.pack("<I", n if n & INDIRECT_SPECIAL else renumber(n))
    new_stroff = len(out)
    out += strings
    out += b"\0" * (-len(out) % 16)
    dy[3] += len(added)
    dy[4] += len(added)
    dy[12] = new_indirect
    struct.pack_into("<4I", out, lc[LC_SYMTAB] + 8, new_symoff, nsyms + len(added), new_stroff, len(out) - new_stroff)
    struct.pack_into("<18I", out, lc[LC_DYSYMTAB] + 8, *dy)
    # The signature covers the header, so its size goes in first (it depends only on the length of the code).
    blob = len(signature(bytes(out), "OpenGLES"))
    struct.pack_into("<2I", out, lc[LC_CODE_SIGNATURE] + 8, len(out), blob)
    size = len(out) + blob - linkedit
    if size > struct.unpack_from("<I", out, segments["__LINKEDIT"] + 28)[0]:
        raise SystemExit("__LINKEDIT has no room left")
    struct.pack_into("<I", out, segments["__LINKEDIT"] + 36, size)
    return bytes(out) + signature(bytes(out), "OpenGLES")


def edit_armv7(path, edit):
    """The fat file `path` with its armv7 slice replaced by edit(slice)."""
    with open(path, "rb") as f:
        fat = bytearray(f.read())
    if fat[:4] != b"\xca\xfe\xba\xbe":
        raise SystemExit(f"{path}: not the fat OpenGLES build.sh makes")
    last = 8 + 20 * (struct.unpack_from(">I", fat, 4)[0] - 1)
    cpu, subtype, offset, size, _ = struct.unpack_from(">5I", fat, last)
    if (cpu, subtype) != (12, 9) or offset + size != len(fat):
        raise SystemExit(f"{path}: the armv7 slice isn't the last one")
    image = edit(bytes(fat[offset:]))
    struct.pack_into(">I", fat, last + 12, len(image))
    with open(path, "wb") as f:
        f.write(fat[:offset] + image)


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    edit_armv7(sys.argv[1], lambda image: add_names(image, sys.argv[2], sys.argv[3:]))


if __name__ == "__main__":
    main()
