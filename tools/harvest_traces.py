#!/usr/bin/env python3
"""Tier-2 autonomous trace harvesting (Phase 2 M4.3): System-1 reflex policies + System-2 planner
over the PC build's coverage stream (Phase 2 M4.1), replacing port.sh's blind Start/Cross mashing.

Interfaces are pluggable by design (NitroGen / VLM planners slot in without touching the runner):
  ReflexPolicy      act(segment_index, last_novel_delta) -> [(frame, "start+cross"), ...] press specs
  PlannerOracle     choose(node) / record(child) over the checkpoint tree
  LlmEscalationOracle ask(prompt) -> str | None   (concolic_fuzz.py owns the escalation ladder)

Local deterministic defaults (no weights, no API keys anywhere):
  BlindReflexPolicy    exactly port.sh's explore baseline (start@300, cross every 300 frames)
  PaletteReflexPolicy  per-segment deterministic menu-navigation palettes
  FrontierPlanner      checkpoint tree over --save-state/--load-state segment runs; expands the
                       least-expanded node first (coverage-frontier F5/F8-style exploration)
  NullLlmOracle        always unavailable (the honest default flavour of an unconfigured LLM)

Each segment is one ps2run invocation with PS2_COVERAGE_STREAM=<file> (+ optional
PS2_CAPTURE_MODULES). Novelty is read back from the stream: ee_novel is the distinct EE entry-pc
count, the same number for blind and frontier runs, so gains are directly comparable.

Usage:
  python tools/harvest_traces.py --game Tekken-5 --mode blind|frontier [--frames 3600] [--segment-frames 600]
      [--segments 6] [--ps2run build/native-Tekken-5/ps2run.exe] [--out report.json] [--workdir DIR]
"""
import argparse
import json
import os
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[1]


class OracleUnavailable(RuntimeError):
    pass


# ------------------------------------------------------------------ System-1: reflex policies
class ReflexPolicy:
    def act(self, segment_index, last_novel_delta):
        raise NotImplementedError


class BlindReflexPolicy(ReflexPolicy):
    """port.sh's explore baseline, byte-for-byte in spirit: Start once, Cross every 300 frames."""

    def act(self, segment_index, last_novel_delta):
        presses = []
        base = segment_index * 600
        if segment_index == 0:
            presses.append((300, "start"))
        f = 300
        while f < 600:
            presses.append((base + f, "cross"))
            f += 300
        return presses


PALETTES = [
    [(60, "start"), (180, "cross"), (360, "cross")],
    [(60, "start"), (180, "down"), (300, "cross"), (480, "cross")],
    [(60, "start"), (180, "down"), (240, "down"), (300, "down"), (420, "cross")],
    [(60, "start"), (180, "up"), (300, "cross")],
    [(60, "start"), (180, "right"), (300, "cross"), (480, "cross")],
    [(120, "cross"), (300, "cross"), (480, "circle")],
    [(60, "start"), (180, "left"), (300, "cross")],
    [(60, "start"), (180, "down"), (240, "cross"), (360, "square"), (480, "cross")],
    [(60, "start"), (180, "r1"), (300, "cross")],
    [(60, "start"), (180, "l1"), (300, "cross"), (480, "triangle")],
]


class PaletteReflexPolicy(ReflexPolicy):
    """Deterministic System-1 default: walk the palette; if the last segment gained nothing, skip ahead."""

    def __init__(self):
        self.cursor = 0

    def act(self, segment_index, last_novel_delta):
        # Segment-relative offsets; the driver adds the branch's absolute frame base (a loaded
        # state's frame counter continues from where the parent segment saved it).
        if last_novel_delta == 0 and segment_index > 0:
            self.cursor += 1  # plateaued: try a different menu path next segment
        palette = PALETTES[self.cursor % len(PALETTES)]
        self.cursor += 1
        return list(palette)


class NitroGenReflexPolicy(ReflexPolicy):
    """Adapter seam for a learned vision-action model. Without real weights this refuses honestly
    instead of pretending to play; provide weights_path + a frame source to wire the real model."""

    def __init__(self, weights_path=None):
        if not weights_path or not pathlib.Path(weights_path).is_file():
            raise OracleUnavailable(
                "NitroGenReflexPolicy: no weights file (pass weights_path to a real checkpoint); "
                "use PaletteReflexPolicy for offline harvesting")
        self.weights_path = weights_path

    def act(self, segment_index, last_novel_delta):
        raise OracleUnavailable("NitroGenReflexPolicy: frame-source wiring not implemented in the local build")


# ------------------------------------------------------------------ System-2: planner oracles
class PlannerOracle:
    def choose(self):
        raise NotImplementedError

    def record(self, node):
        raise NotImplementedError


class NullPlannerOracle(PlannerOracle):
    def choose(self):
        return None

    def record(self, node):
        pass


class TreeNode:
    _next = 0

    def __init__(self, state_path, palette_index, ee_novel, frame_base=0):
        self.id = TreeNode._next
        TreeNode._next += 1
        self.state_path = state_path
        self.palette_index = palette_index
        self.ee_novel = ee_novel
        self.frame_base = frame_base  # guest frame the saved state sits at (absolute timeline)
        self.children = 0


class FrontierPlanner(PlannerOracle):
    """Coverage-frontier checkpoint tree: expand the least-expanded node; a child that gains no
    novelty still costs its parent one expansion, so the frontier walks breadth-first into new
    regions (menus, mode selects, alternate stages) instead of polishing one dead branch."""

    def __init__(self):
        self.nodes = []

    def record(self, node):
        self.nodes.append(node)

    def choose(self):
        if not self.nodes:
            return None
        return min(self.nodes, key=lambda n: (n.children, n.id))

    def expand(self, node):
        node.children += 1


class LlmEscalationOracle:
    def ask(self, prompt):
        raise NotImplementedError


class NullLlmOracle(LlmEscalationOracle):
    def ask(self, prompt):
        return None  # unconfigured by default: callers treat None as "no escalation available"


# ------------------------------------------------------------------ PC runner over the coverage stream
class PcRunner:
    def __init__(self, ps2run, elf, iso, workdir):
        self.ps2run = str(ps2run)
        self.elf = str(elf)
        self.iso = str(iso)
        self.workdir = pathlib.Path(workdir)
        self.workdir.mkdir(parents=True, exist_ok=True)
        self.memcard = self.workdir / "mc.ps2"

    def run_segment(self, tag, frames, presses, load_state=None, save_state_at=None, start_frame=0):
        cov = self.workdir / f"cov_{tag}.txt"
        cov.unlink(missing_ok=True)
        cmd = [self.ps2run, self.elf, "--disc", self.iso,
               "--misses", str(self.workdir / f"misses_{tag}.txt"),
               "--memcard", str(self.memcard), "--frames", str(frames)]
        for frame, spec in presses:
            cmd += ["--press", f"{frame}:{spec}"]
        state_path = None
        if load_state:
            cmd += ["--load-state", str(load_state)]
        if save_state_at:
            state_path = self.workdir / f"state_{tag}.state"
            cmd += ["--save-state", f"{save_state_at}:{state_path}"]
        env = dict(os.environ)
        env["PS2_COVERAGE_STREAM"] = str(cov)
        started = time.time()
        r = subprocess.run(cmd, capture_output=True, text=True, env=env, cwd=self.workdir)
        wall = time.time() - started
        novel = read_coverage(cov)
        return {
            "tag": tag, "frames": frames - start_frame, "wall_s": round(wall, 1), "rc": r.returncode,
            "ee_novel": novel["ee_novel"], "misses": novel["misses"], "vu_new": novel["vu_new"],
            "state": str(state_path) if state_path and state_path.is_file() else None,
            "log_tail": (r.stdout + r.stderr)[-400:],
        }


def read_coverage(path):
    out = {"ee_novel": 0, "misses": 0, "vu_new": 0}
    if not pathlib.Path(path).is_file():
        return out
    total_vu = 0
    for line in pathlib.Path(path).read_text(errors="replace").splitlines():
        fields = dict(part.split("=", 1) for part in line.split(",")[1:] if "=" in part)
        if "ee_novel" in fields:
            out["ee_novel"] = int(fields["ee_novel"])
        if "misses" in fields:
            out["misses"] = int(fields["misses"])
        if "vu_new" in fields:
            total_vu += int(fields["vu_new"])
    out["vu_new"] = total_vu
    return out


# ------------------------------------------------------------------ exploration drivers
def explore_blind(runner, frames):
    seg = frames
    presses = [(300, "start")] + [(f, "cross") for f in range(300, frames, 300)]
    return [runner.run_segment("blind0", seg, presses)]


def explore_blind_segmented(runner, segment_frames, segments):
    """The frontier comparison shape: fresh-boot segments of the same length, blind presses."""
    out = []
    for i in range(segments):
        presses = [(60, "start")] + [(f, "cross") for f in range(180, segment_frames, 300)]
        out.append(runner.run_segment(f"blindseg{i}", segment_frames, presses))
    return out


def explore_frontier(runner, segment_frames, segments):
    planner = FrontierPlanner()
    policy = PaletteReflexPolicy()
    results = []
    # Root segment: fresh boot, save at the end for branching. Frame counters are absolute:
    # --frames/--save-state/--press all speak in the loaded state's timeline.
    presses = policy.act(0, 1)
    first = runner.run_segment("seg0", segment_frames, presses, save_state_at=segment_frames - 1)
    results.append(first)
    root = TreeNode(first["state"], 0, first["ee_novel"], frame_base=segment_frames - 1)
    planner.record(root)
    last_delta = first["ee_novel"]
    for i in range(1, segments):
        node = planner.choose()
        if node is None or not node.state_path:
            break
        planner.expand(node)
        end_frame = node.frame_base + segment_frames
        child_presses = [(node.frame_base + f, spec) for f, spec in policy.act(i, last_delta)]
        child = runner.run_segment(f"seg{i}", end_frame, child_presses,
                                   load_state=node.state_path, save_state_at=end_frame - 1, start_frame=node.frame_base)
        results.append(child)
        last_delta = child["ee_novel"]  # process-local novelty of this segment (see report caveat)
        planner.record(TreeNode(child["state"], node.palette_index + 1, child["ee_novel"], frame_base=end_frame - 1))
    return results


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--game", default="Tekken-5")
    ap.add_argument("--mode", choices=["blind", "blind-segmented", "frontier"], default="blind")
    ap.add_argument("--frames", type=int, default=3600)
    ap.add_argument("--segment-frames", type=int, default=600)
    ap.add_argument("--segments", type=int, default=6)
    ap.add_argument("--ps2run", default="build/native-Tekken-5/ps2run.exe")
    ap.add_argument("--workdir", default="harvest-work")
    ap.add_argument("--out", default=None)
    args = ap.parse_args(argv)
    game = ROOT / "games" / args.game
    elfs = [p for p in (game / "disc").iterdir() if p.is_file() and p.name not in ("SYSTEM.CNF",)] if (game / "disc").is_dir() else []
    isos = list(game.glob("*.iso"))
    if not elfs or not isos:
        print(f"harvest: game data for {args.game} not present locally (elf={elfs}, iso={isos})", file=sys.stderr)
        return 2
    runner = PcRunner(ROOT / args.ps2run if not pathlib.Path(args.ps2run).is_absolute() else args.ps2run,
                      elfs[0], isos[0], pathlib.Path(args.workdir) if pathlib.Path(args.workdir).is_absolute() else ROOT / args.workdir)
    if args.mode == "blind":
        segments = explore_blind(runner, args.frames)
    elif args.mode == "blind-segmented":
        segments = explore_blind_segmented(runner, args.segment_frames, args.segments)
    else:
        segments = explore_frontier(runner, args.segment_frames, args.segments)
    final_novel = max((s["ee_novel"] for s in segments), default=0)
    report = {
        "game": args.game, "mode": args.mode,
        "segments_run": len(segments),
        "frames_total": sum(s["frames"] for s in segments),
        "wall_s": round(sum(s["wall_s"] for s in segments), 1),
        "ee_novel_final": final_novel,
        "misses_final": max((s["misses"] for s in segments), default=0),
        "vu_new_total": sum(s["vu_new"] for s in segments),
        "segment_novelty": [s["ee_novel"] for s in segments],
        # Novelty is process-local per segment run; the sum counts entries visited per segment
        # (overlaps counted again), so compare it against a blind run segmented the same way.
        "segment_entry_visits_sum": sum(s["ee_novel"] for s in segments),
    }
    print(json.dumps(report, indent=1))
    if args.out:
        pathlib.Path(args.out).write_text(json.dumps(report, indent=1), newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
