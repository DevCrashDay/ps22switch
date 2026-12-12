#!/usr/bin/env python3
"""Generate an ld --section-ordering-file that packs hot functions right after .crt0 in .text.

Phase 2 M1.6 (port of D:\\ps2\\make_order.py, proven on the Tekken 5 build). Two ways to count:

  samples:  gen_linker_order.py --out order.ld --min N <log> <nm-dump> [<log> <nm-dump>...]
      Console sampler logs ('[sample] <count> <offset>' lines, PS2_SAMPLE_LINES) attributed
      through an nm dump ('<addr> <type> <name>' lines) of the sampled binary, anchored at its
      crash_marker symbol. Exactly the make_order.py attribution.

  gcda:     gen_linker_order.py --gcda <build-dir> [--gcov <path>] --out order.ld --min N
      Sums execution_count per function from gcov JSON exports of every .gcda in a
      PS2_SWITCH_PGO=GENERATE build dir that still has its sibling .gcno (the object tree).
      Mangled names are used as-is: they are the .text.<name> section names the link sees
      (-ffunction-sections is in the Switch toolchain flags for ps2runtime and ps2game).

Output shape: '.text : { KEEP (*(.crt0)) ... }', hottest first; a clone suffix (.constprop.N)
is matched by including the section pattern with a trailing wildcard. Sample/gcda counts are
only ever as good as the training run -- regenerate per title/scene, and A/B on hardware
(_start gate + gate scene) before keeping an order file.

The crt0 line stays first: libnx's switch.ld puts the entry point there and _start must stay
at 0 (scripts/switch_bench.py start-check).
"""
import argparse
import bisect
import collections
import json
import os
import subprocess
import sys

EXCLUDE = ("memmove", "memcpy", "memset")


def counts_from_samples(pairs):
    cnt = collections.Counter()
    import re
    for log, syms in pairs:
        addrs, names, base = [], [], None
        for line in open(syms, errors="replace"):
            p = line.split()
            if len(p) < 3:
                continue
            if p[1] not in "tTwW":
                if "crash_marker" in p[2] and base is None:
                    base = int(p[0], 16)
                continue
            a = int(p[0], 16)
            if "crash_marker" in p[2] and base is None:
                base = a
            addrs.append(a)
            names.append(p[2])
        if base is None:
            raise SystemExit(f"{syms}: no crash_marker anchor")
        for line in open(log, errors="replace"):
            m = re.match(r"\[sample\] (\d+) (-?\d+)$", line.strip())
            if m:
                i = bisect.bisect_right(addrs, base + int(m.group(2))) - 1
                if i >= 0:
                    cnt[names[i]] += int(m.group(1))
    return cnt


def counts_from_gcda(build_dir, gcov):
    cnt = collections.Counter()
    found = 0
    for root, _dirs, files in os.walk(build_dir):
        for fn in files:
            if not fn.endswith(".gcda"):
                continue
            gcda = os.path.join(root, fn)
            if not os.path.exists(gcda[:-5] + ".gcno"):
                continue
            out = subprocess.run([gcov, "--json-format", "--stdout", gcda],
                                 capture_output=True, text=True, cwd=root)
            if out.returncode or not out.stdout.strip():
                print(f"warning: gcov failed for {gcda}: {out.stderr.strip()[:200]}", file=sys.stderr)
                continue
            found += 1
            doc = json.loads(out.stdout)
            for f in doc.get("files", []):
                for fn2 in f.get("functions", []):
                    cnt[fn2["name"]] += int(fn2.get("execution_count", 0))
    if not found:
        raise SystemExit(f"{build_dir}: no .gcda with a sibling .gcno (needs the GENERATE build's object tree)")
    return cnt


def write_order(path, cnt, minimum):
    names = [k for k, v in cnt.most_common()
             if v >= minimum and not k.startswith("$") and k not in EXCLUDE]
    with open(path, "w", newline="\n") as f:
        f.write(".text : {\n  KEEP (*(.crt0))\n")
        for n in names:
            f.write(f"  *(.text.hot.{n} .text.{n} .text.{n}.*)\n")
        f.write("}\n")
    total = sum(cnt.values())
    kept = sum(cnt[n] for n in names)
    print(f"{len(names)} functions, {kept} of {total} counts -> {path}")
    return names


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", required=True)
    ap.add_argument("--min", type=int, default=50, help="minimum count to keep a function")
    ap.add_argument("--samples", nargs="+", metavar="LOG_NM_PAIRS",
                    help="pairs of <sampler log> <nm dump>")
    ap.add_argument("--gcda", metavar="BUILD_DIR", help="GENERATE build dir with .gcda/.gcno object tree")
    ap.add_argument("--gcov", default=None, help="gcov binary (default: aarch64-none-elf-gcov from devkitPro, else gcov)")
    args = ap.parse_args()
    if bool(args.samples) == bool(args.gcda):
        ap.error("give exactly one of --samples or --gcda")
    if args.samples:
        if len(args.samples) % 2:
            ap.error("--samples needs <log> <nm-dump> pairs")
        cnt = counts_from_samples(list(zip(args.samples[0::2], args.samples[1::2])))
    else:
        gcov = args.gcov or (r"C:\devkitPro\devkitA64\bin\aarch64-none-elf-gcov.exe"
                             if os.path.exists(r"C:\devkitPro\devkitA64\bin\aarch64-none-elf-gcov.exe") else "gcov")
        cnt = counts_from_gcda(args.gcda, gcov)
    write_order(args.out, cnt, args.min)
    return 0


if __name__ == "__main__":
    sys.exit(main())
