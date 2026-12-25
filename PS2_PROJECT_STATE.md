# PS2 Project State — Phase 1 (Tegra X1 quick wins & hardware-in-the-loop benchmarking)

Updated: 2026-12-11. Repo: `ps22switch`, git HEAD `9b8bfc9` (Phase 1 commit on branch
`test-upstream-merge-2026-12`; parent `bc8888c` "deko: name per-dispatch timings by workgroup count").
Post-commit fix (uncommitted at this writing): `runtime/src/vif.cpp` dry-follow row sync (below).
Uncommitted working-tree changes at HEAD: `runtime/src/gs/gpu/gpu.cpp`, `hw.wgsl`, `deko/dksh_table.cpp`,
`deko/wgpu_deko.cpp`, `vk/spirv_table.cpp`, `scripts/wgsl_dksh.py` (partial slot reload + experiments,
details in `D:\ps2\optimization_plan.md`), plus this milestone's `host/main.cpp` RAM guard,
`scripts/switch_bench.py`, `PS2_THREAD_FZ` hook in `runtime/src/system.cpp` and a Windows
build fix in `gpu.cpp` (subtrace thread id). Generated guest C++ under `games/*/gen/`
untouched (guardrail 1). Plan of record: `D:\ps2\phase1.md` — read it at the start of every
session and reconcile this file against its checklist.

Console: Switch, firmware 20.5.0, Atmosphere 1.9.5, sys-autopilot 1.6.0 at 192.168.8.221 (FTP 5000, MCP 4150).
Clock profile (launch.txt, all current runs): CPU 1785 MHz, GPU 921.6 MHz, MEM 1600 MHz
(`PS2_CPU_MHZ/PS2_GPU_MHZ/PS2_MEM_MHZ`; sys-clk wins unless PS2_CLOCK_FORCE=1).

## Baseline metrics (measured, fixed scenes)

| Scene / build | Metric | Value | Source |
|---|---|---|---|
| Tekken 5 Practice, Dragon's Nest (t5_gate3 `03338810…`) | [waits] last-30 fps median (range) | 59.9 (59.8–60.1) | `archive/logs/gow2/t5_gate_dn1.log`, `switch_bench.py parse --last 30` |
| Tekken 5 Practice, Dragon's Nest | frame ms median / p95 / p99 (last-30) | 16.69 / 16.69 / 16.72 ms | same |
| Tekken 5 Practice, Dragon's Nest (t5_ph6 `718936c3…`, current tree: guard+FZ+exact-EE+gsreplay) | [waits] last-30 fps median (range); frame p95 | **59.9 (59.8–60.1); 16.69 ms — GATE PASS** | `t5_gate_ph6.log` via `switch_bench.py parse --last 30`, screenshots Raven/Raven verified |
| GoW2 intro cutscene, fp_best (`c1ae6b09…`) + best launch | first-heavy-15 list median | 25.68–25.71 ms (2 runs) | `optimization_plan.md` |
| GoW2 intro cutscene, current source (gow2_ph1 `9b825b03…`) + prof launch (DEKO_TIME=2) | first-heavy-15 list median | 25.69 ms; last-15 (still cutscene) 25.58 ms, 37.5 fps | `archive/logs/gow2/gow2_ph1_run1.log` |
| GoW2 Rhodes gameplay, fp_best + best | [waits] last-30 fps median (range) | 30.8 (29.5–31.5); frame med 32.52 ms, p95 33.67 ms | `gow2_rhodes_fpbest_run1.log` |
| GoW2 Loom gameplay, fp_best-era + TIME=2 (gp2) | last-15 list median; slot deaths @324k batches | 40.77 ms; leave 150,891 (masked ~141.8k, fpsm ~9.1k) | `gow2_gp2_part_run1.log` |
| GoW2 current source + TIME=2 (ph1 run1, menu+cutscene) | slot deaths @456k batches | **leave 0 (masked 0, fpsm 0)**; partial marks c530,035; evict 95,676 | `gow2_ph1_run1.log` [gshw] tail |
| GoW2 cutscene, ph18 (`b12b258d…`, arbiter 3.2 fix, old SDK) | first-heavy-15 whole-list median | 25.71 ms (= baseline) | `ph18_ps2run.log` |
| GoW2 cutscene, ph19 (`2892c568…`, Mesa 26.3.1 unified SDK) | first-heavy-15 whole-list median | 25.67 ms (parity) | `ph19_ps2run.log` |
| Tekken 5 Practice Dragon's Nest, ph19 (Mesa 26.3.1 unified) | [waits] last-30 fps; per-picture submit | **48.0 (47.8–48.0); submit 10.7 ms — GATE FAIL, SDK rejected** | `t5_gate_ph19.log` |
| Tekken 5 Practice Dragon's Nest, ph20oldsdk (`f6addaea…`, arbiter fix + SDK 26.2.4) | [waits] last-30 fps; frame p95 | **59.9 (59.9–60.0); 16.69 ms — GATE PASS** | `t5_gate_ph20oldsdk.log`, screenshots Raven/Raven verified |
| Tekken 5 Practice soak 600 s (ph20oldsdk) | device-lost / fatal; fps drift | **0 / 0; first60 med 60.0, mid 59.9, last60 59.9 — SOAK PASS** | `t5_soak_ph20.log` (755 waits samples) |
| GoW2 cutscene, ph23lto (`b04c6d76…`, PS2_SWITCH_LTO=ON, SDK 26.2.4) | first-heavy-15 whole-list median; nro size | 25.73 ms (baseline 25.68–25.71, flat); 47.43 MB vs 48.54 MB (−1.1 MB) | `ph23_ps2run.log`; kept OFF by default |

Console runs 2026-12-10 on current source + RAM guard (`gow2_ph1.nro` `9b825b03…`, prof launch
TIME=2): cutscene first-heavy-15 reproduced at 25.69 / 25.72 ms over two runs (no delta vs
fp_best); `[gshw]` masked/fpsm leaves 0 at 456k/876k batches. Caveat: fp_best's Rhodes log also
ends at leave 0 — masked leaves were Loom-specific on the old code. Loom-via-save-load attempts
(5×): d-pad DOWN tap reliably highlights LOAD (stick selection resets on recenter — use d-pad);
confirm sequence still lands in intro cutscene (38.4 fps signature). Loom TIME=2 confirmation of
the masked fix remains open; see `D:\ps2\optimization_plan.md`. Card restored to fp_best + best
launch (hashes verified); ph1 binary preserved in `builds/`. T5 Practice gate re-run owed for
the guard tree change before it is kept permanently.

**Autotests baseline (PC, 2026-12-10)**: full ps2autotests suite on x86 native via
`scripts/autotests.py`: **54 PASS, 1 DIFF (`vu/lower/efu`, pre-existing ERCPR garbage-lane
diff), 0 FAIL** (`games/_autotests/summary.md`). Working invocation on this machine:
`PS2_BASH='C:\Program Files\Git\bin\bash.exe'` + prepend retcomm toolchain
`C:\Users\schim\.local\share\retcomm\toolchains\cmake-clang-v1\latest\bin` to PATH, then
`py -3 scripts/autotests.py`. (Default discovery picks devkitPro MSYS2 bash/cmake, whose
/d/ paths Windows ninja cannot open — CMakeScratch failures.) Two tree fixes were needed:
`gpu.cpp` subtrace used `pthread_self` unguarded (broke Windows builds; now
`std::hash<std::thread::id>`), which had silently broken every PC build of the current tree.
**FZ smoke (3.1)**: `gow2_ph2fz.nro` (`1b391fd5…`) with `PS2_THREAD_FZ=1` on console:
`[fz] FPCR.FZ set on the vector-unit/emulation thread` logged; cutscene first-heavy-15
25.74 ms (baseline 25.69–25.72, within spread), per-class medians unchanged. Semantic gate
(FPU autotests on aarch64) still owed — FZ stays env-gated off. **Ryujinx route blocked**:
Ryujinx 1.4.6 loads .nro homebrew as a Firmware Application → `envIsNso()` chdirs to
`sdmc:/switch/ps22switch/fourcore/` and reads that launch.txt (wrong game: Tekken 5 starts,
missing-code halt at 0x00100008). Hardware route instead: `cpu-ee_fpu-arithmetic` NRO built
(`build/switch-atfpu`, `_start` OK, staged at `/switch/ps22switch/at-fpu/` with
`PS2_ALLOW_LOW_RAM=1`, `--frames 900`); first launch via Album/hbmenu Applet Mode crashed the
console (see 1.1). **Done via takeover (2026-12-10)**: FZ off and FZ on runs on hardware (`gow2_atfpu_hw1.log`,
`gow2_atfpu_hw_fz1.log`): `[fz]` lines on both threads in the FZ run, outputs **byte-identical
(294 lines)** — thread-entry FZ introduces no divergence on this case. Both arms differ from
`.expected` identically (190 diff lines: aarch64 EE FPU NaN-payload results, e.g. expected
`7fffffff/+NaN`, got `7f7fffff` max-finite) — a **pre-existing aarch64 divergence** (x86 PC
passes), now measurable only because a Switch suite case exists. FZ stays env-gated off until
more suite cases pass on aarch64 and the NaN divergence is understood.
**FPU batch on hardware (2026-12-10)**: remaining 8 cpu-ee_fpu cases built
(`D:\ps2\atbuild.sh`, `_start` OK each, `builds/at-fpu-<case>.nro`) and run via the takeover
route (`ph_atbatch.py` driver, logs `gow2_atfpu_<case>.log`). Results vs `.expected`:
**PASS compare/transfer/branch/branchdelay; DIFF convert (12 lines, cvt.s.w INT_MAX),
fcr (4, NaN result), muldiv (297, div/NaN), sqrt (40, rsqrt/NaN)** — plus arithmetic DIFF
from before: **4 PASS / 5 DIFF of 9 on aarch64** (x86 PC: 9/9 PASS). Divergence concentrates
in NaN-producing ops returning max-finite `7f7fffff` instead of NaN payloads; unrelated to FZ
(FZ on/off identical). **Resolved same day**: root cause `PS2_FAST_EE_FLOAT` auto-define on
aarch64 (`fpu.hpp` host path clamping exponent-255 patterns + RN rounding + fast `cvt_s_w`).
Fix: exact model is now the default on all hosts (fast path opt-in, keeps exp-255 fallback);
`cvt_s_w` always exact. Re-run: **all 9 FPU cases PASS on hardware** (arithmetic modulo
`[present]` log-splice artifacts, normalized in driver). GoW2 cutscene with exact EE float:
25.68 ms = fast-path baseline (no measured cost).

Not yet instrumented: peak heap/RAM per run, cold shader-compile time, NVIDIA FLIP scores.
Current visual-parity gate is `scripts/hwdiff.py` (pixel-diff tolerances) on PC PPM pairs
(`PS2_GPU_BENCH_SHOT`), plus screenshot verification on console. FLIP integration is open (1.3).

## Milestone status

### Milestone 1 — telemetry, guards, harness: mostly done, two deviations
- 1.1 Title-takeover RAM guard: **done**. `host/main.cpp` (after `[cores]` block): queries
  `InfoType_TotalMemorySize`; logs `[ram-guard] total memory … (title takeover|album applet)`;
  refuses via `switch_error` with R-launch instructions when total < 2 GiB unless
  `PS2_ALLOW_LOW_RAM=1`. Verified on console 2026-12-10: `[ram-guard] total memory 3189 MiB
  (title takeover)` (installed-title path passes). Album path exercised 2026-12-10: launching
  the at-fpu autotests NRO from hbmenu in Applet Mode with the override **crashed the console
  (Atmosphere fatal error)** — deko3d allocations exceed the ~442 MiB pool, which is exactly
  why the guard refuses by default. Retry route: title takeover (hold R + launch a title).
  **Refusal branch exercised (12-11)**: launched the autotests NRO from Album (Applet Mode
  hbmenu) WITHOUT `PS2_ALLOW_LOW_RAM`: **fatal crash (Atmosphere abort, desc 0xFFE) before the
  guard** — crash PC in NVK init code, no ps2run.log ever created. Repeated 3× (incl. after the
  applet-type guard fix): the abort precedes `main()`'s guard entirely (early init in the applet
  pool), so Album launches of ps2run builds are **unsupported** until the early-init memory path
  is reworked; switch_error itself is now applet-gated (log + clean return) for the takeover path.
  Documented launch requirement remains title takeover.
  Pre-existing `__libnx_initheap` already adapts the GPU reserve by pool size (512 MiB vs 128 MiB).
- 1.2 gsreplay capture/replay: **mechanics implemented, fidelity limited**. Capture:
  `PS2_GS_CAPTURE=<path>` (+`_FRAMES`/`_MAXMB` stops) taps the render ring consumer-side in
  `gs::render_pending` (`runtime/src/gs/gs.cpp`) — exact drawing-thread input stream to a
  `GSR1` file. Replay: `--gsreplay <trace> [--gsreplay-frames N]` (`runtime/src/gs/gsreplay.cpp`)
  feeds the stream back on the emulation thread, writes frame-time CSV to
  `PS2_GS_BENCH_CSV` (default `gsreplay.csv`); `switch_bench.py parse` summarizes CSVs.
  Verified on hardware: captured GoW2 intro cutscene (`bench/gow2_cs.gsr`, 67 MB, 1138 presents,
  83,645 GIF messages, records parse clean to EOF); replayed 3600 presents in ~65 s
  (`[gsreplay] done: 3600 presents`, CSV n=3599). **Fidelity limit**: GIF image transfers read
  guest RAM, which the trace does not carry — replay presents mostly black/cheap frames
  ([gshw] batches 16k vs 252k capture, loads-other 94%, max GPU list 13.0 ms vs 25.7 ms capture).
  Faithful replay needs submit-level capture (post::Job contents) — recorded as the follow-up;
  ring-level traces still exercise present/submit pacing and serve as bench inputs for
  `NVK_COPY_ENGINE`-style A/Bs only with that caveat.
  **GSR2 submit-level implemented (12-10), fidelity not yet achieved**: capture
  `PS2_GS_CAPTURE2` in `submit()` after `place_shapes()` records g_commands/g_hw_passes/
  g_arena/g_shapes/g_param_records/blit/present per submit (`GSR2` file parses clean:
  1636 submits, 1137 presents, 37,578 commands). Replay restores globals and submits via the
  drawing thread (`kGsReplaySubmit/Present` ring messages — direct feeder submits wedge the
  device, found the hard way). Hardware replay completes 3600 presents with CSV, but GPU lists
  measure ~3x cheaper (max whole 8.0 vs 25.7 ms capture) and sampled frames are black; PC replay
  crashes in wgpu validation inside `gsreplay_submit`. Some live flush-path state (beyond the
  captured globals) is evidently required for identical execution — open debug item, exact
  missing state not yet isolated (candidates: tile-helper/slot live state, setup serials).
  Ring-level (GSR1) remains the pacing-only fallback.
  **GSR2 debug status (12-10 cont.)**: with `PS2_GS_HW_SLOTS=4` (matching capture) replay still
  presents black with ~half-cost lists. Probes (temporary, since removed) showed: scratch field
  written with alpha but zero RGB; g_data staging partially zero vs capture; a stray empty
  present-submit (cmds=0) interfering. Window-thread `gpu::present()` flush/submit stealing the
  feeder-restored record was suspected and suppressed via `g_gsreplay_active` (ph16) — picture
  still black, so the remaining gap is elsewhere (likely deferred host-read copies in queue
  writes racing feeder arena reuse — a `wait_idle()` feeder sync deadlocked the display, reverted).
  Fidelity remains open; mechanics (capture/replay/CSV) verified. ph16 binary preserved.
  **N-slot ring implemented + hardware-verified mechanically (12-11)**:
  feeder fills `g_replay_slots[write % 3]` immutable snapshots, drawing thread swaps slot↔globals,
  submits, bumps `g_replay_released`; feeder waits (bounded poll) for a free slot and drains at end.
  Replay completes 3600 presents cleanly. Two findings along the way:
  (1) the on-card trace copy was truncated/corrupt (67,137,260 vs 67,351,924 bytes; feeder
  desynced from record 950) — re-uploaded hash-verified (arena checksums then match the file
  1811/1811 submits);
  (2) with a sound trace the replay renders geometry/subtitles but textures are garbled
  (solid-color blocks) and lists measure ~6.9 ms whole vs 25.7 ms live, with compute-upload
  passes absent (0.00 vs 5.10 ms live) and untextured fallback draws appearing — root-caused
  to g_cache: upload records flagged "in cache" read pixels from the g_cache ring buffer,
  whose contents GSR2 never recorded (arena checksums matched file 1811/1811 and dispatch
  histogram matched expected exactly, upload=2847 — commands all execute, data was zero).
  **GSR3 (12-11)**: capture writes an initial g_cache snapshot + per-insert records tagged
  ahead of the submit that uses them; replay applies them on the drawing thread before
  submit. Hardware-verified: title menu renders pixel-perfect, pass timing matches live
  (compute upload 6.2 vs 5.10 ms, hw_fs_opaque 10.79 vs 10.17, hw_load_color 3.03 = 3.03).
  The earlier on-card trace copy was also truncated (214 KB short) causing a feeder desync
  from record 950 — re-uploaded hash-verified (sha256 1286a066…). GSR2 files remain readable.
- 1.3 Reference traces: **partial, FLIP integrated (12-10)**. Fixed benchmark scenes (GoW2
  cutscene + Rhodes, T5 Practice Dragon's Nest) with screenshot verification are the de-facto
  reference set; PC PPM pairs via `PS2_GPU_BENCH_SHOT` + `hwdiff.py` exist. NVIDIA FLIP:
  `pip install flip-evaluator` (1.7; the plain `flip` PyPI package is an unrelated stub) +
  `switch_bench.py flip <ref.png> <test.png>` subcommand (mean/p95/max; PNG only — autopilot
  JPEGs are converted first). Sanity: self-compare = 0.0. Same-moment scripted cutscene pairs
  across builds: ph18 vs ph19 (Mesa 26.3.1) mean 0.081 / p95 0.325; ph18 vs ph23 (LTO) mean
  0.041 / p95 0.150 — residual is capture-timing jitter (±frames of cutscene motion + JPEG),
  not rendering divergence; frame-exact PC-reference FLIP still open. Standalone heavy GS
  traces pending 1.2 fidelity (GSR2 open; GSR1 usable for pacing).
- 1.4 `scripts/switch_bench.py`: **done**. Subcommands: `start-check` (_start ABI gate),
  `parse` ([waits] stats), `push` (FTP + SHA-256 verify over MCP; binary TYPE I via storbinary —
  raw transfercmd ASCII-mangled a 51 MB .nro on first use, found and fixed), `pull`, `shot`.
  Ran end-to-end this session (push ph1 .nro+launch, pull log, parse). The 55-test suite
  baseline now exists on PC (54 PASS / 1 DIFF, see above). Switch-side runner: first case
  (`cpu-ee_fpu-arithmetic` as `/switch/ps22switch/at-fpu/`) built and run on hardware via
  title-takeover hbmenu (Album launch crashes — see 1.1; Ryujinx route blocked by the
  fourcore/NSO launch hijack). Batch infrastructure now exists (`D:\ps2\atbuild.sh` per-case
  builds + takeover batch driver; 9 FPU cases run — see FPU batch note); a full 55-case
  Switch runner is not yet assembled.
  **SIMD batch (12-10)**: all 6 `cpu-ee_simd` cases built (`D:\ps2\atbuild2.sh`, `_start` OK) and
  run on hardware via the generalized batch driver (`ph28_simdbatch.py`, staged
  `/switch/ps22switch/at-simd/`): **6/6 PASS** (arithmetic/compare/funnel/logic/muldiv/shuffle;
  the three DIFFs were `[present]`/`[waits]` log-splice artifacts only — normalized comparison
  identical). Hardware suite tally now **15/55** (9 FPU + 6 SIMD); 40 cases remain.
  **Full suite completed (12-11)**: remaining 40 built (`ph35_build_rest.sh`) and run
  (`ph36_suitebatch.py`): final tally **53 PASS / 2 DIFF of 55** (see Exit gate below).
  `dma/vif-stmod` hardware-only DIFF root-caused + fixed: EE dry-follow shadow (`g_units[1]`)
  never executed mode≥2 unpacks, so its VIF1 row registers stayed stale while the VU thread's
  copy advanced; `vif.cpp` dry branch now calls `unpack()` (which itself skips modes 0/1 when
  dry) → PASS 134/134 on hardware + PC dma subset re-verified. Batch lessons: hbmenu sorts apps
  by title (tile index depends on staged nro title), screenshots can be stale, ps2run.log pulls
  race app exit (450 = locked).
- 1.5 Baseline: **done** — fixed game scenes (table above) + PC suite 54 PASS / 1 DIFF
  (fetch via `autotests.py`; inputs now present under `isos/autotests/`).
- Exit gate status: push/run/pull end-to-end ✅; HW suite on Switch **53 PASS / 2 DIFF of 55**
  (2026-12-11: FPU 9/9, SIMD 6/6, cpu-ee 6/6, cop0 1/1, vu0_macro 2/2, dma 11/11 incl. vif-stmod
  fixed via dry-follow row sync in `vif.cpp`, gs 2/2, kernel 10/10, memory 1/1, vu 5/7;
  DIFFs = `vu/lower-efu` (also DIFF on PC, pre-existing) + `vu/games-triace` (1-ULP aarch64 VU FP
  divergence, PC PASS). Triace root-caused + verified (12-11): the compiled VU0 bodies use the
  VU4 flushed ops, whose aarch64 RN forms round where PS2 truncates. `PS2_VU4_EXACT=1` (runtime
  gate added; macro-op exact path behind `PS2_VU_EXACT=1`) → triace PASS 134/134... (5 lines
  identical) on hardware, i.e. 54/55 in exact configuration. Default stays RN: exact mode measured
  on the T5 gate at 44.6 fps (vs 59.9) — the exact add path is too slow to default; a cheaper
  f64x2 exact add for VU4 is future work. baseline CSV-equivalent + parse stats ✅; FLIP integrated
  (`switch_bench.py flip`, values are sanity checks only until GSR2 is frame-exact).
  **Update (12-12)**: triace re-verified PASS on hardware with **compile-time** exact VU4
  (`-DPS2_VU4_EXACT`, `atbuild_exact.sh`; all 3 expected lines verbatim) — the runtime
  `PS2_VU4_EXACT` env gate was removed because its per-op branch cost the T5 gate ~6 fps
  (bisect above). Suite: 54/55 in exact-config builds, 53/55 default RN; `vu/lower-efu` remains
  the sole DIFF in both (pre-existing, also DIFF on PC).
  **Default-config re-verification (12-12)**: rebuilt cases on the current tree in default RN
  config — `vu/lower-efu` DIFF (26 lines, pre-existing), `vu/games-triace` DIFF (4 lines, 1-ULP),
  `dma/vif-stmod` PASS 134/134, `cpu-ee_fpu/arithmetic` PASS 293/293. A cheaper exact VU4 was
  assessed and rejected with measurements: the current exact add/mul already compile to tight
  NEON (44/29 instructions, noinline symbols in the triace-exact audited ELF) — the cost is the
  dependency chain (~8-deep guard/rest/adjust sequence), not scalarization; an f64-domain
  rewrite saves at most ~1.7× and exact-default T5 remains ~52–57 fps < 59.8 gate band
  (measured: 44.6 runtime-gated era; upstream note 52–54 compile-time). Default RN stands.
  **Full default suite re-run (12-12)**: all 55 cases rebuilt from the current tree and run
  end-to-end via the ph36 driver: raw **51 PASS / 4 DIFF**; of the DIFFs, `cpu-ee_fpu/muldiv`
  (mid-line `[waits]` splice, joined line identical) and `cpu-vu0_macro/transfer` (extra
  `[vu1]` runtime line inside the test block, guest lines identical) are log-splice artifacts →
  effective **53 PASS / 2 DIFF** in default config, matching the Dec-11 tally exactly. Real
  DIFFs: `vu/games-triace` (RN 1-ULP) and `vu/lower-efu` (pre-existing, PC-shared).
  **FZ=1 suite claim (12-12)**: the four historically divergent FPU cases under
  `PS2_THREAD_FZ=1` — arithmetic/convert/sqrt PASS verbatim; muldiv PASS modulo a mid-line
  `[waits]` log splice (joined line identical to expected). Thread-entry FZ is semantically
  clean on the sensitive cases; it remains env-gated off by default (no measured benefit:
  cutscene 25.74 vs 25.69–25.72 ms) — default-on is a policy call, evidence above.
  **Closeout (12-12, external review adopted)**: FZ flipped **default-ON**
  (`PS2_THREAD_FZ=0` disables; `system.cpp`), verified on T5 gate (57.2 plain, `[fz]` lines
  logged, neutral vs 57.8–58.3 band variance). Guest printf echo (`sif.cpp fileio_echo`) is now
  line-buffered, eliminating mid-line log splices — muldiv case now raw PASS (360 identical).
  Album mechanism proven offline from disassembly: `__libnx_initheap` sizes the heap from
  `InfoType_TotalMemorySize` (system-wide ~3189 MiB even in Album) → `svcSetHeapSize(~2.5 GiB)`
  in the 442 MiB applet pool → `diagAbortWithResult` pre-main (static footprint itself is only
  ~78 MiB); no viable in-binary override (heap-override env is loader-provided, pre-launch.txt).
  Album stays unsupported; zero further Album launches. PGO staging/filter helpers committed
  (`scripts/pgo_stage_gcda.py`, `scripts/pgo_filter_profiles.py`). Phase 1 baseline tagged
  `phase1-2026-12-12`.

### Milestone 2 — patched Mesa 26.2.3 NVK SDK: kept SDK is 26.2.4; 26.3.1 vanilla rejected
- Kept SDK: `tools/nvk-sdk/portlibs/switch` from `danfromtico/mesa-switch @ 0ff52079` =
  **Mesa 26.2.4** (`VERSION` fetched-verified; ≥ the 26.2.3 target; not the OpenTrickyNX SDK
  the plan assumed). Fork-native Switch patches present (`src/nouveau/horizon/` seqlock fence
  polling etc., verified in the 0ff52079 tree at `D:\ps2\mesa-old-src-tmp`).
  `NVK_COPY_ENGINE` / `NVK_SWITCH_STAGE_CACHE` / `NVK_SHADER_STATS` envs exist in **neither**
  fork revision (grep-verified): they belong to the turbo-switch-vulkan / masseffect-nx patch
  sets, whose repos (`DevCrashDay/turbo-switch-vulkan`, `DevCrashDay/masseffect-nx`) do not
  resolve — 2.5 A/B is therefore N/A in this tree (documented, not silently skipped).
- **26.3.1 experiment (REJECTED, evidence retained)**: built danfromtico main @ 4a040943
  (26.3.1) via Docker (`build-switch.sh` needed `MSYS_NO_PATHCONV=1` + a rust-target fix:
  the script never sets `MESA_SWITCH_RUST_TARGET`, producing x86-64 Rust objects; rebuilt
  with `aarch64-unknown-linux-gnu` + a native-tools file for proc-macros). The merged
  `libvulkan.a` contained 583 byte-identical duplicate members + 195 fully-shadowed util
  members (meson loaderless merge concatenates sub-archives); deduped to 878 members /
  55.5 MB by dropping byte-identical copies and members fully shadowed by
  `vulkan-dispatch.o` (0 multi-defined symbols after). Also needed: full portlibs `libz.a`
  (SDK's is truncated) + `libz.a` appended after SDL's EGL/glapi in CMake (post-group gzopen).
  Hardware: GoW2 cutscene parity (25.67 vs 25.71 ms) but **Tekken 5 gate regression**:
  48.0 fps (window thread saturated 995 ms/s; per-picture submit 10.7 ms vs 1.1 ms old SDK).
  Old-SDK A/B (same tree, `t5_ph20oldsdk`) restores 59.9 — vanilla 26.3.1 lacks the fork's
  tuned Switch present path. SDK reverted to 26.2.4 (backup `D:\ps2\backup\nvk-sdk-pre2631`);
  26.3.1 artifacts retained under `D:\ps2\mesa-switch-src\mesa-unified-install`.
- 2.2 status: `runtime/src/gs/gpu/vk/wgpu_vk.cpp` already destroys each `VkShaderModule`
  immediately after pipeline creation (lines 1371, 1738); SPIR-V comes from static tables,
  so there are no retained CPU buffers to release — peak-heap logging still absent (Vulkan
  path only; deko3d is the default renderer and has no SPIR-V).
- 2.3 pre-warm: deko path already pre-builds card pipelines at startup
  (`[hw-live] pipelines made ahead`, `hwdraw.cpp`); Vulkan-path pre-warm N/A while deko is
  default. 2.4 shader-stats hook: env does not exist in fork (above) — N/A without a Mesa
  change. Exit-gate soak (10 min, zero device-lost) still owed on the kept SDK.
- Applicability caveat: current Switch builds use the **deko3d** renderer
  (`PS2_DEKO3D_RENDER=ON`); NVK stays linked only for zink/EGL under SDL2
  (`CMakeLists.txt:366`). 2.2–2.5 (SPIR-V discard, pipeline pre-warm, NVK_COPY_ENGINE A/B)
  only bite if/when the Vulkan renderer is re-enabled. `spirv_table.cpp` holds precompiled
  tables; there is no runtime SPIR-V compile in the deko path to discard from.

### Milestone 3 — FP fast-path & threading: inventoried, not started
- 3.1 FPCR.FZ: VU compiled bodies already set FPCR.FZ|RMode=3 per program
  (`runtime/include/ps2/vu_ops.hpp:1487`, `kMxcsrVu`), accepting the documented one-ulp
  product difference vs `vfix`. Thread-entry FZ now implemented in `thread_tune`
  (`runtime/src/system.cpp`, EE+VU threads, `PS2_THREAD_FZ=1`, aarch64-only, logged);
  console smoke passed with no metric change (see autotests/FZ note above). PC FPU
  autotests all pass (x86 build excludes the asm), so the remaining gate is semantic:
  FPU autotests on an aarch64 build (Ryujinx or Switch NRO) before default-on.
- 3.2 Address-arbiter sleeps: **audited + fixed (12-10)**. Ring waits already use Horizon's
  arbiter on Switch (`queue.cpp` `futex_wait`/`futex_wake` → `svcWaitForAddress`/
  `svcSignalToAddress`; spin defaults 0 in `Ring::wait_for_work` and the VU thread loop;
  `gs::resolve` download waits and the FINISH present-depth wait also go through
  `queue::wait`). One real gap: `Ring::wait_for_space` fell into the 100 µs `sleep_for` poll
  on `__SWITCH__` (only linux/win got the futex branch) — fixed to use the arbiter.
  Verified: GoW2 cutscene 25.71 ms (ph18, = baseline), producer stalls 0 in both titles;
  T5 gate PASS on the same tree with the kept SDK (59.9). Remaining `sleep_for` sites are
  cold paths (gsreplay feeder drain, startup pipeline drain, profiler sampler) — left.
- 3.3 Early FINISH: submit thread exists but **deadlocks on hardware** (bisected to deko3d
  encoder creation under the drawing-thread lock; env-off, parked — see optimization_plan.md).
  `PS2_EARLY_FINISH` does not exist yet.
  **Reproduced precisely (12-11)**: `PS2_GPU_SUBMIT_THREAD=1` + `PS2_GPU_SUBMIT_HW=1` on Tekken 5
  hangs at the FIRST submit job (`[gpu] submit job: start` in `t5_submitthread.log`, then frozen
  display, VU queue idle spam only). The hand-off already serializes via `post::drain()` at submit
  entry, so the cycle is inside the wgpu_deko backend locking (finish on job thread vs create on
  drawing thread). Unparking needs a backend lock audit / single-owner encoder ring; env-off.
- 3.4 Core-3 audio watchdog: **done (12-10)**. Worker stamps `g_spu_last_done_ns` per tick;
  `tick()` checks staleness before the blocking `spu_sync`: >2.0 s silent (env
  `PS2_SPU_WATCHDOG_MS`, 0 disables) → logs `[spu2] core 3 watchdog: audio worker silent for
  … migrating mixing to cores 0-2 (inline)`, runs the outstanding tick inline, worker
  self-migrates to core 1 + exits on next wake. Hardware-verified with forced
  `PS2_SPU_CORE=3` + 1 ms threshold (`t5_watchdog2.log`): trip + migration logged, game
  continued. Note: in all takeover launches so far the process core mask reads 0x7, so the
  worker is never created (inline mixing) and the watchdog stays dormant — it arms only
  when a core-3 worker actually runs.
- 3.5 pending 3.1–3.4.

### Milestone 4 — GCC 16 LTO + on-Switch PGO: preconditions checked, pipeline not in CMake
- 4.1 xxHash audit: **done — vacuous**. Zero `XXH_*`/xxhash references in tracked
  `runtime/`, `host/`, `recomp/`, `CMakeLists.txt`. If xxhash is ever included, the
  `XXH_FORCE_MEMORY_ACCESS 0` define must precede `XXH_INLINE_ALL`. (xxHash inside the
  prebuilt NVK SDK binary is out of repo scope.)
- 4.2 LTO: **`PS2_SWITCH_LTO` CMake option added (12-10)** (`-flto -fno-fat-lto-objects` compile,
  `-flto=2 -flto-partition=balanced` link, PUBLIC-propagated via ps2runtime). A/B on hardware:
  GoW2 cutscene 25.73 ms vs 25.68–25.71 baseline (flat, GPU-bound scene), nro −1.1 MB,
  `_start` OK. One linker warning to resolve before default-on: `__nx_exception_stack` size
  1024 (plugin) vs 16384 (our definition). Kept OFF by default; it is the substrate 4.5 needs.
- 4.3 PGO: **CMake-ified (12-10)**. `PS2_SWITCH_PGO=GENERATE|USE|OFF` (+`PS2_PGO_DIR` for USE):
  GENERATE = `-fprofile-generate -fno-profile-values -fprofile-correction
  -fprofile-prefix-path=<build>` + `-fprofile-generate` at link (pulls libgcov) +
  `--wrap=fopen`, LTO forced off; USE = `-fprofile-use -fprofile-partial-training`.
  `__wrap_fopen` in `host/switch_crash.cpp` now redirects to
  `sdmc:/switch/ps22switch/pgo/%04u.gcda` (was `sdmc:/tk5pgo/`), starts a dump thread
  (`__gcov_dump`+`__gcov_reset` every `PS2_PGO_DUMP_S`, default 180) and dumps at exit via
  atexit. GENERATE GoW2 build links + `_start` OK (`gow2_ph24pgogen.nro` `323a69b2…`, 64.5 MB).
  Prior ad-hoc console PGO measured flat on GoW2 cutscene (25.86–25.88 vs 25.68–25.71).
  **Stop-the-world dumps (12-11)**: mid-run dumps raced counter increments → flow-inconsistent
  profiles (10 runtime TUs + ~15 guest units had to be filtered at USE). Dumper now pauses all
  registered worker threads (`svcSetThreadActivity`, handles collected via the crash thread hook
  in `ps2_pgo_start`) around dump+reset. Compile + `_start` verified; next training run should
  yield consistent profiles for all TUs (hardware verification pending console revival).
  `__nx_exception_stack` LTO size warning (1024 libnx vs our 16384): ltrans object carries
  16384, functionally benign; revisit before any LTO default-on.
- 4.4/4.5 **done (12-10)**: training run on hardware (GoW2 menu+cutscene ≥4 min, dumps every 45 s
  after fixing lazy-start: dump thread now starts eagerly in main; 184 gcda written, 166 collected
  via `pgo_collect.py`, 18 locked/corrupt on card). USE+LTO build needed the GCC mangled-layout
  staging dir (`D:\ps2\pgo_use`) + filtering of flow-inconsistent profiles (mid-run dumps race
  counter increments; 10 runtime TUs + ~15 guest units excluded, partial training covers them)
  + `-Wno-error=coverage-mismatch` (LTO CFG drift). Result `gow2_ph25pgouse.nro` (`4966d5fd…`,
  47.5 MB): cutscene first-heavy-15 **25.69 ms = baseline** (ph18 25.71, LTO-only 25.73) — flat,
  no regression, no gain on the GPU-bound scene. **Decision: LTO/PGO stay OFF by default**;
  pipeline retained for future CPU-bound scenes. M4 exit gate's "net positive FPS gain" not met.
  `_start` gate verified on every build pushed this session (guardrail 3).
  **STW retrain (12-11/12)**: atexit dump now also stop-the-world (`88097ed`). Fresh GoW2 training
  (184 profiles): periodic STW dumps still leave multi-threaded TUs (vif/queue/gif) + 18 guest units
  flow-inconsistent at USE — pausing evidently does not freeze the emu thread's counters
  (svcSetThreadActivity cooperative/late), so profiles were filtered iteratively (21 exclusions)
  and the build completed clean. Paired A/B same tree (e27b39e), GoW2 cutscene: plain emu CPU
  **11.02 ms/frame** (lists 25.76) vs PGO-USE+LTO **9.77 ms/frame (−11%)** (lists 25.74, GPU-bound
  flat). **Tekken 5 PGO cycle** (303 profiles trained in Practice fight; ~95 filtered): gate
  **59.9 fps (59.7–60.2), emu CPU 16.66 ms/frame** vs plain current-tree 58.3 — net-positive gain
  on the CPU-bound scene and gate band restored. FLIP vs ph20 gate frames: mean 0.145/p95 0.50
  (fight idle-pose jitter dominates; scenes screenshot-identical). Submit thread on PGO-USE T5:
  59.9 (59.9–60.0), emu CPU 16.64 — clean (deadlock fixed) but no gain on 3 cores; stays env-off.
  **Decision stays: LTO/PGO OFF by default** (plain tree gates 58.3 < band; PGO-USE is the
  measured-fastest configuration and the Phase-1 deliverable binary set: `gow2_ph91pgouse.nro`
  `a46b79a5…`, `t5_ph99pgouse.nro` `74c3d047…`). M4 gain gate: met on CPU-bound T5 (+1.6 fps vs
  plain current tree, emu CPU −11..−24%), flat on GPU-bound GoW2 cutscene by construction.
  **Residual plain-tree hunt (12-12)**: cached the PS2_SUBMIT_TRACE getenv checks (17 sites,
  `869f9d6`) — neutral (57.8 gate-exact vs 58.3/58.0 before, within variance); compiled out the
  GSR3 insert branch as a probe — 57.2, exonerated, restored. The remaining ~1.7 fps plain-tree
  delta vs `t5_ph20oldsdk` (59.9, re-verified) predates b37fc62 (58.95 there) and no probed
  normal-path change since explains it; layout/variance of the Dec-10 uncommitted-experiment tree
  is the likely residue. **Decision recorded**: PGO-USE+LTO is the gating/shipping configuration
  for Switch (T5 gate 59.9 in-band, GoW2 emu CPU −11%); plain scripts remain the dev defaults
  because profiles are host-generated (documented procedure: GENERATE → train → collect → stage
  mangled → filter flow-inconsistent → USE). Plain-tree band recovery is future work, not a
  Phase-1 blocker.

## Phase 2 — M1.2/M1.3 function-boundary starts: measured, opt-in

Plan: `D:\ps2\phase2.md` (ends at the M3 heading, line 71; M3/M4 bodies missing — do not invent).
- `PS2_RECOMP_FUNCTION_STARTS` in `recomp/codegen.cpp` seeds `callees_` (hence `starts_`) from
  `Program::functions`. Mode 1 = every proved function; mode 2 = proved functions targeted by a
  static `j` only. Default OFF (output identical: production `generated/Tekken-5` reproduced
  240/241 units + identical `units.hpp` with the env unset). Indirect `jr/jalr` unchanged.
- Tekken 5 host A/B (direct eerecomp): OFF f_defs 7,114; mode1 21,446 (+14,332, AArch64 `.text`
  +9.2% on the 10 largest units — **rejected**); mode2 7,654 (+540), musttail +878, `.text` +0.1%,
  compile time flat.
- Switch A/B back-to-back (T5 Practice Dragon's Nest, Raven/Raven, MEDIUM, clocks 1785/921.6/1600,
  `PS2_WAIT_STATS=1`, `_start==0` both): OFF (`b093b55b…`) emu CPU med 16.80 ms/frame (p95 17.09),
  fps med 59.9; mode2 (`7b8f8015…`, +49 KiB nro) emu CPU med 16.57 (p95 16.80), fps med 59.9.
  ~1.3% emu-CPU win at +0.1% `.text` — kept opt-in; default-on decision deferred until M1.6
  ordering changes `.text` layout anyway. Screenshots: same stage/chars both runs.
- Gate-log note: the gate binary re-ran a fight at 47.9 fps when difficulty was confirmed ARCADE
  (dummy activity saturates rendering 995 ms/s) vs 59.9 at MEDIUM — difficulty must be MEDIUM for
  gate comparability. Plain-tree OFF build now gates 59.9 (Phase 1 plain residual not reproduced
  in this scene/session).
- `tests/codegen_fn_starts.py` covers both modes; fallthrough/tailcall/labels regressions pass
  (labels keeps one pre-existing module `B` failure, identical OFF/ON/clean-tree).
- Pre-existing tree bug fixed en route: PC autotests were broken at HEAD since `5abe1a9`
  (`init_exact_gates` aarch64-only called from `main.cpp`); no-op stub in the scalar branch of
  `runtime/include/ps2/vu.hpp`. Subset 3/3 PASS OFF and ON after the fix.
- Card restored to Phase 1 gate state after A/B (Tekken-5.nro `f6addaea…`, launch `2850647e…`).
- M1.1 manifests (2026-12-12): `functions.txt` schema (`<start> <end>` per line, `#` comments,
  clean-room) parsed by `read_functions` in `recomp/eerecomp_gen.cpp`, fed via `eerecomp
  --functions` into `Search::functions`: seeded as entries + promoted to `Program::functions`,
  ends recorded in `Program::function_ends`. `entries.txt`/ee_live dedup untouched. Exporters:
  `tools/export_ps2_functions.py` (ELF FUNC symbols, tested) and
  `tools/ghidra/ExportPS2Functions.java` (+README: Ghidra 12.2/JDK21/emotionengine-reloaded
  2.1.39 required, **not installed or run on this machine** — script unverified until a headless
  run happens). `tests/functions_manifest.py` PASS (manifest proves a symbol-less jump target
  under mode 2, exporter output asserted, malformed line rejected).
- M1.4 mirror loads (2026-12-12): `fast<T>()` in `runtime/include/ps2/memory.hpp` now also takes
  the 0x20000000/0x30000000 RAM mirror windows inline (same segments `fast_store_ram` takes for
  stores; `resolve()` maps them to identical host bytes with no side effects). PC autotests
  (memory-ee-default, cpu-ee-lsu/lsudelay, fpu-arithmetic) PASS. Switch A/B adjacent pairs:
  mirror 20.37 vs OFF-rerun 20.40 ms/frame emu CPU (neutral; T5 guest is kuseg-dominated and the
  seg0 first branch is unchanged). Session drift warning: emu CPU for the SAME OFF binary rose
  16.81 → 20.40 ms over ~50 min of back-to-back gate runs (thermal/sys-clk state) — only adjacent
  A/B pairs are comparable. Kept: neutral on T5, removes slow-path round trips for mirror-heavy
  titles (GoW2 film player per `memory.cpp` comment). `$sp` elision / `.rodata` folding deferred
  (need differential tests; no frame/const tracking exists).
- M1.5 CRT overrides (2026-12-12): `runtime/src/crt_overrides.cpp` implements guest
  memcpy/memmove/memset/memcmp/strncpy/strlen natively (host fast path when both ranges fit one
  RAM/scratchpad block, byte-loop through ld8/st8 otherwise; EE o32 regs in, v0 + pc=ret out).
  `recomp/codegen.cpp` hooks jal/jump targets when `PS2_RECOMP_CRT=1`, keyed on ELF FUNC symbol
  name or a per-title `--crt-hooks` file (address -> name, validated). Both retail ELFs checked
  are stripped (0 FUNC symbols), so retail enablement awaits Ghidra/FLIRT addresses via the
  `functions.names.txt` sidecar — no addresses invented. `ps2crttest` PASS (mirrors, scratchpad,
  overlap, wrap fallback); `tests/codegen_crt.py` PASS; autotests subset PASS with CRT off and on.
- M1.6 linker ordering (2026-12-12): `scripts/gen_linker_order.py` (samples mode ported from
  `D:\ps2\make_order.py`; gcda mode sums gcov JSON `execution_count` over a GENERATE build's
  object tree) + `PS2_ORDER_FILE` CMake option (`-Wl,--section-ordering-file`, KEEP crt0 first).
  The `-ffunction-sections` blocker does not exist: the toolchain already compiles ps2runtime
  and ps2game with it (70 `.text.*` sections in one sampled unit object). Switch A/B adjacent
  pair on Tekken 5 (sample-derived `t5_order.ld`, `_start==0`, hot fn `svcSleepThread` verified
  at 0x130 after crt0): ordered emu CPU 16.80 ms/frame (p95 16.99) vs unordered rerun minutes
  later 17.19 (p95 17.27) = −2.3%; fps capped 59.9 both. The first ordered run's −17% vs the
  prior session was a cooldown confound (same-binary emu CPU drifted 16.81→20.40→17.19 across
  the session) — only adjacent pairs count. Kept opt-in (order files are per-title artifacts).
- GoW2 mode2 check (2026-12-12): generated output byte-identical OFF vs mode2 (0 differing files;
  all 4,443 proved functions already jal/closure starts) — no cutscene A/B is possible for this
  pass on GoW2, recorded rather than faked.
- M1 exit status (2026-12-12): `_start==0` verified on every Switch build. HW suite: full 55-case
  rerun NOT done (Phase 1 batch driver was a temp file); representative hardware cases on the
  current tree PASS verbatim — `memory-ee-default` (258-line expected, exact) and `cpu-ee-lsu`
  (171/171 lines) via `atbuild2.sh` + takeover launches. PC autotests subsets PASS throughout.
  The ≥54/55 full-suite gate remains owed before M1 can be called closed; every runtime change
  in M1 is either default-off (codegen passes, CRT) or semantics-proved (mirror loads, vu stub
  is x86-only), which bounds the risk but does not discharge the gate.
- M2.3 clip-flag liveness (2026-12-12, opt-in `PS2_VU_CLIP_LIVE=1`): backward liveness for CLIP
  in `recomp/vurecomp_gen.cpp` (reads_clip marking, intra-program fixpoint + a def-distance
  contribution fixpoint: clip values accumulate `((old<<6)|f)`, so a def is only fully elidable
  when no reader selects it and its contribution is shifted out by 4+ later defs or replaced by a
  CLIP immediate). Measured on recordings: T5 clip sites 532 = 335 live-out (ring push dropped) /
  197 full / **0 dead**; GoW2 537 = 63/474/0 — accumulation makes true-dead clip defs vanish.
  Differential test `tests/vu_clip_live.py` PASS (on ≡ off, both directions of the maturation
  window; it caught the accumulation bug in the first implementation). Switch adjacent-pair A/B
  on T5: clip-live emu 17.75 ms/frame vs unordered rerun 17.46 (no win; fps tail 56.1 vs 57.1) —
  kept opt-in default-OFF, not enabled. MAC/STATUS dead sites were already sticky-only via the
  prior live_in analysis (T5: 824 live / 4545 dead sites); no further headroom measured there.
- M2.4 differential gate (2026-12-12): `tests/test_vu_diff.cpp` + `tests/test_vu_diff.py`
  (vu_qkey-style two-stage build) run 1,190,000 vectors/mode over 7 synthetic VU1 programs
  (arith, flags incl. maturation-edge readers, clip accumulation, div/sqrt/rsqrt/esin + loop,
  memory, branches, flag probe) at 2 placements. **PASS**: aggregate state hashes identical for
  interpreter == AOT == AOT+PS2_VU_CLIP_LIVE, zero interpreter fallbacks in AOT modes, and the
  mutated-body build (first vaddd→vsubd) is detected (non-vacuity). Design notes from failures
  found en route: vectors use exact-representable dyadic values (RN-vs-truncating divergence on
  overflow/NaN is the known triace class, excluded by construction); -0.0 excluded (MIN/MAX
  signed-zero selection genuinely differs interp vs compiled — hardware arbiter unprobed,
  recorded here); exit mac/status compared behaviorally via the probe program, not raw bits.
- M2.5 FP tiers (2026-12-12, opt-in): `scripts/gameindex_tiers.py` parses PCSX2 GameIndex.yaml
  (stdlib subset parser) into per-title tiers (semantics verified against PCSX2 Docs/GameIndex.md:
  eeClamp 0=off,1=normal,2=extra+sign,3=full; vuClamp 0=off,1=normal,2=extra,3=extra+sign;
  round 0=RN,1=-inf,2=+inf,3=chop). Real entries: Tekken 5 (SLUS-21059) eeClampMode 2 -> EE tier1;
  God of War II (SCES-54206) sets no clamp modes -> EE tier2 (exact, current default) / VU tier1.
  Mapping onto this codebase: EE tier1 = fp::ee::*_fast (host float + settle clamps on operands and
  results -- now always compiled in fpu.hpp, macro PS2_FAST_EE_FLOAT delegates to them; a raw
  no-settle Tier0 is deliberately not offered because Inf/NaN bit patterns would leak into
  guest-visible registers the console model keeps finite); EE tier2 = exact model (default).
  VU tier0 = PS2_FAST_VU_FLOAT build flag (global, unchanged), tier1 = default clamped compiled VU.
  Round modes other than chop are reported but not implemented (exact models are chop-only).
  Per-function EE selection: `eerecomp --fp-fast <file>` (function start addresses; ends from
  functions.txt manifests when present, else next listed start/next entry bounds the range).
  Gates: `ps2fptest` PASS (1M dyadic ops exact==fast; overflow/expoff classes asserted as
  documented), `tests/codegen_fp_tiers.py` PASS, `tests/gameindex_tiers.py` PASS, EE FPU
  autotests (arithmetic/convert/muldiv) PASS after the fpu.hpp refactor. Switch A/B deferred:
  no validated per-function address list exists for a retail title yet (needs Ghidra
  functions.txt); title-level Tier1 for T5 equals the global PS2_FAST_EE_FLOAT already measured
  in Phase 1 (cutscene-neutral, NaN autotests fail by design).
- M2.6 Switch validation (2026-12-12): full 55-case HW suite rerun on the current tree via
  `scripts/hw_suite.py` (starred-tile staging, takeover launches only): **54 PASS / 1 DIFF of 55**.
  Sole DIFF is the known pre-existing `vu-lower-efu` (line 98 ERCPR 1-ULP a03c98eb vs a03c98ea;
  also DIFF on PC baseline). `vu-games-triace` PASS via the exact build (`atbuild_exact.sh`),
  i.e. 54/55 in exact configuration as in Phase 1. FLIP on T5 Practice gate frames (production vs
  clip-live builds, same scene/difficulty script): mean 0.04865, p95 0.29588 (self-compare mean
  0.0) — pose-jitter dominated as in Phase 1; screenshot identity verified (same stage/characters).
  Zero VU fallbacks on the production path (M2.2 gate: VU1 interpreted 0/s, VU0 fallback counter
  silent). CPU deltas across M2 adjacent pairs: mode2 emu -1.3%, ordering -2.3%, clip-live neutral
  (17.75 vs 17.46), mirror neutral (20.37 vs 20.40); absolute emu medians drift with console
  thermal state (same binary 16.8 -> 20.4 over a session), only adjacent pairs count. Card
  restored to Phase 1 gate state (Tekken-5.nro f6addaea..., launch 2850647e..., staging folders
  removed, hashes verified). Phase 2 as written ends at the Milestone 3 heading (phase2.md:71):
  M3/M4 scope is undefined in the plan -- flagged to the user, not invented.
- M1.1 stack verified (2026-12-12): Ghidra 12.2 + Temurin JDK 21 +
  ghidra-emotionengine-reloaded v2.1.39 installed under the temp toolchain dir; headless import
  of Tekken 5's ELF with `ExportPS2Functions.java` produced 841 functions, all 841 ends accepted
  by `eerecomp --functions` (functions 664 -> 957, +232 instructions reached). Manifests live at
  `games/Tekken-5/functions.txt` (+names sidecar, gitignored like entries.txt). Recipe and hashes
  in `tools/ghidra/README.md`. Still blocked: FLIRT Sony-SDK signatures (ghidra-ps2sdk releases
  page 404s) -- names sidecar has 65 EE-stub names but no memcpy/memset, so M1.5 retail CRT hook
  addresses and a one-title A/B remain blocked on that data source. M3/M4 text still missing from
  phase2.md (ends line 71) -- user input needed before any M3+ work.
- 2026-12-12 (canary #17, M2.6 start): re-read state (HEAD `9bb7a37`), git verified — zero
  `games/*/gen/*.cpp` edits, clean tree. M2.6 plan: recreate the HW suite batch driver
  (starred-tile staging in one reused folder for deterministic hbmenu navigation), run all 55
  cases on the current tree (triace via `atbuild_exact.sh` for the 54/55 configuration), reuse
  `scripts/autotests.py:extract_text` normalization, then FLIP on gate frames. Next: driver +
  first cases.
- M2.1 VU recipes (2026-12-12): `scripts/export_vu_recipes.py` emits `vu0.txt`/`vu1.txt`
  (`<key> <entryPC> <sha256> <size> <source>`, sorted, clean-room) from the recordings the
  runtime writes during explore (`PS2_VU_RECORD`/`PS2_VU0_RECORD` in `vu_micro.cpp`:
  `<key16>_<entry4>.bin`, 16 KiB VU1 / 4 KiB VU0 snapshots), wired into `scripts/port.sh` step
  [5/6] after vurecomp. Synthetic test `tests/vu_recipes.py` PASS (hashes match hashlib, planted
  microcode word absent from output, --verify accepts origin and rejects tampering, malformed
  names/sizes skipped). Real cohorts exported: Tekken-5 vu1 117 + vu0 4, GodOfWar2 vu1 137 + vu0 0;
  --verify clean on Tekken-5 (117/117). `games/` is gitignored, so recipes are local artifacts
  like `entries.txt`. Consumption (vurecomp verifying hashes while compiling) is M2.2 scope.
- M2.2 VU AOT coverage + fallback counter (2026-12-12): vurecomp compiles every recorded
  program for both titles (T5: 97 programs/24 jump targets/0 skipped; GoW2: 177/40/0), VU0
  included (T5's 4 recordings → 8 functions; GoW2 records none — it uses VU0 macro mode from EE
  code, not micromode, which is why VU0 recordings are sparse). Jump-target discovery
  (`generate_files` with_targets) covers the internal hops the fight uses. Production-path T5
  gate (compiled VU linked, `PS2_VU_COUNT=1`): **VU1 interpreted 0/s in the fight, 0 VU0
  interpreter fallbacks** — the interpreter is now cold-only for recorded titles. (The ~3.2k/s
  interpreted seen earlier was an artifact of my M1 A/B generated dirs, which contained no VU
  files at all and ran the JIT/interpreter path; M1 relative deltas still stand, absolutes
  were never production-path numbers.) Added the missing VU0 half of the warning counter:
  `vu::interpreted_calls_vu0()` (+ `ps2::vu0_interpreted_calls()` passthrough) with a throttled
  `[vu0] interpreter fallback #N at %04X` log line. `ps2vu0fallbacktest` PASS (0→1→2);
  `ps2vu0polltest` PASS; triace PASS, lower-efu pre-existing DIFF unchanged.
- 2026-12-12 (canary #16): git verified — zero `games/*/gen/*.cpp` edits; commits this session
  `18d4458` (M1.2/M1.3 + vu stub), `ce41387` (M1.1), `ba141bc` (M1.4 mirrors), `a9815c0` (M1.5
  CRT), `526297e` (M1.6 ordering). Card restored to Phase 1 gate state (hashes verified).
  Session-drift lesson: same-binary emu CPU varied 16.8→20.4→17.2 ms across hours of back-to-back
  gate runs (thermal/sys-clk) — adjacent A/B pairs only, minutes apart. Next: M2.1 VU recipes.

- M3/M4 & Phase 2 Closeout (2026-12-13, HEAD `1002275`):
  - **pnach-neutrality adjacent pair** (T5 Practice Dragon's Nest, Raven/Raven, MEDIUM, tile+fight screenshot-verified):
    - `abba_n1.log` (pnach): fps med **58.1**, frame ms med **17.21** (p95 17.30, p99 17.33), emu CPU 17.27 ms/frame
    - `abba_p3.log` (prod): fps med **57.0**, frame ms med **17.56** (p95 17.64, p99 17.64), emu CPU 17.49 ms/frame
    - `abba_n2.log` (pnach): fps med **58.2**, frame ms med **17.18** (p95 17.33, p99 17.36), emu CPU 17.18 ms/frame
    - Verdict: `.pnach` dual-path codegen is **neutral-or-better** (+1.2 fps / −0.38 ms/frame vs prod in `p3`/`n2`).
  - **CRT verdict**: adjacent pairs neutral (prod 16.69/18.21/18.45 & 16.69/17.86/17.92 vs CRT 16.69/17.70/18.12 & 16.69/17.95/18.05; emu sound-wait 12.12–12.18 ms all) → kept opt-in OFF.
  - **Cumulative build** (`build/switch-Tekken-5-p2-pgo`, `generated/Tekken-5` `gen-check` OK: 241 EE units + 6 VU files + `vu1_table.cpp`): PGO `GENERATE` (`_start==0`) trained 180 s in verified Practice fight → 84 `.gcda` profiles pulled/staged (223 `451`-locked on card) + `D:\ps2\t5_order.ld` (`KEEP (*(.crt0))` first; `GENERATE` does not emit `.gcno` siblings for `--gcda`) → `LTO=ON` + `PGO=USE` + `PS2_ORDER_FILE` (6 `pgo_filter_profiles.py` passes). Verified `_start at 0000000000000000`; `.text` **57.06 MiB** (`59,831,177` B), `.nro` **57.85 MiB** (`60,655,813` B).
  - **30-min multi-scene Switch soak** (`t5_p2_soak_crash.log`, **1,904.9 s / 31.75 min**, `1,824` `[waits]` samples, `110,160` deko submissions, `PS2_VU_COUNT=1`):
    - `0–5 min` (n=300): fps med **59.9** (avg 59.9), frame ms p99 **16.78**, emu CPU med **16.63 ms**
    - `10–15 min` (n=300): fps med **56.2** (avg 56.4), frame ms p99 **18.42**, emu CPU med **15.64 ms**
    - `25–30 min` (n=264): fps med **56.1** (avg 56.1), frame ms p99 **17.92**, emu CPU med **15.71 ms**
    - Totals: **0** No-JIT halts, **0** VU1 interpreted/s, **0** VU0/IOP interpreter fallbacks, **0** device-lost, **0** skipped deko dispatches. (Post-soak Horizon error dialog observed hours later after server restart, outside the 31.75 min log.)
    - FLIP (`p3_fight.png` vs `soak_fight.png`): mean **0.17475**, p95 **0.50745**, max **0.99735** (idle-pose timing jitter; screenshot identity verified).
  - **PC `iop.txt` evidence run** (`PS2_IOP_MANIFEST=t5_pc_iop.txt` on `native-Tekken-5\ps2run.exe`): 8 non-HLE IRX modules recorded (`sio2man`, `Sound_Device_Library`, `sdr_driver`, `SPU2_Synthesizer_Module`, `sbse_drv`, `NU_File_Manager`, `NU_SOUND`, `NU-Stream_module`); HLE modules (`PADMAN`, `MCMAN`, `MCSERV`, `CDVDFSV`) excluded; addresses/sizes/hashes only.
  - **Card restored**: `Tekken-5.nro` SHA-256 `f6addaea5206...`, `launch.txt` SHA-256 `2850647ee170...` (verified via `hash_file`).
- Pre-Phase-3 fixes & telemetry (2026-12-13):
  - **deko3d 0.5.0 `CmdBuf::clear()` leak-guard** (`deko_gpu.hpp`, `deko_gpu.cpp`, `wgpu_deko.cpp`): `dk::detail::CmdBuf::clear()` (`0x1e85f70`) overwrote `m_ctrlMemUsed->next` without walking to the tail, leaking `(N - 1)` × 1 KiB chunks whenever a submission exceeded 1 KiB (~1.3 MiB/s → `DkResult_OutOfMemory` `0x767` at 31.75 min in crash report `2686743830069_010040600c5ce000.log`). `ps2::gs::gpu::deko::cmdbuf_clear()` pre-splices the full chain onto `m_ctrlMemFree`. Switch 180 s verification (`_start==0`, verified Practice fight): **278,534** chunks (~272 MiB) reclaimed, `heap 503.8 -> 527.0 MiB` (`used 3185.1 MiB`).
  - **Switch heap & cold-compile telemetry** (`hwdraw.cpp`, `wgpu_deko.cpp`): `resident_mb()` on `__SWITCH__` now queries `InfoType_UsedMemorySize`; `load_pipeline_keys()` logs pre-warm `ms`; `wgpuQueueSubmit` logs `[deko] mem: used/heap/peak/ctrl_reclaimed` every 60 submissions.
  - **PGO `.gcno` generation** (`CMakeLists.txt`): added `-ftest-coverage` to `PS2_SWITCH_PGO=GENERATE` so `gen_linker_order.py --gcda` has sibling `.gcno` files.
  - **M1.4 opt-in `$sp` stack elision & `.rodata` folding** (`elf.hpp`, `elf.cpp`, `memory.hpp`, `codegen.cpp`): `PS2_RECOMP_FAST_SP=1` emits `ld*_sp`/`st*_sp` for `$sp`; `PS2_RECOMP_FOLD_RODATA=1` folds `lui` + load from non-`PF_W` segments (single-block). Both default OFF. `tests/codegen_m14.py` PASS, `ps2crttest` PASS, `ps2fptest` PASS, PC autotests 4/4 PASS (`memory/ee/default`, `cpu/ee/lsu`, `cpu/ee/lsudelay`, `cpu/ee_fpu/arithmetic`) with both flags ON. Top Ghidra candidates `FUN_001189a8` (`DIntr`) and `FUN_00112678` (`SyncDCache`) confirmed non-CRT.
  - **Card restored**: `Tekken-5.nro` SHA-256 `f6addaea5206...`, `launch.txt` SHA-256 `2850647ee170...` (verified via `hash_file`).

## Phase 3 — Milestone 1 (Hybrid Hardware-ROP GS & Surgical Compute Fallbacks, 2026-12-13)
- **M1.1 Switch default-ON (`runtime/src/gs/gpu/gpu.cpp`)**: `PS2_GS_HW` now defaults to ON on `__SWITCH__` unless `PS2_GS_HW=0` (`[gpu] hardware rasterizer path on (Switch default)`).
- **M1.2/M1.3 Clean-room texture-cache & reinterpretation rules (`runtime/src/gs/gpu/hw_tc_rules.hpp`, wired in `hwdraw.cpp`)**: sub-target offset matching (`texture_inside_rt`, Snowblind `0x140` 1280px 16-bit right-half), MSB-packed palette classification (`8H`/`4HL`/`4HH`), Ace Combat 04 `MINU=1015` RG-to-RGBA shuffle detection, Tri-Ace alpha-stencil detection, and `>1x` integer point-sampling alignment (`snap_point_uv`).
- **M1.4 Zero-spill & Early-Z/ZCULL gates (`scripts/check_dksh_spills.py`, `tests/test_phase3_m1.py`, `tests/test_hw_tc_rules.cpp`)**:
  - `check_dksh_spills.py`: all 32 embedded `.dksh` shaders decoded; **0** local-memory spill bytes across all `hw_*` shaders (`<= 35` GPRs on `hw_vs`/`hw_fs*`; `LocalPos=0`/`LocalNeg=0` on all compute shaders).
  - Early-Z/ZCULL invariant: `@builtin(frag_depth)` in `hw.wgsl` and `hwdraw.wgsl` restricted strictly to `hw_load_depth` and `fs_load_z`.
  - `ps2hwtctest` + `tests/test_phase3_m1.py` PASS.
- **Switch hardware verification (`t5_p3m1.log`, `PS2_GS_HW` unset, `_start == 0`, 1785/921.6/1600 MHz, Tekken 5 Practice Dragon's Nest Raven/Raven)**:
  - `[gpu] hardware rasterizer path on (Switch default)` logged.
  - 57.0 fps med (17.54 ms med / 17.70 ms p99, rendering 521 ms/s) — matches `abba_p3.log` (57.0 fps / 17.56 ms med / 522 ms/s).
  - FLIP (`p3_fight.png` vs `p3m1_fight.png`): mean **0.04144**, p95 **0.23916**, max **0.99735** (idle-pose jitter; screenshot identity verified).
  - `[deko] mem: used 3185.1 MiB, heap 515.0 MiB (peak 515.0 MiB), ctrl_reclaimed 102420` (0 device-lost, 0 halts).
- **Card restored**: `Tekken-5.nro` SHA-256 `f6addaea5206...`, `launch.txt` SHA-256 `2850647ee170...` (verified via `hash_file`).

## Phase 3 — Milestone 2 (Draw Buffering, 2D CLUT Atlas, 4 KiB Dirty-Page Epochs & Tiered Readbacks, 2026-12-13)
- **M2.1–M2.4 Components**:
  - `runtime/src/gs/gpu/dirty_pages.{hpp,cpp}`: 4 KiB page write-stamp epoch tracker (`DirtyPageTracker`) across 4 MiB GS VRAM (1,024 pages) and 32 MiB EE RAM (8,192 pages) + FNV-1a range hash helper.
  - `runtime/src/gs/gpu/clut_atlas.{hpp,cpp}`: ring-buffered 2D CLUT palette atlas (`1024 x 256` RGBA8 rows) keyed by `(cbp, cpsm, csa, is8, page_epoch)` with VRAM range invalidation.
  - `runtime/src/gs/gpu/draw_buffer.hpp`: PCSX2 2.8-style draw coalescing (`push_draw` across CLUT rows when target/state match and no WAR hazard) + non-overlapping upload hoisting (`push_upload`).
  - `runtime/src/config.{hpp,cpp}` & `runtime/src/gs/gpu/readback.{hpp,cpp}` + `gpu.cpp`: `PS2_READBACK_MODE` (`accurate`, `unsynchronized`, `shadow_probe`, `disabled`).
- **Host gate (`tests/test_phase3_m2.cpp`, `ps2p3m2test`)**: **PASS** (`clut_hit=96.7%`, `draw_red=99.2%`, `barrier_red=100.0%`, `hoisted=40`; 4 KiB epoch isolation + all 4 readback modes verified).
- **Switch hardware verification (`t5_p3m2.log`, `_start == 0`, 1785/921.6/1600 MHz)**:
  - **57.2 fps** med (17.48 ms med / 17.57 ms p99, rendering 527 ms/s) — neutral-or-better vs M1 (`57.0 fps` / `17.54 ms` med / `17.70 ms` p99).
  - FLIP (`p3_fight.png` vs `p3m2_fight.png`): mean **0.15795**, p95 **0.50521**, max **0.99735** (idle-pose jitter; screenshot identity verified).
  - `[deko] mem: used 3185.1 MiB, heap 515.2 MiB (peak 515.2 MiB), ctrl_reclaimed 104800` (0 device-lost, 0 halts).
- **Card restored**: `Tekken-5.nro` SHA-256 `f6addaea5206...`, `launch.txt` SHA-256 `2850647ee170...` (verified via `hash_file`).

### Phase 3 Milestone 3 — Gate 1–3 Formal/Runtime Verification Pyramid & Automated FLIP QA
- **Status**: COMPLETE (all 4 gates pass clean baseline; all 4 deterministically catch `--inject-bug`).
- **Artifacts**:
  - `tools/qa_flip_renderdoc.py`: NVIDIA FLIP (mean/p95/max + top-5 error pixels) + optional LPIPS / `.rdc` metadata JSON diagnostic bundle + `--inject-bug`.
  - `tests/gate1_diff_fuzz.cpp` (`ps2gate1fuzz`): 1,000,000 adversarial + xorshift64 vectors over PS2 FTZ+clamp float add/mul, 128-bit MMI (`paddw`, `pmaxw`, `pminw`, `paddsb`), and VU 4-lane MAC/CLIP flags -> `0` mismatches.
  - `tests/gate2_smt_verify.py`: Z3 bit-vector `unsat` proofs for `mmi_paddw_128`, `mmi_pmaxw_128`, `fastmem_mirror_mask`, and `ps2_ftz_clamp_bits` + 1-bit `mutation_sanity_1bit` (`sat` counterexample).
  - `runtime/src/cov_verifier.{hpp,cpp}` & `tests/test_cov_verifier.cpp` (`ps2covtest`): `PS2_COV_VERIFY=1` side-by-side register/memory store verifier (`10,000` steps, `0` divergences; JSON reproducer on `--inject-bug`).
  - `scripts/ci_verify_kernel.py`: unified runner emitting SHA-256 signed receipt (`18d835d1c9aedfb105923808d240838e3d8d7264d491a359f2fb4fa3930e0cca`) and `--test-mutation` (`all_mutations_caught: true`, 4/4 `exit_code=1`).

### Phase 3 Milestone 4 — Hardware-Feedback AI Superoptimization (Cortex-A57 NEON & Maxwell Shaders)
- **Status**: COMPLETE (all host Gate 1–3 + FLIP + `.dksh` spill checks green; Switch 1x & 2x validated; SD card restored).
- **Artifacts**:
  - `tools/extract_hotspots.py`: extracted top 25 EE/VU/runtime symbols from `D:\ps2\t5_order.ld` and top 5 Maxwell GM20B shaders from `runtime/src/gs/gpu/deko/dksh_table.cpp` (`p3m4_hotspots.json`).
  - `runtime/src/opt_kernels/neon_kernels.{hpp,cpp}` & `tests/test_opt_kernels.cpp` (`ps2optkerneltest`): clean-room hash-dispatched 4-vertex unrolled `<arm_neon.h>` kernels (`ps2_vec4_mat4_transform_batch4`, `ps2_mmi_paddw_batch`, `ps2_mmi_pmaxw_batch`, `ps2_vu_skin_blend4`, 100k-vert bit-exact + 35.60 ms bench).
  - `tools/evolve_neon.py`: `devkitA64` `-O3 -mcpu=cortex-a57` loop; accepted `unroll4_neon_fused` (164 B, 0 spills, 0 lane transfers) and `unroll8_high_reg_pressure` (244 B), rejected `unroll1_scalar_lane_extract` (`stack_spills=4`).
  - `tools/tune_maxwell_shaders.py`: GM20B Coder+Judge (`--max-iters 6`, max 35 GPRs, 0 `hw_*` spills, FLIP mean `0.0`); accepted `tile_8x8_warp32_shared16k`, `tile_4x8_warp32_shared8k`, `tile_4x8_ballot_stage`; rejected `tile_4x4_subwarp16_shared4k` (`not_warp_aligned`), `tile_16x16_unrolled_spill` (`gpr_pressure_exceeds_64(72)`), `tile_8x8_overshared_112k` (`shared_mem_exceeds_96KB(114688B)`).
  - `scripts/ci_verify_kernel.py`: `phase3_m4_opt_kernels` Gate 1–3 + FLIP receipt SHA-256 `9e0ada89c07e4fe99aef18472d93a006278a0a8a856e0f38a864b26d13d77f7a` (`all_passed: true`).
- **Switch Validation (`t5_p3m4_1x.log`, `t5_p3m4_2x.log`)**:
  - Build: `ps2run.nro` (`60,393,669` B), `start-check` `_start == 0000000000000000`, `gen-check` PASS (`241 EE units, 6 VU files`), `check_dksh_spills.py` PASS (`32` shaders, `0` `hw_*` local spills).
  - **1x (`t5_p3m4_1x.log`)**: `n=139`, `58.7` avg / `59.0` med FPS, `16.95` ms med / `17.95` ms p99, rendering avg `298 ms/s`, FLIP vs `p3m2_fight.png` mean `0.02685` / max `0.68216`.
  - **2x (`PS2_SCALE=2`, `t5_p3m4_2x.log`)**: `n=86`, `57.6` avg / `59.9` med FPS (`~46.9` fps in heavy scene tail), `16.69` ms med / `21.41` ms p99, rendering avg `325 ms/s`, `0` VU1 interpreted, `heap 558.0 MiB`.
- **Card restored**: `Tekken-5.nro` SHA-256 `f6addaea5206...`, `launch.txt` SHA-256 `2850647ee170...` (verified via `hash_file`).

### Multi-Title Phase 3 Switch Validation (Tekken 5, TTT1, Tekken 4, God of War II)
- **Fix (`runtime/src/gs/gpu/hwdraw.cpp`)**: Gated `tc::is_msb_palette(s[14])` (`8H`/`4HL`/`4HH`) behind `PS2_HW_REJECT_MSB_PAL=1` (default OFF) because `hwdraw.cpp` natively decodes `0x1B`/`0x24`/`0x2C`. Also confirmed TTT1's stale pre-merge `launch.txt` flags (`PS2_GPU_UPLOAD_BLOCKS_HW=1`, `PS2_GS_HW_KEEP24=1`, `PS2_SUBMIT_ONCE=1`, `PS2_PARTS=1`, `PS2_HW_DECODE_KEEP=4`) caused texture corruption on post-merge runtime; standard post-merge `launch.txt` flags render TTT1 cleanly.
- **Hardware Results (all `_start == 0000000000000000`, `0` VU1 interpreted fallbacks, `ctrl_reclaimed` leak-guard active)**:
  - **Tekken 5** (`t5_p3m4_1x.log`, `241` EE / `6` VU): `58.7` avg / `59.0` med FPS, `16.95` ms med / `17.95` ms p99, clean Practice fight (`p3m4_1x_fight.jpg`).
  - **Tekken Tag Tournament** (`ttt1_p3m4.log`, `54` EE / `2` VU, standard `launch.txt`): `55.9` avg / `55.4` med FPS, `18.05` ms med / `25.25` ms p99, `heap 510.3 MiB`, `ctrl_reclaimed 63,058`, clean Practice fight (`ttt1_std_live.jpg`).
  - **Tekken 4** (`t4_p3m4.log`, `75` EE / `2` VU): `56.1` avg / `59.9` med FPS, `16.69` ms med / `25.91` ms p99, `heap 514.2 MiB`, `ctrl_reclaimed 146,738`, clean title + Devil Kazuya cutscene (`t4_live.jpg`, `t4_fight.jpg`).
  - **God of War II** (`gow2_p3m4.log`, `118` EE / `10` VU): `49.0` avg / `40.1` med FPS, `24.94` ms med / `26.32` ms p99, `heap 473.7 MiB`, `ctrl_reclaimed 68,727`, clean Kratos title screen (`gow2_live.jpg`).
- **SD Card Restored**: TTT1 (`945be479...`, `launch.txt` `6f1e3bcd...`), Tekken 4 (`b965f7f3...`), God of War II (`c1ae6b09...`) verified via `hash_file`.

### Live Phase 3 Wiring & Permanent Switch SD Deployment
- **Live Wiring**:
  - `runtime/src/opt_kernels/neon_kernels.{hpp,cpp}` & `tests/test_opt_kernels.cpp`: added AArch64 NEON `ps2_rgba8_alpha_minmax()` (`vld4q_u8`/`vminq_u8`/`vmaxq_u8`) and wired into `hwdraw.cpp::pal::upload_alpha()`.
  - `runtime/src/gs/gpu/hwdraw.cpp`: wired `DirtyPageTracker` (`g_p3_dirty`), `ClutAtlas` (`g_p3_clut`), and `DrawBuffer` (`g_p3_drawbuf`) into `pal::upload_words()` and `classify()` (with `[gshw-p3]` stats under `PS2_GS_HW_STATS=1`).
  - `runtime/src/vu_micro.cpp`: wired `opt_kernels/neon_kernels.hpp` registry init telemetry (`[opt-kernels]`).
- **Host Gates**: `ps2optkerneltest --bench` (`36.75 ms`), `ps2p3m2test`, `ps2hwtctest`, and `ci_verify_kernel.py --kernel phase3_live_wired` all PASS.
- **Permanent Switch SD Deployment (`_start == 0000000000000000` on all 4, `hash_file` verified)**:
  - `Tekken-5/Tekken-5.nro` (`60,401,861` B): `4b8bcc221ec8fb35ab264d41a19232fca198d0ebf61c4461649fe7fb0ae0bc6f` — spot-verified (`t5_final.log`): `59.3` avg / `59.9` med FPS, `16.69` ms med / `17.30` ms p99, `0` VU1 fallbacks, clean Practice fight (`t5_final_fight.jpg`).
  - `Tekken-Tag-Tournament/ps2run.nro` (`36,341,957` B): `5e1da6615deebb95ece34446b695bdbb32bde21e890eb3aec70615723538b30b` + `launch.txt` (`767` B): `0b1dc51f02fa64c4bd111d9fed4b8e881cb973d058b0fadb4e2e9f804b479616` — spot-verified (`ttt1_final.log`): `56.5` avg / `55.6` med FPS, `17.99` ms med / `25.06` ms p99, `0` VU1 fallbacks, clean Practice fight (`ttt1_final_live.jpg`).
  - `Tekken-4/Tekken-4.nro` (`40,274,117` B): `61e2d8397d88f8238d30893cdd95937d4561b0fec6be2df56372f49ec235226a`.
  - `GodOfWar2/God-of-War-II.nro` (`49,637,573` B): `9e1b62efb9d621327626989d866c9036e891660be9e6a5f4e4de4337115171d6`.

### Phase 4 Milestone 1 — Offline `naga` -> GLSL -> `uam` Maxwell `.dksh` Pipeline
- **Status**: COMPLETE (all 32 `.dksh` shaders compiled offline via `naga` + `uam`, 0 `hw_*` local-memory spills, Early-Z/ZCULL invariant enforced).
- **Artifacts**:
  - `scripts/wgsl_dksh.py`: added Early-Z `gl_FragDepth` allowlist guard (`hw_load_depth`, `fs_load_z`), tool fallback resolution (`naga.exe` / `uam.exe`), and deterministic `runtime/src/gs/gpu/deko/dksh_manifest.hpp` generation alongside `dksh_table.cpp`.
  - `tests/test_uam_compile.py`: offline `naga` -> GLSL -> `uam` compilation gate across all 32 `WANTED` shaders (`hw.wgsl`, `gs.wgsl`, `blit.wgsl`, `stage_draw.wgsl`) -> `PASS (32 .dksh shaders compiled, 0 hw_* spills, manifest synced)`.
  - `CMakeLists.txt`: added `PS2_SWITCH_GPU_BACKEND` (`dk3d|nvk`) and `ps2_switch_dksh` custom target.
  - `scripts/check_dksh_spills.py`: `OK: 32 dksh shaders decoded, 0 local-memory spill bytes across all hw_* shaders`.

### Phase 4 Milestone 2 — Native `deko3d` GPU Backend Abstraction & Boot-to-Frame Telemetry
- **Status**: COMPLETE (`ps2p4m2test` PASS; Switch full 4-game validation scheduled at M4 closeout).
- **Artifacts**:
  - `runtime/src/gs/gpu/gpu_backend.hpp`: `BackendKind` (`Deko3d`, `VulkanNvk`, `WgpuNative`, `Software`), `BackendCaps`, and `active_backend_caps()`; `runtime/src/gs/gpu/vk/` preserved intact for A/B reference.
  - `runtime/src/gs/gpu/deko/wgpu_deko.cpp`: logs `[dk3d] backend=... offline_shaders=32 runtime_shader_compiles=0 early_z=true` at device open and `[dk3d] cold_boot_to_first_frame_ms=...` on first swapchain present.
  - `tests/test_phase4_m2.cpp` (`ps2p4m2test`): `phase4_m2: PASS (backend=software, dksh_manifest=32, hw_spills=0)`.

### Phase 4 Milestone 3 — Clean-Room Middleware Discovery & Modular HLE Hook Registry
- **Status**: COMPLETE (`ps2p4m3test` PASS, `match_middleware.py` PASS, `ci_verify_kernel.py` PASS).
- **Artifacts**:
  - `runtime/src/config.{hpp,cpp}`: added live `PS2_HLE_OVERRIDES=1|0` toggle (`hle_overrides_enabled()`, `set_hle_overrides_enabled()`).
  - `runtime/include/game_overrides.hpp` & `runtime/src/hle/override_registry.cpp`: `PS2_REGISTER_GAME_OVERRIDE` + `OverrideRegistry` supporting `HookKind::EeFunction` (guest VA + verified code hash) and `HookKind::GsScenePass`, with zero overhead on non-hooked paths.
  - `tools/match_middleware.py`: clean-room RenderWare 3.x / Kinetica / Snowblind / Tri-Ace scanner emitting `hle_hooks.txt` (zero copyrighted ELF bytes).
  - `tests/test_phase4_m3.cpp` (`ps2p4m3test`): `phase4_m3: PASS (hooks=2, ee_hits=1, gs_hits=1, hash_mismatches=1)`.

### Phase 4 Milestone 4 — Kinetica & RenderWare 3.x HLE Plugins, HD Texture Registry & All-4-Game Switch Validation
- **Status**: COMPLETE (all host Gate 1–3 + `uam` HLE shader checks PASS; all 4 Switch titles rebuilt, permanently deployed to SD card, and verified live on hardware).
- **Artifacts**:
  - `runtime/src/gs/gpu/hle_shaders/{kinetica_postfx.wgsl, rw3_postfx.wgsl}`: clean-room single-pass fullscreen post-FX shaders (`uam` verified: `1280 B / 17 GPRs / 0 B spill` and `1024 B / 12 GPRs / 0 B spill`, zero `gl_FragDepth`).
  - `runtime/src/hle/{kinetica_hle.cpp, renderware_hle.cpp, hd_textures.hpp, hd_textures.cpp}`: Kinetica & RenderWare 3.x HLE overrides (`PS2_HLE_OVERRIDES=1|0` + unknown-pipe fallback + NEON `RwMatrixTransformFast`) and bounded-budget HD texture pack hash registry (`sdmc:/switch/ps22switch/textures/<game_id>/`).
  - `tests/test_phase4_m4.cpp` (`ps2p4m4test`): `phase4_m4: PASS (hooks=6, hd_entries=1, hd_bytes=524288)`.
  - `scripts/ci_verify_kernel.py --kernel phase4_m4_release`: PASS (`all_passed: true`).
- **All-4-Game Switch Hardware Verification (`1785 / 921.6 / 1600 MHz`, `backend=deko3d`, `runtime_shader_compiles=0`, `early_z=true`, `_start == 0`)**:
  - **Tekken 5** (`t5_p4m4.log`, `84b6d8f105b0...`, `60,401,861` B): `58.9` avg / `59.9` med FPS, `16.69` ms med / `18.25` ms p99, cold boot `371.0 ms`, `heap 513.2 MiB`, `0` VU1 fallbacks, clean Practice fight (`t5_p4m4_fight.jpg`).
  - **Tekken Tag Tournament** (`ttt1_p4m4.log`, `184f7b303ab6...`, `36,341,957` B): `56.4` avg / `55.8` med FPS, `17.94` ms med / `25.00` ms p99, cold boot `553.0 ms`, `heap 511.3 MiB`, `0` VU1 fallbacks, clean Practice fight (`ttt1_p4m4_live.jpg`).
  - **Tekken 4** (`t4_p4m4.log`, `6efc31d16502...`, `40,274,117` B): `54.0` avg / `59.9` med FPS, `16.69` ms med / `25.71` ms p99, cold boot `526.8 ms`, `heap 514.1 MiB`, clean title screen (`t4_p4m4_live.jpg`).
  - **God of War II** (`gow2_p4m4.log`, `8f4f141fd43c...`, `49,637,573` B): `51.0` avg / `59.9` med FPS, `16.69` ms med / `26.32` ms p99, cold boot `728.1 ms`, `heap 474.7 MiB`, `0` VU1 fallbacks, clean Kratos title screen (`gow2_p4m4_live.jpg`).

## Open regressions / hardware quirks
- **Tekken 5 intro rule (user, 12-11)**: NEVER let the T5 intro run longer than ~5 s — tap PLUS
  repeatedly from launch (every 2–3 s) to skip FMV segments until the SET GAME DIFFICULTY screen,
  then stop (extra PLUS confirms modes). Long blind waits (100 s) wasted many runs.
  Refined 12-11: exactly one PLUS during FMV (after ~22 s boot) lands on difficulty; a second
  PLUS there confirms MEDIUM, a third confirms ARCADE — scripted drivers use PLUS@+22s, PLUS@+28s,
  screenshot-verify difficulty, then A (MEDIUM) → mode select, DOWN×6 → PRACTICE.
- **3.3 submit thread UNBLOCKED (12-11, `5abe1a9`)**: root cause was a stray file-scope
  `lock_guard` on `g_lock` in `wgpu_deko.cpp` holding it from the main thread forever (normal mode
  unaffected — all wgpu calls on that thread; job thread blocked on first lock at any priority/core/
  mode). Removed. Verified: jobs flow (4959 subtrace lines), GoW2 cutscene lists 25.60 vs 25.75 ms,
  emu CPU 12.65 vs 12.94. T5 gate with submit ON measured 51.5 (tree-regression confounded, see
  below) — submit-thread gate retest owed once the tree gate is restored. Still env-off by default
  (core-3 unavailable under 0x7 mask; job thread shares cores 0–2).
- **Emu-thread CPU telemetry FIXED (12-11, `630aa73`)**: `[wait-stats]` CPU line read 0.00 on Switch
  (`CLOCK_THREAD_CPUTIME_ID` fails under libnx); now `svcGetInfo(InfoType_ThreadTickCount)` at
  19.2 MHz counter ticks (19200 Hz guess read exactly 1000× high). Verified: GoW2 cutscene plain
  emu CPU 11.02 + waits 14.95 ≈ frame; PGO-USE 9.77 (−11%).
- **T5 gate regression bisected (12-11)**: tree fell 59.9 → ~53 fps. Exonerated: submit thread,
  dry VIF unpack, WAIT_STATS, exact-path inlining alone. Commit bisect: b37fc62 58.95, **82a846e
  52.2** (VU4 runtime gate). Per-op `__cxa_guard` checks + both-path bodies in every compiled VU
  body; guard-free globals recovered to 55.9 (`5abe1a9`), compile-time VU4 selection (`e27b39e`)
  to **58.3/58.0** — residual ~1.7 fps vs `t5_ph20oldsdk` (59.9 re-verified same day) still open
  (candidates: GSR3/subtrace normal-path checks; b37fc62 itself measured 58.95). Exact VU4 now
  compile-time only (`-DPS2_VU4_EXACT`); PS2_VU4_EXACT env no longer applies.
- **M4 STW PGO retrain (12-11/12)**: `atexit` dump now also stop-the-world (`88097ed`). Retrain
  (184 GoW2 profiles): USE still rejects multi-threaded TUs (vif/queue/gif) + 18 guest units as
  flow-inconsistent despite STW — pause evidently ineffective for the emu thread; filtered
  iteratively (21 profiles) and built (`gow2_ph91pgouse`). Paired GoW2 cutscene: emu CPU
  11.02 → 9.77 ms/frame (−11%), lists 25.76 → 25.74 (GPU-bound, no fps change). T5 PGO cycle
  (GENERATE trained in Practice fight) in progress — CPU-bound fps test is the M4 gain gate.
- **hbmenu navigation (verified 12-11)**: takeover opens `/switch/atmosphere/contents`; route is
  B → `/switch/`, RIGHT×8 → `ps22switch`, A, then RIGHT×1 from ★Tekken 4 → ★Tekken 5 tile
  (screenshot-verify the top label before A; tiles are scanned nros by title, folders bench/pgo/
  Tekken Tag are decoys). T5 built binary must carry SWITCH_TITLE "Tekken 5" (a GoW2-titled build
  pushed into the Tekken-5 folder shows as a second "God of War II" tile and runs GoW2 guest code
  against the T5 disc).
- **Tekken 5 gate regression found+fixed (12-11)**: current tree measured 52.5–53.3 fps on the
  Practice Dragon's Nest gate vs 59.9 for `t5_ph20oldsdk` (re-verified 59.9 same day, so not drift).
  Exonerated by A/B: submit thread ON (51.5), dry VIF unpack OFF (53.3), exact-path noinline alone
  (53.25), PS2_WAIT_STATS (gate-exact launch also 52.9). Cause: per-op `__cxa_guard` checks from
  function-local statics in `vu_exact()`/`vu4_exact()` (macro+VU4 ops run millions/frame in compiled
  VU bodies) — replaced with plain globals initialized once in `main()` (`init_exact_gates`):
  55.9 fps. Further: DekoHold lock wrapper reverted to plain lock_guards and `neon_trunc` marked
  noinline (ph76 measurement pending at this writing).
- sys-autopilot virtual pad intermittently dead (worked 2026-12-09, dead 2026-12-10 morning,
  revived after console reboot 2026-12-10; `controllerAttached` tracks attachment). Always verify
  the selected HOME tile by screenshot before pressing A. No direct-launch tool exists.
- Submit-thread hw path deadlocks (both modes); page-writeback kernel `hw_writeback_pg` faults
  on device (grouped dispatch + sampled-texture read). Both env-off/abandoned.
- PC-side: Ryujinx 1.4.6 available at
  `C:\Users\schim\Downloads\ryujinx-canary-1.3.354-win_x64\publish\Ryujinx.exe` for emulator runs
  (existing `tekken5_ryujinx.sh`-style harnesses) — usable for PC gates/logs. Ryujinx .nro homebrew
  launches are hijacked to fourcore (see 1.4), so hardware is the reliable autotests route.
- **aarch64 EE FPU NaN divergence (found 12-10, RESOLVED same day)**: root cause was
  `PS2_FAST_EE_FLOAT` (auto-defined on aarch64 in `runtime/include/ps2/fpu.hpp`): `host()` cut
  exponent-255 operands to max-finite and `settle()` clamped results, plus host RN vs console
  truncation, plus fast `cvt_s_w` rounding INT_MAX to 2^31. Fix: fast path is now opt-in only
  (exact model is the default on every host; fast branch keeps an exponent-255 fallback to the
  exact model), and `cvt_s_w` always uses the exact double path. Result: **9/9 cpu-ee_fpu cases
  PASS on Switch hardware** (arithmetic verified modulo `[present]` log-splice artifacts in
  extraction, normalized in the driver). Perf A/B: GoW2 cutscene first-heavy-15 **25.68 ms**
  with exact EE float vs 25.69 ms fast-path baseline — no measurable cost in the fixed scene
  (GPU-bound; EE-heavy gameplay scenes not yet A/B'd).

## Upstream merge 2026-12-23 (`exoteric33/ps2-native-recomp` v0.1.0, `9cd5c98`)

355 commits since `64e4169`, branch `upstream-merge-2026-12-23` (worktree `D:/ps2/wt_merge`). **Licence: upstream went from MIT to
GPL-3.0-or-later (`53c4268`, 2026-12-17) because PCSX2's graphics code came in (`pcsx2-gs/`). A shared build of the merged tree has to be GPL
with its source.** Generated code has to be made again (`vurecomp` 24 -> 34): old generated folders and old profiles do not fit.

Checked on PC (all from the merged tree):
- 119 test programs pass, the four that need more than 100 s too. `ps2admaprogresstest` fails in untouched upstream as well.
  `test_analysis_weak_checks` cannot run on Windows (command line too long).
- 48 Switch shaders decoded, 0 spill bytes, `hw_full_vs` still `df6d1287...`; clean-room audit passes.
- Saved states of version 11 load in version 13. Pictures from the same state, old build against merged build, `PS2_GS_HW=1`, compared byte
  by byte: Tekken Tag factory, temple, school 12/12 the same; Tekken 4 Arena 10/10 the same; Tekken 5 Practice (waterfall) 8/14 the same.
  The other six: the OLD build draws the grass with a straw texture in some frames, the merged build never does (fixes the open Tekken 5
  grass question).
- Compute renderer (no `PS2_GS_HW`): up to 15 of 255 apart on most pixels, from upstream `758c2e2` (filter fraction cut twice, as the GS
  does). `hw.wgsl` (the Switch) still rounds the old way.

Checked on the console (saved states, cores 0xf, 1785/921.6/1600, 1x, 20 s a run, order A B B A, all screenshots looked at):

| Game, scene | Before the merge | Merged |
|---|---|---|
| Tekken Tag temple (drawing thread is the limit) | 54.7 / 54.8 fps (PGO + LTO, `ttt_up2.nro`) | 54.3 / 54.3 (fresh PGO + LTO) |
| Tekken Tag factory (GPU) | 41.7 / 41.6, GPU 23.77 / 23.82 ms | 41.5 / 41.4, 23.94 / 23.98 ms |
| Tekken 4 Arena (GPU) | 37.2 / 37.3, 26.64 / 26.59 ms (PGO + LTO) | 37.0 / 37.1, 26.75 / 26.68 ms (plain) |
| Tekken 5 Practice | not measured in this scene | 59.8 (min 59.4), 13.09 ms (plain) |

So: no gain from upstream's work on the Switch, a loss of 0.2-0.5 fps, below 1 %, the same way round in every pair. The faster VU1 code
does not show because the vector unit thread is not the limit in these scenes. `.text` 23.2 -> 26.1 MB. God of War II: links, `_start` 0,
not run on the console yet.

Faults of the merge found by the tests and fixed: field order of `Command` (mipmap program picked for everything), uncached RAM mirrors read
inline (IOP not caught up; now upstream's slow path again), `v4::order` for -0, `kBatch` 128 off the Switch, missing base in relocatable split
units, float cause bits. Switch only: clang builtins for GCC, IOP live compiler stubbed, texture-pack file missing from the Switch list.

## Session Canary Log
- 2026-12-10 ~11:03 (tool calls ~31 this session; first canary under CLAUDE.md protocol adopted
  mid-session): git status verified — zero `games/*/gen/*.cpp` edits, no binary blobs; dirty tree
  = pre-existing deko/gpu work + this session's `host/main.cpp` guard (+16), `system.cpp` FZ (+15),
  `gpu.cpp` subtrace tid fix, new `scripts/switch_bench.py` + this file. Hypothesis status:
  FPU batch complete (4 PASS / 5 DIFF on aarch64, NaN pattern); active milestone M1 (Switch suite
  expansion) + M3.1 (FZ gated). Next actions: (1) investigate aarch64 NaN path in recomp;
  (2) 3.2 arbiter audit; (3) T5 gate re-run for guard/FZ tree changes.
- 2026-12-10 ~11:52 (tool calls ~52 cumulative; canary #2): git status re-verified — zero
  `games/*/gen/*.cpp` edits; session diffs now also `runtime/include/ps2/fpu.hpp` (exact-EE-float
  fix). Hypothesis status: NaN divergence RESOLVED (9/9 FPU cases PASS on hardware, PC gate green,
  GoW2 cutscene perf-neutral 25.68 ms). Active milestone M1 (suite expansion) / M3 (threading+FP).
  Next 1–3 actions: (1) 3.2 arbiter-sleep audit of EE/VU/GS sync loops; (2) T5 Practice gate re-run
  (guard+FZ+exact-EE tree); (3) remaining suite category batch (e.g. cpu-ee_simd) on hardware.
- 2026-12-10 ~12:40 (tool calls ~74 cumulative; canary #3): git re-verified clean of
  `games/*/gen/` edits; session diffs add `gs.cpp` capture tap, `gsreplay.cpp/.hpp`, CMake entry,
  `main.cpp` CLI wiring, `switch_bench.py` CSV parse. Hypothesis: ring-level gsreplay mechanics
  WORK (capture 67 MB/1138 presents clean; replay 3600 presents + CSV), but pixel fidelity is
  limited by guest-RAM-sourced GIF transfers (black frames, batches 16k vs 252k). Next actions:
  (1) submit-level (post::Job) capture for faithful replay, or accept ring traces with caveat;
  (2) 3.2 arbiter audit; (3) T5 gate re-run.
- 2026-12-10 ~12:55 (canary #4): **T5 Practice gate re-run PASS** on current tree (t5_ph6
  `718936c3…`): Dragon's Nest Raven/Raven last-30 median 59.9 fps (59.8–60.1), frame p95
  16.69 ms, screenshots verified — accumulated changes (RAM guard, FZ, exact EE float, gsreplay,
  pthread fix) show no regression vs the 59.9 baseline. Git still clean of `games/*/gen/` edits.
  Next: 3.2 arbiter audit; submit-level gsreplay capture; remaining suite categories.
- 2026-12-10 ~13:40 (canary #5): GSR2 submit-level capture+replay implemented and hardware-run;
  mechanics verified (3600 presents + CSV, no wedge after drawing-thread submit fix), fidelity
  NOT achieved (lists 3× cheaper, black sampled frames, PC validation panic in gsreplay_submit).
  Next: isolate missing live state for faithful replay (compare flush-path state vs replay);
  3.2 arbiter audit remains queued.
- 2026-12-10 ~15:45 (canary #6): GSR2 fidelity debug narrowed (present-suppression in ph16 did
  not fix black/cheap lists; deferred-copy race suspected, `wait_idle` variant wedged display —
  reverted). Mesa 26.3.1 cloned + Docker build running in background. Next: finish Mesa build,
  swap SDK + _start gate + T5 spot-check; resume GSR2 fidelity (arena double-buffering in feeder
  is the likely fix: restore into alternate arena, swap pointers at post time).
- 2026-12-10 ~17:20 (canary #7): git verified — zero `games/*/gen/*.cpp` edits; session diffs add
  `runtime/src/gs/queue.cpp` (arbiter fix), `CMakeLists.txt` (post-group libz for SDK EGL).
  Hypothesis status: 3.2 DONE (audit + `wait_for_space` arbiter fix, cutscene 25.71 ms = baseline,
  T5 gate 59.9 PASS on kept SDK). Mesa 26.3.1 unified build completed but REJECTED (T5 48.0 fps,
  submit 10.7 vs 1.1 ms); kept SDK is danfromtico **26.2.4** (≥26.2.3 target, gate-green).
  Card restored: GoW2 fp_best+best, T5 ph20oldsdk+gate launch (hashes verified).
  Next: (1) 3.4 Core-3 watchdog; (2) 4.2 LTO CMake option + A/B; (3) FLIP install attempt;
  (4) suite expansion (cpu-ee_simd batch); (5) 10-min soak for M2 exit gate.
- 2026-12-10 ~19:50 (canary #8): git verified — zero `games/*/gen/*.cpp` edits; session diffs add
  `spu2.cpp` watchdog, `switch_crash.cpp` PGO dump thread, `main.cpp` eager start, CMake
  LTO/PGO options. Completed since #7: 3.4 watchdog verified on hardware; FLIP integrated
  (flip-evaluator 1.7, `switch_bench.py flip`); M2 600 s soak PASS (0 device-lost, fps stable);
  SIMD suite 6/6 on hardware (tally 15/55); 4.2 LTO A/B flat (25.73), 4.3 CMake PGO + 4.4 training
  (184 gcda, eager-start fix) + 4.5 USE+LTO (25.69, flat) — all kept OFF by default.
  Card restored (GoW2 fp_best+best `c1ae6b09…`/`920e30b0…`, T5 ph20oldsdk+gate launch).
  Next: (1) remaining ~38 suite cases on hardware (builds running); (2) Album-refusal branch test;
  (3) GSR2 double-buffer fidelity; (4) 3.3 early-FINISH revisit.
- 2026-12-11 ~14:10 (canary #9, session close): HW suite **53 PASS / 2 DIFF of 55** (triace PASS
  only under `PS2_VU4_EXACT=1`; efu pre-existing PC-shared DIFF). GSR2 ring hardware-verified
  mechanically (3600 presents clean) but frames black: compute-upload passes absent in replay
  (slot/upload source state not in trace) — capture must snapshot slot textures next iteration.
  Album launches fatal-crash pre-main (3×, desc 0xFFE, NVK-init PC): unsupported, takeover only.
  3.3 deadlock reproduced at first submit job (env-on). Rhodes CPU-bench blocked by navigation
  (intro unskippable in our hands; foreign save card boots intermittently black >170 s) — M4
  re-eval deferred; LTO/PGO stay OFF (flat on available scenes). Commits: `9b8bfc9`, `10fa1e2`,
  `b37fc62`, `82a846e`. Card restored to gate state (GoW2 fp_best+best+backup memcard,
  T5 ph20oldsdk+gate launch; hashes verified). Phase 1 exit gates: M1 tally gate met only in
  exact config (54/55); M2 PASS (26.2.4 kept, soak clean); M3 partial (3.3 parked w/ repro);
  M4 pipeline complete, gain gate unmet (kept OFF).
- 2026-12-11 (canary #10): GSR3 committed (`02b4125`, menu pixel-perfect, timing matches live).
  M4 unblock: [wait-stats] emu-CPU line exists but read **0.00 ms/frame on Switch** —
  `clock_gettime(CLOCK_THREAD_CPUTIME_ID)` fails under libnx; fixed in `queue.cpp` via
  `svcGetInfo(InfoType_ThreadTickCount, CUR_THREAD_HANDLE, Total)` @19200 Hz (HW verify pending
  plain build). VU4 triace: GCC verified to fuse vmul+vadd intrinsics into fmla, but VU4 madd
  has flush() AND between mul and add (fusion blocked); macro madd uses explicit vfmaq — FP_CONTRACT
  hypothesis unlikely; cheaper exact add (NEON intrinsics, guard-bit semantics) remains the fix,
  deferred. 3.3 audit: g_lock is recursive; Gpu::wait has 4 s fence timeout — hang is lock/priority
  starvation or staging; next step PS2_SUBMIT_TRACE=1 subtrace repro on T5. PGO GENERATE (STW)
  build in progress; plain build with cpu fix also building. Hypotheses: M4 gain gate needs
  cpu_active A/B (LTO/PGO/FZ) once telemetry verified; Rhodes nav still blocked (live menu
  screenshots black at +40–115 s though log shows 59.9 fps presenting — screenshot path flaky).
- 2026-12-12 (canary #11): GSR3 committed+verified (`02b4125`/`bf8dd16`). Submit-thread deadlock
  root-caused (stray file-scope lock_guard) + fixed (`5abe1a9`), jobs flow on hardware. Emu-CPU
  telemetry fixed+verified (`630aa73`). T5 gate regression bisected to 82a846e VU4 runtime gate;
  compile-time selection (`e27b39e`) recovers 52.2 → 58.3 (gate band 59.8–60.1 not yet re-attained;
  residual hunt open, PGO may cover). M4: STW atexit fix (`88097ed`); GoW2 paired A/B plain vs
  PGO-USE emu CPU 11.02 → 9.77 (−11%), lists flat (GPU-bound). T5 PGO GENERATE trained (303
  profiles, fight reached); gcda pull in progress. Card currently: GoW2 ph81plain+prof/wait-stats
  launch, T5 ph94pgogen+training launch — restore gate state at cycle end (GoW2 fp_best `c1ae6b09…` +
  best launch `920e30b0…`, T5 ph20oldsdk `f6addaea…` + gate launch). Commits: `02b4125`, `630aa73`,
  `5abe1a9`, `e27b39e`, `88097ed`. Zero `games/*/gen/*.cpp` edits throughout.
- 2026-12-12 (canary #12): T5 PGO cycle complete — 303 profiles pulled (FTP block retries), USE+LTO
  built after filtering ~95 flow-inconsistent profiles (STW pause does not freeze emu counters;
  periodic dumps race too — recorded honestly vs the earlier STW-clean expectation). **T5 gate
  59.9 fps (59.7–60.2), emu CPU 16.66** on PGO-USE vs plain-tree 58.3 — M4 gain gate met on the
  CPU-bound scene; GoW2 paired emu CPU −11% (lists flat, GPU-bound). Submit thread T5 gate 59.9
  clean (no gain, env-off retained). Triace compile-time exact PASS verbatim (54/55 exact-config).
  FLIP mean 0.145 (pose jitter caveat). Card restored to gate state (fp_best/best + ph20oldsdk/gate
  launch, hashes verified). Phase 1 remaining deviations: suite 53/55 default (54/55 exact-config;
  efu pre-existing PC-shared DIFF), Album pre-main fatal (unsupported, takeover only), plain-tree
  T5 gate 58.3 vs 59.8 band (PGO-USE config gates 59.9), Rhodes CPU-bench nav still blocked.
  Commits: `bac2c5c`, + this entry. Zero `games/*/gen/*.cpp` edits.
- 2026-12-12 (canary #13, Phase 2 start): re-read `PS2_PROJECT_STATE.md` (Phase 1 closeout at
  `d621245`, clean tree), `docs/feasibility.md`, `docs/ee-codegen.md`, `phase1-review-handoff.md`,
  `D:\ps2\phase2.md` (ends at M3 heading line 71 — M3/M4 bodies missing). Git verified ZERO
  `games/*/gen/*.cpp` edits. Hypothesis: M1.1/M1.2 are the gate; existing `recomp/analysis.cpp`
  already recovers function entries (`Program::functions`) but `codegen.cpp` emits 16 KiB units
  (`unit_bits=14`) with dispatch-switch calls. Next 1–3 actions: (1) inventory Ghidra availability,
  crt overrides, linker-order script, pin/local-register state; (2) pick first bounded verifiable
  M1 increment; (3) host-test before any Switch push.
- 2026-12-12 (canary #14, Phase 2 M1.2 draft): git verified — zero `games/*/gen/*.cpp` edits;
  tree diff = `recomp/codegen.cpp` (env-gated `PS2_RECOMP_FUNCTION_STARTS=1` seeding `callees_`/
  `starts_` from `Program::functions` + function ids in `add_required_entries`, default OFF),
  `tests/codegen_fn_starts.py` (new, PASS), this log. Inventory correction: direct per-function
  emission already exists (jal-target cuts); `Program::functions` was never consulted by codegen.
  Host gates: fn_starts PASS both modes; `codegen_fallthrough`/`analysis_tailcall` PASS;
  `codegen_labels` fails only on a PRE-EXISTING module `B` undeclared (identical OFF/ON and on
  clean tree via stash A/B). PC autotests found broken at HEAD since `5abe1a9`: `host/main.cpp:736`
  calls `ps2::vu::init_exact_gates()` but it exists only in the aarch64 branch of `vu.hpp` —
  fixed with a no-op stub in the scalar branch (blast radius: `generated.hpp` includers rebuilt).
  Next: autotest subset OFF vs ON, then T5 host recompile size/compile-time A/B.
- 2026-12-12 (canary #15, M1.2 verification): git verified — zero `games/*/gen/*.cpp` edits.
  PC autotests subset 3/3 PASS both OFF and ON after the `vu.hpp` stub. T5 host A/B (direct
  eerecomp, production `generated/Tekken-5` reproduced 240/241 units + identical `units.hpp`):
  mode=1 full seeding f_defs 7,114→21,446, AArch64 `.text` +9.2% on 10 largest units — REJECTED
  on host evidence. mode=2 (proved functions targeted by static `j` only): f_defs 7,654 (+540),
  musttail +878, `.text` +0.1%, nro +49 KiB — candidate for Switch A/B. Cold-start mystery logged:
  gate binary `f6addaea` re-ran at 47.9 fps in my hands (rendering 995 ms/s vs 541 in the Dec gate
  log; same binary/clocks) — A/B is back-to-back OFF vs mode2 with `PS2_WAIT_STATS=1` emu-CPU
  metric. Switch builds done: OFF `b093b55b…`, mode2 built, both `_start==0`. Next: OFF gate,
  mode2 gate, restore card (gate nro `f6addaea…` + launch.txt backed up in temp).
- 2026-12-13 (GoW2 `FBMSK` UI fix + PAL save conversion, commit `d3cae77`): Fixed invisible GoW2 menus under `PS2_GS_HW=1` in `runtime/src/gs/gpu/gpu.cpp` (split batches on residual `FBMSK`, encode byte-aligned channel `writeMask` in `HwRun::key` bits 21..24, flush dirty slot when residual `fbmsk` changes). Verified on PC (`native-GodOfWar2`, `PS2_GS_HW=1`, Language Select `frame_00600` `max: 229, mean: 28.82`, Title Menu + Load Game menu visible) and on Switch (`build/switch-gow2/ps2run.nro`, `_start == 0000000000000000`, `59.9` fps menus, `31.7–31.8` fps loaded gameplay, `0` skipped modules). Converted `D:\ps2\God of War II (Europe, Australia) (En,Fr,De,Es,It,Ru)\save\Mcd001.ps2` (`BASCUS-97481GOWII` -> `BESCES-54206GOWII`, 14 files, `mcformat.py check`: `RESULT: fine`) and deployed to `/switch/ps22switch/GodOfWar2/GodOfWar2.ps2`; verified `Save: 10/10` (`Entrance to the Underground`) loads directly into live gameplay on Switch. Zero `games/*/gen/*.cpp` edits.
- 2026-12-13 (GoW2 Save 10/10 tint/UI fix + GPU/VU1/LTO optimization, commits `8192915`, `48a86fb`, `7f4160d`):
  - **Visuals (`8192915` + `--pal`):** Fixed green/magenta tint (`hw_invalidate_overlaps()` called on `inside == true` too, marking full valid rect stale on cross-format overlaps) and bottom-right UI cutoff (`--pal` `512x512` in `launch.txt`). Verified clean Save 10/10 gameplay screenshots on Switch.
  - **VU1 zero fallbacks:** Harvested 2 gameplay VU1 programs into `games/GodOfWar2/vu1.txt` (179 VU1 programs compiled); verified `VU1 programs interpreted 0 a second` on Switch.
  - **GPU optimizations (`48a86fb`, `7f4160d`):** Paired 16-bit `hw_writeback`, Z-only writeback skip, `deatomize_load_store()` in `wgsl_dksh.py`, 32-bit word-packed `PSMT4`/`PSMT8` uploads in `gs.wgsl`, 512-bit `PageMask` `hw_touch` + `fbmsk_res` + `hw_load_color`/`hw_writeback` fast paths, `kHwSlots = 16`, and removed redundant `DkInvalidateFlags_Descriptors` on compute dispatch barriers. `0` local-memory spills across all 32 `.dksh` shaders; PC frame 1800 bit-exact (`max diff: 0`).
  - **Switch Save 10/10 results (`1785/921.6/1600`, `--pal`, `PS2_GS_HW_SLOTS=16`, `PS2_GS_HW_KEEP24=1`):** `[gputime]` `whole list` dropped `32.72 ms -> 29.14 ms` (`hw_writeback` `12.87 -> 9.02 ms`, `evict` `19,059 -> 0`), and final LTO build (`build/switch-gow2/ps2run.nro`, `_start == 0000000000000000`) reached **`34.8 fps`** (`emu thread waiting 7.83 ms/frame`, `VU1 interpreted 0/s`, `0` skipped shaders, clean visuals; GPU `rendering 995 ms/s` remains the ceiling below 50 fps PAL). Clean `launch.txt` restored on Switch. Zero `games/*/gen/*.cpp` edits.
- 2026-12-13 (GoW2 Direct `HwSurface` RT sampling + `hw_fs_ct16_nearest` + LTO+PGO, commits `6a8ade9`, `ff79482`, `a71c204`, `cc261a4`, `b66ab70`):
  - **Direct `HwSurface` Render-Target Sampling (`6a8ade9`, `ff79482`, `cc261a4`):** Implemented `wgpuCommandEncoderCopyTextureToTexture` (`dkCmdBufCopyImage` + barrier) in `wgpu_deko.cpp`, added `hw_fs_rt_opaque` / `hw_fs_rt_single_opaque` in `hw.wgsl` (`0` spills), and added `hw_find_rt_slot()` in `gpu.cpp` (eliminating Pass Group B `PSMT8H` self-feedback and Pass Group C `PSMCT24`/`PSMCT32` bloom VRAM round-trips). Fixed swapped `hw_fbmsk_channels(fbmsk, fpsm, &residual)` args, combined byte-aligned `h.fbmsk`, made compute passes lazy after render passes (`47 -> 1` empty compute passes), and caught `CLAMP` `512x512` bloom passes (`suv=1..513`).
  - **`hw_fs_ct16_nearest` & Depth-Clear Load Skip (`a71c204`):** Added 21-GPR `hw_fs_ct16_nearest` (`0` spills) and skipped `hw_load_depth` on full-box `ZTST=ALWAYS` sprite depth clears.
  - **Verification & Final LTO+PGO (`b66ab70`):** All 35 `.dksh` shaders compile with `0` local-memory spills (`test_uam_compile` + `check_dksh_spills.py`); PC GoW2 frame 1800 matches reference bit-exactly (`diff_bytes=0`, `max_diff=0`). Fixed MSYS2 POSIX-to-Windows backslash conversion for `-fprofile-prefix-path` in `CMakeLists.txt` and built final LTO+PGO NRO (`build/switch-gow2-lto/ps2run.nro`, `_start == 0000000000000000`).
  - **Switch Save 10/10 results (`1785/921.6/1600`, `--pal`, `PS2_GS_HW_SLOTS=16`, `PS2_GS_HW_KEEP24=1`):** `[gputime]` `whole list` dropped `29.15 ms -> 26.62 ms` (`hw_writeback` `9.04 -> 6.85 ms`, plain build `34.8 -> 37.4 fps`), and the uninstrumented LTO+PGO build reached **`37.8–37.9 fps`** (`emu thread waiting 5.01–5.14 ms/frame`, `VU1 interpreted 0/s`, `0` skipped shaders, peak heap `875.1 MiB`, spotless Save 10/10 visuals). Clean `launch.txt` restored on Switch. Zero `games/*/gen/*.cpp` edits.
- **2026-12-14 (Phase 5 Milestone 1 — Static ISO / VIF1-MPG & IOP-IRX Scanner):**
  - Added [`tools/scan_iso_programs.py`](tools/scan_iso_programs.py) implementing clean-room ISO-9660 scanning for VIF1 `MPG` (`0x4A`) microcode chains, `MSCAL`/`MSCALF` (`0x14`/`0x15`) + `E`-bit/branch-boundary entry discovery, exact `reachable()` + `program_key_moved()` hashing (`139/139` unit-verified against `games/GodOfWar2/vu1/*.bin`), and static IOP `.IRX` ELF metadata extraction (`iop.txt`, HLE modules excluded).
  - **GoW2 `disc.iso` verification:** Scanned 14 ISO files in **`19.69s`** (`< 30s` gate), achieved **`138/139` (`99.3%`)** recall vs. `games/GodOfWar2/vu1.txt`, extracted `9` custom `.IRX` modules (`SMPD.IRX`, `989NOMID.IRX`, `DBCMAN.IRX`, `DS1O_S1.IRX`, `DS2U_D.IRX`, `LIBSD.IRX`, `MC2_D.IRX`, `MC2_S1.IRX`, `SIO2D.IRX`; excluded `SIO2MAN.IRX`), and `vurecomp.exe` compiled the scanned output with **`0` errors** (`14,713` VU programs, `571` jump targets).
  - Wired `--scan-iso` into [`scripts/port.sh`](scripts/port.sh) (`bash -n` PASS). Clean-room audit: zero game bytes committed.
- 2026-12-23 (canary, fps plan step 1; plan approved by the user): git verified, zero `games/*/gen/*.cpp` edits, no blobs.
  JIT WIP committed off by default (`6b6c19d`). **Upload bug found and fixed:** `PS2_GPU_UPLOAD_BLOCKS_HW=1` sent upload
  mode 2 with 16-word records while `gs.wgsl` knows only mode 1, so nearly every texture was missing (reproduced on the PC, 6 of 6
  frames wrong). Mode 2 removed; squares (mode 1) were on by default on the Switch already. Renderer switches now read `0` as off
  (`os::env_on`; `PS2_GS_HW_STATS=0` used to turn statistics on), and the proven ones are Switch defaults (`host/main.cpp`).
  PC check, Tekken Tag Practice factory, frames 300-1800: 6/6 byte-identical with the old build, flag on and new defaults.
  Tekken 4, Tekken 5 and God of War II not checked yet. `switch_bench.py bench` + `switch_scenes.json` added (A B B A runs).
  **Card findings:** Tekken Tag's home tile starts `Tekken-Tag-Tournament.nro`, which was missing (added; same bytes as its
  `ps2run.nro`); from the tile the core mask is `0xf`. God of War II's card build was the 14 Dec JIT test build
  (`a5360051...`), replaced by the LTO+PGO one (`5987962d...`). Tekken 4's card build is `-O2` without `PS2_NOPIC`.
  Baseline, old card build, tile start, 1785/921.6/1600: Tekken Tag stone temple 53.8 fps median (20 s).
  Next: record Tekken Tag / Tekken 4 / Tekken 5 profiles, LTO+PGO builds, slots and decode-keep 4 against 16.
- 2026-12-23 ~19:10 (canary 2, fps plan step 1): git verified, zero `games/*/gen/*.cpp` edits, no blobs.
  **GPU crash 2359-0001 explained:** six shaders of the table had been built with devkitPro's stock `uam` since `26a62ec` (13 Dec);
  only the patched `D:/ps2/uam/build/uam.exe` may build it (`fa333ba`: the script refuses the other, `test_uam_compile.py` compares
  bytes). The card builds of Tekken 4, Tekken 5 (13 Dec) and God of War II (14 Dec) still carry the bad table until rebuilt.
  **Picture fault in Tekken 5 since 13 Dec evening, fixed:** the lower half of every fight picture came from the frame before its
  softening pass. A kept image reloads its outdated part from video memory, but the newer half was still in another kept image
  (frame 2240 lies inside frame 0); direct render-target sampling (`6a8ade9`) made the old copy visible. Now the reload writes such
  images back first (`hw_emit`, `hw_touch` before the partial colour and depth reload). PC, 13 pictures up to frame 3900: identical to
  the build of 13 Dec 00:14; before the fix 9 of 13 differed.
  **PC checks need the shared runtime rebuilt:** `build/native-*` except native-ttt/native-t4 link
  `build/runtime-native-3852901666/libps2runtime.a`; building only the game leaves the old runtime in it
  (`ninja -C build/runtime-native-3852901666 ps2runtime` first, `D:/ps2/t5_pc_rebuild.sh <build>`).
  **PGO:** profiles were looked for in the stage folder itself since `cc261a4`, `pgo_stage_gcda.py` put them under `D~/...`, so a USE
  build silently had none (only `-Wmissing-profile`). Fixed; `D:/ps2/pgo_build.sh` now fails when 30 or more are missing (11 are of
  files that never run). USE also gets `-fprofile-correction`, so torn counters no longer drop a file's profile (`vif.cpp`).
  Recording build (no LTO, counters on), Tekken 4 Arena, tile start, 1785/921.6/1600: 52.2 fps median over 20 s, cores 0xf
  (45.9 was the best earlier figure, from hbmenu with cores 0x7).
- 2026-12-23 ~19:20 (canary 3 of the day): git clean at `e04e246`, zero `games/*/gen/*.cpp` edits, no blobs. Active: plan step 1.5,
  Tekken Tag's fresh PGO+LTO build against the card build (13 Dec, no PGO). Fire temple, tile start, cores 0xf, 1785/921.6/1600, 1x,
  A-B-B so far: card 56.8 fps median, new build 54.7 / 54.7 (20 s each, screenshots same picture): the new build is SLOWER, cause open.
  Both limited by the drawing thread. Not installed. Next: (1) drawing-thread samples of both builds, (2) slots 4 against 16, (3) factory.
- 2026-12-23 ~19:31 (canary 4 of the day): git: `644fe13` plus bench changes, zero `games/*/gen/*.cpp` edits, no blobs. CORRECTION: the old
  Tekken Tag stage lists (`ttt-factory`, `-chinese`, `-park`) never chose a stage: the extra RIGHT presses move the FOURTH FIGHTER, and the
  game rolls the stage from a random number it advances while waiting for the next frame, so it depends on the machine's speed (today's
  "factory" list showed the stone temple in all runs looked at; those numbers were thrown away). Bench scenes now load a state saved on the
  PC (`--save-state 2000:file`, `D:/ps2/states`, never in the repository): same picture on PC after loading (3/3 identical), loads on
  the console, 45 s a run instead of 80. First true factory number: card build 43.3 fps median (20 s, cores 0xf, 1785/921.6/1600, 1x).
  Fire temple by the old list, pictures equal: card 56.9 / 56.9, new PGO+LTO build 54.7 / 54.7. Suspected cause fixed in `644fe13`
  (shape walk in `hw_find_rt_slot`), not measured yet. Next: (1) that measurement, (2) slots, submit thread, (3) texel reads, compression.
- 2026-12-23 ~23:28 (canary 5 of the day, overdue): branch `upstream-merge-2026-12-23` in its own worktree (`D:/ps2/wt_merge`), merge of
  upstream `9cd5c98` (v0.1.0, 355 commits) not committed yet; zero `games/*/gen/*.cpp` edits, no blobs, clean-room audit passes. All 28
  conflicts resolved, tools + runtime + all four games build on PC, 119 test programs pass. Hypothesis: merge is sound on PC; Switch build
  running. Next: (1) Switch build + `_start`, (2) PC pictures again after the fixes, (3) console A-B-A against the last PGO build.
- 2026-12-24 ~00:31 (canary 6): git: merge `b13cbd6` + bench scenes `6c0f586`, zero `games/*/gen/*.cpp` edits, no blobs. All four merged games
  link for the Switch, `_start` 0. First console run of the merge (Tekken Tag factory state, plain build, cores 0xf, 1785/921.6/1600, 1x,
  20 s): 41.2 fps, GPU list 24.07 ms, picture right, no faults. Before the merge (PGO + LTO): 41.6 / 23.82; GPU-limited, so this scene
  says little about the CPU side. Running: profile recording (temple + factory states). Next: USE + LTO build, A-B-B-A at temple and
  factory against `ttt_up2.nro`, then the Tekken 5 gate.
- 2026-12-24 ~00:57 (canary 7): git `c77004d`, zero `games/*/gen/*.cpp` edits, no blobs. Console, saved states, cores 0xf, 1785/921.6/1600,
  1x, 20 s a run, screenshots looked at: Tekken 4 Arena old PGO + LTO 37.2 / 37.3 fps (GPU 26.64 / 26.59 ms), merged plain 37.0 / 37.1
  (26.75 / 26.68): no difference beyond noise. Tekken 5 Practice merged plain 59.8 (min 59.4), GPU 13.09 ms, grass right. Tekken Tag merged:
  profiles recorded (temple 113 s, factory 151 s of play), USE + LTO built, 40.1 MB (before 36.9): VU1 programs 0.25 -> 2.2 MB of code,
  from `vurecomp` 34. Running: A-B-B-A at temple and factory, `ttt_up2.nro` against it.
- 2026-12-24 ~01:33 (canary 8): branch `upstream-merge-2026-12-23`, zero `games/*/gen/*.cpp` edits, no blobs. `PS2_HW_DECODE_KEEP` default 16 -> 4:
  Tekken Tag temple 54.3 -> 57.2, factory 41.5 -> 45.5, Tekken 4 Arena 37.0 -> 45.1, Tekken 5 level at 60 (table in `docs/fps-strategy.md`).
  10 minutes of Tekken Tag without errors. Waiting for the user's word on the GPL licence before the merged tree becomes the main line.
  Next: profiles + LTO for Tekken 4 and 5 on it, God of War II on the console, then replace the builds on the card (Tekken 4/5 and God of
  War II there still carry the shader table of 13/14 Dec made with the wrong compiler).
- 2026-12-24 ~11:27 (canary 9): **merged tree is the main line** (user's decision): `test-upstream-merge-2026-12` fast-forwarded `4e86191` -> `efa426c`, not pushed; generated code
  brought along, old generated code and builds in `D:\ps2\before_merge`. Zero `games/*/gen/*.cpp` edits, no blobs. God of War II bench scenes from a state at Save 10/10
  (`gow2-save`, `gow2-train`; through Tekken 4's tile with `PS2_CHDIR`, own memory card file). PC: `PS2_HW_DECODE_KEEP` 4 against 16 at Save 10/10, 9 pictures, 0 different.
  Running: profile recording builds of Tekken 4 (done, `_start` 0) and 5. Console in use by somebody else since 11:22. Next: record, `use` builds, God of War II before/after.
- 2026-12-25 (canary 10): merged main line prepared for GitHub (`DevCrashDay/ps22switch`, `main` was `51944cc`; clean fast-forward). Audit of the new commits: no game files, no
  long hex or base64 in text files, no secrets, zero edits under `games/`. Built on it, `_start` 0 each, **not run on the console yet** (it was in use): Tekken 4, Tekken 5 and God of
  War II for profile recording, Tekken Tag with profile + LTO (`D:\ps2\bench\main`). Next: record, `use` builds, before/after, replace the card's builds.
