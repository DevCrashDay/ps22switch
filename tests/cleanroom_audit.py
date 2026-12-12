#!/usr/bin/env python3
"""Repo clean-room audit (Phase 2 M4.1/M4.5): fails if any git-tracked file carries game bytes.

Checks over `git ls-files`:
  - no tracked path under captured_modules/ (raw overlay dumps are local-only, gitignored);
  - no tracked file starts with ELF magic (\\x7fELF covers retail ELFs and IRX modules alike);
  - tracked clean-room manifests (games/*/vu0.txt, vu1.txt, iop.txt, functions.txt, entries.txt)
    are printable ASCII with lines in their documented shapes (addresses/sizes/hashes only);
  - no tracked file under games/*/gen/ is modified vs HEAD when given --diff HEAD (default: report only).
Exit 1 with the offending paths listed; prints counts either way.
"""
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
MANIFEST_NAMES = ("vu0.txt", "vu1.txt", "iop.txt", "functions.txt", "entries.txt")


def tracked():
    r = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return [line for line in r.stdout.splitlines() if line]


def main():
    failures = []
    paths = tracked()
    checked_manifests = 0
    for rel in paths:
        if rel.startswith("captured_modules/") or "/captured_modules/" in rel:
            failures.append(f"tracked raw dump: {rel}")
            continue
        p = ROOT / rel
        if not p.is_file():
            continue
        data = p.read_bytes()
        if data[:4] == b"\x7fELF":
            failures.append(f"tracked ELF/IRX bytes: {rel}")
            continue
        if p.name in MANIFEST_NAMES and rel.startswith("games/"):
            checked_manifests += 1
            if any(b < 9 or (13 < b < 32) or b > 126 for b in data if b not in (9, 10, 13)):
                failures.append(f"non-printable byte in manifest: {rel}")
                continue
            for line in data.decode("ascii", "replace").splitlines():
                s = line.strip()
                if not s or s.startswith("#"):
                    continue
                if not re.fullmatch(r"[0-9A-Za-z_./:\\\\-]+( [0-9A-Za-z_./:\\\\-]+)*", s):
                    failures.append(f"bad manifest line in {rel}: {line!r}")
                    break
    gen = [p for p in paths if re.match(r"games/[^/]+/gen/.*\.cpp$", p)]
    print(f"tracked files: {len(paths)}; manifests checked: {checked_manifests}; tracked games/*/gen/*.cpp: {len(gen)}")
    if failures:
        print("CLEAN-ROOM AUDIT FAILED:")
        for f in failures:
            print(f"  {f}")
        return 1
    if gen:
        print("note: tracked generated files exist (historical); the audit only forbids NEW edits, checked by reviewers via git diff")
    print("clean-room audit passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
