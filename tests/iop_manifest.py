#!/usr/bin/env python3
"""Clean-room IOP manifest hygiene (Phase 2 M3.1), modeled on tests/vu_recipes.py.

Builds a tiny driver around runtime/src/iop/manifest.cpp and checks:
  - PS2_IOP_MANIFEST unset: nothing is written;
  - a recorded module line carries name/source/base/size/entry/gp and the SHA-256 of the image,
    and the file is plain printable ASCII (no IRX bytes leak: a distinctive byte pattern from the
    synthetic image must not appear, only its hash);
  - HLE-excluded names (PADMAN/MCMAN/MCSERV/CDVDFSV, any case) record nothing;
  - every games/*/iop.txt already in the tree (if any) is printable and matches the line format.

Usage: python tests/iop_manifest.py [c++ compiler]
"""
import hashlib
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
CXX = sys.argv[1] if len(sys.argv) > 1 else "clang++"

DRIVER = r'''
#include "runtime/src/iop/manifest.cpp"
#include <cstdio>
#include <cstring>
#include <vector>

int main() {
    std::vector<std::uint8_t> elf(256);
    std::memcpy(elf.data(), "\x7f" "ELF", 4);
    for (std::size_t i = 4; i < elf.size(); ++i) elf[i] = static_cast<std::uint8_t>(0xA5u ^ (i * 37u));
    // DISTINCTIVE marker bytes that must never reach the manifest file.
    const char marker[] = "SECRETIRXBYTES";
    std::memcpy(elf.data() + 64, marker, sizeof(marker) - 1);
    ps2::iop::record_iop_module("SOUNDDRV", "modules/SOUNDDRV.IRX;1", 0x00100000, 0x00020000, 0x00100100, 0x00108000,
                                elf.data(), elf.size());
    ps2::iop::record_iop_module("padman", "PADMAN.IRX", 0x00200000, 0x1000, 0x00200100, 0x00200800, elf.data(), elf.size());
    ps2::iop::record_iop_module("CDVDFSV", "CDVDFSV.IRX", 0x00300000, 0x1000, 0x00300100, 0x00300800, elf.data(), elf.size());
    std::printf("excluded(padman)=%d excluded(SoundDrv)=%d\n", ps2::iop::iop_module_excluded("padman"),
                ps2::iop::iop_module_excluded("SoundDrv"));
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="ps2-iopmanifest-") as temp:
    work = pathlib.Path(temp)
    src = work / "driver.cpp"
    exe = work / "driver.exe"
    src.write_text(DRIVER)
    r = subprocess.run([CXX, "-std=c++20", "-I", str(ROOT), "-I", str(ROOT / "runtime/include"), "-I", str(ROOT / "runtime/src"),
                        str(src), "-o", str(exe)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr

    import os
    env = dict(os.environ)
    env.pop("PS2_IOP_MANIFEST", None)
    manifest = work / "iop.txt"
    r = subprocess.run([str(exe)], capture_output=True, text=True, env=env, cwd=work)
    assert r.returncode == 0, r.stderr
    assert not manifest.exists(), "manifest written without PS2_IOP_MANIFEST set"

    env["PS2_IOP_MANIFEST"] = str(manifest)
    r = subprocess.run([str(exe)], capture_output=True, text=True, env=env, cwd=work)
    assert r.returncode == 0, r.stderr
    assert "excluded(padman)=1 excluded(SoundDrv)=0" in r.stdout, r.stdout
    raw = manifest.read_bytes()
    text = raw.decode("ascii")  # raises on any non-ASCII byte: nothing but text may be there
    assert all(32 <= b < 127 or b == 10 for b in raw), "non-printable byte in manifest"
    assert b"SECRETIRXBYTES" not in raw, "IRX bytes leaked into iop.txt"
    lines = [line for line in text.splitlines() if line and not line.startswith("#")]
    assert len(lines) == 1, lines  # PADMAN/CDVDFSV recorded nothing
    fields = lines[0].split()
    assert len(fields) == 8, fields
    name, source, base, size, entry, gp, sha, elf_size = fields
    assert name == "SOUNDDRV" and source == "modules/SOUNDDRV.IRX_1", fields  # ';' sanitized to '_' by the writer
    assert (base, size, entry, gp) == ("00100000", "00020000", "00100100", "00108000"), fields
    elf = bytearray(256)
    elf[0:4] = b"\x7fELF"
    for i in range(4, 256):
        elf[i] = (0xA5 ^ (i * 37)) & 0xFF
    elf[64:64 + 14] = b"SECRETIRXBYTES"
    assert sha == hashlib.sha256(bytes(elf)).hexdigest(), fields
    assert int(elf_size, 16) == 256, fields
    print("iop manifest driver passed")

LINE = re.compile(r"^(\S+) (\S+) ([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9a-f]{64}) ([0-9A-F]+)$")
for path in sorted(ROOT.glob("games/*/iop.txt")):
    raw = path.read_bytes()
    assert all(32 <= b < 127 or b == 10 for b in raw), f"{path}: non-printable byte"
    for line in raw.decode("ascii").splitlines():
        assert not line or line.startswith("#") or LINE.match(line), f"{path}: bad line {line!r},"

print("IOP manifest hygiene passed")
