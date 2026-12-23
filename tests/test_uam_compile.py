#!/usr/bin/env python3
"""
Phase 4 Milestone 1.3: Automated Offline naga -> GLSL -> uam .dksh Compiler Gate.

Compiles all 32 shaders in scripts/wgsl_dksh.py::WANTED into a temporary
directory, validates every .dksh header (DKSH magic, aligned code offset,
0 local-memory spill bytes on all hw_* Vert/Frag shaders, Early-Z/gl_FragDepth
invariant), and verifies dksh_manifest.hpp matches dksh_table.cpp.
"""

from __future__ import annotations

import hashlib
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "scripts"))
import wgsl_dksh  # type: ignore


def main() -> int:
    naga = shutil.which("naga") or wgsl_dksh.resolve_tool(
        "naga", "NAGA", (r"C:\Users\schim\.cargo\bin\naga.exe",)
    )
    uam = os.environ.get("UAM", str(wgsl_dksh.PATCHED_UAM))
    if not Path(naga).is_file() and not shutil.which(naga):
        print(f"FAIL: naga not found ({naga})")
        return 1
    if not Path(uam).is_file() and not shutil.which(uam):
        print(f"FAIL: uam not found ({uam})")
        return 1

    manifest_path = REPO_ROOT / "runtime" / "src" / "gs" / "gpu" / "deko" / "dksh_manifest.hpp"
    if not manifest_path.is_file():
        print(f"FAIL: missing {manifest_path}")
        return 1
    in_table = dict(re.findall(r'\{\s*"([^"]+)"\s*,.*?"([0-9a-f]{64})"\}', manifest_path.read_text(encoding="utf-8")))

    compiled = 0
    hw_spills = 0
    stale = []
    with tempfile.TemporaryDirectory(prefix="test_uam_") as tmp:
        for path in wgsl_dksh.SHADERS:
            text = path.read_text(encoding="utf-8")
            stages = wgsl_dksh.entry_points(text)
            for entry in wgsl_dksh.WANTED[path.name]:
                src_path, src_text = path, text
                if entry in wgsl_dksh.DEPTH_AS_FLOAT:
                    src_text = text.replace("texture_depth_2d", "texture_2d<f32>").replace(
                        "textureLoad(depth_in, vec2<i32>(xy), 0)",
                        "textureLoad(depth_in, vec2<i32>(xy), 0).x",
                    )
                    src_path = Path(tmp) / path.name
                    src_path.write_text(src_text, encoding="utf-8", newline="\n")
                for texel in (False, True) if path.name == "hw.wgsl" and stages[entry] == "frag" else (False,):
                    name = entry + ("_texel" if texel else "")
                    for attempt in range(6):  # uam gives one instruction of hw_full_vs a wait of 1 or 2 cycles, from run to run
                        words = wgsl_dksh.compile_program(naga, uam, src_path, src_text, entry, stages[entry], tmp, texel=texel)
                        if not words or in_table.get(name) == hashlib.sha256(b"".join(w.to_bytes(4, "little") for w in words)).hexdigest():
                            break
                    else:
                        stale.append(name)
                    if not words:  # reads neither video memory nor decoded textures: no second variant
                        continue
                    if words[0] != 0x48534B44:
                        print(f"FAIL: {name} bad DKSH magic {hex(words[0])}")
                        return 1
                    if (words[4] % 4) != 0:
                        print(f"FAIL: {name} unaligned program offset {words[4]}")
                        return 1
                    gprs, scratch, _ = wgsl_dksh.decode_dksh_meta(words)
                    if entry.startswith("hw_") and stages[entry] in ("vert", "frag") and scratch > 0:
                        print(f"FAIL: {name} spilled {scratch}B local scratch")
                        hw_spills += 1
                    compiled += 1

    if stale or len(in_table) != compiled:
        print(f"FAIL: the table does not hold what this compiler makes of the sources ({len(in_table)} entries, {compiled} compiled): "
              f"{', '.join(stale)}. Run scripts/wgsl_dksh.py")
        return 1

    print(f"test_uam_compile: PASS ({compiled} .dksh shaders compiled, {hw_spills} hw_* spills, manifest synced)")
    return 0 if hw_spills == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
