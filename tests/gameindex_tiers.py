#!/usr/bin/env python3
"""Phase 2 M2.5: GameIndex.yaml -> FP tier assignment (scripts/gameindex_tiers.py).

Synthetic fixture only (no network, no game data): verifies clamp/round/hack extraction,
serial normalization (dots), per-unit VU clamp override, defaults for absent entries and
unknown serials, and the tier mapping (explicit EE clamp -> tier1 fast-settle, absent -> tier2
exact; VU clamp 0 -> tier0, absent/positive -> tier1).
"""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
tool = root / "scripts/gameindex_tiers.py"

FIXTURE = """\
# synthetic GameIndex subset
SLUS-21059:
  name: "Tekken-like fixture"
  region: "NTSC-U"
  compat: 5
  clampModes:
    eeClampMode: 2 # comment after value
    vuClampMode: 3
  gsHWFixes:
    halfPixelOffset: 4
SCES-54206:
  name: "No clamp entry fixture"
  region: "PAL-M6"
  compat: 5
  speedHacks:
    mvuFlag: 0
SLUS-00001:
  name: "Clamp-off fixture"
  clampModes:
    eeClampMode: 0
    vuClampMode: 0
    vu1ClampMode: 2
  roundModes:
    eeRoundMode: 0
    vuRoundMode: 2
  gameFixes:
    - VuAddSubHack
    - FpuMulHack
"""


def query(yaml_path, *serials):
    r = subprocess.run([sys.executable, str(tool), str(yaml_path), *serials], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return r.stdout.splitlines()


with tempfile.TemporaryDirectory(prefix="ps2-gameindex-test-") as temp:
    y = Path(temp) / "GameIndex.yaml"
    y.write_text(FIXTURE)
    got = query(y, "SLUS-210.59", "SCES-54206", "SLUS-00001", "XXXX-99999")
    want = [
        "SLUS-21059 ee=1 vu=1 eeRound=- vuRound=- hacks=-",
        "SCES-54206 ee=2 vu=1 eeRound=- vuRound=- hacks=-",
        "SLUS-00001 ee=1 vu=1 eeRound=0 vuRound=2 hacks=VuAddSubHack,FpuMulHack",
        "XXXX-99999 ee=2 vu=1 eeRound=- vuRound=- hacks=-",
    ]
    assert got == want, (got, want)
    # vuClampMode 0 overridden by vu1ClampMode 2 -> vu tier 1 (not 0); checked implicitly above.
    dumped = subprocess.run([sys.executable, str(tool), str(y), "--dump"], capture_output=True, text=True)
    assert dumped.returncode == 0, dumped.stderr
    want_dump = [want[2], want[0]]  # sorted by serial; the no-settings entry is not dumped
    assert dumped.stdout.splitlines() == want_dump, dumped.stdout

print("GameIndex tiers regression passed")
