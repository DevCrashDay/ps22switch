#!/usr/bin/env python3
"""Export a clean-room functions.txt manifest for eerecomp from an ELF's FUNC symbols.

Phase 2 M1.1 without Ghidra: reads the ELF32 symbol table (the same STT_FUNC rule
recomp/elf.cpp uses), writes one "<start hex> <end hex>" line per symbol with a
non-zero size. Addresses and sizes only -- never code bytes. With --names, also
writes a sidecar "<start hex> <name>" file (symbol names are identifiers, kept out
of the manifest itself).

Usage: export_ps2_functions.py <elf> <functions.txt> [--names <names.txt>]
"""
import argparse
import struct
import sys


def read_cstr(data, off):
    end = data.index(b"\0", off)
    return data[off:end].decode("utf-8", "replace")


def func_symbols(data):
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise SystemExit("not a little-endian 32-bit ELF")
    (shoff,) = struct.unpack_from("<I", data, 32)
    (ehsize, phentsize, phnum, shentsize, shnum, shstrndx) = struct.unpack_from("<HHHHHH", data, 40)
    sections = []
    for i in range(shnum):
        at = shoff + i * shentsize
        name, typ, flags, addr, off, size, link, info, align, entsize = struct.unpack_from("<IIIIIIIIII", data, at)
        sections.append(dict(name=name, type=typ, addr=addr, off=off, size=size, link=link, entsize=entsize))
    shstr = sections[shstrndx]
    for s in sections:
        s["sname"] = read_cstr(data, shstr["off"] + s["name"]) if shstr["size"] else ""
    out = []
    for s in sections:
        if s["type"] != 2 or not s["entsize"]:  # SHT_SYMTAB
            continue
        strtab = sections[s["link"]]
        for at in range(s["off"], s["off"] + s["size"], s["entsize"]):
            name, value, size, info, other, shndx = struct.unpack_from("<IIIBBH", data, at)
            if (info & 0xF) != 2 or not value or not size:  # STT_FUNC only, sized symbols only
                continue
            out.append((value, value + size, read_cstr(data, strtab["off"] + name) if name else ""))
    out.sort()
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("elf")
    ap.add_argument("functions", help="output functions.txt path")
    ap.add_argument("--names", help="optional sidecar: '<start hex> <symbol name>' per line")
    args = ap.parse_args()
    data = open(args.elf, "rb").read()
    funcs = func_symbols(data)
    with open(args.functions, "w") as f:
        for start, end, _ in funcs:
            f.write(f"{start:08x} {end:08x}\n")
    if args.names:
        with open(args.names, "w") as f:
            for start, _end, name in funcs:
                f.write(f"{start:08x} {name}\n")
    print(f"{len(funcs)} functions -> {args.functions}" + (f" (+ {args.names})" if args.names else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
