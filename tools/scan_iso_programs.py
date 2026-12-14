#!/usr/bin/env python3
"""Static ISO / VIF1-MPG & IOP-IRX clean-room scanner (Phase 5 Milestone 1).

Extracts VU1 microprograms and custom IOP .IRX module metadata directly from a
PS2 disc image without running the game, feeding vurecomp (vu1.txt) and
ioprecomp (iop.txt) with clean-room recipes (keys, entry PCs, hashes, sizes).
"""

import argparse
import bisect
import hashlib
import os
import struct
import sys
import time

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT_DIR = os.path.dirname(SCRIPT_DIR)
sys.path.insert(0, os.path.join(ROOT_DIR, "scripts"))
import disc  # noqa: E402

VU1_SIZE = 16384
VU1_MASK = VU1_SIZE - 1
EXCLUDED_IOP = {"PADMAN", "MCMAN", "MCSERV", "CDVDFSV", "SIO2MAN"}


def lower_major(lo: int) -> int:
    return (lo >> 25) & 0x7F


def is_branch(lo: int) -> bool:
    return lower_major(lo) in (0x20, 0x21, 0x24, 0x25, 0x28, 0x29, 0x2C, 0x2D, 0x2E, 0x2F)


def is_jump_register(lo: int) -> bool:
    return lower_major(lo) in (0x24, 0x25)


def is_unconditional(lo: int) -> bool:
    return lower_major(lo) in (0x20, 0x21)


def links(lo: int) -> bool:
    return lower_major(lo) in (0x21, 0x25)


def branch_target(lo: int, pc: int, mask: int) -> int:
    imm11 = lo & 0x7FF
    if imm11 & 0x400:
        imm11 -= 0x800
    return (pc + 8 + imm11 * 8) & mask


def reachable(code: bytes, mask: int, entry: int) -> list[int]:
    """Exact port of ps2::vu::reachable() in runtime/include/ps2/vu_ops.hpp."""
    seen = bytearray((mask + 1) // 8)
    work = [entry & mask]
    out: list[int] = []
    while work:
        pc = work.pop()
        stop_after = -1
        for _ in range(4096):
            if seen[pc >> 3]:
                break
            seen[pc >> 3] = 1
            out.append(pc)
            if stop_after == 0:
                break
            if stop_after > 0:
                stop_after -= 1
            lo, hi = struct.unpack_from("<II", code, pc)
            if hi & 0x40000000:
                stop_after = 0
            if not (hi & 0x80000000) and is_branch(lo):
                if not is_jump_register(lo):
                    work.append(branch_target(lo, pc, mask))
                if links(lo):
                    work.append((pc + 16) & mask)
                if is_unconditional(lo) or is_jump_register(lo):
                    stop_after = 0
            pc = (pc + 8) & mask
    out.sort()
    return out


def program_key_moved(code: bytes, pcs: list[int], entry: int, mask: int) -> int:
    """Exact port of ps2::vu::program_key_moved() in runtime/include/ps2/vu_ops.hpp."""
    h = (0xCBF29CE484222325 ^ 0x4D4F564544) & 0xFFFFFFFFFFFFFFFF
    fnv_prime = 0x100000001B3
    mask64 = 0xFFFFFFFFFFFFFFFF
    unpack_from = struct.unpack_from

    first = bisect.bisect_left(pcs, entry & mask)
    n = len(pcs)
    for k in range(n):
        pc = pcs[(first + k) % n]
        lo, hi = unpack_from("<II", code, pc)
        for v in ((pc - entry) & mask, lo, hi):
            for i in range(4):
                h ^= (v >> (i * 8)) & 0xFF
                h = (h * fnv_prime) & mask64
    return h


def is_plausible_vu1_mpg(data: bytes, payload_off: int, n_inst: int) -> bool:
    """Fast structural filter rejecting false-positive 0x4A headers."""
    zero_pairs = 0
    ascii_bytes = 0
    sample_len = min(n_inst, 64)
    for i in range(sample_len):
        lo, hi = struct.unpack_from("<II", data, payload_off + i * 8)
        if lo == 0 and hi == 0:
            zero_pairs += 1
        elif lo == 0xFFFFFFFF or hi == 0xFFFFFFFF:
            return False
    if zero_pairs * 2 > sample_len:
        return False
    if n_inst >= 4:
        chunk = data[payload_off : payload_off + sample_len * 8]
        for b in chunk:
            if 0x20 <= b <= 0x7E or b in (9, 10, 13):
                ascii_bytes += 1
        if ascii_bytes * 4 > len(chunk) * 3:
            return False
    return True


def is_vu_nop(lo: int, hi: int) -> bool:
    return lo == 0x8000033C and (hi & 0x3FFFFFFF) == 0x000002FF


def scan_vu1_in_blob(data: bytes) -> list[tuple[bytes, int, int]]:
    """Scan a binary blob for VIF1 MPG chains and extract unique VU1 programs.

    Returns list of (16KB_image_bytes, entry_pc, key).
    """
    n = len(data)
    if n < 20:
        return []

    # 1. Collect all MSCAL / MSCALF immediate addresses in this blob
    mscal_entries: set[int] = set()
    mpgs: list[tuple[int, int, int]] = []  # (file_off, vu_addr, n_inst)

    unpack_u32 = struct.Struct("<I").unpack_from
    off = 0
    limit = n - 4
    while off <= limit:
        (w,) = unpack_u32(data, off)
        cmd = (w >> 24) & 0x7F
        if cmd == 0x4A:
            num = (w >> 16) & 0xFF
            imm = w & 0xFFFF
            n_inst = 256 if num == 0 else num
            vu_addr = imm * 8
            end_off = off + 4 + n_inst * 8
            if vu_addr + n_inst * 8 <= VU1_SIZE and end_off <= n:
                if is_plausible_vu1_mpg(data, off + 4, n_inst):
                    mpgs.append((off, vu_addr, n_inst))
                    off = end_off
                    continue
        elif cmd in (0x14, 0x15) and ((w >> 16) & 0xFF) == 0:
            ent = (w & 0xFFFF) * 8
            if ent < VU1_SIZE:
                mscal_entries.add(ent)
        off += 4

    if not mpgs:
        return []

    # 2. Assemble consecutive MPG packets into virtual 16 KiB VU1_MICRO images
    images: list[tuple[bytes, bytearray, list[int]]] = []
    cur_buf = bytearray(VU1_SIZE)
    cur_pop = bytearray(VU1_SIZE // 8)
    cur_starts: list[int] = []
    prev_end = -1

    for pkt_off, vu_addr, n_inst in mpgs:
        slot = vu_addr // 8
        overlaps = any(cur_pop[slot : slot + n_inst])
        continues = (
            bool(cur_starts)
            and (pkt_off - prev_end) <= 64
            and vu_addr > 0
            and not overlaps
        )
        if not continues and cur_starts:
            images.append((bytes(cur_buf), cur_pop, cur_starts))
            cur_buf = bytearray(VU1_SIZE)
            cur_pop = bytearray(VU1_SIZE // 8)
            cur_starts = []

        payload = data[pkt_off + 4 : pkt_off + 4 + n_inst * 8]
        cur_buf[vu_addr : vu_addr + n_inst * 8] = payload
        for s in range(slot, slot + n_inst):
            cur_pop[s] = 1
        cur_starts.append(vu_addr)
        prev_end = pkt_off + 4 + n_inst * 8

    if cur_starts:
        images.append((bytes(cur_buf), cur_pop, cur_starts))

    # 3. Discover entry PCs and extract valid programs
    found: dict[int, tuple[bytes, int, int]] = {}
    for buf, pop, starts in images:
        candidates: set[int] = set(starts)
        for ent in mscal_entries:
            if pop[ent >> 3]:
                candidates.add(ent)

        for s in range(VU1_SIZE // 8):
            if not pop[s]:
                continue
            pc = s * 8
            lo, hi = struct.unpack_from("<II", buf, pc)
            if (hi & 0x40000000) or (
                not (hi & 0x80000000) and lower_major(lo) in (0x20, 0x21, 0x24, 0x25)
            ):
                nxt = (pc + 16) & VU1_MASK
                if pop[nxt >> 3]:
                    candidates.add(nxt)
                    lo2, hi2 = struct.unpack_from("<II", buf, nxt)
                    if is_vu_nop(lo2, hi2):
                        nxt2 = (nxt + 8) & VU1_MASK
                        if pop[nxt2 >> 3]:
                            candidates.add(nxt2)
            elif lo == 0 and hi == 0:
                nxt = (pc + 8) & VU1_MASK
                if pop[nxt >> 3]:
                    lo2, hi2 = struct.unpack_from("<II", buf, nxt)
                    if lo2 != 0 or hi2 != 0:
                        candidates.add(nxt)

        # Modular dispatch stubs: <entry> loads jump reg, <entry+8> is JR/JALR
        for ent in list(candidates):
            nxt = (ent + 8) & VU1_MASK
            if pop[nxt >> 3]:
                lo2, hi2 = struct.unpack_from("<II", buf, nxt)
                if not (hi2 & 0x80000000) and lower_major(lo2) in (0x24, 0x25):
                    candidates.add(nxt)

        for entry in sorted(candidates):
            if not pop[entry >> 3]:
                continue
            lo0, hi0 = struct.unpack_from("<II", buf, entry)
            if lo0 == 0 and hi0 == 0:
                continue
            pcs = reachable(buf, VU1_MASK, entry)
            if len(pcs) < 2:
                continue
            valid = True
            has_term = False
            for pc in pcs:
                if not pop[pc >> 3]:
                    valid = False
                    break
                lo, hi = struct.unpack_from("<II", buf, pc)
                if lo == 0 and hi == 0:
                    valid = False
                    break
                if (hi & 0x40000000) or (
                    not (hi & 0x80000000) and lower_major(lo) in (0x20, 0x21, 0x24, 0x25)
                ):
                    has_term = True
            if not valid or not has_term:
                continue

            key = program_key_moved(buf, pcs, entry, VU1_MASK)
            if key not in found:
                found[key] = (buf, entry, key)

    return list(found.values())


def parse_iop_irx(path: str, data: bytes):
    """Return clean-room IRX metadata tuple if `data` is a PS2 IOP .IRX ELF, else None."""
    if len(data) < 52 or data[:4] != b"\x7fELF":
        return None
    if data[4] != 1 or data[5] != 1:  # ELFCLASS32, ELFDATA2LSB
        return None
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_machine != 8:  # EM_MIPS
        return None
    e_entry, e_phoff, e_shoff = struct.unpack_from("<III", data, 24)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 46)

    is_irx = e_type == 0xFF80
    iopmod_data = None
    if e_shoff and e_shentsize >= 40 and e_shoff + e_shnum * e_shentsize <= len(data):
        shstr = b""
        if e_shstrndx < e_shnum:
            str_off, str_sz = struct.unpack_from(
                "<II", data, e_shoff + e_shstrndx * e_shentsize + 16
            )
            shstr = data[str_off : str_off + str_sz]
        for i in range(e_shnum):
            sh_base = e_shoff + i * e_shentsize
            sh_name, sh_type, _, _, sh_offset, sh_size = struct.unpack_from(
                "<IIIIII", data, sh_base
            )
            sname = shstr[sh_name:].split(b"\x00", 1)[0] if sh_name < len(shstr) else b""
            if sh_type == 0x70000080 or sname == b".iopmod":
                is_irx = True
                iopmod_data = data[sh_offset : sh_offset + sh_size]
                break

    if not is_irx:
        return None

    base_name = os.path.splitext(os.path.basename(path))[0]
    mod_name = base_name
    entry = e_entry
    gp = 0
    mem_size = len(data)

    if iopmod_data and len(iopmod_data) >= 26:
        _, m_entry, m_gp, text_sz, data_sz, bss_sz, _ = struct.unpack_from(
            "<IIIIIIH", iopmod_data, 0
        )
        raw_name = iopmod_data[26:].split(b"\x00", 1)[0].decode("ascii", "replace").strip()
        if raw_name:
            mod_name = raw_name
        entry = m_entry
        gp = m_gp
        mem_size = text_sz + data_sz + bss_sz

    stem_upper = base_name.upper()
    mod_upper = mod_name.upper()
    if stem_upper in EXCLUDED_IOP or mod_upper in EXCLUDED_IOP:
        return None

    digest = hashlib.sha256(data).hexdigest()
    return (mod_name, path, 0, mem_size, entry, gp, digest, len(data))


def parse_boot_elf_name(img: disc.Image) -> str | None:
    entry = img.find("SYSTEM.CNF")
    if not entry:
        return None
    cnf = disc.read_at(img, entry[2], 0, entry[3]).decode("ascii", "replace")
    for line in cnf.splitlines():
        if "BOOT2" in line.upper() and "=" in line:
            rhs = line.split("=", 1)[1].strip()
            if ":" in rhs:
                rhs = rhs.split(":", 1)[1]
            rhs = rhs.lstrip("\\/").split(";", 1)[0].strip()
            return rhs.upper()
    return None


def main() -> int:
    ap = argparse.ArgumentParser(description="Static ISO VIF1-MPG & IOP-IRX scanner")
    ap.add_argument("iso", help="Path to PS2 .iso disc image")
    ap.add_argument("--vu1-dir", required=True, help="Output directory for 16 KiB VU1 .bin snapshots")
    ap.add_argument("--vu1-out", required=True, help="Output clean-room vu1.txt recipe manifest")
    ap.add_argument("--iop-out", help="Optional output clean-room iop.txt manifest")
    ap.add_argument("--source", default="iso", help="Source label in recipe lines")
    ap.add_argument("--max-file-mb", type=float, default=32.0, help="Skip non-boot files larger than N MiB")
    ap.add_argument("--merge", action="store_true", help="Merge into existing vu1.txt / iop.txt instead of overwriting")
    ap.add_argument("--verify-recipes", help="Optional existing vu1.txt to report recall against")
    args = ap.parse_args()

    t0 = time.monotonic()
    img = disc.Image(args.iso)
    boot_name = parse_boot_elf_name(img)
    max_bytes = int(args.max_file_mb * 1024 * 1024)

    os.makedirs(args.vu1_dir, exist_ok=True)
    if os.path.dirname(args.vu1_out):
        os.makedirs(os.path.dirname(args.vu1_out), exist_ok=True)

    existing_vu1_keys: set[str] = set()
    existing_vu1_lines: list[str] = []
    if args.merge and os.path.exists(args.vu1_out):
        with open(args.vu1_out, "r", encoding="utf-8") as f:
            for line in f:
                s = line.strip()
                if not s or s.startswith("#"):
                    continue
                existing_vu1_lines.append(s)
                existing_vu1_keys.add(s.split()[0].lower())

    vu1_found: dict[int, tuple[bytes, int, str]] = {}
    iop_found: list[tuple[str, str, int, int, int, int, str, int]] = []
    scanned_files = 0

    for path, _, sector, size in img.files():
        is_boot = boot_name is not None and path.upper() == boot_name
        if not is_boot and size > max_bytes:
            continue
        if size < 52:
            continue
        data = disc.read_at(img, sector, 0, size)
        scanned_files += 1

        irx = parse_iop_irx(path, data)
        if irx is not None:
            iop_found.append(irx)
            continue

        for buf, entry, key in scan_vu1_in_blob(data):
            if key not in vu1_found:
                vu1_found[key] = (buf, entry, f"{args.source}:{path}")

    new_vu1_lines: list[str] = []
    for key in sorted(vu1_found):
        buf, entry, src = vu1_found[key]
        key_hex_lo = f"{key:016x}"
        key_hex_hi = f"{key:016X}"
        ent_hex_lo = f"{entry:08x}"
        ent_hex_hi = f"{entry:04X}"
        bin_path = os.path.join(args.vu1_dir, f"{key_hex_hi}_{ent_hex_hi}.bin")
        if not os.path.exists(bin_path):
            with open(bin_path, "wb") as bf:
                bf.write(buf)
        digest = hashlib.sha256(buf).hexdigest()
        if key_hex_lo not in existing_vu1_keys:
            new_vu1_lines.append(f"{key_hex_lo} {ent_hex_lo} {digest} 00004000 {src}")
            existing_vu1_keys.add(key_hex_lo)

    with open(args.vu1_out, "w", encoding="utf-8", newline="\n") as out:
        out.write("# vu1.txt -- clean-room VU1 microcode recipes (Phase 5 M1 static ISO scan)\n")
        out.write("# format: <key16> <entry8> <sha256> <size8> <source>\n")
        for line in existing_vu1_lines:
            out.write(line + "\n")
        for line in new_vu1_lines:
            out.write(line + "\n")

    if args.iop_out:
        if os.path.dirname(args.iop_out):
            os.makedirs(os.path.dirname(args.iop_out), exist_ok=True)
        existing_iop_lines: list[str] = []
        existing_iop_keys: set[str] = set()
        if args.merge and os.path.exists(args.iop_out):
            with open(args.iop_out, "r", encoding="utf-8") as f:
                for line in f:
                    s = line.strip()
                    if not s or s.startswith("#"):
                        continue
                    existing_iop_lines.append(s)
                    parts = s.split()
                    if len(parts) >= 7:
                        existing_iop_keys.add(parts[6].lower())
        with open(args.iop_out, "w", encoding="utf-8", newline="\n") as out:
            out.write("# iop.txt -- clean-room IOP module load manifest (Phase 5 M1 static ISO scan)\n")
            out.write("# format: <name> <source> <base> <size> <entry> <gp> <sha256 of IRX image> <image size hex>\n")
            for line in existing_iop_lines:
                out.write(line + "\n")
            for mod_name, src_path, base, msize, entry, gp, digest, raw_sz in iop_found:
                if digest not in existing_iop_keys:
                    out.write(
                        f"{mod_name} {src_path} {base:08X} {msize:08X} {entry:08X} {gp:08X} {digest} {raw_sz:08X}\n"
                    )
                    existing_iop_keys.add(digest)

    elapsed = time.monotonic() - t0
    print(
        f"[scan_iso] scanned {scanned_files} files in {elapsed:.2f}s: "
        f"{len(vu1_found)} unique VU1 programs ({len(new_vu1_lines)} new), "
        f"{len(iop_found)} custom IOP IRX modules"
    )

    if args.verify_recipes:
        ref_keys: set[str] = set()
        with open(args.verify_recipes, "r", encoding="utf-8") as rf:
            for line in rf:
                s = line.strip()
                if s and not s.startswith("#"):
                    ref_keys.add(s.split()[0].lower())
        found_keys = {f"{k:016x}" for k in vu1_found}
        hits = len(ref_keys & found_keys)
        recall = (100.0 * hits / len(ref_keys)) if ref_keys else 100.0
        print(f"[scan_iso] recall vs {args.verify_recipes}: {hits}/{len(ref_keys)} ({recall:.1f}%)")
        missed = sorted(ref_keys - found_keys)
        if missed:
            print(f"[scan_iso] missed keys ({len(missed)}): {' '.join(missed[:10])}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
