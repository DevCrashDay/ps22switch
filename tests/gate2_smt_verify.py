#!/usr/bin/env python3
"""
Phase 3 Milestone 3.3: Gate 2 Bounded SMT Equivalence Verifier.

Uses Z3 bit-vectors to prove equivalence (unsat of ref != cand) for:
  1. mmi_paddw_128 (4x32-bit lane add vs 128-bit masked SWAR add)
  2. mmi_pmaxw_128 (4x32-bit signed max)
  3. fastmem_mirror_mask (EE RAM 0x00/0x20/0x30 mirror address masking)
  4. ps2_ftz_clamp_bits (PS2 FTZ + Inf/NaN -> +-0x7F7FFFFF clamp)
Also runs a 1-bit mutation sanity check verifying non-vacuity (must yield sat).
"""

from __future__ import annotations

import argparse
import json
import sys
from typing import Any

import z3


def _solve_eq(name: str, lhs: z3.BitVecRef, rhs: z3.BitVecRef, vars_map: dict[str, z3.BitVecRef]) -> dict[str, Any]:
    s = z3.Solver()
    s.add(lhs != rhs)
    res = s.check()
    if res == z3.unsat:
        return {"kernel": name, "status": "unsat", "passed": True, "counterexample": None}
    model = s.model()
    cex = {k: hex(model[v].as_long()) for k, v in vars_map.items()}
    return {"kernel": name, "status": str(res), "passed": False, "counterexample": cex}


def verify_mmi_paddw_128(inject_bug: bool = False) -> dict[str, Any]:
    a = z3.BitVec("a", 128)
    b = z3.BitVec("b", 128)
    # Reference: 4 independent 32-bit lanes concatenated
    lanes = []
    for i in range(4):
        la = z3.Extract(32 * i + 31, 32 * i, a)
        lb = z3.Extract(32 * i + 31, 32 * i, b)
        lanes.append(la + lb)
    ref = z3.Concat(lanes[3], lanes[2], lanes[1], lanes[0])

    # Candidate: SWAR 128-bit add with lane-carry isolation via 31-bit mask + MSB XOR
    mask_31 = z3.BitVecVal(
        (0x7FFFFFFF << 96) | (0x7FFFFFFF << 64) | (0x7FFFFFFF << 32) | 0x7FFFFFFF, 128
    )
    msb_mask = z3.BitVecVal(
        (0x80000000 << 96) | (0x80000000 << 64) | (0x80000000 << 32) | 0x80000000, 128
    )
    if inject_bug:
        cand = a + b  # Bug: allows carry across 32-bit lane boundaries
    else:
        cand = ((a & mask_31) + (b & mask_31)) ^ ((a ^ b) & msb_mask)
    return _solve_eq("mmi_paddw_128", ref, cand, {"a": a, "b": b})


def verify_mmi_pmaxw_128() -> dict[str, Any]:
    a = z3.BitVec("a", 128)
    b = z3.BitVec("b", 128)
    ref_lanes = []
    cand_lanes = []
    for i in range(4):
        la = z3.Extract(32 * i + 31, 32 * i, a)
        lb = z3.Extract(32 * i + 31, 32 * i, b)
        ref_lanes.append(z3.If(la > lb, la, lb))
        # Candidate using strict signed less-than inversion
        cand_lanes.append(z3.If(la < lb, lb, la))
    ref = z3.Concat(ref_lanes[3], ref_lanes[2], ref_lanes[1], ref_lanes[0])
    cand = z3.Concat(cand_lanes[3], cand_lanes[2], cand_lanes[1], cand_lanes[0])
    return _solve_eq("mmi_pmaxw_128", ref, cand, {"a": a, "b": b})


def verify_fastmem_mirror_mask() -> dict[str, Any]:
    addr = z3.BitVec("addr", 32)
    # Precondition: EE RAM base (0x00xxxxxx), uncached (0x20xxxxxx), or uncached accel (0x30xxxxxx)
    top_nibble = addr & z3.BitVecVal(0xF0000000, 32)
    in_ee_mirror = z3.And(
        z3.Or(
            top_nibble == z3.BitVecVal(0x00000000, 32),
            top_nibble == z3.BitVecVal(0x20000000, 32),
            top_nibble == z3.BitVecVal(0x30000000, 32),
        ),
        (addr & z3.BitVecVal(0x0E000000, 32)) == z3.BitVecVal(0, 32),
    )
    ref_off = z3.If(
        top_nibble == z3.BitVecVal(0x00000000, 32),
        addr,
        z3.If(
            top_nibble == z3.BitVecVal(0x20000000, 32),
            addr - z3.BitVecVal(0x20000000, 32),
            addr - z3.BitVecVal(0x30000000, 32),
        ),
    )
    cand_off = addr & z3.BitVecVal(0x01FFFFFF, 32)

    s = z3.Solver()
    s.add(in_ee_mirror)
    s.add(ref_off != cand_off)
    res = s.check()
    if res == z3.unsat:
        return {"kernel": "fastmem_mirror_mask", "status": "unsat", "passed": True, "counterexample": None}
    m = s.model()
    return {
        "kernel": "fastmem_mirror_mask",
        "status": str(res),
        "passed": False,
        "counterexample": {"addr": hex(m[addr].as_long())},
    }


def verify_ps2_ftz_clamp_bits() -> dict[str, Any]:
    x = z3.BitVec("x", 32)
    sign = x & z3.BitVecVal(0x80000000, 32)
    exp = (x >> 23) & z3.BitVecVal(0xFF, 32)

    ref = z3.If(
        exp == z3.BitVecVal(0, 32),
        sign,
        z3.If(
            exp == z3.BitVecVal(0xFF, 32),
            sign | z3.BitVecVal(0x7F7FFFFF, 32),
            x,
        ),
    )
    # Candidate using unsigned abs-bits comparison
    abs_x = x & z3.BitVecVal(0x7FFFFFFF, 32)
    cand = z3.If(
        z3.ULT(abs_x, z3.BitVecVal(0x00800000, 32)),
        sign,
        z3.If(
            z3.UGE(abs_x, z3.BitVecVal(0x7F800000, 32)),
            sign | z3.BitVecVal(0x7F7FFFFF, 32),
            x,
        ),
    )
    return _solve_eq("ps2_ftz_clamp_bits", ref, cand, {"x": x})


def run_mutation_sanity() -> dict[str, Any]:
    """1-bit mutation sanity check: must return sat with a valid counterexample."""
    res = verify_mmi_paddw_128(inject_bug=True)
    non_vacuous = res["status"] == "sat" and res["counterexample"] is not None
    return {
        "kernel": "mutation_sanity_1bit",
        "status": res["status"],
        "passed": non_vacuous,
        "counterexample": res["counterexample"],
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Gate 2 Bounded SMT Equivalence Verifier")
    parser.add_argument("--json", action="store_true", help="Emit JSON output")
    parser.add_argument(
        "--inject-bug",
        action="store_true",
        help="Inject a 1-bit/carry bug in mmi_paddw_128 to verify Gate 2 fails",
    )
    args = parser.parse_args()

    results = [
        verify_mmi_paddw_128(inject_bug=args.inject_bug),
        verify_mmi_pmaxw_128(),
        verify_fastmem_mirror_mask(),
        verify_ps2_ftz_clamp_bits(),
    ]
    mutation = run_mutation_sanity()

    all_passed = all(r["passed"] for r in results) and mutation["passed"]
    report = {
        "gate": "gate2_smt_verify",
        "inject_bug": args.inject_bug,
        "proofs": results,
        "mutation_sanity": mutation,
        "passed": all_passed,
    }

    if args.json:
        print(json.dumps(report, indent=2))
    else:
        for r in results:
            print(f"{r['kernel']}: {r['status']} (passed={r['passed']})")
        print(f"{mutation['kernel']}: {mutation['status']} (passed={mutation['passed']})")

    return 0 if all_passed else 1


if __name__ == "__main__":
    sys.exit(main())
