#!/usr/bin/env python3
"""Turns the hardware renderer's programs (runtime/src/gs/gpu/hw.wgsl, blit.wgsl) into deko3d shaders (.dksh) and writes
runtime/src/gs/gpu/deko/dksh_table.cpp, which the build compiles in. The deko3d counterpart of scripts/wgsl_spirv.py.

  python scripts/wgsl_dksh.py [--naga path/to/naga] [--uam path/to/uam]

Two programs are needed, and neither speaks WGSL:

  naga  WGSL -> GLSL 450, one entry point at a time (naga-cli; the same program wgsl_spirv.py uses)
  uam   GLSL -> deko3d shader module, for the Tegra X1 (github.com/PalindromicBreadLoaf/uam, zlib licence; meson build:
        meson setup build && ninja -C build, then build/uam)

uam wants every uniform block, storage block, sampler and image to say its binding (`layout(binding = N)`), because that number is
the deko3d binding ID. naga does not write bindings, but it does name each block after the binding it came from
(`_group_0_binding_3_vs`), so this script puts the number back. deko3d allows 16 UBOs, 16 SSBOs, 32 samplers and 8 images per stage,
which is what the WebGPU bindings of these shaders already fit into.

naga is told `--keep-coordinate-space`. Without it, its GLSL writer adds the adjustment a *Vulkan* driver needs — it negates
gl_Position.y and rewrites z as `z * 2 - w`, so that WebGPU's 0..1 depth lands in Vulkan's -1..1. deko3d's depth is 0..1 like WebGPU's,
so that rewrite puts every vertex behind the near plane and nothing is drawn, with no error from anywhere: the first console run of the
triangle showed exactly that. The Y axis is the device's business instead (`DkDeviceFlags_OriginLowerLeft`), not the shader's.
"""

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# Only the patched uam: the one devkitPro installs does not wait for the multiply-add of its integer division, and programs that
# divide (upload, copy_read, copy_write, snapshot, hw_fs_rt_*) then stop the console's GPU. So no search of PATH or devkitPro's folder.
PATCHED_UAM = ROOT.parent / "uam" / "build" / "uam.exe"
DEKO_DIR = ROOT / "runtime" / "src" / "gs" / "gpu" / "deko"
SHADERS = [ROOT / "runtime" / "src" / "gs" / "gpu" / "hw.wgsl", ROOT / "runtime" / "src" / "gs" / "gpu" / "gs.wgsl",
           ROOT / "runtime" / "src" / "gs" / "gpu" / "blit.wgsl",
           DEKO_DIR / "stage_draw.wgsl"]
OUT = DEKO_DIR / "dksh_table.cpp"
MANIFEST_OUT = DEKO_DIR / "dksh_manifest.hpp"
DEPTH_WRITE_ALLOWLIST = ("hw_load_depth", "fs_load_z")

# entry point -> naga's extension (which picks the GLSL stage) and uam's name for the same stage
STAGES = {"vert": ("vert", "vert"), "frag": ("frag", "frag"), "comp": ("comp", "comp")}
# What the renderer draws with, and the memory moves it can do on the GPU, per shader file. hw_writeback_depth is the exception: it
# reads back through a textureLoad of a depth texture, which naga cannot write as GLSL at all ("not supported in GLSL"). The colour
# writeback next to it is a separate program and compiles, which is what matters: only the depth half of the writeback is missing.
WANTED = {
    "hw.wgsl": ("hw_vs", "hw_full_vs", "hw_fs", "hw_fs_single", "hw_fs_opaque", "hw_fs_single_opaque", "hw_fs_rt_opaque", "hw_fs_rt_single_opaque", "hw_fs_ct16_nearest", "hw_fs_dec_opaque", "hw_fs_ct32", "hw_fs_untex", "hw_fs_pass", "hw_fs_fail", "hw_fs_dec_pass", "hw_fs_dec_fail", "hw_load_depth", "hw_load_color", "hw_load_color_pg", "hw_writeback", "hw_writeback_pg", "hw_writeback_depth"),
    # the hardware path still uses these for video memory: uploads, the two halves of a local copy, CLUT loads, texture decoding, the
    # display (which is where the picture on the screen comes from), the snapshot and the resolve. `raster` is not needed: hw.wgsl draws
    # the triangles on this path.
    "gs.wgsl": ("upload", "upload_packed", "copy_read", "copy_write", "load_clut", "display", "decode", "snapshot", "resolve"),
    "blit.wgsl": ("vs", "fs", "fs_fast"),
    "stage_draw.wgsl": ("triangle_vs", "triangle_fs"),
}
NOT_YET = ()
# naga cannot write a depth texture read (textureLoad of texture_depth_2d) as GLSL, but deko3d can sample a depth image as a plain float
# texture, so these entries are compiled from a copy of the shader that declares the depth texture as texture_2d<f32> and takes .x
DEPTH_AS_FLOAT = ("hw_writeback_depth",)




def wgsl_hash(text: str) -> int:
    h = 1469598103934665603
    for b in text.replace("\r", "").encode("utf-8"):
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def entry_points(text: str) -> dict:
    """{name: stage} for every @vertex/@fragment/@compute function in a WGSL module."""
    found = {}
    for stage, name in re.findall(r"@(vertex|fragment|compute)\b[^\n]*\n\s*fn\s+(\w+)\s*\(", text):
        found[name] = {"vertex": "vert", "fragment": "frag", "compute": "comp"}[stage]
    return found


def bindings(text: str) -> dict:
    """{name: (group, binding)} for every @group(G) @binding(N) global in a WGSL module."""
    return {name: (int(g), int(n)) for g, n, name in re.findall(r"@group\((\d+)\)\s*@binding\((\d+)\)\s*var(?:<[^>]*>)?\s+(\w+)", text)}


def add_bindings(glsl: str, wgsl: str) -> str:
    """naga leaves the binding off each global; uam needs it, and it is the deko3d binding ID the pipeline must match."""
    out = []
    for line in glsl.splitlines():
        layout = re.match(r"\s*layout\(([^)]*)\)", line)
        # uniform and storage blocks, samplers and images: any of them, naga writes no binding:
        #   layout(std140) uniform Name { ... }   layout(std430) readonly buffer Name { ... }
        #   layout(rgba8) writeonly uniform image2D Name;   layout(...) uniform sampler2D Name;
        if layout and "binding" not in layout.group(1) and re.search(r"\b(uniform|buffer)\s", line):
            found = re.search(r"_group_\d+_binding_(\d+)", line)
            if not found:
                sys.exit(f"naga wrote a global this script cannot give a binding to:\n{line}")
            line = line[:layout.start(1)] + f"{layout.group(1)}, binding = {found.group(1)}" + line[layout.end(1):]
        elif re.match(r"\s*uniform\s+\w*(sampler|image)\w*", line) and "layout(" not in line:
            # a sampler or image, which naga writes with no layout at all: uam still needs the binding, and it is the same number
            found = re.search(r"_group_\d+_binding_(\d+)", line)
            if not found:
                sys.exit(f"naga wrote a sampler or image this script cannot give a binding to:\n{line}")
            line = f"layout(binding = {found.group(1)}) " + line.lstrip()
        elif re.search(r"\b(sampler\w*|image\w*)\b", line) and "binding" not in line:
            # a global of a kind this script does not know how to bind: guessing would be worse than stopping
            sys.exit(f"naga wrote a global this script cannot give a binding to:\n{line}")
        out.append(line)
    used = set(re.findall(r"_group_\d+_binding_(\d+)", glsl))
    known = {str(n) for _, n in bindings(wgsl).values()}
    if used - known:
        sys.exit(f"naga used bindings this shader does not declare: {', '.join(sorted(used - known))}")
    return "\n".join(out) + "\n"


def single_exit(glsl: str) -> str:
    """main() calls the body, so that its early returns are lowered before code generation: a return in the middle of main itself
    becomes the Maxwell instructions PRET/RET, which Ryujinx's shader translator lacks (the program then draws nothing there)."""
    if glsl.count("void main()") != 1:
        sys.exit("expected exactly one main() in naga's output")
    return glsl.replace("void main()", "void ps2_body()") + "\nvoid main() {\n    ps2_body();\n}\n"


def _find_call_args(text: str, open_idx: int):
    """Return (arg0, arg1, close_idx) for a two-argument call whose '(' is at open_idx, or None."""
    depth = 0
    comma = -1
    for i in range(open_idx, len(text)):
        c = text[i]
        if c in "([":
            depth += 1
        elif c in ")]":
            depth -= 1
            if depth == 0:
                if comma < 0:
                    return None
                return text[open_idx + 1:comma], text[comma + 1:i], i
        elif c == "," and depth == 1 and comma < 0:
            comma = i
    return None


def deatomize_load_store(glsl: str) -> str:
    """Lower naga's fake load/store atomics (atomicOr(x, 0u) and standalone atomicExchange(x, v);) to plain L1-cached accesses."""
    for name in ("atomicOr(", "atomicExchange("):
        out = []
        pos = 0
        while True:
            idx = glsl.find(name, pos)
            if idx < 0:
                out.append(glsl[pos:])
                break
            # Ensure whole identifier match (not a suffix of another name)
            if idx > 0 and (glsl[idx - 1].isalnum() or glsl[idx - 1] == "_"):
                out.append(glsl[pos:idx + len(name)])
                pos = idx + len(name)
                continue
            parsed = _find_call_args(glsl, idx + len(name) - 1)
            if not parsed:
                out.append(glsl[pos:idx + len(name)])
                pos = idx + len(name)
                continue
            arg0, arg1, close_idx = parsed
            if name == "atomicOr(":
                if arg1.strip() == "0u":
                    out.append(glsl[pos:idx])
                    out.append(arg0.strip())
                    pos = close_idx + 1
                    continue
            else:  # atomicExchange(
                # Only replace standalone statements: preceded by whitespace/newline and followed by ';'
                line_start = glsl.rfind("\n", 0, idx) + 1
                before = glsl[line_start:idx]
                after = glsl[close_idx + 1:].lstrip(" \t")
                if before.strip() == "" and after.startswith(";"):
                    semi_idx = glsl.find(";", close_idx + 1)
                    out.append(glsl[pos:idx])
                    out.append(f"{arg0.strip()} = {arg1.strip()};")
                    pos = semi_idx + 1
                    continue
            out.append(glsl[pos:idx + len(name)])
            pos = idx + len(name)
        glsl = "".join(out)
    return glsl


def texel_reads(glsl: str) -> str:
    """The drawing shaders' reads of video memory (binding 5) and of the decoded textures (binding 6) as texel fetches from a buffer
    texture over the same memory: the same words, but through the texture unit and its cache. wgpu_deko.cpp binds both ways."""
    for n in (5, 6):
        name = f"_group_0_binding_{n}_fs"
        glsl = re.sub(rf"layout\([^)]*binding = {n}\) readonly buffer \w+ {{ uint {name}\[\]; }};", f"layout(binding = {n}) uniform usamplerBuffer {name};", glsl)
        at = glsl.find(name + "[")
        while at >= 0:
            start = at + len(name) + 1
            end, depth = start, 1
            while depth:
                depth += {"[": 1, "]": -1}.get(glsl[end], 0)
                end += 1
            glsl = f"{glsl[:at]}texelFetch({name}, int({glsl[start:end - 1]})).x{glsl[end:]}"
            at = glsl.find(name + "[", at)
    return glsl


def compile_program(naga, uam, wgsl_path: Path, wgsl_text: str, entry: str, stage: str, tmp: str, texel=False):
    ext, uam_stage = STAGES[stage]
    glsl = Path(tmp) / f"{entry}.{ext}"
    dksh = Path(tmp) / f"{entry}.dksh"
    r = subprocess.run([naga, "--profile", "core450", "--keep-coordinate-space", "--entry-point", entry, str(wgsl_path), str(glsl)],
                       capture_output=True, text=True)
    if r.returncode != 0 or not glsl.is_file():
        sys.exit(f"naga failed on {wgsl_path.name}:{entry}:\n{r.stdout}{r.stderr}")
    norm_glsl = deatomize_load_store(single_exit(add_bindings(glsl.read_text(encoding="utf-8"), wgsl_text)))
    if stage == "frag" and entry not in DEPTH_WRITE_ALLOWLIST and "gl_FragDepth" in norm_glsl:
        sys.exit(f"Early-Z/ZCULL violation: {wgsl_path.name}:{entry} writes gl_FragDepth")
    if texel:
        plain, norm_glsl = norm_glsl, texel_reads(norm_glsl)
        if norm_glsl == plain:
            return None
    glsl.write_text(norm_glsl, encoding="utf-8", newline="\n")
    r = subprocess.run([uam, str(glsl), "-s", uam_stage, "-o", str(dksh)], capture_output=True, text=True)
    if r.returncode != 0 or not dksh.is_file():
        sys.exit(f"uam failed on {wgsl_path.name}:{entry}:\n{r.stdout}{r.stderr}")
    data = dksh.read_bytes()
    if len(data) < 16 or len(data) % 4:
        sys.exit(f"uam's output for {entry} is not a deko3d shader module ({len(data)} bytes)")
    return [int.from_bytes(data[i:i + 4], "little") for i in range(0, len(data), 4)]


def resolve_tool(name: str, env_key: str, fallbacks: tuple[str, ...]) -> str:
    cand = os.environ.get(env_key, name)
    found = shutil.which(cand)
    if found:
        return found
    for fb in fallbacks:
        if Path(fb).is_file():
            return fb
    return cand


def decode_dksh_meta(words: list[int]) -> tuple[int, int, bool]:
    p = words[4] // 4
    ptype = words[p + 0]
    gprs = words[p + 2]
    per_warp_scratch = words[p + 5]
    early_z = bool((words[p + 6] >> 8) & 1) if ptype == 1 else False
    return gprs, per_warp_scratch, early_z


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--naga", default=os.environ.get("NAGA", "naga"), help="the naga program (naga-cli)")
    parser.add_argument("--uam", default=os.environ.get("UAM", str(PATCHED_UAM)), help="the patched uam program (see PATCHED_UAM)")
    args = parser.parse_args()
    naga = shutil.which(args.naga) or resolve_tool("naga", "NAGA", (r"C:\Users\schim\.cargo\bin\naga.exe",))
    uam = args.uam
    if not Path(uam).is_file():
        sys.exit(f"no patched uam at {uam}: build it (patch.py and patch_fma.py) or name it with --uam; devkitPro's will not do")

    programs = []  # (name, stage, words)
    hashes = []
    with tempfile.TemporaryDirectory() as tmp:
        for path in SHADERS:
            text = path.read_text(encoding="utf-8")
            hashes.append((path, hashlib.sha256(text.replace("\r", "").encode("utf-8")).hexdigest()))
            stages = entry_points(text)
            for entry in WANTED[path.name]:
                if entry not in stages:
                    sys.exit(f"{path.name} no longer has {entry}: update WANTED in this script")
                src_path, src_text = path, text
                if entry in DEPTH_AS_FLOAT:
                    src_text = text.replace("texture_depth_2d", "texture_2d<f32>").replace("textureLoad(depth_in, vec2<i32>(xy), 0)", "textureLoad(depth_in, vec2<i32>(xy), 0).x")
                    src_path = Path(tmp) / path.name
                    src_path.write_text(src_text, encoding="utf-8", newline="\n")
                words = compile_program(naga, uam, src_path, src_text, entry, stages[entry], tmp)
                programs.append((entry, stages[entry], words))
                print(f"{path.name}:{entry} ({stages[entry]}): {len(words) * 4} bytes")
                if path.name == "hw.wgsl" and stages[entry] == "frag":
                    words = compile_program(naga, uam, src_path, src_text, entry, stages[entry], tmp, texel=True)
                    if words:
                        programs.append((entry + "_texel", stages[entry], words))
                        print(f"{path.name}:{entry}_texel: {len(words) * 4} bytes")
            for entry in sorted(stages):
                if entry not in WANTED[path.name]:
                    print(f"{path.name}:{entry} ({stages[entry]}): not compiled"
                          f"{' (see NOT_YET)' if entry in NOT_YET else ''}")

    lines = [
        "// Made by scripts/wgsl_dksh.py from " + ", ".join(p.name for p in SHADERS) +
        ": do not edit, run the script again after changing them.",
        *(f"// {path.name} sha256 {sha}" for path, sha in hashes),
        '#include "dksh.hpp"',
        "",
        "#include <cstring>",
        "",
        "namespace ps2::gs::gpu::deko {",
        "",
        "namespace {",
    ]
    for n, (_, _, words) in enumerate(programs):
        # deko3d reads a module's control block from this address: keep it aligned like the file format's own sections
        lines.append(f"alignas(256) const std::uint32_t kProgram{n}[] = {{")
        for i in range(0, len(words), 12):
            lines.append("    " + ", ".join(f"0x{w:08x}" for w in words[i:i + 12]) + ",")
        lines.append("};")
    lines += ["}  // namespace", "", "const DkshProgram kDkshPrograms[] = {"]
    for n, (name, stage, words) in enumerate(programs):
        lines.append(f'    {{"{name}", DkshStage_{stage.capitalize()}, kProgram{n}, sizeof kProgram{n} / 4}},')
    lines += ["};", "const std::size_t kDkshProgramCount = sizeof kDkshPrograms / sizeof kDkshPrograms[0];", "",
              "const DkshProgram *dksh_program(const char *name) {",
              "    for (std::size_t i = 0; i < kDkshProgramCount; ++i)",
              "        if (std::strcmp(kDkshPrograms[i].name, name) == 0) return &kDkshPrograms[i];",
              "    return nullptr;",
              "}",
              "", "}  // namespace ps2::gs::gpu::deko", ""]
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    print(f"wrote {OUT.relative_to(ROOT)}")

    mlines = [
        "// Made by scripts/wgsl_dksh.py: deterministic .dksh shader manifest (Phase 4 M1).",
        "#pragma once",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "namespace ps2::gs::gpu::deko {",
        "",
        "struct DkshManifestEntry {",
        "    const char *name;",
        "    const char *stage;",
        "    std::uint32_t code_words;",
        "    std::uint32_t gprs;",
        "    std::uint32_t per_warp_scratch;",
        "    bool early_z;",
        "    const char *sha256;",
        "};",
        "",
        "inline constexpr DkshManifestEntry kDkshManifest[] = {",
    ]
    for name, stage, words in programs:
        gprs, scratch, early_z = decode_dksh_meta(words)
        raw = b"".join(w.to_bytes(4, "little") for w in words)
        sha = hashlib.sha256(raw).hexdigest()
        mlines.append(
            f'    {{"{name}", "{stage}", {len(words)}u, {gprs}u, {scratch}u, {"true" if early_z else "false"}, "{sha}"}},'
        )
    mlines += [
        "};",
        "inline constexpr std::size_t kDkshManifestCount = sizeof(kDkshManifest) / sizeof(kDkshManifest[0]);",
        "",
        "}  // namespace ps2::gs::gpu::deko",
        "",
    ]
    MANIFEST_OUT.write_text("\n".join(mlines), encoding="utf-8", newline="\n")
    print(f"wrote {MANIFEST_OUT.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
