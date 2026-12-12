#!/usr/bin/env python3
"""Tier-1 static slicing yields (Phase 2 M4.2): real ELFs, clean-room supplement, eerecomp acceptance.

Runs tools/static_cfg_slice.py on Tekken 5 and God of War II, checks the JSON yield, the supplement
format (hex targets + comments only), and that eerecomp accepts the supplement as --entries (function
count grows by the previously-unnamed case targets; instruction count must not drop). Skips cleanly
when the local disc ELFs/manifests are absent (games/ is gitignored local data).
"""
import json
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
GAMES = {
    "Tekken-5": ("games/Tekken-5/disc/SLUS_210.59", "games/Tekken-5/functions.txt"),
    "GodOfWar2": ("games/GodOfWar2/disc/SCES_542.06", "games/GodOfWar2/functions.txt"),
}
present = {n: (ROOT / e).is_file() and (ROOT / f).is_file() for n, (e, f) in GAMES.items()}
if not all(present.values()):
    print(f"static_cfg_slice: local ELFs/manifests absent ({present}), skipping")
    sys.exit(0)

EERECOMP = ROOT / "build/tools/eerecomp.exe"
if not EERECOMP.exists():
    EERECOMP = ROOT / "build/tools/eerecomp"


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    assert r.returncode == 0, (cmd, r.stdout[-1500:], r.stderr[-1500:])
    return r


def eerecomp_counts(elf, functions, entries=None):
    cmd = [str(EERECOMP), str(elf), "--functions", str(functions)]
    if entries:
        cmd += ["--entries", str(entries)]
    out = run(cmd).stdout
    m = re.search(r"code (\d+) instructions .*functions (\d+)", out)
    assert m, out
    return int(m.group(1)), int(m.group(2))


with tempfile.TemporaryDirectory(prefix="ps2-cfgslice-") as temp:
    work = pathlib.Path(temp)
    for name, (elf_rel, fn_rel) in GAMES.items():
        elf, functions = ROOT / elf_rel, ROOT / fn_rel
        supp = work / f"{name}_supp.txt"
        r = run([sys.executable, str(ROOT / "tools/static_cfg_slice.py"), str(elf), str(functions), "--out", str(supp)])
        summary = json.loads(r.stdout)
        assert summary["tables_resolved"] >= 1, summary
        assert summary["unique_targets"] >= 1, summary
        assert summary["targets_outside_all_bodies"] == 0, summary
        assert summary["sites_resolved"] <= summary["indirect_sites_seen"], summary
        text = supp.read_text()
        assert all(32 <= b < 127 or b in (10, 13) for b in supp.read_bytes())
        targets = [l.split()[0] for l in text.splitlines() if l.strip() and not l.startswith("#")]
        assert len(targets) == summary["unique_targets"], (len(targets), summary)
        assert all(re.fullmatch(r"[0-9A-F]{8}", t) for t in targets)
        if EERECOMP.exists():
            base_code, base_fns = eerecomp_counts(elf, functions)
            supp_code, supp_fns = eerecomp_counts(elf, functions, supp)
            assert supp_code >= base_code, (base_code, supp_code)
            assert supp_fns > base_fns, (base_fns, supp_fns)
            print(f"{name}: tables={summary['tables_resolved']} targets={summary['unique_targets']} "
                  f"eerecomp functions {base_fns}->{supp_fns} (+{supp_fns - base_fns}), code {base_code}->{supp_code}")
        else:
            print(f"{name}: tables={summary['tables_resolved']} targets={summary['unique_targets']} (eerecomp not built, skipped)")

print("static_cfg_slice regression passed")
