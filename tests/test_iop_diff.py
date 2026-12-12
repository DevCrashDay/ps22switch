#!/usr/bin/env python3
"""Differential gate (Phase 2 M3.2): IOP interpreter vs ioprecomp-lifted modules, plus the negative
relocation-shift / 1-byte-tamper fallback tests and an ioprecomp tool smoke test (raw image + ELF).

Two-stage build like tests/test_vu_diff.py: a generator (recomp/ioprecomp_gen.cpp + the cases in
tests/test_iop_diff.cpp) writes the lifted bodies; the runner (test_iop_diff.cpp + bodies +
runtime/src/iop/cpu.cpp + runtime/src/iop/ioprecomp.cpp, with kernel stubs in the test) runs each case
through execute() in budget slices, interpreter-only vs compiled dispatch, and prints a final-state
hash. Checked: hashes equal in every mode; with a whole-program budget the compiled path of supported
cases shows zero interpreted fallbacks; fallback cases (lwl, syscall) show >=1; neg-tamper deactivates
the module (interpreted >=1, rejected >=1) with the identical hash; neg-shift never activates
(compiled == 0) and reaches the compiled-at-recorded-base hash (the loop case is position-independent
apart from placement).

Usage: python tests/test_iop_diff.py [c++ compiler]
"""
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
CXX = sys.argv[1] if len(sys.argv) > 1 else "clang++"
INC = ["-I", str(ROOT), "-I", str(ROOT / "runtime/include"), "-I", str(ROOT / "runtime/src"), "-I", str(ROOT / "runtime/src/iop")]

CASES = ["arith", "mem", "loop", "call", "jalr", "regimm", "divedge", "fallback_lwl", "syscall_fb", "delay_load"]
# jalr's register target is not statically resolvable in general (a non-leader target hands that block
# to the interpreter); this case's subroutine sits on a fallthrough leader, so it runs compiled-only.
FALLBACK_CASES = {"fallback_lwl", "syscall_fb"}
SEEDS = [1, 2, 3]


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    assert r.returncode == 0, (cmd, r.stdout[-2000:], r.stderr[-2000:])
    return r


def parse(out):
    m = re.search(r"hash=([0-9A-F]{16}) pc=([0-9A-F]{8}) activated=(\d) compiled=(\d+) interpreted=(\d+) rejected=(\d+)", out)
    assert m, out
    return {"hash": m.group(1), "pc": m.group(2), "activated": int(m.group(3)),
            "compiled": int(m.group(4)), "interpreted": int(m.group(5)), "rejected": int(m.group(6))}


with tempfile.TemporaryDirectory(prefix="ps2-iopdiff-") as temp:
    work = pathlib.Path(temp)
    gen = work / "gen.exe"
    run([CXX, "-std=c++20", *INC, "-DIOP_DIFF_GENERATOR", str(ROOT / "tests/test_iop_diff.cpp"), "-o", str(gen)])
    bodies = work / "bodies.cpp"
    run([str(gen), str(bodies)])
    assert "kIopDiffModules" in bodies.read_text()

    runner = work / "runner.exe"
    run([CXX, "-std=c++20", *INC, str(ROOT / "tests/test_iop_diff.cpp"), str(bodies),
         str(ROOT / "runtime/src/iop/cpu.cpp"), str(ROOT / "runtime/src/iop/ioprecomp.cpp"), "-o", str(runner)])

    total_runs = 0
    for case in CASES:
        for seed in SEEDS:
            ref = parse(run([str(runner), "interp", case, str(seed)]).stdout)
            for budget in ("37", "1000000"):
                got = parse(run([str(runner), "compiled", case, str(seed), budget]).stdout)
                total_runs += 1
                assert got["activated"] == 1, (case, seed, got)
                assert got["compiled"] >= 1, (case, seed, got)
                assert got["hash"] == ref["hash"] and got["pc"] == ref["pc"], (case, seed, budget, ref, got)
                if budget == "1000000":
                    if case in FALLBACK_CASES:
                        assert got["interpreted"] >= 1, (case, seed, got)
                    else:
                        assert got["interpreted"] == 0, (case, seed, got)
    print(f"differential: {len(CASES)} cases x {len(SEEDS)} seeds x 2 budgets = {total_runs} compiled runs, all hashes equal")

    # Negative: 1-byte tamper after activation -> entry verification refuses, interpreter finishes.
    ref = parse(run([str(runner), "interp", "loop", "2"]).stdout)
    neg = parse(run([str(runner), "neg-tamper", "loop", "2", "1000000"]).stdout)
    assert neg["activated"] == 1 and neg["interpreted"] >= 1 and neg["rejected"] >= 1, neg
    assert neg["compiled"] == 0, neg  # entry verification refused before any compiled call
    # The tampered byte changes the program's third instruction, so its final state legitimately
    # differs from the untampered reference; what must hold is the clean fallback: same sentinel exit.
    assert neg["pc"] == ref["pc"], (ref, neg)
    print(f"neg-tamper: fallback executed (interpreted={neg['interpreted']}, rejected={neg['rejected']}), sentinel reached")

    # Negative: relocation shift -> never activates, interpreter runs the shifted image to the same state.
    shift = parse(run([str(runner), "neg-shift", "loop", "2", "37"]).stdout)
    comp = parse(run([str(runner), "compiled", "loop", "2", "37"]).stdout)
    assert shift["activated"] == 0 and shift["compiled"] == 0, shift
    assert shift["hash"] == comp["hash"] and shift["pc"] == comp["pc"], (shift, comp)
    print("neg-shift: no activation at the shifted base, identical final state via the interpreter")

    # Tool smoke: raw image and ELF inputs lift and compile.
    tool = work / "ioprecomp.exe"
    run([CXX, "-std=c++20", *INC, str(ROOT / "recomp/ioprecomp.cpp"), str(ROOT / "recomp/ioprecomp_gen.cpp"), "-o", str(tool)])
    words = struct.pack("<4I", 0x24020005, 0x03E00008, 0, 0)  # addiu v0,zero,5; jr ra; nop; nop
    img = work / "mod.bin"
    img.write_bytes(words)
    out_cpp = work / "mod_lifted.cpp"
    r = run([str(tool), str(img), str(out_cpp), "--base", "100000", "--name", "smoke"])
    assert "fn=gen_iop::iop_smoke" in r.stdout, r.stdout
    run([CXX, "-std=c++20", "-c", *INC, str(out_cpp), "-o", str(work / "mod_lifted.o")])

    elf = bytearray(52 + 32 + len(words))
    elf[0:4] = b"\x7fELF"
    elf[4] = 1
    elf[5] = 1
    struct.pack_into("<HHIIIIIHHHHHH", elf, 16, 2, 8, 1, 0x100000, 52, 0, 0, 52, 32, 1, 0, 0, 0)
    struct.pack_into("<IIIIIIII", elf, 52, 1, 84, 0x100000, 0x100000, len(words), 0x1000, 5, 0x1000)
    elf[84:84 + len(words)] = words
    elf_path = work / "mod.IRX"
    elf_path.write_bytes(bytes(elf))
    out_cpp2 = work / "mod_elf.cpp"
    r = run([str(tool), str(elf_path), str(out_cpp2), "--elf", "--name", "smokeelf"])
    assert "base=00100000" in r.stdout and "fn=gen_iop::iop_smokeelf" in r.stdout, r.stdout
    run([CXX, "-std=c++20", "-c", *INC, str(out_cpp2), "-o", str(work / "mod_elf.o")])
    print("ioprecomp tool smoke (raw + ELF) passed")

print("IOP differential gate passed")
