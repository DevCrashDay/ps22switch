#!/usr/bin/env python3
"""Phase 2 M2.5: per-function EE FP tier emission (--fp-fast).

Synthetic program: two tiny functions with ADD.S, the first listed in the --fp-fast file.
With the file, the first function's ADD.S emits fp::ee::add_fast and the second keeps the exact
fp::ee::add; without the file both keep the exact form (byte-identical default path). Generated
code must pass a clang++ syntax check either way.
"""
from pathlib import Path
import argparse
import re
import shutil
import struct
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


def adds(fd, fs, ft):
    return (0x11 << 26) | (0x10 << 21) | (ft << 16) | (fs << 11) | (fd << 6) | 0x00


def elf(words):
    data = bytearray(0x100 + 4 * len(words))
    data[:7] = b'\x7fELF\x01\x01\x01'
    struct.pack_into('<HHIIIIIHHHHHH', data, 16, 2, 8, 1, BASE, 52, 0, 0, 52, 32, 1, 40, 0, 0)
    struct.pack_into('<8I', data, 52, 1, 0x100, BASE, 0, 4 * len(words), 4 * len(words), 5, 4)
    struct.pack_into(f'<{len(words)}I', data, 0x100, *words)
    return bytes(data)


def run(env_extra, elf_path, extra, out):
    import os
    env = dict(os.environ)
    env.pop('PS2_RECOMP_FUNCTION_STARTS', None)
    return subprocess.run([str(args.recompiler.resolve()), str(elf_path), *extra, '--out', str(out)],
                          capture_output=True, text=True, env=env)


def syntax_ok(out):
    if not compiler:
        return True
    r = subprocess.run([compiler, '-std=c++20', '-fsyntax-only', '-I' + str(root / 'runtime/include'),
                        '-I' + str(out), *map(str, sorted(out.glob('*.cpp')))], capture_output=True, text=True)
    return r.returncode == 0


# f1 at BASE: ADD.S f1,f2,f3; JR RA; nop.  f2 at BASE+0x20: ADD.S f4,f5,f6; JR RA; nop.
words = [adds(1, 2, 3), JR_RA, NOP] + [NOP] * 5 + [adds(4, 5, 6), JR_RA, NOP]
F1, F2 = BASE, BASE + 0x20

with tempfile.TemporaryDirectory(prefix='ps2-fptier-test-') as temp:
    work = Path(temp)
    elf_path = work / 'prog.elf'
    elf_path.write_bytes(elf(words))
    entries = work / 'entries.txt'
    entries.write_text(f"{F1:x}\n{F2:x}\n")
    fastlist = work / 'fp_fast.txt'
    fastlist.write_text(f"{F1:x}\n")

    for name, extra, want_fast, want_exact in [
            ('no file', [], 0, 2),
            ('f1 listed', ['--fp-fast', str(fastlist)], 1, 1)]:
        out = work / name.replace(' ', '-')
        r = run(None, elf_path, ['--entries', str(entries), *extra], out)
        assert r.returncode == 0, (name, r.stderr, r.stdout)
        assert syntax_ok(out), f'{name}: generated code does not compile'
        text = "\n".join(p.read_text() for p in sorted(out.glob('*.cpp')))
        n_fast = len(re.findall(r'fp::ee::add_fast\(', text))
        n_exact = len(re.findall(r'fp::ee::add\(', text))
        assert (n_fast, n_exact) == (want_fast, want_exact), f'{name}: fast={n_fast} exact={n_exact}, want {(want_fast, want_exact)}'

print('FP tier codegen regression passed')
