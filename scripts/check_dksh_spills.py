#!/usr/bin/env python3
"""Decode embedded .dksh binaries in runtime/src/gs/gpu/deko/dksh_table.cpp and verify zero
local-memory spills across primary Maxwell GM20B hw_* shaders (Phase 3 M1.4).
"""
import argparse
import re
import sys
from pathlib import Path

STAGES = {0: "Vert", 1: "Frag", 2: "Geom", 3: "TessCtrl", 4: "TessEval", 5: "Comp"}
DKSH_MAGIC = 0x48534B44


def parse_dksh_table(path: Path):
    text = path.read_text(encoding="utf-8", errors="replace")
    arrays = {}
    for m in re.finditer(r"const std::uint32_t (kProgram\d+)\[\]\s*=\s*\{(.*?)\};", text, re.S):
        name = m.group(1)
        words = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", m.group(2))]
        arrays[name] = words

    entries = []
    for m in re.finditer(r'\{\s*"([^"]+)"\s*,\s*DkshStage_\w+\s*,\s*(kProgram\d+)\s*,', text):
        entries.append((m.group(1), m.group(2)))
    return entries, arrays


def decode_program(words):
    assert len(words) >= 12 and words[0] == DKSH_MAGIC, "invalid DKSH header"
    programs_off_words = words[4] // 4
    num_programs = words[5]
    assert num_programs >= 1
    p = programs_off_words
    ptype = words[p + 0]
    num_gprs = words[p + 2]
    per_warp_scratch = words[p + 5]
    early_z = None
    local_pos = local_neg = 0
    if ptype == 1:  # Fragment
        early_z = bool((words[p + 6] >> 8) & 1)
    elif ptype == 5:  # Compute
        local_pos = words[p + 10]
        local_neg = words[p + 11]
    return {
        "stage": STAGES.get(ptype, str(ptype)),
        "gprs": num_gprs,
        "scratch_bytes": per_warp_scratch,
        "local_pos": local_pos,
        "local_neg": local_neg,
        "early_z": early_z,
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--table", type=Path,
                    default=Path(__file__).resolve().parents[1] / "runtime/src/gs/gpu/deko/dksh_table.cpp")
    args = ap.parse_args()

    entries, arrays = parse_dksh_table(args.table)
    assert entries, f"no programs found in {args.table}"

    spills = []
    print(f"{'Shader':<24} {'Stage':<6} {'GPRs':>4} {'Scratch/Warp':>12} {'LocalPos':>8} {'LocalNeg':>8}")
    print("-" * 68)
    for name, arr_name in entries:
        info = decode_program(arrays[arr_name])
        print(f"{name:<24} {info['stage']:<6} {info['gprs']:>4} {info['scratch_bytes']:>12} "
              f"{info['local_pos']:>8} {info['local_neg']:>8}")
        has_spill = (info["local_pos"] > 0 or info["local_neg"] > 0) if info["stage"] == "Comp" else (info["scratch_bytes"] > 0)
        if name.startswith("hw_") and has_spill:
            spills.append((name, info))

    if spills:
        print(f"FAIL: {len(spills)} hw_* shaders have local-memory spills: {spills}", file=sys.stderr)
        return 1
    print(f"OK: {len(entries)} dksh shaders decoded, 0 local-memory spill bytes across all hw_* shaders")
    return 0


if __name__ == "__main__":
    sys.exit(main())
