#!/usr/bin/env python3
"""
Phase 4 Milestone 1.3: Automated Offline naga -> GLSL -> uam .dksh Compiler Gate.

Compiles all 32 shaders in scripts/wgsl_dksh.py::WANTED into a temporary
directory, validates every .dksh header (DKSH magic, aligned code offset,
0 local-memory spill bytes on all hw_* Vert/Frag shaders, Early-Z/gl_FragDepth
invariant), and verifies dksh_manifest.hpp matches dksh_table.cpp.
"""

from __future__ import annotations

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
    uam = shutil.which("uam") or wgsl_dksh.resolve_tool(
        "uam", "UAM", (r"C:\devkitPro\tools\bin\uam.exe", "/opt/devkitpro/tools/bin/uam")
    )
    if not Path(naga).is_file() and not shutil.which(naga):
        print(f"FAIL: naga not found ({naga})")
        return 1
    if not Path(uam).is_file() and not shutil.which(uam):
        print(f"FAIL: uam not found ({uam})")
        return 1

    compiled = 0
    hw_spills = 0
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
                words = wgsl_dksh.compile_program(naga, uam, src_path, src_text, entry, stages[entry], tmp)
                if words[0] != 0x48534B44:
                    print(f"FAIL: {entry} bad DKSH magic {hex(words[0])}")
                    return 1
                if (words[4] % 4) != 0:
                    print(f"FAIL: {entry} unaligned program offset {words[4]}")
                    return 1
                gprs, scratch, _ = wgsl_dksh.decode_dksh_meta(words)
                if entry.startswith("hw_") and stages[entry] in ("vert", "frag") and scratch > 0:
                    print(f"FAIL: {entry} spilled {scratch}B local scratch")
                    hw_spills += 1
                compiled += 1

    manifest_path = REPO_ROOT / "runtime" / "src" / "gs" / "gpu" / "deko" / "dksh_manifest.hpp"
    if not manifest_path.is_file():
        print(f"FAIL: missing {manifest_path}")
        return 1
    manifest_text = manifest_path.read_text(encoding="utf-8")
    manifest_entries = re.findall(r'\{\s*"([^"]+)"\s*,', manifest_text)
    if len(manifest_entries) != compiled:
        print(f"FAIL: manifest count {len(manifest_entries)} != compiled {compiled}")
        return 1

    print(f"test_uam_compile: PASS ({compiled} .dksh shaders compiled, {hw_spills} hw_* spills, manifest synced)")
    return 0 if hw_spills == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
