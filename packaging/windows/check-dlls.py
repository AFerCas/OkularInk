#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
"""Checks that the DLLs of a portable folder fit together: check-dlls.py <folder>

collect.sh makes sure that every DLL is there. This looks inside: does it also have every function
that the others import from it? If not, Windows says "The specified procedure could not be found".
"""
import struct
import sys
from pathlib import Path


class Image:
    """Name, exports and imports of an .exe or .dll."""

    def __init__(self, data):
        self.data = data
        pe = self.u32(0x3C)
        if data[:2] != b"MZ" or data[pe:pe + 4] != b"PE\0\0":
            raise ValueError("not a Windows program")
        count, optional_size = self.u16(pe + 6), self.u16(pe + 20)
        optional = pe + 24
        if self.u16(optional) != 0x20B:
            raise ValueError("not a 64-bit program")
        table = optional + optional_size
        self.sections = [struct.unpack_from("<4I", data, table + 40 * i + 8) for i in range(count)]
        self.name, self.exports = self.read_exports(self.u32(optional + 112))
        self.imports = self.read_imports(self.u32(optional + 120))

    def u16(self, at):
        return struct.unpack_from("<H", self.data, at)[0]

    def u32(self, at):
        return struct.unpack_from("<I", self.data, at)[0]

    def offset(self, rva):
        for size, start, raw_size, raw in self.sections:
            if start <= rva < start + max(size, raw_size):
                return rva - start + raw
        raise ValueError(f"address {rva:#x} is in no section")

    def text(self, rva):
        at = self.offset(rva)
        return self.data[at:self.data.index(b"\0", at)].decode("latin-1")

    def read_exports(self, rva):
        if not rva:
            return "", set()
        at = self.offset(rva)
        base, functions, names = (self.u32(at + i) for i in (16, 20, 24))
        found = {f"#{base + i}" for i in range(functions)}
        if names:
            table = self.offset(self.u32(at + 32))
            found |= {self.text(self.u32(table + 4 * i)) for i in range(names)}
        return self.text(self.u32(at + 12)), found

    def read_imports(self, rva):
        found = {}
        if not rva:
            return found
        at = self.offset(rva)
        while self.u32(at + 12):
            names = found.setdefault(self.text(self.u32(at + 12)).lower(), set())
            entry = self.offset(self.u32(at) or self.u32(at + 16))
            while value := struct.unpack_from("<Q", self.data, entry)[0]:
                names.add(f"#{value & 0xFFFF}" if value >> 63 else self.text((value & 0x7FFFFFFF) + 2))
                entry += 8
            at += 20
        return found


def mismatches(images):
    """images: {file name in lower case: Image}. Yields (file, DLL, missing functions)."""
    for file, image in sorted(images.items()):
        for dll, names in sorted(image.imports.items()):
            if dll in images and (missing := names - images[dll].exports):
                yield file, dll, sorted(missing)


def main():
    folder = Path(sys.argv[1])
    images = {p.name.lower(): Image(p.read_bytes()) for p in folder.rglob("*") if p.suffix.lower() in (".dll", ".exe")}
    if not images:
        sys.exit(f"check-dlls.py: ERROR: no programs in {folder}")
    bad = list(mismatches(images))
    for file, dll, missing in bad:
        print(f"check-dlls.py: {file} needs from {dll}, which does not have it: {', '.join(missing[:8])}"
              + (f" and {len(missing) - 8} more" if len(missing) > 8 else ""), file=sys.stderr)
    if bad:
        sys.exit("check-dlls.py: ERROR: the DLLs do not fit together")
    print(f"check-dlls.py: ok, {len(images)} files fit together")


if __name__ == "__main__":
    main()
