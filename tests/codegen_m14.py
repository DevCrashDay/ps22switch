#!/usr/bin/env python3
"""Phase 2 M1.4: opt-in $sp stack elision (PS2_RECOMP_FAST_SP=1) and .rodata constant folding
(PS2_RECOMP_FOLD_RODATA=1), both default OFF.

No game data: synthetic ELF with:
  - PT_LOAD #0 (R+X) at 0x100000:
      lui $t0, 0x0011        # points into .rodata
      lw  $v0, 0($t0)        # must fold to 0xCAFEBABE under FOLD_RODATA=1
      lui $t1, 0x0012        # points into writable .data
      lw  $v1, 0($t1)        # must NOT fold (writable segment)
      sw  $v0, 16($sp)       # must become st32_sp under FAST_SP=1
      lw  $a0, 16($sp)       # must become ld32_sp under FAST_SP=1
      lw  $a1, 4($t0)        # $t0 still holds 0x00110000 -> must fold to 0x12345678
      jr  $ra
      nop
  - PT_LOAD #1 (R only, !PF_W) at 0x110000: [0xCAFEBABE, 0x12345678]
  - PT_LOAD #2 (R+W, PF_W) at 0x120000: [0xDEADBEEF]
"""
from pathlib import Path
import argparse
import os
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
RODATA = 0x110000
DATA = 0x120000


def lui(rt, imm16):
    return 0x3C000000 | (rt << 16) | (imm16 & 0xFFFF)


def lw(rt, off, rs):
    return 0x8C000000 | (rs << 21) | (rt << 16) | (off & 0xFFFF)


def sw(rt, off, rs):
    return 0xAC000000 | (rs << 21) | (rt << 16) | (off & 0xFFFF)


JR_RA = 0x03E00008
NOP = 0


def build_elf(code_words):
    phnum = 3
    hdr_sz = 52 + 32 * phnum
    code_off = (hdr_sz + 15) & ~15
    code_bytes = struct.pack(f'<{len(code_words)}I', *code_words)
    ro_off = code_off + len(code_bytes)
    ro_bytes = struct.pack('<2I', 0xCAFEBABE, 0x12345678)
    rw_off = ro_off + len(ro_bytes)
    rw_bytes = struct.pack('<1I', 0xDEADBEEF)

    buf = bytearray(rw_off + len(rw_bytes))
    buf[:7] = b'\x7fELF\x01\x01\x01'
    struct.pack_into('<HHIIIIIHHHHHH', buf, 16, 2, 8, 1, BASE, 52, 0, 0, 52, 32, phnum, 40, 0, 0)
    # PF_X=1, PF_W=2, PF_R=4
    struct.pack_into('<8I', buf, 52, 1, code_off, BASE, 0, len(code_bytes), len(code_bytes), 5, 4)
    struct.pack_into('<8I', buf, 84, 1, ro_off, RODATA, 0, len(ro_bytes), len(ro_bytes), 4, 4)
    struct.pack_into('<8I', buf, 116, 1, rw_off, DATA, 0, len(rw_bytes), len(rw_bytes), 6, 4)
    buf[code_off:code_off + len(code_bytes)] = code_bytes
    buf[ro_off:ro_off + len(ro_bytes)] = ro_bytes
    buf[rw_off:rw_off + len(rw_bytes)] = rw_bytes
    return bytes(buf)


def run_recomp(elf_path, out_dir, fast_sp, fold_rodata):
    env = dict(os.environ)
    env.pop('PS2_RECOMP_FAST_SP', None)
    env.pop('PS2_RECOMP_FOLD_RODATA', None)
    if fast_sp:
        env['PS2_RECOMP_FAST_SP'] = '1'
    if fold_rodata:
        env['PS2_RECOMP_FOLD_RODATA'] = '1'
    res = subprocess.run([str(args.recompiler.resolve()), str(elf_path), '--out', str(out_dir)],
                         capture_output=True, text=True, env=env)
    assert res.returncode == 0, res.stderr
    cpp = '\n'.join(p.read_text() for p in sorted(out_dir.glob('*unit_*.cpp')))
    if compiler:
        syn = subprocess.run([compiler, '-std=c++20', '-fsyntax-only', '-I' + str(root / 'runtime/include'),
                              '-I' + str(out_dir), *map(str, sorted(out_dir.glob('*.cpp')))],
                             capture_output=True, text=True)
        assert syn.returncode == 0, syn.stderr
    return cpp


words = [
    lui(8, 0x0011),       # $t0 = 0x00110000
    lw(2, 0, 8),          # $v0 = *(0x00110000) -> 0xCAFEBABE
    lui(9, 0x0012),       # $t1 = 0x00120000
    lw(3, 0, 9),          # $v1 = *(0x00120000) -> writable, must NOT fold
    sw(2, 16, 29),        # st32_sp
    lw(4, 16, 29),        # ld32_sp
    lw(5, 4, 8),          # $a1 = *(0x00110004) -> 0x12345678
    JR_RA,
    NOP,
]

with tempfile.TemporaryDirectory(prefix='ps2-m14-test-') as temp:
    work = Path(temp)
    elf_path = work / 'test.elf'
    elf_path.write_bytes(build_elf(words))

    off_cpp = run_recomp(elf_path, work / 'off', False, False)
    assert 'ld32_sp(' not in off_cpp and 'st32_sp(' not in off_cpp, 'default OFF emitted _sp'
    assert '0xCAFEBABEu' not in off_cpp and '0x12345678u' not in off_cpp, 'default OFF folded rodata'
    assert 'ld32(' in off_cpp and 'st32(' in off_cpp

    sp_cpp = run_recomp(elf_path, work / 'sp', True, False)
    assert 'st32_sp(' in sp_cpp and 'ld32_sp(' in sp_cpp, 'FAST_SP=1 missing _sp helpers'
    assert 'ld32(' in sp_cpp, 'non-$sp load should stay ld32'

    ro_cpp = run_recomp(elf_path, work / 'ro', False, True)
    assert '0xCAFEBABEu' in ro_cpp and '0x12345678u' in ro_cpp, 'FOLD_RODATA=1 did not fold rodata'
    assert '0xDEADBEEFu' not in ro_cpp, 'FOLD_RODATA=1 folded writable .data!'
    assert 'ld32(' in ro_cpp, 'writable .data load should remain ld32'

print('codegen_m14: PASS')
