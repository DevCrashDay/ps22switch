#!/usr/bin/env python3
"""
Phase 3 Milestone 4.1: PGO & GPU Hotspot Extractor.

Extracts:
  1. Top 15-30 hottest EE/VU0/VU1 symbols from orden_funciones.ld / t5_order.ld
  2. Top Maxwell GM20B shaders from runtime/src/gs/gpu/deko/dksh_table.cpp
     (GPR count, per-warp scratch/local-memory spills, Early-Z status)

Clean-room: records only symbol names, categories, and shader metrics (zero game bytes).
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_LD = Path(r"D:\ps2\t5_order.ld")
DEFAULT_DKSH = REPO_ROOT / "runtime" / "src" / "gs" / "gpu" / "deko" / "dksh_table.cpp"
DEFAULT_OUT = Path(r"C:\Users\schim\AppData\Local\Temp\opencode\p3m4_hotspots.json")

DKSH_MAGIC = 0x48534B44
STAGES = {0: "Vert", 1: "Frag", 2: "Geom", 3: "TessCtrl", 4: "TessEval", 5: "Comp"}


def extract_ld_hotspots(ld_path: Path, limit: int = 25) -> list[dict[str, Any]]:
    if not ld_path.exists():
        return []
    text = ld_path.read_text(encoding="utf-8", errors="replace")
    hotspots: list[dict[str, Any]] = []
    seen: set[str] = set()
    for m in re.finditer(r"\*\(\.text\.hot\.([^\s)]+)", text):
        sym = m.group(1)
        if sym in seen:
            continue
        seen.add(sym)
        if "vu0_" in sym or "vu1_" in sym:
            kind = "vu_microprogram"
        elif "gen" in sym:
            kind = "ee_recompiled"
        elif "iop" in sym or "svc" in sym or "gs" in sym:
            kind = "runtime_core"
        else:
            kind = "other"
        hotspots.append({"rank": len(hotspots) + 1, "symbol": sym, "kind": kind})
        if len(hotspots) >= limit:
            break
    return hotspots


def extract_dksh_shaders(dksh_path: Path, top_k: int = 5) -> list[dict[str, Any]]:
    if not dksh_path.exists():
        return []
    text = dksh_path.read_text(encoding="utf-8", errors="replace")
    arrays: dict[str, list[int]] = {}
    for m in re.finditer(r"const std::uint32_t (kProgram\d+)\[\]\s*=\s*\{(.*?)\};", text, re.S):
        name = m.group(1)
        words = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", m.group(2))]
        arrays[name] = words

    shaders: list[dict[str, Any]] = []
    for m in re.finditer(r'\{\s*"([^"]+)"\s*,\s*DkshStage_\w+\s*,\s*(kProgram\d+)\s*,', text):
        sname, arr_name = m.group(1), m.group(2)
        words = arrays.get(arr_name)
        if not words or len(words) < 12 or words[0] != DKSH_MAGIC:
            continue
        p = words[4] // 4
        ptype = words[p + 0]
        num_gprs = words[p + 2]
        per_warp_scratch = words[p + 5]
        early_z = bool((words[p + 6] >> 8) & 1) if ptype == 1 else None
        shaders.append(
            {
                "name": sname,
                "stage": STAGES.get(ptype, f"Unknown({ptype})"),
                "gprs": int(num_gprs),
                "per_warp_scratch_bytes": int(per_warp_scratch),
                "early_z": early_z,
                "code_words": len(words),
            }
        )

    # Prioritize hw_* and gs_* shaders sorted by GPR pressure + code size
    hw_first = sorted(
        shaders,
        key=lambda s: (0 if s["name"].startswith(("hw_", "gs_")) else 1, -s["gprs"], -s["code_words"]),
    )
    return hw_first[:top_k]


def main() -> int:
    parser = argparse.ArgumentParser(description="Extract PGO EE/VU and Maxwell GPU hotspots")
    parser.add_argument("--ld", default=str(DEFAULT_LD), help="Linker order script path")
    parser.add_argument("--dksh", default=str(DEFAULT_DKSH), help="dksh_table.cpp path")
    parser.add_argument("--out", default=str(DEFAULT_OUT), help="Output JSON path")
    parser.add_argument("--limit", type=int, default=25, help="Max EE/VU symbols")
    args = parser.parse_args()

    cpu_hotspots = extract_ld_hotspots(Path(args.ld), limit=args.limit)
    gpu_hotspots = extract_dksh_shaders(Path(args.dksh), top_k=5)

    report = {
        "ld_source": str(args.ld),
        "dksh_source": str(args.dksh),
        "cpu_hotspots_count": len(cpu_hotspots),
        "cpu_hotspots": cpu_hotspots,
        "gpu_top_shaders": gpu_hotspots,
    }

    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
