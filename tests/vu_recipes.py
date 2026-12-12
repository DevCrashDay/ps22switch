#!/usr/bin/env python3
"""Phase 2 M2.1: vu0.txt/vu1.txt recipe export from recorded VU programs.

Synthetic recordings only (made-up byte patterns, no game data): the exporter must emit
key/entry/sha256/size/source lines whose hashes match hashlib's, sorted, and the output must
contain no microcode bytes (checked by searching for the hex encoding of a distinctive word
planted in the recordings). --verify must accept the folder it came from and reject a tampered
recording. Malformed names and wrong sizes are skipped with a warning.
"""
from pathlib import Path
import argparse
import hashlib
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
args = parser.parse_args()
EXPORTER = root / "scripts/export_vu_recipes.py"
MARKER = bytes.fromhex("deadbeefcafebabe")  # planted word pair; must never appear in a recipe


def recording_bytes(unit_size, seed):
    body = bytearray((seed + i * 7) & 0xFF for i in range(unit_size))
    body[0x40:0x40 + len(MARKER)] = MARKER
    return bytes(body)


def run_export(rec_dir, out, unit, source="synthetic-game"):
    return subprocess.run([sys.executable, str(EXPORTER), str(rec_dir), str(out),
                           "--unit", str(unit), "--source", source], capture_output=True, text=True)


with tempfile.TemporaryDirectory(prefix="ps2-vurecipes-test-") as temp:
    work = Path(temp)
    for unit, size, files in [
            (1, 16384, [("0123456789ABCDEF", 0x2800, 3), ("FEDCBA9876543210", 0x0018, 9)]),
            (0, 4096, [("AAAAAAAAAAAAAAAA", 0x0100, 5)])]:
        rec = work / f"vu{unit}"
        rec.mkdir()
        expect = {}
        for key, entry, seed in files:
            data = recording_bytes(size, seed)
            (rec / f"{key}_{entry:04X}.bin").write_bytes(data)
            expect[(key.lower(), entry)] = hashlib.sha256(data).hexdigest()
        # malformed neighbours: bad name, wrong size
        (rec / "scratch.bin").write_bytes(b"x" * size)
        (rec / "1111111111111111_0000.bin").write_bytes(b"short")

        out = work / f"vu{unit}.txt"
        r = run_export(rec, out, unit)
        assert r.returncode == 0, r.stderr
        assert "skipping scratch.bin" in r.stderr and "skipping 1111111111111111_0000.bin" in r.stderr, r.stderr
        text = out.read_text()
        assert MARKER.hex() not in text.replace("\n", ""), "microcode bytes leaked into the recipe"
        lines = [l for l in text.splitlines() if l and not l.startswith("#")]
        assert len(lines) == len(expect), lines
        got = {}
        prev = None
        for line in lines:
            parts = line.split()
            assert len(parts) == 5, line
            key, entry, sha, size_s, source = parts
            assert source == "synthetic-game"
            assert int(size_s, 16) == size
            got[(key, int(entry, 16))] = sha
            cur = (key, int(entry, 16))
            assert prev is None or prev < cur, "recipe lines must be sorted by (key, entry)"
            prev = cur
        assert got == expect, (got, expect)

        # verify mode: accepts the folder of origin...
        r = subprocess.run([sys.executable, str(EXPORTER), "--verify", str(rec), str(out), "--unit", str(unit)],
                           capture_output=True, text=True)
        assert r.returncode == 0 and "0 mismatches" in r.stdout, (r.stdout, r.stderr)
        # ...and rejects a tampered recording
        victim = rec / f"{files[0][0]}_{files[0][1]:04X}.bin"
        data = bytearray(victim.read_bytes())
        data[0x80] ^= 0xFF
        victim.write_bytes(bytes(data))
        r = subprocess.run([sys.executable, str(EXPORTER), "--verify", str(rec), str(out), "--unit", str(unit)],
                           capture_output=True, text=True)
        assert r.returncode == 1 and "mismatch" in r.stderr, (r.returncode, r.stdout, r.stderr)

# vurecomp --recipes verification (Phase 2 M2.6): a tampered recording is skipped, a verified one compiles.
import shutil as _sh
vurecomp = root / "build/tools/vurecomp.exe"
if not vurecomp.exists():
    vurecomp = root / "build/tools/vurecomp"
if vurecomp.exists():
    with tempfile.TemporaryDirectory(prefix="ps2-vurecipes-verify-") as temp:
        work = Path(temp)
        rec = work / "vu1"
        rec.mkdir()
        good = bytearray()
        for _ in range(16384 // 8):
            good += bytes.fromhex("3c030080") + bytes.fromhex("ff020000")  # NOP pair (lo, hi little-endian)
        good[4:8] = bytes.fromhex("ff020040")  # E bit on the first pair's upper word: program ends at once
        good = bytes(good)
        (rec / "abcdef0123456789_0000.bin").write_bytes(good)
        recipe = work / "vu1.txt"
        recipe.write_text(
            "# vu1.txt -- clean-room VU1 recording recipes (Phase 2 M2.1)\n"
            f"abcdef0123456789 00000000 {hashlib.sha256(good).hexdigest()} 00004000 synthetic-game\n")
        out = work / "gen"
        r = subprocess.run([str(vurecomp), str(rec), str(out), "--recipes", str(recipe)], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr
        assert "1 VU programs" in r.stdout, r.stdout
        # tamper one byte: verification must skip the recording
        bad = bytearray(good)
        bad[100] ^= 0xFF
        (rec / "abcdef0123456789_0000.bin").write_bytes(bytes(bad))
        r = subprocess.run([str(vurecomp), str(rec), str(out), "--recipes", str(recipe)], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr
        assert "hash mismatch" in r.stderr and "0 VU programs" in r.stdout, (r.stdout, r.stderr)
    print("vurecomp recipe verification passed")

print("VU recipes regression passed")
