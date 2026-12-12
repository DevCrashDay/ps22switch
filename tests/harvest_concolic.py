#!/usr/bin/env python3
"""Tier-2/3 tool unit tests (Phase 2 M4.3/M4.4): deterministic local defaults, escalation order,
budget cap, and real-Z3 solve/unsat. No PC run here (the harvesting gains run is separate evidence).

Checked:
  - BlindReflexPolicy reproduces port.sh's baseline presses for segment 0;
  - PaletteReflexPolicy is deterministic and plateaus skip palettes;
  - FrontierPlanner expands the least-expanded node first;
  - NitroGenReflexPolicy without weights refuses honestly;
  - escalation: mutation hit -> Z3/LLM never consulted; mutation miss + Z3 sat -> model, no LLM;
    Z3 unsat -> exactly one LLM escalation; budget cap halts cleanly with BudgetExhausted;
  - real Z3 (when installed): checksum predicate sat with a verifying model; contradiction unsat.
"""
import importlib.util
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import harvest_traces as H  # noqa: E402
import concolic_fuzz as C  # noqa: E402


def load(name):
    return H if name == "h" else C


# Blind baseline == port.sh: start@300, cross every 300 frames.
blind = H.BlindReflexPolicy()
got = blind.act(0, 0)
assert got[0] == (300, "start"), got
assert [f for f, s in got[1:]] == [300], got  # segment window is 600 frames in the local policy
p = H.PaletteReflexPolicy()
first = p.act(0, 5)
second = p.act(1, 0)  # plateau: palette advances
assert first != second, (first, second)
# determinism: same sequence from a fresh policy
p2 = H.PaletteReflexPolicy()
assert p2.act(0, 5) == first and p2.act(1, 0) == second
print("reflex policies passed")

try:
    H.NitroGenReflexPolicy()
    raise AssertionError("weights-less NitroGen must refuse")
except H.OracleUnavailable:
    pass
nul = H.NullLlmOracle()
assert nul.ask("anything") is None
print("pluggable-oracle defaults passed")

planner = H.FrontierPlanner()
n0 = H.TreeNode("s0", 0, 10)
n1 = H.TreeNode("s1", 1, 20)
planner.record(n0)
planner.record(n1)
assert planner.choose() is n0
planner.expand(n0)
assert planner.choose() is n1  # least-expanded wins
print("frontier planner passed")


class CountingSolver(C.SmtSolver):
    def __init__(self, result):
        self.result = result
        self.calls = 0

    def solve(self, predicate, timeout_ms):
        self.calls += 1
        return self.result


def pred_trivial():
    return (lambda z3, xs: xs["x"] == 7, lambda v: v["x"] == 7, ["x"])


def pred_never():
    return (lambda z3, xs: xs["x"] == xs["x"] + 1, lambda v: False, ["x"])


# 1) mutation hit: Z3 and LLM untouched. Force hit by seeding: LocalMutator.seeds uses rng; instead
#    use a mutator whose first seed satisfies the predicate.
class HitMutator(C.LocalMutator):
    def seeds(self, rng):
        return {"x": 7}


oracle = C.ScriptedLlmOracle({"branch": "x=7"})
solver = CountingSolver(C.SolveResult("unsat"))
runner = C.EscalationRunner(HitMutator(["x"]), solver, oracle, max_mutations=10)
out = runner.run(pred_trivial())
assert out["tier"] == "mutation" and out["values"] == {"x": 7}, out
assert solver.calls == 0 and oracle.calls == 0, (solver.calls, oracle.calls)
print("escalation order (mutation first) passed")

# 2) mutation miss + Z3 sat: model returned, LLM untouched.
solver = CountingSolver(C.SolveResult("sat", {"x": 7}))
oracle = C.ScriptedLlmOracle()
runner = C.EscalationRunner(C.LocalMutator(["x"]), solver, oracle, max_mutations=3, seed=3)
out = runner.run(pred_never())  # evaluate() always False: mutation exhausts, stub solver answers sat
assert out["tier"] == "z3" and out["values"] == {"x": 7} and oracle.calls == 0, out
print("escalation order (Z3 second) passed")

# 3) Z3 unsat -> exactly one LLM escalation; cap=0 halts cleanly before consulting the oracle.
solver = CountingSolver(C.SolveResult("unsat"))
oracle = C.ScriptedLlmOracle({"branch predicate": "x=7"})
runner = C.EscalationRunner(C.LocalMutator(["x"]), solver, oracle, max_mutations=2, seed=3)
out = runner.run(pred_never())
assert out["tier"] == "llm" and oracle.calls == 1, out
solver2 = CountingSolver(C.SolveResult("timeout"))
oracle2 = C.ScriptedLlmOracle({"branch predicate": "x=1"})
runner2 = C.EscalationRunner(C.LocalMutator(["x"]), solver2, oracle2, max_mutations=2, max_llm_calls=0, seed=3)
try:
    runner2.run(pred_never())
    raise AssertionError("budget cap must halt")
except C.BudgetExhausted:
    pass
assert oracle2.calls == 0
print("escalation order + budget cap passed")

# 4) real Z3 when available.
if C._z3 is not None:
    solver = C.Z3SmtSolver()
    res = solver.solve(C.demo_predicate(), 5000)
    assert res.status == "sat", res
    assert C.demo_predicate()[1](res.model), res
    contra = (lambda z3, xs: (xs["x"] == 1) & (xs["x"] == 2), lambda v: False, ["x"])
    assert solver.solve(contra, 5000).status == "unsat"
    print(f"real Z3 passed (demo model x={res.model['x']:#x} verifies)")
else:
    print("z3-solver not installed: real-Z3 checks skipped (stub paths above still ran)")

print("harvest/concolic unit tests passed")
