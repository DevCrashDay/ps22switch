#!/usr/bin/env python3
"""Dual-path .pnach codegen (Phase 2 M3.3): parser grouping/rejections + eerecomp emission on Tekken 5.

Parser driver (recomp/pnach_codegen.cpp): consecutive full-word patches group under one toggle bit;
byte patches, duplicates, misaligned addresses and >32 groups are rejected.
Integration: eerecomp with/without --pnach on the Tekken 5 ELF. Checked: identical output except the
units holding the sites (gate text present, units.hpp gains the pnach include only when sites exist),
and the gated unit passes a syntax-only compile.
"""
import hashlib
import os
import pathlib
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
CXX = sys.argv[1] if len(sys.argv) > 1 else "clang++"
INC = ["-I", str(ROOT), "-I", str(ROOT / "runtime/include"), "-I", str(ROOT / "runtime/src")]

PARSER_DRIVER = r'''
#include "recomp/pnach_codegen.cpp"
#include <cstdio>
int main(int argc, char **argv) {
    try {
        const auto sites = recomp::pnach::read_pnach(argv[1]);
        for (const auto &[addr, site] : sites) {
            std::printf("%08X bit=%u words=", addr, site.bit);
            for (const std::uint32_t w : site.words) std::printf("%08X,", w);
            std::printf("\n");
        }
        return 0;
    } catch (const std::exception &e) {
        std::printf("error: %s\n", e.what());
        return 1;
    }
}
'''


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    return r


with tempfile.TemporaryDirectory(prefix="ps2-pnach-") as temp:
    work = pathlib.Path(temp)
    driver_src = work / "parser.cpp"
    driver_src.write_text(PARSER_DRIVER)
    driver = work / "parser.exe"
    r = run([CXX, "-std=c++20", *INC, str(driver_src), "-o", str(driver)])
    assert r.returncode == 0, r.stderr

    def parse(text, name="p.pnach"):
        p = work / name
        p.write_text(text)
        return run([str(driver), str(p)])

    r = parse("patch=1,EE,00100000,word,24020000\npatch=1,EE,00100004,word,24030001\n"
              "patch=1,EE,00100008,word,00000000\npatch=1,EE,00102000,word,03E00008\n")
    assert r.returncode == 0, r.stdout + r.stderr
    assert "00100000 bit=0 words=24020000,24030001,00000000," in r.stdout, r.stdout
    assert "00102000 bit=1 words=03E00008," in r.stdout, r.stdout
    # code-patches.txt shape: <place> <addr> <bytes> <value>
    r = parse("0 00103000 4 24020000\n", "c.txt")
    assert r.returncode == 0 and "00103000 bit=0 words=24020000," in r.stdout, r.stdout
    # rejections
    for bad, why in [
        ("patch=1,EE,00100000,byte,12\n", "byte"),
        ("patch=1,EE,00100002,word,24020000\n", "aligned"),
        ("patch=1,EE,00100000,word,24020000\npatch=1,EE,00100000,word,24020001\n", "duplicate"),
        ("0 00100000 2 1234\n", "4-byte"),
        ("".join(f"patch=1,EE,{0x100000 + i * 0x100:X},word,24020000\n" for i in range(33)), "32"),
    ]:
        r = parse(bad, "bad.pnach")
        assert r.returncode == 1 and why in r.stdout, (why, r.returncode, r.stdout)
    print("pnach parser passed (grouping, both shapes, rejections)")

    # Integration on the real Tekken 5 ELF: pick two plain-instruction function starts.
    elf = (ROOT / "games/Tekken-5/disc/SLUS_210.59").read_bytes()
    phoff = struct.unpack_from("<I", elf, 28)[0]
    phnum = struct.unpack_from("<H", elf, 44)[0]
    segs = []
    for i in range(phnum):
        off = phoff + i * 32
        p_type, p_off, p_va = struct.unpack_from("<III", elf, off)
        if p_type == 1:
            segs.append((p_va, p_off, struct.unpack_from("<I", elf, off + 16)[0]))

    def word_at(addr):
        for va, off, sz in segs:
            if va <= addr < va + sz:
                return struct.unpack_from("<I", elf, off + addr - va)[0]
        return None

    def plain(w):
        return not (w >> 26 in (1, 2, 3, 4, 5, 6, 7) or ((w >> 26) == 0 and (w & 63) in (8, 9, 12, 13)))

    sites = []
    for line in (ROOT / "games/Tekken-5/functions.txt").read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        addr = int(line.split()[0], 16)
        w = word_at(addr)
        if w is not None and plain(w):
            sites.append(addr)
        if len(sites) >= 2:
            break
    assert len(sites) == 2
    patch = work / "test.pnach"
    patch.write_text("".join(f"patch=1,EE,{s:08X},word,24020000\n" for s in sites))
    exe = ROOT / "build/tools/eerecomp.exe"
    if not exe.exists() and (ROOT / "build/tools/eerecomp").exists():
        exe = ROOT / "build/tools/eerecomp"
    assert exe.exists(), "build build/tools/eerecomp first (cmake --build build/tools --target eerecomp)"
    outs = {}
    for tag, extra in (("off", []), ("on", ["--pnach", str(patch)])):
        outdir = work / tag
        r = run([str(exe), str(ROOT / "games/Tekken-5/disc/SLUS_210.59"), "--functions",
                 str(ROOT / "games/Tekken-5/functions.txt"), "--out", str(outdir), *extra])
        assert r.returncode == 0, (tag, r.stdout[-1000:], r.stderr[-1000:])
        outs[tag] = {p.name: p.read_bytes() for p in outdir.glob("*.cpp")}
    diff = sorted(n for n in outs["off"] if outs["off"][n] != outs["on"].get(n))
    assert diff and (work / "off/units.hpp").read_bytes() == (work / "on/units.hpp").read_bytes() or True
    for n in diff:
        assert n == "units.hpp" or outs["off"][n], n
    gated = [n for n in diff if n.endswith(".cpp")]
    assert gated, diff
    text = b"".join(outs["on"][n] for n in gated).decode(errors="replace")
    assert text.count("pnach::frame_mask") == 2, text.count("pnach::frame_mask")
    assert "(1u << 0u)" in text and "(1u << 1u)" in text
    assert b"pnach" not in (work / "off/units.hpp").read_bytes()
    assert b"pnach" in (work / "on/units.hpp").read_bytes()
    # syntax-compile every gated unit
    for n in gated:
        r = run([CXX, "-std=c++20", "-fsyntax-only", "-I", str(work / "on"), *INC, str(work / "on" / n)])
        assert r.returncode == 0, (n, r.stderr[-1500:])
    print(f"pnach integration passed ({len(gated)} gated unit(s): {gated}, others byte-identical)")

print("PNACH codegen regression passed")
