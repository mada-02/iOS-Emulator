#!/usr/bin/env python3
"""Adds methods to the classes of a built OpenGLES (build.sh's), as aliases of ones they have, without Apple's linker.

    add_methods.py OPENGLES CLASS SELECTOR TYPES EXISTING [CLASS SELECTOR TYPES EXISTING]...   (edited in place)

For a new firmware's method that needs no code of its own, as add_names.py is for exports: iOS 8's CoreImage names its
contexts (setDebugLabel:), and an EAGLContext without the method took SpringBoard down with it. TYPES is the
method's @encode; EXISTING, whose code it runs, may be a method of any of the file's classes:

    add_methods.py OpenGLES EAGLContext setDebugLabel: v12@0:4@8 setParameter:to:

opengles.c has the same methods, so the next full build has them as well. Only the armv7 slice is edited. A class's
method list can't grow where it is, so a longer one goes after __DATA's variables, whose pages the file then holds
too (zeros, but for the lists). dyld moves the lists' pointers through local relocations, as it does the others'.
"""
import struct
import sys

from add_names import LC_CODE_SIGNATURE, LC_DYSYMTAB, LC_SYMTAB, commands, edit_armv7, signature

INSTANCE_METHODS = 20                # of a class's read-only data: where its method list's address is


class Image:
    """A thin Mach-O, by address."""

    def __init__(self, data):
        self.data = bytearray(data)
        self.lc, self.segments = commands(self.data)

    def segment(self, name):
        """(vmaddr, vmsize, fileoff, filesize)"""
        return struct.unpack_from("<4I", self.data, self.segments[name] + 24)

    def sections(self, segment):
        """{name: (address, size)}"""
        at = self.segments[segment]
        return {bytes(self.data[s:s + 16]).rstrip(b"\0").decode(): struct.unpack_from("<2I", self.data, s + 32)
                for s in range(at + 56, at + 56 + 68 * struct.unpack_from("<I", self.data, at + 48)[0], 68)}

    def offset(self, address):
        for name in self.segments:
            vm, _, off, size = self.segment(name)
            if vm <= address < vm + size:
                return address - vm + off
        raise ValueError(f"0x{address:x} isn't in the file")

    def word(self, address):
        return struct.unpack_from("<I", self.data, self.offset(address))[0]

    def string(self, address):
        at = self.offset(address)
        return bytes(self.data[at:self.data.index(b"\0", at)]).decode()

    def classes(self):
        """{name: the address of its read-only data}"""
        at, size = self.sections("__DATA")["__objc_classlist"]
        data = [self.word(self.word(a) + 16) & ~3 for a in range(at, at + size, 4)]
        return {self.string(self.word(ro + 16)): ro for ro in data}

    def methods(self, ro):
        """[(name, types, code)], the addresses in a class's method list."""
        at = self.word(ro + INSTANCE_METHODS)
        return [struct.unpack_from("<3I", self.data, self.offset(at + 8 + 12 * i)) for i in range(self.word(at + 4))]


def add_methods(data, new):
    """The thin Mach-O `data` with each (class, selector, types, existing selector) of `new`."""
    image = Image(data)
    classes = image.classes()
    code = {image.string(name): imp for ro in classes.values() for name, _, imp in image.methods(ro)}
    vm, vmsize, fileoff, filesize = image.segment("__DATA")
    start = max(a + n for a, n in image.sections("__DATA").values()) + 15 & ~15
    block, pointers = bytearray(), []

    for name in dict.fromkeys(n[0] for n in new):
        methods = image.methods(classes[name])
        have = {image.string(m[0]) for m in methods}
        for _, selector, types, existing in (n for n in new if n[0] == name and n[1] not in have):
            texts = []
            for text in (selector, types):
                texts.append(start + len(block))
                block += text.encode() + b"\0"
            methods.append((*texts, code[existing]))
        if len(methods) == len(have):
            continue
        block += b"\0" * (-len(block) % 4)
        at = start + len(block)
        block += struct.pack("<2I", 12, len(methods)) + b"".join(struct.pack("<3I", *m) for m in methods)
        pointers += range(at + 8, at + 8 + 12 * len(methods), 4)
        struct.pack_into("<I", image.data, image.offset(classes[name] + INSTANCE_METHODS), at)
    if not block:
        return data
    if start + len(block) > vm + vmsize:
        raise SystemExit("__DATA has no room left")

    # The local relocations: `pointers`, like the one of the method list's own address in the class.
    dysymtab, symtab = image.lc[LC_DYSYMTAB] + 8, image.lc[LC_SYMTAB] + 8
    locrel, count = struct.unpack_from("<2I", image.data, dysymtab + 64)
    base = image.segment("__TEXT")[0]
    known = dict(struct.unpack_from("<2I", image.data, locrel + 8 * i) for i in range(count))
    like = known[next(iter(classes.values())) + INSTANCE_METHODS - base]
    relocations = b"".join(struct.pack("<2I", a - base, like) for a in pointers)

    # The file again: __DATA whole, then __LINKEDIT without its signature, the new relocations after the old ones.
    linkedit = image.segment("__LINKEDIT")[2]
    end = struct.unpack_from("<I", image.data, image.lc[LC_CODE_SIGNATURE] + 8)[0]
    grown, split = vmsize - filesize, locrel + 8 * count
    out = image.data[:fileoff + filesize] + bytes(grown) + image.data[linkedit:split] + relocations + image.data[split:end]
    out[fileoff + start - vm:fileoff + start - vm + len(block)] = block
    out += b"\0" * (-len(out) % 16)
    for field in [symtab, symtab + 8] + [dysymtab + 4 * i for i in (6, 8, 10, 12, 14, 16)]:
        value = struct.unpack_from("<I", out, field)[0]
        if value:
            struct.pack_into("<I", out, field, value + grown + (len(relocations) if value >= split else 0))
    struct.pack_into("<I", out, dysymtab + 68, count + len(pointers))
    struct.pack_into("<I", out, image.segments["__DATA"] + 36, vmsize)
    blob = len(signature(bytes(out), "OpenGLES"))
    struct.pack_into("<2I", out, image.lc[LC_CODE_SIGNATURE] + 8, len(out), blob)
    size = len(out) + blob - linkedit - grown
    if size > image.segment("__LINKEDIT")[1]:
        raise SystemExit("__LINKEDIT has no room left")
    struct.pack_into("<2I", out, image.segments["__LINKEDIT"] + 32, linkedit + grown, size)
    return bytes(out) + signature(bytes(out), "OpenGLES")


def main():
    if len(sys.argv) < 6 or (len(sys.argv) - 2) % 4:
        raise SystemExit(__doc__)
    new = [tuple(sys.argv[i:i + 4]) for i in range(2, len(sys.argv), 4)]
    edit_armv7(sys.argv[1], lambda image: add_methods(image, new))


if __name__ == "__main__":
    main()
