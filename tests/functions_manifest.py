#!/usr/bin/env python3
"""Phase 2 M1.1: functions.txt manifests feed Program::functions through eerecomp --functions.

Synthetic program (same shape as codegen_fn_starts case A): the entry tail-jumps across a 16 KiB
unit boundary to F, which no jal names and no entries.txt token lists. With F's boundary in a
functions.txt manifest (here also produced by tools/export_ps2_functions.py from the ELF's FUNC
symbols) and PS2_RECOMP_FUNCTION_STARTS=2, F becomes a direct-call C++ function and the run
reports the manifest end; without the manifest it stays unit-dispatched. A malformed manifest
line is an error, not a silent skip.
"""
from pathlib import Path
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--recompiler', type=Path, default=root / 'build/tools/eerecomp')
args = parser.parse_args()
compiler = shutil.which('clang++')
BASE = 0x100000
NOP = 0
JR_RA = 0x03E00008
F = BASE + 0x4000


def addiu(rs, rt, imm):
    return 0x24000000 | rs << 21 | rt << 16 | imm & 0xFFFF


def elf_with_symbols(words, symbols):
    """ELF32: one LOAD segment (the code), .text, .symtab/.strtab/.shstrtab sections.
    symbols: [(name, value, size)] FUNC symbols (plus the null symbol)."""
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


def run(env_mode, elf_path, extra, out):
    env = dict(os.environ)
    env.pop('PS2_RECOMP_FUNCTION_STARTS', None)
    if env_mode:
        env['PS2_RECOMP_FUNCTION_STARTS'] = env_mode
    return subprocess.run([str(args.recompiler.resolve()), str(elf_path), *extra, '--out', str(out)],
                          capture_output=True, text=True, env=env)


def has_fn(out, addr):
    text = "\n".join(p.read_text() for p in sorted(out.glob('*.cpp')))
    return re.search(rf'^void f_{addr:08X}\(Cpu &', text, re.M) is not None


words = [0x08000000 | (F >> 2) & 0x3FFFFFF, NOP, JR_RA, NOP] + [NOP] * (0x4000 // 4 - 4) + \
        [addiu(9, 9, 1), JR_RA, NOP]

with tempfile.TemporaryDirectory(prefix='ps2-fnmanifest-test-') as temp:
    work = Path(temp)
    elf_path = work / 'prog.elf'
    elf_path.write_bytes(elf_with_symbols(words, [("entry_main", BASE, 16), ("tail_helper", F, 12)]))

    # exporter: FUNC symbols -> manifest + names sidecar
    manifest = work / 'functions.txt'
    names = work / 'functions.names.txt'
    r = subprocess.run([sys.executable, str(root / 'tools/export_ps2_functions.py'), str(elf_path), str(manifest),
                        '--names', str(names)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    lines = manifest.read_text().splitlines()
    assert f"{F:08x} {F + 12:08x}" in lines, lines
    assert f"{BASE:08x} {BASE + 16:08x}" in lines, lines
    assert f"{F:08x} tail_helper" in names.read_text(), names.read_text()

    # The symbol-less ELF control: only the manifest can prove F there.
    plain = work / 'plain.elf'
    plain.write_bytes(elf_with_symbols(words, []))
    hand = work / 'hand.txt'
    hand.write_text(f"# proved boundaries\n{F:08x} {F + 12:08x}  # tail_helper\n")
    out = work / 'with-manifest'
    r = run('2', plain, ['--functions', str(hand)], out)
    assert r.returncode == 0, r.stderr
    assert '1 with manifest ends' in r.stdout, r.stdout
    assert has_fn(out, F), 'F must be a C++ function when the manifest proves it'
    out = work / 'no-manifest'
    r = run('2', plain, [], out)
    assert r.returncode == 0, r.stderr
    assert not has_fn(out, F), 'F must stay unit-dispatched without a manifest or symbol'

    # malformed manifest: error, not silent
    bad = work / 'bad.txt'
    bad.write_text(f"{F:x}\n")
    r = run('2', plain, ['--functions', str(bad)], work / 'bad-out')
    assert r.returncode != 0, 'a one-token functions.txt line must be rejected'

print('Functions manifest regression passed')
