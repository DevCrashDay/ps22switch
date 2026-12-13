#!/usr/bin/env python3
"""
Phase 3 Milestone 3.5: Unified Gate 1-3 + FLIP QA Verification Runner.

Runs:
  - Gate 1: Differential fuzzing (ps2gate1fuzz, >= 1M vectors)
  - Gate 2: Bounded SMT equivalence (tests/gate2_smt_verify.py)
  - Gate 3: Speculative runtime Chain of Verification (ps2covtest)
  - FLIP QA: Perceptual visual oracle (tools/qa_flip_renderdoc.py)

Emits a SHA-256 signed JSON verification receipt when --receipt is provided,
or validates deterministic failure of all 4 gates under --test-mutation.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_SHOT = Path(r"C:\Users\schim\AppData\Local\Temp\opencode\shots\p3m2_fight.png")


def find_binary(name: str) -> Path:
    candidates = [
        REPO_ROOT / "build" / "tools" / f"{name}.exe",
        REPO_ROOT / "build" / "tools" / name,
        REPO_ROOT / "build" / f"{name}.exe",
        REPO_ROOT / "build" / name,
    ]
    for p in candidates:
        if p.exists():
            return p
    raise FileNotFoundError(f"Could not locate built binary '{name}' in build/tools or build/")


def run_cmd(cmd: list[str]) -> tuple[int, dict[str, Any] | str]:
    proc = subprocess.run(cmd, cwd=str(REPO_ROOT), capture_output=True, text=True)
    stdout = proc.stdout.strip()
    parsed: dict[str, Any] | str
    try:
        parsed = json.loads(stdout)
    except json.JSONDecodeError:
        parsed = stdout or proc.stderr.strip()
    return proc.returncode, parsed


def run_all_gates(
    ref_path: Path,
    test_path: Path,
    threshold: float,
    inject_bug: bool = False,
) -> tuple[bool, list[dict[str, Any]]]:
    gate1_bin = find_binary("ps2gate1fuzz")
    gate3_bin = find_binary("ps2covtest")
    gate2_py = REPO_ROOT / "tests" / "gate2_smt_verify.py"
    flip_py = REPO_ROOT / "tools" / "qa_flip_renderdoc.py"

    extra = ["--inject-bug"] if inject_bug else []
    commands: list[tuple[str, list[str]]] = [
        ("gate1_diff_fuzz", [str(gate1_bin), "--json", *extra]),
        ("gate2_smt_verify", [sys.executable, str(gate2_py), "--json", *extra]),
        ("gate3_cov_verify", [str(gate3_bin), "--json", *extra]),
        (
            "flip_qa",
            [
                sys.executable,
                str(flip_py),
                "--ref",
                str(ref_path),
                "--test",
                str(test_path),
                "--threshold",
                str(threshold),
                *extra,
            ],
        ),
    ]

    results: list[dict[str, Any]] = []
    all_passed = True
    for name, cmd in commands:
        t0 = time.monotonic()
        rc, out = run_cmd(cmd)
        dt_ms = round((time.monotonic() - t0) * 1000.0, 2)
        passed = rc == 0
        if not passed:
            all_passed = False
        results.append(
            {
                "name": name,
                "exit_code": rc,
                "passed": passed,
                "duration_ms": dt_ms,
                "output": out,
            }
        )
    return all_passed, results


def sign_receipt(payload: dict[str, Any]) -> dict[str, Any]:
    canonical = json.dumps(payload, sort_keys=True, separators=(",", ":")).encode("utf-8")
    digest = hashlib.sha256(canonical).hexdigest()
    signed = dict(payload)
    signed["signature_sha256"] = digest
    return signed


def main() -> int:
    parser = argparse.ArgumentParser(description="Unified Gate 1-3 + FLIP QA Runner")
    parser.add_argument("--kernel", default="phase3_m3_baseline", help="Kernel/target identifier")
    parser.add_argument("--ref", default=str(DEFAULT_SHOT), help="Reference frame for FLIP QA")
    parser.add_argument("--test", default=str(DEFAULT_SHOT), help="Candidate frame for FLIP QA")
    parser.add_argument("--threshold", type=float, default=0.05, help="FLIP mean threshold")
    parser.add_argument("--receipt", default=None, help="Output path for SHA-256 signed JSON receipt")
    parser.add_argument(
        "--test-mutation",
        action="store_true",
        help="Run all 4 gates with --inject-bug and assert all 4 return non-zero",
    )
    args = parser.parse_args()

    ref_path = Path(args.ref)
    test_path = Path(args.test)

    if args.test_mutation:
        _, results = run_all_gates(ref_path, test_path, args.threshold, inject_bug=True)
        all_caught = all(r["exit_code"] != 0 for r in results)
        summary = {
            "mode": "mutation_test",
            "all_mutations_caught": all_caught,
            "gates": [
                {"name": r["name"], "exit_code": r["exit_code"], "caught": r["exit_code"] != 0}
                for r in results
            ],
        }
        print(json.dumps(summary, indent=2))
        return 0 if all_caught else 1

    all_passed, results = run_all_gates(ref_path, test_path, args.threshold, inject_bug=False)
    receipt = sign_receipt(
        {
            "kernel": args.kernel,
            "timestamp_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
            "all_passed": all_passed,
            "gates": results,
        }
    )

    payload_str = json.dumps(receipt, indent=2)
    if args.receipt:
        rp = Path(args.receipt)
        rp.parent.mkdir(parents=True, exist_ok=True)
        rp.write_text(payload_str + "\n", encoding="utf-8")

    print(payload_str)
    return 0 if all_passed else 1


if __name__ == "__main__":
    sys.exit(main())
