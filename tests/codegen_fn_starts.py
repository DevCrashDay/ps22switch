#!/usr/bin/env python3
"""Phase 2 M1.2: analysis-proved function starts (Program::functions) become C++ function starts under
PS2_RECOMP_FUNCTION_STARTS=1, and stay dispatch-only without it.

No game data: two synthetic programs.
  A: the entry tail-jumps (j, not jal) across a 16 KiB unit boundary to F. The jal scan never names F, and
     find_starts' goto closure only works inside a unit, so only the functions seeding can make the jump a
     direct musttail call to f_<F>. F is proved a function by an entries.txt token.
  B: H immediately follows the entry point and is reached by fallthrough. With seeding H gets its own C++
     function and the entry function tail-calls it; without, H is plain code inside the entry function.

Checks, per run: f_<addr> definition/decl presence matches the env+token combination, every goto has its
label, and (where clang++ is on PATH) the units pass a syntax check.
"""
from pathlib import Path
import argparse
import os
import re
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--recompiler', type=Path, default=root / 'build/tools/eerecomp')
args = parser.parse_args()
compiler = shutil.which('clang++')
BASE = 0x100000
NOP = 0
JR_RA = 0x03E00008


def addiu(rs, rt, imm):
    return 0x24000000 | rs << 21 | rt << 16 | imm & 0xFFFF


def elf(words):
    import struct
    data = bytearray(0x100 + 4 * len(words))
    data[:7] = b'\x7fELF\x01\x01\x01'
    struct.pack_into('<HHIIIIIHHHHHH', data, 16, 2, 8, 1, BASE, 52, 0, 0, 52, 32, 1, 40, 0, 0)
    struct.pack_into('<8I', data, 52, 1, 0x100, BASE, 0, 4 * len(words), 4 * len(words), 5, 4)
    struct.pack_into(f'<{len(words)}I', data, 0x100, *words)
    return bytes(data)


def run(mode, elf_path, entries_path, out):
    env = dict(os.environ)
    env.pop('PS2_RECOMP_FUNCTION_STARTS', None)
    env.pop('PS2_RECOMP_NO_DIRECT', None)
    if mode:
        env['PS2_RECOMP_FUNCTION_STARTS'] = mode
    argv = [str(args.recompiler.resolve()), str(elf_path), '--out', str(out)]
    if entries_path:
        argv += ['--entries', str(entries_path)]
    result = subprocess.run(argv, capture_output=True, text=True, env=env)
    assert result.returncode == 0, result.stderr
    return out


def checks(out, fn_addr):
    text = '\n'.join(p.read_text() for p in sorted(out.glob('*.cpp')))
    header = (out / 'units.hpp').read_text()
    fn = f'f_{fn_addr:08X}'
    defined = re.search(rf'^void {fn}\(Cpu &', text, re.M) is not None
    declared = f'void {fn}(ps2::Cpu &c' in header
    labels = set(re.findall(r'^(L_[0-9A-F]+):', text, re.M))
    missing = sorted(set(re.findall(r'goto (L_[0-9A-F]+);', text)) - labels)
    errors = []
    if compiler:
        result = subprocess.run([compiler, '-std=c++20', '-fsyntax-only', '-I' + str(root / 'runtime/include'),
                                 '-I' + str(out), *map(str, sorted(out.glob('*.cpp')))],
                                capture_output=True, text=True)
        errors = [l for l in result.stderr.splitlines() if 'error' in l] if result.returncode else []
    return defined, declared, missing, errors


def expect(label, out, fn_addr, want_fn):
    defined, declared, missing, errors = checks(out, fn_addr)
    assert not missing, f'{label}: goto without label: {missing}'
    assert not errors, f'{label}: clang++: {errors[:3]}'
    assert defined == want_fn and declared == want_fn, \
        f'{label}: f_{fn_addr:08X} defined={defined} declared={declared}, want {want_fn}'


with tempfile.TemporaryDirectory(prefix='ps2-fnstarts-test-') as temp:
    work = Path(temp)

    # A: entry at BASE tail-jumps to F at the next unit; padding between is never walked.
    F = BASE + 0x4000
    words = [0x08000000 | (F >> 2) & 0x3FFFFFF, NOP, JR_RA, NOP] + [NOP] * (0x4000 // 4 - 4) + \
            [addiu(9, 9, 1), JR_RA, NOP]
    (work / 'a.elf').write_bytes(elf(words))
    (work / 'a-entries.txt').write_text(f'{F:x}\n')

    # B: fallthrough function H right after the entry instruction.
    H = BASE + 4
    (work / 'b.elf').write_bytes(elf([addiu(8, 8, 1), addiu(9, 9, 1), JR_RA, NOP]))
    (work / 'b-entries.txt').write_text(f'{H:x}\n')

    # mode 1 seeds every proved function; mode 2 only proved functions a static jump targets
    # (case a's F, not case b's fallthrough-only H).
    for name, mode, elf_file, entries, target, want in [
            ('a off, token', None, 'a.elf', 'a-entries.txt', F, False),
            ('a mode1, no token', '1', 'a.elf', None, F, False),
            ('a mode1, token', '1', 'a.elf', 'a-entries.txt', F, True),
            ('a mode2, token', '2', 'a.elf', 'a-entries.txt', F, True),
            ('b off, token', None, 'b.elf', 'b-entries.txt', H, False),
            ('b mode1, token', '1', 'b.elf', 'b-entries.txt', H, True),
            ('b mode2, token', '2', 'b.elf', 'b-entries.txt', H, False)]:
        tag = name.replace(' ', '-').replace(',', '')
        out = run(mode, work / elf_file,
                  work / entries if entries else None, work / tag)
        expect(name, out, target, want_fn=want)

print('Function-starts regression passed')
