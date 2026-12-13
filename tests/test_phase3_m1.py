#!/usr/bin/env python3
"""Phase 3 Milestone 1 verification gate:
1. Maxwell GM20B Early-Z/ZCULL invariant: @builtin(frag_depth) MUST NOT appear in any geometry
   fragment shader in hw.wgsl / hwdraw.wgsl (only fullscreen depth-reload hw_load_depth / fs_load_z).
2. Zero local-memory spills across all primary hw_* shaders in dksh_table.cpp.
3. Clean-room texture-cache & reinterpretation rules unit tests (ps2hwtctest).
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ALLOWED_FRAG_DEPTH = {"hw_load_depth", "fs_load_z"}


def check_frag_depth(wgsl_path: Path):
    text = wgsl_path.read_text(encoding="utf-8", errors="replace")
    # Find every function definition and inspect any that contain @builtin(frag_depth).
    fn_pat = re.compile(r"(?:@\w+(?:\([^)]*\))?\s*)*fn\s+(\w+)\s*\(", re.M)
    matches = list(fn_pat.finditer(text))
    for i, m in enumerate(matches):
        name = m.group(1)
        start = m.start()
        end = matches[i + 1].start() if i + 1 < len(matches) else len(text)
        body = text[start:end]
        if "@builtin(frag_depth)" in body and name not in ALLOWED_FRAG_DEPTH:
            raise AssertionError(
                f"{wgsl_path.name}: geometry shader '{name}' uses @builtin(frag_depth) (violates GM20B Early-Z/ZCULL invariant)"
            )
    print(f"OK: {wgsl_path.name} Early-Z/ZCULL invariant verified (frag_depth restricted to {sorted(ALLOWED_FRAG_DEPTH)})")


def main():
    check_frag_depth(ROOT / "runtime/src/gs/gpu/hw.wgsl")
    check_frag_depth(ROOT / "runtime/src/gs/gpu/hwdraw.wgsl")

    r1 = subprocess.run([sys.executable, str(ROOT / "scripts/check_dksh_spills.py")], check=False)
    assert r1.returncode == 0, "check_dksh_spills.py failed"

    tc_exe = ROOT / "build/tools/ps2hwtctest.exe"
    if not tc_exe.exists():
        tc_exe = ROOT / "build/tools/ps2hwtctest"
    r2 = subprocess.run([str(tc_exe)], check=False)
    assert r2.returncode == 0, "ps2hwtctest failed"

    print("phase3_m1: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
