#!/usr/bin/env python3
"""Differential gate (Phase 2 M2.4): VU1 interpreter vs AOT-compiled programs over >= 1,000,000 vectors.

Two-stage build like tests/vu_qkey.py: a generator binary (recomp/vurecomp_gen.cpp + the cases from
tests/test_vu_diff.cpp) writes compiled bodies; the runner (tests/test_vu_diff.cpp + compiled bodies +
runtime/src/vu_micro.cpp) executes every case at two placements over a seeded random+adversarial vector
stream, once per mode, and prints an aggregate state hash per case. Checked:
  - interpreter mode == AOT mode == AOT with PS2_VU_CLIP_LIVE=1 (aggregate hashes identical, runs >= 1M,
    AOT mode shows zero interpreter fallbacks and one compiled call per run);
  - mutation non-vacuity: the compiled body of the first case with its first vadd turned into vsub must
    produce a DIFFERENT aggregate (if it does not, the gate is blind and this driver fails).

Usage: python tests/test_vu_diff.py [c++ compiler]
"""
import contextlib
import os
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
CXX = sys.argv[1] if len(sys.argv) > 1 else 'clang++'

GENERATOR = r'''
#define main vurecomp_main
#include "recomp/vurecomp_gen.cpp"
#undef main
#define VU_DIFF_GENERATOR 1
#include "tests/test_vu_diff.cpp"
#undef VU_DIFF_GENERATOR
#include <cstdio>

int main(int, char **argv) {
    const fs::path out = argv[1];
    std::string text = "#include \"ps2/vu_ops.hpp\"\n#include <cstdio>\n\nnamespace gen {\n\nusing namespace ps2;\nusing namespace ps2::vuops;\n\nunsigned long long g_compiled_calls = 0;\n";
    std::string table;
    int failures = 0;
    const auto cases = vudiff::build_cases();
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const std::uint64_t key = ps2::vurecomp::key_of(1, cases[i].code, 0);
        Program p{key, 0, cases[i].code, 1};
        std::string name;
        const std::string body = generate(p, name);
        if (name.empty()) { std::printf("FAIL case %s: not compiled\n", cases[i].name); ++failures; continue; }
        text += body;
        text += std::format("void w{}(ps2::Vu0Regs &r, std::uint8_t *mem) {{ ++g_compiled_calls; {}(r, mem); }}\n", i, name);
        table += std::format("    {{0x{:016X}ull, w{}, 1}},\n", key, i);
    }
    text += "extern const ps2::vu::Program kVuPrograms[];\nconst ps2::vu::Program kVuPrograms[] = {\n" + table + "};\n";
    text += std::format("unsigned kVuCount = {}u;\n", cases.size());
    text += "}\n";
    std::ofstream(out / "compiled.cpp") << text;
    return failures ? 1 : 0;
}
'''


def compile_(*args, env=None):
    r = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, env=env)
    if r.returncode:
        sys.exit(r.stderr or 'compile failed')


def build_variant(tmp, tag, clip_live, mutate):
    gen_dir = tmp / f"gen_{tag}"
    gen_dir.mkdir()
    (gen_dir / "generator.cpp").write_text(GENERATOR)
    base = [CXX, '-std=c++20', '-w', '-I.', '-Iruntime/include', '-Iruntime/src', f'-I{tmp}']
    compile_(*base, '-O1', str(gen_dir / 'generator.cpp'), 'runtime/src/vu_jit.cpp', '-o', str(gen_dir / 'generator'))
    env = dict(os.environ)
    if clip_live:
        env['PS2_VU_CLIP_LIVE'] = '1'
    else:
        env.pop('PS2_VU_CLIP_LIVE', None)
    r = subprocess.run([str(gen_dir / 'generator'), str(gen_dir)], cwd=ROOT, capture_output=True, text=True, env=env)
    sys.stdout.write(r.stdout)
    if r.returncode:
        sys.exit(r.stderr or f'{tag}: generator failed')
    compiled = gen_dir / 'compiled.cpp'
    if mutate:
        text = compiled.read_text()
        token = next((t for t in ('vaddd(', 'vadd(') if t in text), None)
        if token is None:
            sys.exit('mutation token vadd( not found in generated code -- gate would be vacuous, refusing to pass')
        compiled.write_text(text.replace(token, token.replace('vadd', 'vsub'), 1))
    exe = '.exe' if sys.platform == 'win32' else ''
    runner = tmp / f"run_{tag}{exe}"
    compile_(*base, '-O1', '-w', '-Iruntime/src', 'tests/test_vu_diff.cpp', str(compiled),
             'runtime/src/vu_micro.cpp', 'runtime/src/vu_jit_web.cpp', '-o', str(runner))
    return runner


def run_mode(runner, mode):
    # Production rounding on both sides (no PS2_VU_EXACT: that env would short-circuit vu::run to the reference
    # interpreter). Bit-exactness holds because the vector pool is exact-representable (see test_vu_diff.cpp).
    env = dict(os.environ)
    env.pop('PS2_VU_EXACT', None)
    r = subprocess.run([str(runner), mode], cwd=ROOT, capture_output=True, text=True, env=env)
    sys.stdout.write(r.stdout)
    if r.returncode:
        sys.exit(f'{mode} run failed rc={r.returncode}\n{r.stderr[:2000]}')
    agg = [l for l in r.stdout.splitlines() if ' agg=' in l]
    total = [l for l in r.stdout.splitlines() if l.startswith('TOTAL')]
    return agg, total


with (contextlib.nullcontext(os.environ['VU_KEEP']) if os.environ.get('VU_KEEP') else tempfile.TemporaryDirectory(prefix='vu-diff-')) as tmp:
    tmp = pathlib.Path(tmp)
    tmp.mkdir(parents=True, exist_ok=True)
    runner_off = build_variant(tmp, 'off', clip_live=False, mutate=False)
    runner_on = build_variant(tmp, 'on', clip_live=True, mutate=False)
    runner_mut = build_variant(tmp, 'mut', clip_live=False, mutate=True)

    agg_interp, tot_interp = run_mode(runner_off, 'interp')
    agg_aot, tot_aot = run_mode(runner_off, 'aot')
    agg_on, tot_on = run_mode(runner_on, 'aot')
    agg_mut, _tot_mut = run_mode(runner_mut, 'aot')

    failures = []
    if agg_interp != agg_aot:
        failures.append('AOT aggregate differs from interpreter')
    if agg_interp != agg_on:
        failures.append('PS2_VU_CLIP_LIVE=1 aggregate differs from interpreter')
    if agg_interp == agg_mut:
        failures.append('MUTATION NOT DETECTED: mutated compiled body still matches the interpreter (gate is vacuous)')
    for label, tot in (('interp', tot_interp), ('aot', tot_aot), ('clip-live', tot_on)):
        print(label, tot[0] if tot else 'no TOTAL line')
    if failures:
        for f in failures:
            print('FAIL', f)
        sys.exit(1)
    print(f'differential gate passed: {len(agg_interp)} case/placement aggregates identical across interp/aot/clip-live; mutation detected')
