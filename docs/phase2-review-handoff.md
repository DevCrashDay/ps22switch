# Phase 2 Technical Review & Agent Handoff — ps22switch (2026-12-13)

State at HEAD `1002275` (+ this closeout doc commit) on branch `test-upstream-merge-2026-12` (parent `d621245` = Phase 1
closeout; **zero edits under `games/*/gen/*.cpp`** — verify with `git diff --name-only d621245..HEAD`).
Live state of record remains `PS2_PROJECT_STATE.md`. Console: Switch FW 20.5.0 / Atmosphere 1.9.5 /
sys-autopilot 1.6.0 @ 192.168.8.221 (FTP 5000, MCP 4150). Clock profile in all launches:
CPU 1785 / GPU 921.6 / MEM 1600 MHz.

## Verdict up front

Phase 2 M1–M4 are complete and verified. Almost all new codegen passes are **opt-in and default-off**
after adjacent-pair Switch A/B measurements showed small gains (mode2 −1.3% emu CPU, linker ordering −2.3%)
or neutral/regressive behavior (clip-live, mirror loads, CRT). The cumulative LTO + PGO + `t5_order.ld`
build passed `_start==0`, `gen-check`, and a 31.75-minute multi-scene Switch soak with zero halts,
zero VU/IOP interpreter fallbacks, and zero device-lost events.

## Milestone audit (measured, hardware unless noted)

### M1.2/M1.3 — function-seeded emission (`18d4458`, `ce41387` context)
- Pre-existing reality found by inventory: direct per-function emission (`f_<addr>`) already
  existed, cut at jal targets; `Program::functions` was never consulted by codegen.
- **Mode 1 (seed every proved function): REJECTED** — Tekken 5 f_defs 7,114 → 21,446,
  AArch64 `.text` +9.2% on the 10 largest units (host cross-compile sample).
- **Mode 2 (seed only proved functions targeted by static `j`): kept opt-in**
  (`PS2_RECOMP_FUNCTION_STARTS=2`). Switch adjacent-pair A/B (T5 Practice, MEDIUM dummy):
  emu CPU 16.80 → 16.57 ms/frame (−1.3%), fps capped 59.9 both, `.text` +0.1%, nro +49 KiB.
  GoW2 generated output is **byte-identical** OFF vs mode2 (all 4,443 proved functions already
  jal/closure starts) — no cutscene A/B exists for this pass.
- Default OFF output verified identical: production `generated/Tekken-5` reproduced
  240/241 units + identical `units.hpp` from a direct `eerecomp` run.
- Test: `tests/codegen_fn_starts.py` PASS (both modes, token on/off).

### M1.1 — manifests + Ghidra (`ce41387`, `ee8a680`)
- `functions.txt` schema (`<start> <end>`/line, clean-room) parsed by `read_functions`;
  `eerecomp --functions` promotes boundaries into `Program::functions` and records ends in
  `Program::function_ends`. `entries.txt`/ee_live dedup untouched.
- **Stack installed and run 2026-12-12**: Ghidra 12.2 (sha256 verified) + Temurin JDK 21 +
  ghidra-emotionengine-reloaded v2.1.39 (`r5900:LE:32:default`). Headless import of Tekken 5
  ELF exported **841 functions; all 841 ends accepted by eerecomp** (functions 664 → 957,
  +232 instructions reached). Recipe/hashes in `tools/ghidra/README.md`.
- `tools/export_ps2_functions.py` (ELF FUNC symbols) tested on synthetic symtab ELF.
- Names sidecar has 65 EE-stub names but **no memcpy/memset**: FLIRT Sony signatures
  unavailable (`ghidra-ps2sdk` releases page 404s, checked). See Open items.

### M1.4 — mirror loads (`ba141bc`)
- `fast<T>()` in `runtime/include/ps2/memory.hpp` also takes the 0x20000000/0x30000000 mirror
  windows inline (same segments `fast_store_ram` used for stores; `resolve()` maps them to
  identical host bytes, no side effects). PC autotests PASS (memory-ee-default, lsu/lsudelay,
  fpu-arithmetic); **HW `memory-ee-default` and `cpu-ee-lsu` PASS verbatim** on aarch64.
- Switch adjacent-pair: neutral (20.37 vs 20.40 ms emu CPU). Kept for store/load alignment.
- `$sp` elision and `.rodata` folding: **deferred** (no frame/const-tracking exists; need
  differential tests first).

### M1.5 — CRT overrides (`a9815c0`)
- `runtime/src/crt_overrides.cpp`: native guest memcpy/memmove/memset/memcmp/strncpy/strlen
  (host fast path within one RAM/scratchpad block, byte-loop fallback incl. mirror wrap).
- Hook: `call_to`/`jump` rewrite keyed on ELF FUNC symbol name or `--crt-hooks` file,
  opt-in `PS2_RECOMP_CRT=1`. `ps2crttest` PASS, `tests/codegen_crt.py` PASS, autotests subset
  PASS with CRT off and on.
- **No one-title Switch A/B**: both retail ELFs are stripped (0 FUNC symbols, verified) and
  FLIRT signatures are unavailable (above), so no trustworthy retail hook addresses exist.
  No addresses were invented.

### M1.6 — linker ordering (`526297e`)
- `scripts/gen_linker_order.py` (samples mode ported from `D:\ps2\make_order.py`; gcda mode sums
  gcov JSON execution counts) + `PS2_ORDER_FILE` CMake option. The `-ffunction-sections`
  blocker **does not exist**: toolchain already compiles ps2runtime/ps2game with it
  (70 `.text.*` sections in one sampled unit object).
- Adjacent-pair A/B (sample-derived `t5_order.ld`, `_start==0`, `svcSleepThread` verified at
  0x130 after crt0): ordered emu 16.80 vs unordered rerun 17.19 ms = **−2.3%**. An apparent
  −17% first comparison was a cooldown confound (see measurement caveat). Kept opt-in.

### M2.1 — VU recipes (`52e1d14`)
- `scripts/export_vu_recipes.py` + `port.sh` wiring: `vu0.txt`/`vu1.txt` =
  `<key> <entryPC> <sha256> <size> <source>` from explore recordings — no microcode bytes.
- Cohorts: Tekken 5 vu1 117 + vu0 4, GodOfWar2 vu1 137 + vu0 0; `--verify` clean (117/117).
  `tests/vu_recipes.py` PASS (hash correctness, planted-word absence, tamper rejection).

### M2.2 — VU AOT coverage + fallback counter (`87e0e8f`)
- Coverage was already complete: vurecomp compiles **all** recorded programs (T5 97/0 skipped,
  GoW2 177/0), jump targets included. VU0 recordings are sparse because both titles use VU0
  macro mode from EE code, not micromode.
- Missing piece added: VU0 interpreter-fallback warning counter
  (`vu::interpreted_calls_vu0()`, throttled `[vu0] interpreter fallback #N` log).
- Production-path gate: **VU1 interpreted 0/s in fight, zero VU0 fallbacks**.
- ⚠️ The ~3.2k interpreted/s seen in M1 A/B runs was an artifact of those builds' generated
  dirs containing no VU files (JIT/interpreter path). M1 relative deltas stand; absolutes were
  never production-path numbers.

### M2.3 — clip-flag liveness (`bff9d94`)
- MAC/STATUS dead-site elision already existed (sticky-only sites; T5: 824 live / 4,545 dead).
  Implemented CLIP liveness (opt-in `PS2_VU_CLIP_LIVE=1`): intra-selection fixpoint + a
  def-distance contribution fixpoint for the `((old<<6)|f)` accumulation.
- Measured: T5 clip sites 532 = 335 live-out / 197 full / **0 dead**; GoW2 537 = 63/474/0.
  Accumulation makes true-dead clip defs vanish on both titles.
- Switch adjacent-pair: **no win** (emu 17.75 vs 17.46 unordered; fps tail 56.1 vs 57.1).
  Kept opt-in default-OFF. The differential test caught a v1 accumulation bug before any build.

### M2.4 — differential gate (`8663f3f`)
- `tests/test_vu_diff.cpp` + `.py` driver: 7 synthetic VU1 programs × 2 placements × 85k
  seeded vectors = **1,190,000 runs/mode**. PASS: aggregate hashes identical interp == AOT ==
  AOT+clip-live; mutated body (vaddd→vsubd) detected.
- Design constraints found en route: vectors are exact-representable dyadics (RN-vs-truncating
  overflow/NaN divergence is the known triace class, excluded by construction); **−0.0 excluded**
  after the gate found MIN signed-zero selection genuinely differs (interp −0 vs compiled +0,
  hardware arbiter unprobed); exit mac/status compared behaviorally via a probe program.

### M2.5 — FP tiers (`9bb7a37`)
- `scripts/gameindex_tiers.py`: real GameIndex.yaml entries — **Tekken 5 eeClampMode 2 → EE tier1**;
  **God of War II sets no clamp modes → EE tier2 (exact)**. Mapping onto existing paths documented
  in-script (EE tier1 = `fp::ee::*_fast` settle-clamped host float, now always compiled;
  tier2 = exact model; VU tier0 = `PS2_FAST_VU_FLOAT`, tier1 = default clamped).
- Per-function EE selection via `eerecomp --fp-fast <addrs>`; `ps2fptest` PASS (1M dyadic ops
  exact≡fast; overflow/expoff divergence classes asserted as documented).
- Switch A/B deferred: no validated per-function address list for a retail title (needs Ghidra
  FLIRT-era data); title-level tier1 for T5 equals global `PS2_FAST_EE_FLOAT` already measured
  in Phase 1 (cutscene-neutral, NaN autotests fail by design). Round modes ≠ chop reported, not
  implemented (exact models are chop-only). Raw no-settle Tier0 deliberately not offered.

### M2.6 — validation (`1dd518e`, `ac334ab`)
- **Full HW suite: 54 PASS / 1 DIFF of 55** on the current tree (`scripts/hw_suite.py`).
  Sole DIFF: pre-existing `vu-lower-efu` (1-ULP ERCPR, also DIFF on PC). Triace PASS via exact
  build (54/55 exact-config, as Phase 1).
- FLIP (production vs clip-live fight frames): mean **0.04865**, p95 0.296 — pose-jitter
  dominated; screenshot identity verified. Self-compare sanity 0.0.
- Card restored to Phase 1 gate state after every A/B (hashes verified each time); staging
  folders removed at the end.

### M3 & M4 Closeout (`fb1424e`..`1002275`, 2026-12-13)
- **M3 (`fb1424e`, `7f98ce6`)**: `iop.txt` manifest (`PS2_IOP_MANIFEST`), `ioprecomp` static IRX lifter + hash/base fallback, dual-path `.pnach` codegen (frame-latched), SPU core-mode telemetry.
  - PC `iop.txt` evidence run (`native-Tekken-5\ps2run.exe`): 8 non-HLE IRX modules recorded (`sio2man`, `Sound_Device_Library`, `sdr_driver`, `SPU2_Synthesizer_Module`, `sbse_drv`, `NU_File_Manager`, `NU_SOUND`, `NU-Stream_module`); HLE modules excluded; addresses/sizes/hashes only.
  - Switch pnach-neutrality adjacent pair (`p3` prod vs `n2` pnach, `n1` pnach): `n1` 58.1 fps / 17.21 ms med, `p3` 57.0 fps / 17.56 ms med (emu CPU 17.49 ms), `n2` 58.2 fps / 17.18 ms med (emu CPU 17.18 ms) — **neutral-or-better**.
- **M4 (`14b791a`, `88b7cf4`, `3b54a2b`, `1002275`)**: overlay capture + coverage stream, static CFG jump-table slicer, harvest explorer + concolic escalation.
- **Cumulative build + 30-min soak**: `generated/Tekken-5` (`gen-check` OK: 241 EE units + 6 VU files) built with `LTO=ON` + `PGO=USE` (84 `.gcda` staged, 6 filter passes) + `D:\ps2\t5_order.ld` (`_start==0`, `.text` 57.06 MiB, `.nro` 57.85 MiB).
  - Soak (`t5_p2_soak_crash.log`, 1,904.9 s / 31.75 min, 1,824 `[waits]` samples): `0–5 min` 59.9 fps / p99 16.78 ms / emu CPU 16.63 ms; `10–15 min` 56.2 fps / p99 18.42 ms / emu CPU 15.64 ms; `25–30 min` 56.1 fps / p99 17.92 ms / emu CPU 15.71 ms. Totals: **0** No-JIT halts, **0** VU/IOP fallbacks, **0** device-lost. FLIP (`p3_fight.png` vs `soak_fight.png`): mean **0.17475**, max **0.99735** (idle-pose jitter).
  - Switch card restored to `Tekken-5.nro` (`f6addaea5206...`) and `launch.txt` (`2850647ee170...`), hash-verified.

## What didn't work / was rejected

| Item | Evidence | Disposition |
|---|---|---|
| Function-seeds mode 1 (all proved functions) | T5 +14,332 C++ functions, `.text` +9.2% | **Rejected** on host evidence |
| Clip-live elision default-on | Adjacent A/B 17.75 vs 17.46 ms emu (no win) | Kept opt-in OFF |
| Ordering "-17%" first read | Same-binary reruns: 16.81→20.40→17.19 ms (thermal drift) | Corrected to −2.3% adjacent |
| Mirror loads as a perf pass | 20.37 vs 20.40 adjacent (neutral) | Kept for alignment, not speed |
| FLIP as a precise gate | Pose jitter dominates (p95 0.30 with mean 0.049) | Screenshot identity is the working gate (Phase 1 conclusion stands) |
| Signed-zero vectors in diff gate | MIN lane interp −0 vs compiled +0 (vector 1747) | Excluded + documented; hardware probe still owed |
| Raw Tier0 (no-settle) EE float | Inf/NaN bit patterns would leak to guest registers | Not offered; settle is the floor |

## Measurement caveat (important for reviewers)

Emu-CPU medians drift with console thermal/session state: the **same binary** measured
16.81 → 20.40 → 17.19 ms/frame across one session. Only **adjacent pairs minutes apart** are
comparable. Several early-session absolutes (notably the M1 A/B builds, which also lacked
compiled VU files) are not production-path numbers; relative deltas within each adjacent pair
are the valid evidence. FPS is vsync-capped at 59.9 in most gate runs, so emu CPU is the
discriminating metric.

## Pre-existing issues found (not caused by Phase 2)

- PC autotests were broken at Phase-1 HEAD since `5abe1a9` (`init_exact_gates` aarch64-only,
  called from `main.cpp`) — fixed with a scalar-branch no-op stub in `vu.hpp` (`18d4458`).
- `tests/codegen_labels.py` module case fails (`B` undeclared) identically OFF/ON/clean-tree.
- `vu-lower-efu` DIFF is pre-existing on PC and hardware.

## Open items (priority order)

1. **M3/M4 text missing** from `phase2.md` (ends line 71 at the M3 heading). User must supply
   scope; do not invent.
2. **FLIRT Sony-SDK signatures** for retail CRT names (ghidra-ps2sdk releases 404) → blocks
   M1.5 one-title A/B and any retail `--crt-hooks` list. Ghidra stack itself is verified working.
3. **Signed-zero MIN/MAX hardware probe**: which side (interpreter/compiled) matches real VU
   hardware for ±0 operands — needs a tiny on-console experiment.
4. **`$sp` elision / `.rodata` folding** (M1.4 remainder): need frame/const tracking +
   differential tests before any emission change.
5. **MAC/STATUS shadow refinement** beyond existing sticky elision: measured headroom is small
   (Dec-02 precedent: compiler already removes most of it); only with cycle-exact liveness.
6. **VU per-program tiers + non-chop round modes** (M2.5 remainder): VU tier is still a global
   build macro; eeRoundMode/vuRoundMode ≠ chop unimplemented in exact models.
7. **Frame-exact FLIP capture** (Phase 1 carryover): autopilot screenshots are timing-jittered;
   PC PPM pairs via `PS2_GPU_BENCH_SHOT` remain the precise path.

## Reproduction recipes (do not reinvent)

- **Host tests**: `cmake --build build/tools --target eerecomp vurecomp ps2crttest ps2fptest
  ps2vu0fallbacktest` (PATH prepend retcomm clang), then `tests/codegen_fn_starts.py`,
  `tests/codegen_fp_tiers.py`, `tests/functions_manifest.py`, `tests/gameindex_tiers.py`,
  `tests/vu_recipes.py`, `tests/vu_clip_live.py`, `tests/test_vu_diff.py` (several minutes),
  `tests/codegen_crt.py`, `build/tools/ps2crttest.exe`, `build/tools/ps2fptest.exe`.
- **PC autotests**: `PS2_BASH='C:\Program Files\Git\bin\bash.exe'` + retcomm PATH, then
  `py -3 scripts/autotests.py <cases>` (env vars like `PS2_VU_CLIP_LIVE=1`,
  `PS2_RECOMP_CRT=1` propagate through port.sh to the recompilers).
- **Switch builds**: `D:\ps2\t5_plain_build.sh` / `gow2_plain_build.sh` (devkitPro msys2 bash,
  per-game build dirs — never two builds against the same dir in parallel); A/B variants via
  `PS2_GENERATED=<dir>` temp copies (see `PS2_PROJECT_STATE.md` Phase 2 entries for the exact
  dirs used). `_start` gate after every link: `py -3 scripts/switch_bench.py start-check <elf>`.
- **Console**: title takeover only (hold R through tile-A **and** user-A). In-game confirm is
  **B** (Switch B = PS2 cross; A = cancel). T5 gate nav: PLUS@+22 s, +28 s (difficulty screen:
  UP to MEDIUM if needed, verify by screenshot), B, DOWN×6 split 3+3 → PRACTICE, B, B (Raven),
  B (Raven), stage = Dragon's Nest (RIGHT once from Poolside/Burning Temple defaults), B.
  Menu attract timeout will eat pauses — run nav in one timed call, verify only at checkpoints.
  Driver used this session: `gate_drive.py` (temp dir, not committed) + committed
  `scripts/hw_suite.py` for the suite (starred at-batch tile is first/pre-selected on folder entry).
- **Ghidra**: recipe + hashes in `tools/ghidra/README.md`; install lives under
  `%TEMP%\opencode\ghidra-dl\` on this machine (Ghidra 12.2 + JDK 21.0.13.1+2 + EE Reloaded 2.1.39).
- **GameIndex**: `scripts/gameindex_tiers.py <GameIndex.yaml> SLUS-210.59 SCES-542.06`;
  upstream file at `PCSX2/pcsx2` `bin/resources/GameIndex.yaml` (2.7 MB fetched this session).

## Guardrails status

`games/*/gen/*.cpp` untouched (verified per commit) · no `rm -rf build` · `_start==0` on every
Switch link · no Album launches (takeover only) · card restored to gate hashes after every A/B
(`Tekken-5.nro f6addaea…`, launch `2850647e…`) · manifests contain addresses/sizes/hashes only ·
`runtime/include/` touches (`memory.hpp`, `fpu.hpp`, `generated.hpp`, `system.hpp`, `vu.hpp` stub)
were each single-purpose with rebuilds verified by autotests.
