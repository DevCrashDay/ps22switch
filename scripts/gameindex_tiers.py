#!/usr/bin/env python3
"""Parse PCSX2's GameIndex.yaml into per-title FP tier assignments (Phase 2 M2.5).

Stdlib-only subset parser for the fields we consume: clampModes (eeClampMode, vuClampMode,
vu0ClampMode, vu1ClampMode), roundModes (eeRoundMode, vuRoundMode), gameFixes (VuAddSubHack,
FpuMulHack among others). Other keys are ignored.

Clamp semantics (PCSX2 Docs/GameIndex.md, verified 2026-12-12):
  eeClampMode: 0 = off, 1 = normal (results), 2 = extra+preserve-sign (results+operands), 3 = full
  vuClampMode: 0 = off, 1 = normal (results), 2 = extra (results+operands), 3 = extra+preserve-sign
  roundModes:  0 = nearest, 1 = -inf, 2 = +inf, 3 = chop (the common default)

Tier mapping onto this project's FP paths (see PS2_PROJECT_STATE.md, M2.5):
  EE tier1 = fast host float with settle clamping (fp::ee::*_fast: operands and results cut to the
    largest finite, overflow flags) -- the closest available rung for every explicit clamp mode;
    a pure Tier0 (raw host bits, no settle) is not offered because Inf/NaN bit patterns would leak
    into guest-visible registers the console model keeps finite.
  EE tier2 = the exact integer model (fp::ee default), used when the entry sets no clamp mode.
  VU tier0 = PS2_FAST_VU_FLOAT build (no clamps), VU tier1 = the default clamped compiled VU.
  Round modes other than chop are reported ({ee,vu}Round) but not implemented: the exact models
  are chop-only, so a non-chop entry is a known divergence to revisit, recorded in the output.

Usage:
  gameindex_tiers.py <GameIndex.yaml> <serial> [<serial>...]   (serials with or without the dot)
  gameindex_tiers.py <GameIndex.yaml> --dump                   (every entry that sets clamp/round/hacks)
  gameindex_tiers.py <GameIndex.yaml> --manifest <out.txt>     (same lines as --dump, to a file)
"""
import argparse
import re
import sys

SERIAL_RE = re.compile(r"^([A-Za-z0-9]+-[0-9]+):\s*(?:#.*)?$")
KEY_RE = re.compile(r"^(\s*)([A-Za-z0-9_]+):\s*([^#]*?)\s*(?:#.*)?$")
FIX_RE = re.compile(r"^\s*-\s*([A-Za-z0-9_]+)\s*$")


def normalize(serial):
    return serial.strip().upper().replace(".", "")


def parse(path):
    entries = {}
    current = None
    section = None
    for line in open(path, encoding="utf-8", errors="replace"):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        m = SERIAL_RE.match(line)
        if m:
            current = normalize(m.group(1))
            entries[current] = {}
            section = None
            continue
        if current is None:
            continue
        indent = len(line) - len(line.lstrip())
        if indent == 2:
            km = KEY_RE.match(line)
            if km:
                section = km.group(2) if km.group(3) == "" else None
            else:
                section = None
            continue
        if indent == 4:
            fm = FIX_RE.match(line)
            if fm and section == "gameFixes":
                entries[current].setdefault("gameFixes", []).append(fm.group(1))
                continue
            km = KEY_RE.match(line)
            if km and section in ("clampModes", "roundModes"):
                try:
                    entries[current][km.group(2)] = int(km.group(3))
                except ValueError:
                    pass
            continue
    return entries


def tiers_for(entry):
    if entry is None:
        return {"ee": 2, "vu": 1, "eeRound": "-", "vuRound": "-", "hacks": "-"}
    ee_clamp = entry.get("eeClampMode")
    ee_tier = 2 if ee_clamp is None else 1  # any explicit EE clamp mode: fast settle path (see module doc)
    vu_clamp = entry.get("vu1ClampMode", entry.get("vuClampMode"))
    vu_tier = 0 if vu_clamp == 0 else 1
    hacks = entry.get("gameFixes", [])
    return {
        "ee": ee_tier,
        "vu": vu_tier,
        "eeRound": entry.get("eeRoundMode", "-"),
        "vuRound": entry.get("vuRoundMode", "-"),
        "hacks": ",".join(hacks) if hacks else "-",
    }


def format_line(serial, entry):
    t = tiers_for(entry)
    return f"{serial} ee={t['ee']} vu={t['vu']} eeRound={t['eeRound']} vuRound={t['vuRound']} hacks={t['hacks']}"


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("gameindex")
    ap.add_argument("serials", nargs="*")
    ap.add_argument("--dump", action="store_true", help="print every entry that sets clamp/round/hacks")
    ap.add_argument("--manifest", metavar="OUT", help="write the --dump lines to OUT")
    args = ap.parse_args()
    entries = parse(args.gameindex)
    lines = []
    if args.dump or args.manifest:
        for serial in sorted(entries):
            e = entries[serial]
            if any(k in e for k in ("eeClampMode", "vuClampMode", "vu0ClampMode", "vu1ClampMode",
                                    "eeRoundMode", "vuRoundMode", "gameFixes")):
                lines.append(format_line(serial, e))
    else:
        if not args.serials:
            ap.error("give serials, --dump, or --manifest")
        for s in args.serials:
            n = normalize(s)
            lines.append(format_line(n, entries.get(n)))
    text = "\n".join(lines) + ("\n" if lines else "")
    if args.manifest:
        open(args.manifest, "w", newline="\n").write(text)
        print(f"{len(lines)} entries -> {args.manifest}")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
