#!/usr/bin/env python3
"""Hardware-in-the-loop bench helper for ps22switch Switch builds (sys-autopilot).

Subcommands:
  start-check <elf>...        _start ABI gate: aarch64-none-elf-nm must show _start at 0. Exit 1 on any failure.
  gen-check <dir>...          production-complete generated-dir gate (EE units + compiled VU files present)
  parse <log>... [--last N]   [waits] telemetry from a ps2run.log: fps min/avg/median/p95/p99, frame-ms
                              median/p95/p99, window-thread rendering ms. --last N keeps only the last N samples.
  push <local> <remote-dir>   FTP upload to the Switch (port 5000), then SHA-256 verify over the MCP channel
                              unless --no-verify. Remote dir is an sdmc:/ path without the scheme.
  pull <remote> <local>       FTP download from the Switch.
  shot <local.jpg>            screenshot over HTTP (port 4150).

Connection defaults: 192.168.8.221 (FTP 5000, MCP/screenshot 4150); override with PS2_SWITCH_IP.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import urllib.request
from ftplib import FTP
from pathlib import Path

IP = os.environ.get("PS2_SWITCH_IP", "192.168.8.221")
FTP_PORT = int(os.environ.get("PS2_SWITCH_FTP_PORT", "5000"))
MCP_PORT = int(os.environ.get("PS2_SWITCH_MCP_PORT", "4150"))


def find_nm() -> str:
    candidates = [os.environ.get("AARCH64_NM", ""),
                  r"C:\devkitPro\devkitA64\bin\aarch64-none-elf-nm.exe",
                  shutil.which("aarch64-none-elf-nm") or ""]
    for c in candidates:
        if c and (Path(c).is_file() or shutil.which(c)):
            return c
    sys.exit("start-check: aarch64-none-elf-nm not found (set AARCH64_NM)")


def gen_check(gen_dir: Path) -> bool:
    """Production-complete generated-dir gate (Phase 2 M2.6 ABBA protocol): an A/B build whose generated
    folder lacks the compiled VU0/VU1 units silently falls back to JIT/interpreter paths and invalidates
    the comparison (this bit the M1 A/B builds). Requires EE units plus vu1_*.cpp bodies and vu1_table.cpp."""
    units = sorted(gen_dir.glob("*unit_*.cpp"))
    vu = sorted(gen_dir.glob("vu1_*.cpp"))
    table = gen_dir / "vu1_table.cpp"
    ok = bool(units) and bool(vu) and table.exists() and table.stat().st_size > 0
    print(f"{'OK  ' if ok else 'FAIL'} {gen_dir}: {len(units)} EE units, {len(vu)} VU files, "
          f"vu1_table.cpp {'present' if table.exists() else 'MISSING'}")
    return ok


def start_check(elf: Path) -> bool:
    out = subprocess.run([find_nm(), str(elf)], capture_output=True, text=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[-1] == "_start":
            ok = parts[0].lower().strip() == "0000000000000000"
            print(f"{'OK  ' if ok else 'FAIL'} {elf.name}: _start at {parts[0]}")
            return ok
    print(f"FAIL {elf.name}: no _start symbol")
    return False


WAITS = re.compile(r"\[waits\] ([\d.]+) frames/s.*?rendering (\d+) ms")


def pct(sorted_vals, q):
    if not sorted_vals:
        return float("nan")
    i = min(len(sorted_vals) - 1, max(0, int(round(q / 100 * (len(sorted_vals) - 1)))))
    return sorted_vals[i]


def parse_log(path: Path, last: int) -> bool:
    if path.suffix.lower() == ".csv":  # gsreplay frame times: frame,ms
        rows = []
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines()[1:]:
            parts = line.split(",")
            if len(parts) == 2:
                try:
                    rows.append(float(parts[1]))
                except ValueError:
                    pass
        if last and len(rows) > last:
            rows = rows[-last:]
        if not rows:
            print(f"{path.name}: no frame samples")
            return False
        s = sorted(rows)
        print(f"{path.name}: n={len(rows)} frame ms min={s[0]:.2f} avg={statistics.mean(s):.2f}"
              f" med={statistics.median(s):.2f} p95={pct(s, 95):.2f} p99={pct(s, 99):.2f} max={s[-1]:.2f}"
              f" | avg fps={1000.0 / statistics.mean(s):.1f}")
        return True
    text = path.read_text(encoding="utf-8", errors="replace")
    rows = [(float(f), int(r)) for f, r in WAITS.findall(text)]
    if last and len(rows) > last:
        rows = rows[-last:]
    if not rows:
        print(f"{path.name}: no [waits] samples")
        return False
    fps = sorted(f for f, _ in rows)
    frame_ms = sorted(1000.0 / f for f, _ in rows)
    rend = [r for _, r in rows]
    print(f"{path.name}: n={len(rows)}"
          f" fps min={fps[0]:.1f} avg={statistics.mean(fps):.1f} med={statistics.median(fps):.1f}"
          f" p95={pct(fps, 95):.1f} p99={pct(fps, 99):.1f}"
          f" | frame ms med={statistics.median(frame_ms):.2f} p95={pct(frame_ms, 95):.2f} p99={pct(frame_ms, 99):.2f}"
          f" | rendering avg={statistics.mean(rend):.0f} ms/s"
          f" | [gputime] lines={text.count('[gputime]')}, [gshw] lines={text.count('[gshw]')}")
    return True


def mcp_call(name, args):
    req = urllib.request.Request(
        f"http://{IP}:{MCP_PORT}/mcp",
        data=json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                         "params": {"name": name, "arguments": args}}).encode(),
        headers={"Content-Type": "application/json"})
    r = json.loads(urllib.request.urlopen(req, timeout=60).read().decode())
    return r["result"]["content"][0]["text"]


def ftp_connect() -> FTP:
    ftp = FTP()
    ftp.connect(IP, FTP_PORT, timeout=60)
    ftp.login()
    return ftp


def remote_to_ftp(remote: str) -> str:
    return remote[len("sdmc:/"):].lstrip("/") if remote.startswith("sdmc:/") else remote.lstrip("/")


def push(local: Path, remote_dir: str, verify: bool, remote_name: str = "") -> bool:
    import io
    data = local.read_bytes()
    remote = remote_dir.rstrip("/") + "/" + (remote_name or local.name)
    with ftp_connect() as ftp:
        ftp.storbinary("STOR " + remote_to_ftp(remote), io.BytesIO(data))
    print(f"pushed {local.name} ({len(data)} bytes) -> {remote}")
    if not verify:
        return True
    want = hashlib.sha256(data).hexdigest()
    got = json.loads(mcp_call("hash_file", {"path": remote}))["hash"]
    ok = got.lower() == want.lower()
    print(f"{'OK  ' if ok else 'FAIL'} sha256 {local.name}: {got}")
    return ok


def pull(remote: str, local: Path) -> bool:
    local.parent.mkdir(parents=True, exist_ok=True)
    with ftp_connect() as ftp, open(local, "wb") as f:
        ftp.retrbinary("RETR " + remote_to_ftp(remote), f.write)
    print(f"pulled {remote} -> {local} ({local.stat().st_size} bytes)")
    return True


def shot(local: Path) -> bool:
    data = urllib.request.urlopen(f"http://{IP}:{MCP_PORT}/screenshot", timeout=30).read()
    local.parent.mkdir(parents=True, exist_ok=True)
    local.write_bytes(data)
    print(f"screenshot {local} ({len(data)} bytes)")
    return True


def flip(reference: Path, test: Path) -> bool:
    """NVIDIA FLIP mean error (LDR) between two png/bmp/tga images; 0 = identical."""
    try:
        import flip_evaluator as fe
    except ImportError:
        print("FAIL flip: flip-evaluator not installed (pip install flip-evaluator)")
        return False
    err_map, mean, _params = fe.evaluate(str(reference), str(test), "LDR")
    import numpy as np
    e = np.asarray(err_map, dtype=float)
    print(f"FLIP mean={mean:.5f} p95={np.percentile(e, 95):.5f} max={e.max():.5f}  ({reference.name} vs {test.name})")
    return True


def main():
    p = argparse.ArgumentParser(description="ps22switch Switch bench helper (sys-autopilot)")
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("start-check"); s.add_argument("elfs", nargs="+")
    s = sub.add_parser("gen-check"); s.add_argument("dirs", nargs="+")
    s = sub.add_parser("parse"); s.add_argument("logs", nargs="+"); s.add_argument("--last", type=int, default=0)
    s = sub.add_parser("push"); s.add_argument("local"); s.add_argument("remote_dir"); s.add_argument("--name", default=""); s.add_argument("--no-verify", action="store_true")
    s = sub.add_parser("pull"); s.add_argument("remote"); s.add_argument("local")
    s = sub.add_parser("shot"); s.add_argument("local")
    f = sub.add_parser("flip"); f.add_argument("reference"); f.add_argument("test")
    a = p.parse_args()
    ok = True
    if a.cmd == "start-check":
        ok = all(start_check(Path(e)) for e in a.elfs)
    elif a.cmd == "gen-check":
        ok = all(gen_check(Path(d)) for d in a.dirs)
    elif a.cmd == "parse":
        ok = all(parse_log(Path(f), a.last) for f in a.logs)
    elif a.cmd == "push":
        ok = push(Path(a.local), a.remote_dir, not a.no_verify, a.name)
    elif a.cmd == "pull":
        ok = pull(a.remote, Path(a.local))
    elif a.cmd == "shot":
        ok = shot(Path(a.local))
    elif a.cmd == "flip":
        ok = flip(Path(a.reference), Path(a.test))
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
