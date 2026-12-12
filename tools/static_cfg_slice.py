#!/usr/bin/env python3
"""Tier-1 static CFG jump-table slicing (Phase 2 M4.2; the M1.1 indirect jump-table work deferred here).

Resolves GCC 2.x R5900 switch jump tables and simple vtable-style indirect calls *before* execution by
forward abstract interpretation over each Ghidra function in the clean-room manifest: registers carry
Const addresses folded from lui/ori/addiu pairs and pointer loads, a scaled-index value, or an
indexed-table value (&table[idx]); at a jr/jalr whose register holds an indexed-table value the table
entries are read from the ELF's own segments and validated as executable addresses. angr CFGFast is
deliberately not used: its VEX lifter has no Sony R5900 128-bit MMI/VU semantics and aborts or
mis-decodes blocks containing them, so slicing runs on plain MIPS words decoded here, cross-checked
against Ghidra's own site dump (tools/ghidra/DumpCFG.java) when provided.

Usage:
  python tools/static_cfg_slice.py <elf> <functions.txt> [--out supplement.txt] [--ghidra-dump dump.txt]
Output supplement (clean-room): one target address per line (eerecomp --entries compatible), with
'# site=........ table=........' provenance comments. The ELF is read locally only; nothing but
addresses leaves this tool.
"""
import argparse
import json
import pathlib
import struct
import sys

U = ("u",)


def const(v):
    return ("c", v & 0xFFFFFFFF)


def sext16(v):
    return v - 0x10000 if v & 0x8000 else v


class Elf:
    def __init__(self, path):
        self.data = pathlib.Path(path).read_bytes()
        d = self.data
        if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
            raise ValueError(f"{path}: not a 32-bit little-endian ELF")
        phoff = struct.unpack_from("<I", d, 28)[0]
        phentsize, phnum = struct.unpack_from("<HH", d, 42)
        self.segs = []  # (vaddr, fileoff, filesz, flags)
        for i in range(phnum):
            off = phoff + i * phentsize
            p_type = struct.unpack_from("<I", d, off)[0]
            if p_type != 1:
                continue
            p_off, p_va, _pa, p_filesz, _memsz, p_flags = struct.unpack_from("<IIIIII", d, off + 4)
            self.segs.append((p_va, p_off, p_filesz, p_flags))

    def word(self, addr):
        for va, off, sz, _f in self.segs:
            if va <= addr < va + sz and addr % 4 == 0:
                return struct.unpack_from("<I", self.data, off + addr - va)[0]
        return None

    def executable(self, addr):
        return any(va <= addr < va + sz and (flags & 1) for va, _o, sz, flags in self.segs)


def read_functions(path):
    out = []
    for line in pathlib.Path(path).read_text().splitlines():
        line = line.split("#")[0].strip()
        if not line:
            continue
        a, b = line.split()[:2]
        out.append((int(a, 16), int(b, 16)))
    return sorted(out)


CALLER_SAVED = set(range(2, 8)) | set(range(8, 16)) | {24, 25, 31}


def slice_function(elf, start, end):
    """Yield (site_addr, kind, payload) for resolved indirect sites in one function.

    payload for 'table' is (table_base, [targets]); for 'const' is [target]."""
    regs = [U] * 32
    regs[0] = const(0)
    results = []
    addr = start
    while addr + 4 <= end:
        w = elf.word(addr)
        if w is None:
            break
        op, rs, rt, rd = w >> 26, (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
        sa, fn, imm = (w >> 6) & 31, w & 63, w & 0xFFFF
        simm = sext16(imm)

        def setreg(r, v):
            if r != 0:
                regs[r] = v

        def clobber_call():
            for r in CALLER_SAVED:
                regs[r] = U

        if op == 0:
            if fn == 8:  # jr
                v = regs[rs]
                if v[0] in ("ti", "target_of"):
                    results.append((addr, "table", (v[1], v[2])))
                elif v[0] == "c":
                    results.append((addr, "const", (v[1], None)))
                addr += 8  # skip the delay slot; the landing pad after it may hold further sites
                continue
            elif fn == 9:  # jalr
                v = regs[rs]
                if v[0] in ("ti", "target_of"):
                    results.append((addr, "table", (v[1], v[2])))
                elif v[0] == "c":
                    results.append((addr, "const", (v[1], None)))
                setreg(31, U)
                clobber_call()
            elif fn in (0, 2, 3):  # sll/srl/sra by sa
                a = regs[rt]
                if a[0] == "c":
                    if fn == 0:
                        setreg(rd, const(a[1] << sa))
                    elif fn == 2:
                        setreg(rd, const(a[1] >> sa))
                    else:
                        sv = a[1] - 0x100000000 if a[1] & 0x80000000 else a[1]
                        setreg(rd, const(sv >> sa))
                elif fn == 0 and sa == 2 and a[0] in ("idx", "u"):
                    setreg(rd, ("scaled", rt))
                else:
                    setreg(rd, U)
            elif fn in (4, 6, 7):  # variable shifts: result scalar-unknown unless both const
                a, b = regs[rt], regs[rs]
                if a[0] == "c" and b[0] == "c":
                    sh = b[1] & 31
                    if fn == 4:
                        setreg(rd, const(a[1] << sh))
                    elif fn == 6:
                        setreg(rd, const(a[1] >> sh))
                    else:
                        sv = a[1] - 0x100000000 if a[1] & 0x80000000 else a[1]
                        setreg(rd, const(sv >> sh))
                elif fn == 4 and sh_is_two(regs[rs]):
                    setreg(rd, ("scaled", rt))
                else:
                    setreg(rd, U)
            elif fn in (32, 33, 34, 35, 36, 37, 38, 39, 42, 43):
                a, b = regs[rs], regs[rt]
                if a[0] == "c" and b[0] == "c":
                    setreg(rd, const(alu(fn, a[1], b[1])))
                elif fn in (32, 33) and ((a[0] == "c" and b[0] == "scaled") or (b[0] == "c" and a[0] == "scaled")):
                    base = a[1] if a[0] == "c" else b[1]
                    idx = (b if a[0] == "c" else a)[1]
                    setreg(rd, ("ti", base, idx))
                elif fn in (32, 33) and a[0] == "target_of" and b[0] == "c":
                    setreg(rd, U)
                else:
                    setreg(rd, U)
                    if fn in (32, 33):
                        # addu rd, rs, rt where neither side folded: rd may be a fresh switch index
                        setreg(rd, ("idx", rd))
            elif fn == 16:
                setreg(rd, U)
            elif fn == 18:
                setreg(rd, U)
            elif fn in (17, 19):
                pass
            elif fn in (24, 25, 26, 27):
                pass
            else:
                setreg(rd, U)
        elif op == 0x0F:  # lui
            setreg(rt, const(imm << 16))
        elif op in (0x08, 0x09):  # addi/addiu
            a = regs[rs]
            if a[0] == "c":
                setreg(rt, const(a[1] + simm))
            elif a[0] == "scaled" and simm == 0:
                setreg(rt, U)
            else:
                setreg(rt, U)
        elif op == 0x0D:  # ori
            a = regs[rs]
            setreg(rt, const(a[1] | imm) if a[0] == "c" else U)
        elif op in (0x0C, 0x0E):
            a = regs[rs]
            if a[0] == "c":
                setreg(rt, const((a[1] & imm) if op == 0x0C else (a[1] ^ imm)))
            else:
                setreg(rt, U)
        elif op in (0x0A, 0x0B):
            a = regs[rs]
            setreg(rt, const(1 if a[0] == "c" and ((a[1] - 0x100000000 if a[1] & 0x80000000 else a[1]) < simm if op == 0x0A else a[1] < (simm & 0xFFFF)) else 0) if a[0] == "c" else U)
        elif op == 0x23:  # lw
            a = regs[rs]
            ea = None
            if a[0] == "c":
                ea = (a[1] + simm) & 0xFFFFFFFF
            elif a[0] == "ti" and simm == 0:
                setreg(rt, ("target_of", a[1], a[2]))
                ea = -1  # handled
            if ea is not None and ea >= 0:
                v = elf.word(ea)
                setreg(rt, const(v) if v is not None else U)
            elif ea is None:
                setreg(rt, U)
        elif op in (0x20, 0x21, 0x24, 0x25):
            setreg(rt, U)  # sub-word loads feeding an index stay unknown (precision loss only)
        elif op in (0x02, 0x03):  # j/jal
            if op == 0x03:
                clobber_call()
            if op == 0x02:
                addr += 8  # skip j + delay slot, keep scanning the fallthrough block
                continue
        elif op in (0x01, 0x04, 0x05, 0x06, 0x07):
            pass  # conditional branch: fallthrough continues this linear pass
        else:
            # stores and everything else: conservatively clobber the destination-shaped fields
            if op in (0x28, 0x29, 0x2B, 0x22, 0x26, 0x2A, 0x2E):
                pass
            else:
                setreg(rt, U)
        regs[0] = const(0)
        addr += 4
    return results


def sh_is_two(_v):
    return False


def alu(fn, a, b):
    sa = a - 0x100000000 if a & 0x80000000 else a
    sb = b - 0x100000000 if b & 0x80000000 else b
    return {32: a + b, 33: a + b, 34: a - b, 35: a - b, 36: a & b, 37: a | b, 38: a ^ b,
            39: ~(a | b), 42: 1 if sa < sb else 0, 43: 1 if a < b else 0}[fn] & 0xFFFFFFFF


def resolve_table(elf, base, idxreg, func_words):
    # Bound from a sltiu/slti against the index register anywhere in the function: switches compare
    # the index before the table load. Fall back to entry validity.
    bound = None
    for w in func_words:
        if w >> 26 in (0x0A, 0x0B) and ((w >> 21) & 31) == idxreg:
            bound = w & 0xFFFF
            break
    targets = []
    i = 0
    while i < 512 and (bound is None or i < bound):
        v = elf.word(base + i * 4)
        if v is None or v == 0 or v % 4 != 0 or not elf.executable(v):
            break
        targets.append(v)
        i += 1
    return targets


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("elf")
    ap.add_argument("functions")
    ap.add_argument("--out", help="supplement entries file (targets, one per line)")
    ap.add_argument("--ghidra-dump", help="DumpCFG.java output for site cross-check")
    args = ap.parse_args(argv)
    elf = Elf(args.elf)
    functions = read_functions(args.functions)
    starts = {s for s, _e in functions}
    ghidra_sites = set()
    if args.ghidra_dump and pathlib.Path(args.ghidra_dump).is_file():
        for line in pathlib.Path(args.ghidra_dump).read_text().splitlines():
            parts = line.split()
            if len(parts) == 4 and parts[0] == "SITE":
                ghidra_sites.add(int(parts[2], 16))
    tables = 0
    sites_found = 0
    resolved_sites = 0
    all_targets = {}
    site_set = set()
    for start, end in functions:
        words = []
        a = start
        while a + 4 <= end and elf.word(a) is not None:
            words.append(elf.word(a))
            a += 4
        for site, kind, payload in slice_function(elf, start, end):
            sites_found += 1
            site_set.add(site)
            if kind == "const":
                tgt, _ = payload
                if elf.executable(tgt):
                    resolved_sites += 1
                    all_targets.setdefault(tgt, []).append(site)
                continue
            base, idxreg = payload
            tgts = resolve_table(elf, base, idxreg, words)
            if tgts:
                tables += 1
                resolved_sites += 1
                for t in tgts:
                    all_targets.setdefault(t, []).append(site)
    targets = sorted(all_targets)
    new_targets = [t for t in targets if t not in starts]
    in_ghidra = [t for t in targets if t in starts]
    # Case labels usually land inside a Ghidra function body (not at its start): count those apart from
    # targets outside every recovered body, which are the genuinely new regions for eerecomp seeding.
    bodies = functions

    def in_body(t):
        return any(s <= t < e for s, e in bodies)

    inside_bodies = [t for t in targets if in_body(t)]
    truly_new = [t for t in targets if not in_body(t)]
    summary = {
        "elf": pathlib.Path(args.elf).name,
        "functions": len(functions),
        "indirect_sites_seen": sites_found,
        "sites_resolved": resolved_sites,
        "tables_resolved": tables,
        "unique_targets": len(targets),
        "targets_in_ghidra_functions": len(in_ghidra),
        "targets_new_vs_ghidra": len(new_targets),
        "targets_inside_ghidra_bodies": len(inside_bodies),
        "targets_outside_all_bodies": len(truly_new),
        "ghidra_sites_in_dump": len(ghidra_sites),
        "sites_agree_with_ghidra": len(site_set & ghidra_sites) if ghidra_sites else None,
        "sites_only_in_slicer": len(site_set - ghidra_sites) if ghidra_sites else None,
    }
    if args.out:
        lines = ["# static_cfg_slice supplement: resolved indirect targets (addresses only).",
                 f"# tables={tables} targets={len(targets)} new_vs_ghidra={len(new_targets)}"]
        for t in targets:
            where = ",".join(f"{s:08X}" for s in sorted(set(all_targets[t]))[:4])
            lines.append(f"{t:08X} # {where}")
        pathlib.Path(args.out).write_text("\n".join(lines) + "\n", newline="\n")
        summary["out"] = args.out
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
