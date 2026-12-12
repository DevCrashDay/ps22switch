#!/usr/bin/env python3
"""Full 55-case PS2 HW validation suite on real Switch hardware (Phase 2 M2.6; recreates the Phase 1
ph36 batch driver, which was a temporary file).

Per case: build with D:\\ps2\\atbuild2.sh (atbuild_exact.sh for vu-games-triace, the 54/55
configuration), stage into one reused sdmc folder (at-batch/) with a starred nro so the hbmenu
tile position is deterministic (starred tiles sort first: Tekken 4, Tekken 5, then at-batch),
title-takeover launch only (never Album), wait for --frames completion by polling ps2run.log,
dismiss the post-test error dialog, pull the log and compare TEST BEGIN..END against the
expected file using scripts/autotests.py extract_text normalization (plus a splice-join
fallback for mid-line runtime log interleaving, the Phase 1 artifact class).

Resumable: results land in <out>/<case>/result.json; cases with a result are skipped.
Usage: py -3 scripts/hw_suite.py [--out DIR] [--cases name,name,...] [--from N]
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time
import urllib.request
from ftplib import FTP
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import autotests as atx  # noqa: E402  (extract_text, count_differences, RUNTIME_LINE)

IP = os.environ.get("PS2_SWITCH_IP", "192.168.8.221")
BASH = r"C:\devkitPro\msys2\usr\bin\bash.exe"
STAGE = "switch/ps22switch/at-batch"
LAUNCH = ("disc/TEST.ELF\n--disc\ndisc.iso\n--memcard\nat-test.ps2\n--frames\n900\n"
          "PS2_ALLOW_LOW_RAM=1\nPS2_GS_HW=1\nPS2_PRESENT_LOG=1\n")


def mcp(name, args):
    req = urllib.request.Request(f"http://{IP}:4150/mcp",
        data=json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                         "params": {"name": name, "arguments": args}}).encode(),
        headers={"Content-Type": "application/json"})
    r = json.loads(urllib.request.urlopen(req, timeout=180).read().decode())
    return r["result"]["content"][0]["text"]


def tap(*buttons, hold=150):
    return mcp("tap_buttons", {"buttons": list(buttons), "durationMs": hold})


def taps(seq):
    return mcp("tap_sequence", {"taps": [{"buttons": [b], "durationMs": 150, "delayAfterMs": 350} for b in seq]})


def shot(name):
    data = urllib.request.urlopen(f"http://{IP}:4150/screenshot", timeout=60).read()
    p = Path(r"C:\Users\schim\AppData\Local\Temp\opencode\shots") / f"suite_{name}.jpg"
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)
    return p


def ftp():
    f = FTP()
    f.connect(IP, 5000, timeout=120)
    f.login()
    return f


def push_file(ftp_conn, local, remote):
    import io
    data = Path(local).read_bytes()
    ftp_conn.storbinary("STOR " + remote, io.BytesIO(data))
    return data


def build_case(name):
    category, case = name.rsplit("-", 1)
    script = "atbuild_exact.sh" if name == "vu-games-triace" else "atbuild2.sh"
    out_nro = Path(rf"D:\ps2\builds\at-{category}-{case}.nro") if script == "atbuild2.sh" \
        else Path(rf"D:\ps2\builds\at-exact-{category}-{case}.nro")
    if out_nro.exists():
        return out_nro
    r = subprocess.run([BASH, "-lc", f"bash /d/ps2/{script} {category} {case}"], capture_output=True, text=True)
    if r.returncode != 0 or not out_nro.exists():
        raise RuntimeError(f"build failed for {name}:\n{r.stdout[-1500:]}\n{r.stderr[-1500:]}")
    if "_start=0000000000000000" not in r.stdout:
        raise RuntimeError(f"_start gate failed for {name}:\n{r.stdout[-800:]}")
    return out_nro


def stage_case(name, nro):
    game = ROOT / "games" / f"at-{name}"
    with ftp() as f:
        for d in (f"{STAGE}", f"{STAGE}/disc"):
            try:
                f.mkd(d)
            except Exception:
                pass
        push_file(f, game / "disc/TEST.ELF", f"{STAGE}/disc/TEST.ELF")
        push_file(f, game / "disc.iso", f"{STAGE}/disc.iso")
        push_file(f, nro, f"{STAGE}/at-batch.nro")
        f.storbinary(f"STOR {STAGE}/launch.txt", __import__("io").BytesIO(LAUNCH.encode()))
        f.storbinary(f"STOR {STAGE}/.at-batch.nro.star", __import__("io").BytesIO(b""))
        try:
            f.delete(f"{STAGE}/ps2run.log")
        except Exception:
            pass


def launch_case(tag):
    mcp("hold_buttons", {"buttons": ["R"]}); tap("A"); time.sleep(3)
    mcp("hold_buttons", {"buttons": ["R"]}); tap("A"); time.sleep(4)
    mcp("release_buttons", {"buttons": ["R"]})
    taps(["RIGHT"] * 8); tap("A"); time.sleep(2)
    # at-batch.nro is starred (.at-batch.nro.star) and sorts before the starred Tekken tiles:
    # entering the folder lands the cursor on it (verified 2026-12-12). No RIGHT taps.
    p = shot(f"{tag}_tile")
    tap("A")
    return p


def wait_done(timeout_s=300):
    t0 = time.time()
    while time.time() - t0 < timeout_s:
        time.sleep(10)
        try:
            d = json.loads(mcp("list_directory", {"path": f"/{STAGE}"}))
        except Exception:
            continue
        ent = next((e for e in d["entries"] if e["name"] == "ps2run.log"), None)
        if ent and ent["size"] > 0:
            txt = mcp("read_file", {"path": f"/{STAGE}/ps2run.log", "offset": max(0, ent["size"] - 3000), "length": 3000})
            if "-- TEST END" in txt or "[ee] halted" in txt:
                return True
    return False


def pull_log(local):
    with ftp() as f, open(local, "wb") as fh:
        f.retrbinary(f"RETR {STAGE}/ps2run.log", fh.write)


RUNTIME_SEG = re.compile(r"\[(waits|present|wait-stats|gshw|gputime|queue|vu0|vu1|vu|ee|dma|gif|ipu|audio|sif|thread|gs|vif[01]?)\][^\n]*")


def normalize_splice(lines):
    """Join guest lines that a runtime log line split mid-line (Phase 1 artifact class)."""
    stripped = [RUNTIME_SEG.sub("", l).rstrip() for l in lines]
    return [l for l in stripped if l != ""]


def compare(name, log_path):
    expected_path = ROOT / "isos/autotests" / name / "expected"
    expected = [l.rstrip("\n") for l in open(expected_path, encoding="utf-8", errors="replace")]
    lines = open(log_path, encoding="utf-8", errors="replace").read().splitlines()
    got, ended, _ = atx.extract_text(lines)
    if got is None:
        return "FAIL", "no TEST block"
    exp = atx.strip_blank_tail([l.rstrip("\n") for l in expected
                                 if not atx.RUNTIME_LINE.match(l)])
    if got == exp:
        return "PASS", ""
    if normalize_splice(got) == normalize_splice(exp):
        return "PASS", "splice-normalized"
    diff = atx.first_difference(exp, got)
    return "DIFF", f"first difference at line {diff[0]}: want {diff[1]!r} got {diff[2]!r}" if diff else "diff"


def case_list():
    r = subprocess.run([sys.executable, str(ROOT / "scripts/autotests.py"), "--list"],
                       capture_output=True, text=True, cwd=ROOT)
    names = []
    for line in r.stdout.splitlines():
        parts = line.split()
        if len(parts) >= 2 and "/" not in parts[0]:
            names.append(parts[0])
    return names


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", default=r"C:\Users\schim\AppData\Local\Temp\opencode\hw_suite")
    ap.add_argument("--cases", default=None, help="comma-separated case names (default: all 55)")
    ap.add_argument("--from", type=int, default=0, dest="skip")
    args = ap.parse_args()
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    names = [c for c in (args.cases.split(",") if args.cases else case_list())]
    names = names[args.skip:]
    print(f"{len(names)} cases queued", flush=True)
    for i, name in enumerate(names):
        cdir = out / name
        if (cdir / "result.json").exists():
            print(f"skip {name} (already have result)", flush=True)
            continue
        cdir.mkdir(parents=True, exist_ok=True)
        print(f"[{i + 1}/{len(names)}] {name}", flush=True)
        try:
            nro = build_case(name)
            stage_case(name, nro)
            tile_shot = launch_case(name.replace("/", "_"))
            print(f"  tile shot: {tile_shot}", flush=True)
            done = wait_done()
            if done:
                tap("A")  # dismiss the post-test error dialog (app already exited to it)
            else:
                tap("HOME"); time.sleep(2); tap("X"); time.sleep(1); tap("A")  # force-close a hung run
            time.sleep(2)
            log = cdir / "ps2run.log"
            pull_log(log)
            status, note = compare(name, log)
            if not done and status == "FAIL":
                status, note = "TIMEOUT", "no TEST END within timeout"
        except Exception as e:
            status, note = "ERROR", str(e)[:400]
        (cdir / "result.json").write_text(json.dumps({"case": name, "status": status, "note": note}, indent=1))
        print(f"  -> {status} {note}", flush=True)
    tally = {}
    for name in case_list():
        rj = out / name / "result.json"
        if rj.exists():
            s = json.loads(rj.read_text())["status"]
            tally[s] = tally.get(s, 0) + 1
    print("tally:", tally, flush=True)


if __name__ == "__main__":
    main()
