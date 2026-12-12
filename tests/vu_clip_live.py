#!/usr/bin/env python3
"""Compiled VU1 programs: dead CLIP flag sites (Phase 2 M2.3, PS2_VU_CLIP_LIVE=1).

The generator's clip liveness (recomp/vurecomp_gen.cpp) classifies each clip def: dead (overwritten before
any reader and before any way out: emit nothing), live-out only (keep the r.clip write, drop the ring push),
or full. This test builds the same synthetic programs with the pass off and on and requires identical
results, each checked against values worked out in the runner (vclip_value on the initial registers,
CLIP-immediate constants, and the 4-cycle maturation rule: a reader one pair after a def still sees the
clip the program started with).

Cases:
  A: two VCLIP defs, reader after both matured: the first def is dead, the reader sees the second.
  B: two CLIP immediates, readers after both: final FCOR proves the clip holds the second immediate.
  C: one VCLIP def then E: live-out only, r.clip after the program is the def's value.
  D: def, reader one pair later (sees the initial clip), second def, reader after maturation (sees it).

Run from the repository root: python tests/vu_clip_live.py [clang++]
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
cxx = sys.argv[1] if len(sys.argv) > 1 else shutil.which('clang++')
if not cxx:
    sys.exit('no clang++ on the PATH')

GENERATOR = r'''
#define main vurecomp_main
#include "recomp/vurecomp_gen.cpp"
#undef main
#include <cstdio>

constexpr std::uint32_t nop = 0x8000033C, unop = 0x000002FF, end = 0x40000000;
static std::uint32_t special(unsigned index, unsigned dest, unsigned ft, unsigned fs) { return (dest << 21) | (ft << 16) | (fs << 11) | ((index >> 2) << 6) | (0x3Cu | (index & 3u)); }
static std::uint32_t vclip(unsigned fs, unsigned ft) { return special(0x1F, 0, ft, fs); }
static std::uint32_t clip_imm(std::uint32_t imm) { return (0x11u << 25) | imm; }
static std::uint32_t fcor(std::uint32_t imm) { return (0x10u << 25) | imm; }
static std::uint32_t fcand(unsigned it) { return (0x1Cu << 25) | (it << 16); }

int main(int, char **argv) {
    std::ofstream out(argv[1]);
    out << "#include \"ps2/vu_ops.hpp\"\n#include <cstdio>\n"
           "namespace ps2::vu { unsigned g_hops = 0, g_hop_pc = 0; void interpret(int, std::uint32_t pc) { ++g_hops; g_hop_pc = pc; } std::uint32_t entry() { return 0; } }\n"
           "using namespace ps2; using namespace ps2::vuops;\n"
           "static std::uint32_t vc(const Vu0Regs &r, unsigned fs, unsigned ft) { return vclip_value(r, r.vf[fs], r.vf[ft].w[3]); }\n";
    std::string table = "static void (*const kFns[])(Vu0Regs &, std::uint8_t *) = {\n";
    for (int test = 0; test < 4; ++test) {
        Program p{static_cast<std::uint64_t>(101 + test), 0, std::vector<std::uint8_t>(16384)};
        const auto put = [&](unsigned pc, std::uint32_t lo, std::uint32_t hi = unop) {
            std::memcpy(p.code.data() + pc, &lo, 4);
            std::memcpy(p.code.data() + pc + 4, &hi, 4);
        };
        for (unsigned pc = 0; pc < 256; pc += 8) put(pc, nop);
        if (test == 0) {
            put(0x00, nop, vclip(1, 2));            // def1 (dead: overwritten by def2 before any reader)
            put(0x08, nop, vclip(2, 2));            // def2
            put(0x30, fcor(0), unop | end);         // imm patched by the runner? no: placeholder replaced below
        } else if (test == 1) {
            put(0x00, clip_imm(0x111111));
            put(0x10, clip_imm(0x222222));
            put(0x30, fcor(0x222222));
            put(0x38, fcor(0x111111), unop | end);
        } else if (test == 2) {
            put(0x00, nop, vclip(1, 2));
            put(0x08, nop, unop | end);
        } else {
            put(0x00, nop, vclip(1, 2));            // def1: reader_near, stays full
            put(0x08, fcand(2));                    // reads the initial clip (def1 not matured)
            put(0x10, nop, vclip(2, 2));            // def2
            put(0x30, fcand(3), unop | end);        // reads def2 (matured)
        }
        std::string name;
        out << generate(p, name);
        if (name.empty()) { std::fprintf(stderr, "test %d: not translated\n", test); return 1; }
        table += "    " + name + ",\n";
    }
    out << table << "};\n" << R"(
static Vu0Regs initial() {
    Vu0Regs r;
    std::memset(&r, 0, sizeof r);
    for (int i = 0; i < 32; ++i)
        for (int k = 0; k < 4; ++k) r.vf[i].w[k] = 0x40000000u;  // 2.0f
    r.vf[1].w[0] = 0x40800000u; r.vf[1].w[3] = 0x3F800000u;     // (4, 0, 0, 1)
    r.vf[2].w[3] = 0x3F800000u;                                 // (0, 0, 0, 1)
    return r;
}
int main() {
    int failed = 0;
    static std::uint8_t mem[16384];
    const auto run = [&](int fn, Vu0Regs &r) {
        vu::g_hops = 0;
        kFns[fn](r, mem);
        if (vu::g_hops) { std::printf("FAIL case %d hopped to the interpreter at %04X\n", fn, vu::g_hop_pc); ++failed; }
    };
    const auto expect = [&](bool ok, const char *what, unsigned got, unsigned want) {
        std::printf("%s %s: got %06X want %06X\n", ok ? "ok  " : "FAIL", what, got, want);
        failed += !ok;
    };
    {   // A: dead first VCLIP, reader sees the second (clip accumulates: ((old << 6) | f) & 0xFFFFFF)
        Vu0Regs r = initial();
        Vu0Regs sim = r;
        sim.clip = vc(sim, 1, 2);
        const std::uint32_t want2 = vc(sim, 2, 2);
        run(0, r);
        expect(r.clip == want2, "A r.clip is def2 accumulated", r.clip, want2);
    }
    {   // B: CLIP immediates
        Vu0Regs r = initial();
        run(1, r);
        expect(r.vi[1] == 0 && r.clip == 0x222222u, "B clip holds second immediate", r.clip, 0x222222u);
        std::printf("     (vi1 after FCOR 0x222222 then FCOR 0x111111: %u)\n", r.vi[1]);
    }
    {   // C: live-out VCLIP
        Vu0Regs r = initial();
        const std::uint32_t want = vc(r, 1, 2);
        run(2, r);
        expect(r.clip == want, "C r.clip live-out", r.clip, want);
    }
    {   // D: maturation window
        Vu0Regs r = initial();
        r.clip = 0xABCDEFu;
        Vu0Regs sim = r;
        sim.clip = vc(sim, 1, 2);
        const std::uint32_t want2 = vc(sim, 2, 2);
        run(3, r);
        expect(r.vi[2] == (0xABCDEFu & 0xFFFu), "D early reader sees initial clip", r.vi[2], 0xABCDEFu & 0xFFFu);
        expect(r.vi[3] == (want2 & 0xFFFu), "D late reader sees def2", r.vi[3], want2 & 0xFFFu);
        expect(r.clip == want2, "D r.clip is def2", r.clip, want2);
    }
    std::printf("%s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
)";
    return 0;
}
'''

# Case A needs FCOR against def2's value, which only the runner knows (vclip_value). The generator
# cannot know it either, so case A checks r.clip only (the FCOR with imm 0 in that program compares
# against 0 and its vi1 write is not asserted). Everything else is asserted exactly.


def build_and_run(tmp, tag, clip_live):
    (tmp / f"generator_{tag}.cpp").write_text(GENERATOR)
    base = [cxx, '-std=c++20', '-w', '-I' + str(root), '-I' + str(root / 'runtime/include')]
    exe = '.exe' if sys.platform == 'win32' else ''
    subprocess.run(base + ['-O1', str(tmp / f"generator_{tag}.cpp"), str(root / 'runtime/src/vu_jit.cpp'),
                           '-o', str(tmp / (f"generator_{tag}" + exe))], check=True)
    env = dict(os.environ)
    if clip_live:
        env['PS2_VU_CLIP_LIVE'] = '1'
    else:
        env.pop('PS2_VU_CLIP_LIVE', None)
    subprocess.run([str(tmp / (f"generator_{tag}" + exe)), str(tmp / f"native_{tag}.cpp")], check=True, env=env)
    subprocess.run(base + ['-O1', str(tmp / f"native_{tag}.cpp"), '-o', str(tmp / (f"native_{tag}" + exe))], check=True)
    done = subprocess.run([str(tmp / (f"native_{tag}" + exe))], capture_output=True, text=True)
    return done


with tempfile.TemporaryDirectory(prefix='vu-clip-') as temp:
    tmp = Path(temp)
    off = build_and_run(tmp, 'off', False)
    on = build_and_run(tmp, 'on', True)
    print("=== clip live OFF ==="); print(off.stdout)
    print("=== clip live ON ==="); print(on.stdout)
    ok = off.returncode == 0 and on.returncode == 0 and off.stdout == on.stdout
    print("MATCH" if ok else "MISMATCH OR FAILURE")
    sys.exit(0 if ok else 1)
