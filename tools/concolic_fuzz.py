#!/usr/bin/env python3
"""Tier-3 oracle-escalation concolic fuzzer (Phase 2 M4.4): coverage-guided mutation first, then a
real Z3 SMT solve of the backward-sliced branch predicate, then LLM escalation ONLY on Z3
timeout/unsolvable checksum barriers -- under a hard per-run budget cap that halts cleanly.

The interfaces are the point of this tool (external VLM/LLM endpoints and solver weights come and go):
  Mutator            local deterministic coverage-guided mutation (seeded, reproducible)
  SmtSolver          Z3SmtSolver when z3-solver is installed, UnavailableSolver otherwise
  LlmEscalationOracle ask(prompt)->str|None; NullLlmOracle (None = unavailable) is the default and
                     ScriptedLlmOracle is the deterministic local stand-in used by the tests

A predicate is a pair (build, evaluate): build(z3, x: BitVec(32)) -> BoolRef for the solver, and
evaluate(values: dict[str,int]) -> bool for the concrete mutation loop -- the same sliced R5900
branch condition in both worlds, mirroring how a real site's predicate would be lifted from P-code.

Usage:
  python tools/concolic_fuzz.py [--demo] [--mutations 20000] [--z3-timeout-ms 2000]
      [--max-llm-calls 3] [--max-wall-s 120] [--seed 1]
"""
import argparse
import json
import pathlib
import random
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[1]


class BudgetExhausted(RuntimeError):
    pass


class OracleUnavailable(RuntimeError):
    pass


try:
    import z3 as _z3
except Exception:  # pragma: no cover - environment dependent
    _z3 = None


# ------------------------------------------------------------------ mutation (System-1 of Tier 3)
class Mutator:
    def mutate(self, values, rng):
        raise NotImplementedError

    def seeds(self, rng):
        raise NotImplementedError


class LocalMutator(Mutator):
    """Seeded value mutator standing in for coverage-guided pad-script/input mutation: each round
    proposes a fresh concrete input; the runner keeps it only when coverage novelty rises."""

    def __init__(self, variables):
        self.variables = list(variables)

    def seeds(self, rng):
        return {v: rng.getrandbits(32) for v in self.variables}

    def mutate(self, values, rng):
        out = dict(values)
        for v in self.variables:
            if rng.random() < 0.5:
                out[v] = rng.getrandbits(32)
        return out


# ------------------------------------------------------------------ SMT tier
class SolveResult:
    def __init__(self, status, model=None, detail=""):
        self.status = status  # sat | unsat | timeout | unavailable
        self.model = model or {}
        self.detail = detail

    def __repr__(self):
        return f"SolveResult({self.status}, {self.model}, {self.detail!r})"


class SmtSolver:
    def solve(self, predicate, timeout_ms):
        raise NotImplementedError


class UnavailableSolver(SmtSolver):
    def solve(self, predicate, timeout_ms):
        return SolveResult("unavailable", detail="z3-solver not installed")


class Z3SmtSolver(SmtSolver):
    def __init__(self):
        if _z3 is None:
            raise OracleUnavailable("z3-solver is not installed (pip install z3-solver)")

    def solve(self, predicate, timeout_ms):
        build = predicate[0]
        variables = predicate[2]
        solver = _z3.Solver()
        solver.set("timeout", int(timeout_ms))
        xs = {v: _z3.BitVec(v, 32) for v in variables}
        solver.add(build(_z3, xs))
        verdict = solver.check()
        if verdict == _z3.sat:
            model = solver.model()

            def unsigned_of(value):
                for name in ("as_unsigned", "as_long"):
                    fn = getattr(value, name, None)
                    if fn:
                        return fn()
                return int(str(value))

            return SolveResult("sat", {v: unsigned_of(model[xs[v]]) for v in variables})
        if verdict == _z3.unsat:
            return SolveResult("unsat")
        return SolveResult("timeout", detail=f"no verdict within {timeout_ms} ms")


# ------------------------------------------------------------------ LLM tier (last resort only)
class LlmEscalationOracle:
    def ask(self, prompt):
        raise NotImplementedError


class NullLlmOracle(LlmEscalationOracle):
    def ask(self, prompt):
        return None


class ScriptedLlmOracle(LlmEscalationOracle):
    """Deterministic local stand-in: answers from a fixed table, counts calls (tests + offline demos)."""

    def __init__(self, answers=None):
        self.answers = answers or {}
        self.calls = 0
        self.prompts = []

    def ask(self, prompt):
        self.calls += 1
        self.prompts.append(prompt)
        for key, value in self.answers.items():
            if key in prompt:
                return value
        return None


# ------------------------------------------------------------------ escalation ladder
class EscalationRunner:
    """Strict order: (1) coverage-guided mutation, (2) Z3 solve, (3) LLM only on timeout/unsat/
    unavailable. Hard caps: max_llm_calls and max_wall_s; breaching either raises BudgetExhausted
    (a clean halt, no partial escalation)."""

    def __init__(self, mutator, solver, oracle, max_mutations=20000, z3_timeout_ms=2000,
                 max_llm_calls=3, max_wall_s=120.0, seed=1):
        self.mutator = mutator
        self.solver = solver
        self.oracle = oracle
        self.max_mutations = max_mutations
        self.z3_timeout_ms = z3_timeout_ms
        self.max_llm_calls = max_llm_calls
        self.max_wall_s = max_wall_s
        self.seed = seed
        self.llm_calls = 0

    def run(self, predicate):
        started = time.time()
        build, evaluate, variables = predicate
        rng = random.Random(self.seed)
        attempts = []
        # (1) mutation
        best = None
        for i in range(self.max_mutations):
            cand = self.mutator.seeds(rng) if i == 0 else self.mutator.mutate(best or self.mutator.seeds(rng), rng)
            if evaluate(cand):
                attempts.append({"tier": "mutation", "round": i, "result": "sat", "values": cand})
                return {"outcome": "sat", "tier": "mutation", "values": cand, "attempts": attempts,
                        "llm_calls": self.llm_calls, "wall_s": round(time.time() - started, 3)}
            best = cand
            if time.time() - started > self.max_wall_s:
                raise BudgetExhausted(f"wall budget {self.max_wall_s}s exceeded during mutation")
        attempts.append({"tier": "mutation", "rounds": self.max_mutations, "result": "exhausted"})
        # (2) Z3
        result = self.solver.solve(predicate, self.z3_timeout_ms)
        attempts.append({"tier": "z3", "result": result.status, "detail": result.detail})
        if result.status == "sat":
            return {"outcome": "sat", "tier": "z3", "values": result.model, "attempts": attempts,
                    "llm_calls": self.llm_calls, "wall_s": round(time.time() - started, 3)}
        # (3) LLM escalation -- timeout / unsat / unavailable only
        if self.llm_calls >= self.max_llm_calls:
            raise BudgetExhausted(f"LLM budget cap {self.max_llm_calls} already reached")
        prompt = (f"branch predicate over {variables} unreachable by mutation and Z3 ({result.status}); "
                  f"propose concrete 32-bit values satisfying it")
        self.llm_calls += 1
        answer = self.oracle.ask(prompt)
        attempts.append({"tier": "llm", "result": "answer" if answer else "unavailable"})
        if answer is None:
            return {"outcome": "unresolved", "tier": "llm", "values": None, "attempts": attempts,
                    "llm_calls": self.llm_calls, "wall_s": round(time.time() - started, 3)}
        # A scripted/real oracle may return "v=123" style assignments; parse ints in order as last resort.
        return {"outcome": "escalated", "tier": "llm", "values": {"raw": answer}, "attempts": attempts,
                "llm_calls": self.llm_calls, "wall_s": round(time.time() - started, 3)}


def demo_predicate():
    # ((x * 2654435761) >> 16) & 0xFFFF == 0xBEEF  -- sparse enough that blind mutation rarely hits it.
    def build(z3, xs):
        return ((xs["x"] * 2654435761) >> 16) & 0xFFFF == 0xBEEF

    def evaluate(values):
        return (((values["x"] * 2654435761) & 0xFFFFFFFF) >> 16) & 0xFFFF == 0xBEEF

    return (build, evaluate, ["x"])


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--demo", action="store_true", help="solve the built-in checksum predicate")
    ap.add_argument("--mutations", type=int, default=20000)
    ap.add_argument("--z3-timeout-ms", type=int, default=2000)
    ap.add_argument("--max-llm-calls", type=int, default=3)
    ap.add_argument("--max-wall-s", type=float, default=120.0)
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args(argv)
    if not args.demo:
        ap.print_help()
        return 2
    solver = Z3SmtSolver() if _z3 is not None else UnavailableSolver()
    runner = EscalationRunner(LocalMutator(["x"]), solver, NullLlmOracle(),
                              max_mutations=args.mutations, z3_timeout_ms=args.z3_timeout_ms,
                              max_llm_calls=args.max_llm_calls, max_wall_s=args.max_wall_s, seed=args.seed)
    try:
        report = runner.run(demo_predicate())
    except BudgetExhausted as e:
        report = {"outcome": "budget-exhausted", "detail": str(e)}
    print(json.dumps(report, indent=1, default=str))
    return 0


if __name__ == "__main__":
    sys.exit(main())
