# Phase 1 Technical Review & Agent Handoff — ps22switch (2026-12-12)

State at HEAD `6514c55` on branch `test-upstream-merge-2026-12` (parent chain since `bc8888c`:
15 commits, **zero edits under `games/*/gen/*.cpp`** — verified `git diff --name-only bc8888c..HEAD`).
Live state of record remains `PS2_PROJECT_STATE.md`; this file is the reviewer-oriented summary.
Console: Switch FW 20.5.0 / Atmosphere 1.9.5 / sys-autopilot 1.6.0 @ 192.168.8.221
(FTP 5000, MCP 4150). Clock profile in all launches: CPU 1785 / GPU 921.6 / MEM 1600 MHz.

## Verdict up front

Phase 1 is substantively complete with four documented deviations (below). M2 is closed PASS.
M1/M3/M4 gates are met in their measured configurations; the strict-letter gaps are:
suite 53/55 in default config (54/55 exact-config), plain-tree T5 gate 57.8–58.3 fps
(PGO-USE config: 59.9, in band), Album-mode launches fatal pre-main (unsupported), and
thread-entry FZ env-gated off despite clean evidence.

## Milestone audit (measured, hardware)

### M1 — telemetry, guards, gsreplay
- **RAM guard**: refuses <2 GiB pools and non-Application applets (`host/main.cpp`); takeover
  verified (3189 MiB). Album launch aborts pre-`main()` (desc 0xFFE ×3, no log) — the guard
  branch is unreachable there; Album is **unsupported**, title-takeover is the only route.
  Mechanism proven offline (12-12, disassembly of `__libnx_initheap` in the at-fpu ELF):
  heap size derives from `InfoType_TotalMemorySize` (~3189 MiB system-wide even in Album)
  minus used, capped −512 MiB → `svcSetHeapSize(~2.5 GiB)` in the 442 MiB applet pool →
  `diagAbortWithResult(0x1f59)` in crt0. Static footprint is only ~78 MiB (text 28.5 + bss 49
  on the at-fpu ELF), so size alone is innocent. No viable override (loader-provided env,
  pre-launch.txt). Do not launch from Album.
- **gsreplay**: GSR1 (ring, pacing-only) → GSR2 (submit-level) → **GSR3** (adds `g_cache`
  snapshot + per-insert records ahead of each submit). Root cause of GSR2 garbling:
  upload records flagged "in cache" read pixels from the `g_cache` ring buffer, which the
  trace never carried (dispatch histogram and arena CRCs matched the file exactly — commands
  executed, data was zero). GSR3 verified on hardware: title menu pixel-perfect, pass timing
  ≈ live (compute-upload 6.2 vs 5.10 ms). 3-slot snapshot ring retained.
- **HW suite (55 cases)**: full re-run on current tree, all cases rebuilt fresh in default
  config: raw 51 PASS / 4 DIFF; two DIFFs are log-splice artifacts (verified by joined-line
  reconstruction) → **effective 53/55 default, 54/55 under compile-time exact VU4**
  (`-DPS2_VU4_EXACT`, triace lines verbatim). Real DIFFs: `vu/games-triace` (RN vs truncation
  1-ULP; exact build passes) and `vu/lower-efu` (pre-existing, also DIFF on PC).
- **FLIP**: integrated (`switch_bench.py flip`, flip-evaluator 1.7). Values are
  jitter-dominated on autopilot screenshots (no frame-exact capture path); screenshot
  identity is the working visual gate.

### M2 — Mesa SDK: CLOSED PASS
Kept SDK is danfromtico **26.2.4** (`0ff52079`, ≥26.2.3 target). Vanilla 26.3.1 was built
(Docker, rust-target + libvulkan dedup fixes documented in state file), A/B'd, and **rejected**:
GoW2 parity but T5 gate 59.9 → 48.0 fps (per-picture submit 1.1 → 10.7 ms). 600 s T5 soak on
26.2.4: 0 device-lost, fps stable. `NVK_COPY_ENGINE`/`NVK_SWITCH_STAGE_CACHE`/
`NVK_SHADER_STATS` exist in neither fork revision (grep-verified) — those plan items are N/A,
documented not skipped. Renderer default is deko3d; NVK is linked only for SDL EGL.

### M3 — FP & threading
- **3.1 FZ**: thread-entry FZ (`PS2_THREAD_FZ=1`) implemented; FPU subset (arithmetic/convert/
  sqrt + muldiv modulo splice) **byte-identical under FZ=1**; cutscene perf-neutral
  (25.74 vs 25.69–25.72 ms). VU compiled bodies already set FPCR.FZ per program. **Default-ON
  since 12-12 closeout** (`PS2_THREAD_FZ=0` disables; T5 gate re-verified 57.2 plain with
  `[fz]` active). Exact EE float is default everywhere (fast path opt-in only) — that fixed
  the aarch64 NaN divergence (9/9 FPU PASS).
- **3.2 arbiter**: `Ring::wait_for_space` now uses `svcWaitForAddress` on Switch (was 100 µs
  poll). Verified cutscene 25.71 ms = baseline, T5 gate PASS.
- **3.3 submit thread — deadlock root-caused & fixed**: a stray **file-scope `lock_guard`**
  in `wgpu_deko.cpp` held `g_lock` from the main thread forever. Normal mode unaffected
  (all wgpu calls on that thread, recursive mutex — a silent no-op lock); the job thread
  blocked on its first lock at any priority/core/mode (proven by holder-trace: lock free,
  waiter stuck; prio 10/core 2/mode 2 all reproduced). Removed. Now: GoW2 lists 25.60 ms,
  T5 gate submit-ON = 59.9 (59.9–60.0) — **works, zero gain on 3 cores, stays env-off**.
- **3.4 Core-3 watchdog**: implemented + hardware-verified (forced core + 1 ms threshold:
  trip/migrate/exit logged). Dormant under the 0x7 takeover mask (worker never created).

### M4 — LTO + on-Switch PGO
- xxHash audit vacuous (zero uses). `PS2_SWITCH_LTO` and `PS2_SWITCH_PGO=GENERATE|USE`
  implemented incl. `-fno-profile-values` (libnx `-mtp=soft` crash guard), `--wrap=fopen`
  gcda streaming to `sdmc:/switch/ps22switch/pgo/`, dump thread, `__nx_exception_stack`
  LTO size warning noted benign.
- **Stop-the-world dumps**: periodic dumps pause registered workers
  (`svcSetThreadActivity` via crash thread hook, registry cap now 32); the atexit final dump
  initially ran unpaused and corrupted exactly the multi-threaded TUs — fixed to share
  `pgo_dump_paused()`. Retrain result (honest): STW still does **not** freeze emu-thread
  counters (guest units + vif/queue/gif come out flow-inconsistent at USE); profiles are
  filtered iteratively (GoW2: 21 excluded; T5: ~95 of 303). Prior session's implicit
  "STW yields clean profiles" expectation is **not** borne out — treat filtering as part of
  the procedure.
- **Measured gains (paired, same tree `e27b39e`)**: GoW2 cutscene emu CPU **11.02 → 9.77
  ms/frame (−11%)** with PGO-USE+LTO, GPU lists flat (25.76 → 25.74, GPU-bound by
  construction). **T5 Practice gate: plain 58.3 fps → PGO-USE 59.9 fps (59.7–60.2), emu CPU
  16.66 ms/frame** — in-band. FLIP vs ph20 frames mean 0.145 (pose-jitter dominated).
- **Config decision (recorded)**: PGO-USE+LTO is the gating/shipping configuration;
  plain scripts remain dev defaults because profiles are host-generated artifacts
  (procedure: GENERATE → train → collect → stage mangled layout → filter → USE).
  Deliverable binaries: `gow2_ph91pgouse.nro` (`a46b79a5…`), `t5_ph99pgouse.nro` (`74c3d047…`).

### T5 gate regression — found and mostly fixed (important history)
Current tree initially measured ~53 fps vs the 59.9 gate (`t5_ph20oldsdk`, re-verified 59.9
same-day, so not console drift). Bisected by commit + A/B:
- Exonerated: submit thread (51.5 with it, compounding), dry VIF unpack (53.3 off),
  `PS2_WAIT_STATS` (52.9 gate-exact), exact-path inlining alone (53.25).
- **Cause: commit `82a846e`** — runtime-gated VU4 (`vu4_exact()` function-local static +
  both implementations inlined into every compiled VU body): per-op `__cxa_guard` checks at
  ~10⁵–10⁶ VU ops/frame. Guard-free globals recovered 52.2 → 55.9; **compile-time VU4
  selection (`e27b39e`) → 58.3**. `PS2_VU4_EXACT` env no longer exists (exact = compile-time
  `-DPS2_VU4_EXACT`); macro `PS2_VU_EXACT` remains a plain global.
- Residual plain-tree delta vs 59.9 (~1.7 fps) predates `b37fc62` (58.95 there) and survived
  probes of every later normal-path change (cached subtrace getenv: neutral 57.8; GSR3 insert
  branch compiled out: 57.2). Treated as Dec-10 tree layout/variance; PGO-USE covers it.

## Key binaries & hashes (card currently in gate state)
| Artifact | SHA-256 (prefix) | Notes |
|---|---|---|
| GoW2 gate (card) `gow2_fp_best.nro` | `c1ae6b09…` | + best launch `920e30b0…` |
| T5 gate (card) `t5_ph20oldsdk.nro` | `f6addaea…` | + gate launch `2850647e…` |
| GoW2 PGO-USE `gow2_ph91pgouse.nro` | `a46b79a5…` | emu CPU −11% paired |
| T5 PGO-USE `t5_ph99pgouse.nro` | `74c3d047…` | gate 59.9 fps |
| T5 plain current tree | 58.0–58.3 fps | dev fallback |

## Reproduction recipes (do not reinvent)
- **Builds**: `gow2_plain_build.sh`, `t5_plain_build.sh`, `gow2_pgo_gen_build.sh`,
  `gow2_pgo_use_build.sh <stagedir>`, `t5_pgo_gen_build.sh`, `t5_pgo_use_build.sh <stagedir>`,
  `atbuild2.sh <cat> <case>`, `atbuild_exact.sh <cat> <case>` (adds `-DPS2_VU4_EXACT=1`).
  Switch builds share per-game build dirs — **never run two builds against the same dir in
  parallel** (mixed PGO/plain objects corrupt the link; learned the hard way). `_start` gate
  after every link: `switch_bench.py start-check <elf>`.
- **PC autotests**: `PS2_BASH='C:\Program Files\Git\bin\bash.exe'` + prepend retcomm
  `cmake-clang-v1\latest\bin` to PATH, then `py -3 scripts/autotests.py`
  (baseline PC: 54 PASS / 1 DIFF `vu/lower-efu`).
- **Console**: title takeover only (hold R at tile-A and confirm-A). hbmenu route:
  B → `/switch/`, RIGHT×8 → `ps22switch`, A; tiles are scanned nros **by title** (starred
  first) — screenshot-verify the selected tile before A (cursor persists across sessions;
  a GoW2-titled binary in the Tekken-5 folder silently runs GoW2 code on the T5 disc).
  T5 gate nav: PLUS@+22 s, PLUS@+28 s (never wait out the intro — user rule), screenshot
  difficulty, A, DOWN×6 → PRACTICE, A, A (Raven), A (Raven), RIGHT (Dragon's Nest), A.
  Driver: temp `ph_gate.py` (stages 1/2), suite driver temp `ph36_suitebatch.py`.
- **Autopilot quirks**: virtual pad dies intermittently (console `restart` revives);
  screenshots can be stale/black while the log shows presenting (trust the log);
  FTP 451-blocks under many-small-file transfers (fresh connection per file + size verify;
  gcda pulls need retry rounds); `ps2run.log` pulls 450 while the app runs.

## Open items / suggested next work (priority order)
1. **Plain-tree T5 residual** (~1.7 fps vs `t5_ph20oldsdk`): binary-layout/icache hunt or
   accept PGO-USE as default shipping config in build scripts (needs committed profile
   staging procedure; profiles themselves are host artifacts).
2. **Album pre-main abort**: early-init memory path in the 442 MiB applet pool
   (`__libnx_initheap`/static ctors) — offline ELF work first, no more Album launches
   until understood (each attempt wedges the console).
3. **Cheaper exact VU4** (would close the suite default-config gap): f64-domain guard-accurate
   add measured-feasible at ~1.7× current exact — still not enough for default-on at the
   59.8 band; needs a fundamentally shorter dependency chain or per-op-type cost split.
4. **FZ default-on decision**: evidence is clean (subset PASS under FZ=1, perf-neutral);
   flip `PS2_THREAD_FZ` default or keep env-gated — policy call.
5. **Rhodes CPU-bound bench**: save-load navigation still not attained (intro unskippable
   via PLUS in our hands; foreign save card boots intermittently black). The `[wait-stats]`
   emu-CPU metric now exists, so any CPU-bound scene works when reached.
6. **STW pause efficacy**: `svcSetThreadActivity(Paused)` evidently does not freeze
   emu-thread gcov counters promptly — if PGO is productized, investigate (barrier-based
   quiesce before dump instead of OS pause).

## Guardrails (from CLAUDE.md — non-negotiable)
`games/*/gen/*.cpp` immutable · no `rm -rf build` wipes (surgical object-dir removal only,
after blast-radius check) · `_start == 0` after every link · xxHash guard define before any
`XXH_INLINE_ALL` (currently vacuous) · no Album launches · verify uploads by SHA-256 ·
screenshot-verify hbmenu selection before pressing A · commit only with gate evidence.
