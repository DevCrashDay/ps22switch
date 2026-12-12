#!/usr/bin/env python3
"""Phase 2 M1.5: with PS2_RECOMP_CRT=1, a jal/jump to a proved guest memcpy/memset becomes a native crt_* call
(runtime/src/crt_overrides.cpp). Keyed on the ELF FUNC symbol name or a --crt-hooks address file; off by default.

Synthetic program: entry jal's to F (symbol "memcpy") and tail-jumps to G (symbol "memset") reachable after the
return block. Cases: env off (ordinary direct calls, no crt_ refs), env on with symbols, env on with a hooks file
on a symbol-less ELF, and a hooks file naming an unimplemented routine (an error).
"""
from pathlib import Path
import argparse
import os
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
F = BASE + 0x100      # memcpy
G = BASE + 0x120      # memset


def jal(to):
    return 0x0C000000 | (to >> 2) & 0x3FFFFFF


def j(to):
    return 0x08000000 | (to >> 2) & 0x3FFFFFF


def elf_with_symbols(words, symbols):
    text_off = 0x100
    text = struct.pack(f"<{len(words)}I", *words)
    strtab = b"\0"
    syms = [(b"", 0, 0, 0, 0)]
    for name, value, size in symbols:
        syms.append((name.encode() + b"\0", value, size, 0x12, len(strtab)))
        strtab += name.encode() + b"\0"
    symtab = b"".join(struct.pack("<IIIBBH", off, val, size, info, 0, 1 if val else 0)
                       for _, val, size, info, off in syms)
    shstr = b"\0.text\0.symtab\0.strtab\0.shstrtab\0"
    at = lambda s: shstr.index(s.encode() + b"\0")
    symtab_off = text_off + len(text)
    strtab_off = symtab_off + len(symtab)
    shstr_off = strtab_off + len(strtab)
    shoff = (shstr_off + len(shstr) + 3) & ~3
    data = bytearray(shoff + 40 * 5)
    data[:7] = b"\x7fELF\x01\x01\x01"
    struct.pack_into("<HHIIIIIHHHHHH", data, 16, 2, 8, 1, BASE, 52, shoff, 0, 52, 32, 1, 40, 5, 4)
    struct.pack_into("<8I", data, 52, 1, text_off, BASE, BASE, len(text), len(text), 5, 4)
    data[text_off:text_off + len(text)] = text
    data[symtab_off:symtab_off + len(symtab)] = symtab
    data[strtab_off:strtab_off + len(strtab)] = strtab
    data[shstr_off:shstr_off + len(shstr)] = shstr
    sections = [
        (0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
        (at(".text"), 1, 6, BASE, text_off, len(text), 0, 0, 4, 0),
        (at(".symtab"), 2, 0, 0, symtab_off, len(symtab), 3, 1, 4, 16),
        (at(".strtab"), 3, 0, 0, strtab_off, len(strtab), 0, 0, 1, 0),
        (at(".shstrtab"), 3, 0, 0, shstr_off, len(shstr), 0, 0, 1, 0),
    ]
    for i, s in enumerate(sections):
        struct.pack_into("<IIIIIIIIII", data, shoff + 40 * i, *s)
    return bytes(data)


def run(env_on, elf_path, extra, out):
    env = dict(os.environ)
    env.pop('PS2_RECOMP_CRT', None)
    env.pop('PS2_RECOMP_FUNCTION_STARTS', None)
    if env_on:
        env['PS2_RECOMP_CRT'] = '1'
    return subprocess.run([str(args.recompiler.resolve()), str(elf_path), *extra, '--out', str(out)],
                          capture_output=True, text=True, env=env)


def generated(out):
    return "\n".join(p.read_text() for p in sorted(out.glob('*.cpp')))


def syntax_ok(out):
    if not compiler:
        return True
    r = subprocess.run([compiler, '-std=c++20', '-fsyntax-only', '-I' + str(root / 'runtime/include'),
                        '-I' + str(out), *map(str, sorted(out.glob('*.cpp')))], capture_output=True, text=True)
    return r.returncode == 0


# entry: jal F; nop; j G; nop; (G and F bodies just return)
words = [NOP] * ((G + 8 - BASE) // 4)
words[0] = jal(F)
words[2] = j(G)
words[(F - BASE) // 4] = JR_RA
words[(G - BASE) // 4] = JR_RA

with tempfile.TemporaryDirectory(prefix='ps2-crt-test-') as temp:
    work = Path(temp)
    sym_elf = work / 'sym.elf'
    sym_elf.write_bytes(elf_with_symbols(words, [("memcpy", F, 8), ("memset", G, 8)]))
    bare_elf = work / 'bare.elf'
    bare_elf.write_bytes(elf_with_symbols(words, []))
    hooks = work / 'crt_hooks.txt'
    hooks.write_text(f"# retail-style addresses\n{F:08x} memcpy\n{G:08x} memset\n")

    for name, env_on, elf_path, extra, want in [
            ('symbols, env off', False, sym_elf, [], False),
            ('symbols, env on', True, sym_elf, [], True),
            ('hooks file, env on', True, bare_elf, ['--crt-hooks', str(hooks)], True),
            ('bare, env on', True, bare_elf, [], False)]:
        tag = name.replace(' ', '-').replace(',', '')
        out = work / tag
        r = run(env_on, elf_path, extra, out)
        assert r.returncode == 0, f'{name}: {r.stderr}'
        text = generated(out)
        assert syntax_ok(out), f'{name}: generated code does not compile'
        has_memcpy = 'crt_memcpy(c,' in text
        has_memset = 'crt_memset(c,' in text
        assert has_memcpy == want and has_memset == want, \
            f'{name}: crt_memcpy={has_memcpy} crt_memset={has_memset}, want {want}'
        if want:
            assert f'f_{F:08X}(c, 0u, depth + 1u)' not in text, f'{name}: jal still calls the guest memcpy body'

    bad = work / 'bad_hooks.txt'
    bad.write_text(f"{F:08x} strcpy\n")
    r = run(True, bare_elf, ['--crt-hooks', str(bad)], work / 'bad-out')
    assert r.returncode != 0, 'an unimplemented CRT name in the hooks file must be rejected'

print('CRT hook regression passed')
