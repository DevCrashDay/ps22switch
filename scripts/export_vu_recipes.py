#!/usr/bin/env python3
"""Export a clean-room VU recording recipe manifest (vu0.txt / vu1.txt) from recorded microprograms.

Phase 2 M2.1: the runtime records VU programs during explore runs (PS2_VU_RECORD / PS2_VU0_RECORD in
runtime/src/vu_micro.cpp) as full VU-memory snapshots named '<key16>_<entry4>.bin' (16384 bytes for VU1,
4096 for VU0; the key is the address-independent program hash the runtime and vurecomp agree on). This
script turns a recordings folder into a manifest of provenance only:

    # header lines
    <key hex> <entryPC hex> <sha256 hex of the recording> <size hex> <source token>

Addresses, sizes and hashes only -- never microcode bytes -- so the manifest is safe to commit and to
diff. vurecomp still consumes the .bin recordings themselves; the recipe is the auditable record of
which programs (which entry, which exact bytes by hash, recorded from which run) a build compiled.
Verify a recordings folder against its recipe with --verify (recomputes hashes; exit 1 on mismatch).

Usage:
  export_vu_recipes.py <recordings-dir> <out.txt> [--unit 1|0] [--source TOKEN]
  export_vu_recipes.py --verify <recordings-dir> <recipe.txt>
"""
import argparse
import hashlib
import os
import re
import sys

NAME_RE = re.compile(r"^([0-9A-Fa-f]{16})_([0-9A-Fa-f]{4})\.bin$")
SIZES = {1: 16384, 0: 4096}


def scan(recordings, unit):
    """Yield (key, entry, sha256, size) per valid recording; warn and skip anything else."""
    want = SIZES[unit]
    rows = []
    for fn in sorted(os.listdir(recordings)):
        m = NAME_RE.match(fn)
        if not m:
            if fn.endswith(".bin"):
                print(f"warning: skipping {fn}: not a '<key16>_<entry4>.bin' recording name", file=sys.stderr)
            continue
        key, entry = int(m.group(1), 16), int(m.group(2), 16)
        path = os.path.join(recordings, fn)
        size = os.path.getsize(path)
        if size != want or entry >= want or entry & 7:
            print(f"warning: skipping {fn}: size {size} / entry {entry:#x} does not fit a VU{unit} recording", file=sys.stderr)
            continue
        digest = hashlib.sha256(open(path, "rb").read()).hexdigest()
        rows.append((key, entry, digest, size))
    rows.sort()
    return rows


def sanitize_source(token):
    return re.sub(r"[^A-Za-z0-9._-]", "-", token) or "recordings"


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("recordings")
    ap.add_argument("out", nargs="?", help="recipe file to write (required unless --verify)")
    ap.add_argument("--unit", type=int, choices=(0, 1), default=1)
    ap.add_argument("--source", default="recordings", help="provenance token written per line (e.g. the game slug)")
    ap.add_argument("--verify", action="store_true", help="check recordings against the recipe named by <out>")
    args = ap.parse_args()
    if not args.verify and not args.out:
        ap.error("<out.txt> is required unless --verify")
    rows = scan(args.recordings, args.unit)
    if args.verify:
        want = {}
        for line in open(args.out):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            key_s, entry_s, sha, size_s, *_ = line.split()
            want[(int(key_s, 16), int(entry_s, 16))] = sha
        got = {(k, e): sha for k, e, sha, _s in rows}
        bad = [k for k in sorted(set(want) | set(got)) if want.get(k) != got.get(k)]
        for k in bad:
            print(f"mismatch {k[0]:016x} entry {k[1]:04x}: recipe={want.get(k)} recordings={got.get(k)}", file=sys.stderr)
        print(f"{len(want)} recipe entries, {len(got)} recordings, {len(bad)} mismatches")
        return 1 if bad else 0
    source = sanitize_source(args.source)
    with open(args.out, "w", newline="\n") as f:
        f.write(f"# vu{args.unit}.txt -- clean-room VU{args.unit} recording recipes (Phase 2 M2.1)\n")
        f.write("# format: <program key hex> <entryPC hex> <sha256 of recording> <size hex> <source>\n")
        f.write("# addresses, sizes and hashes only -- never microcode bytes.\n")
        f.write(f"# recordings: {os.path.basename(os.path.normpath(args.recordings))}/ "
                f"({'PS2_VU_RECORD' if args.unit else 'PS2_VU0_RECORD'}), snapshot size {SIZES[args.unit]}\n")
        for key, entry, digest, size in rows:
            f.write(f"{key:016x} {entry:08x} {digest} {size:08x} {source}\n")
    print(f"{len(rows)} VU{args.unit} recipes -> {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
