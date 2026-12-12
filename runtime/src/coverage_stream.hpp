#pragma once

// Real-time coverage stream (Phase 2 M4.1): tracks EE code-entry novelty, indirect-branch (dispatch
// miss) targets and new VU program hashes, and streams one CSV line per ~0.5 s of guest time to
// PS2_COVERAGE_STREAM=<path> (append file) or PS2_COVERAGE_STREAM=tcp:<host>:<port>. Checkpoint notes
// (F5/F8 quick save/load, wired in system.cpp vblank) are emitted immediately. PC builds only; on
// Switch/web every entry point is a no-op behind one plain bool check, so compiled game code pays a
// single predictable branch at the instrumentation sites (dispatch entry, interpreter entry, miss path).
//
// Line format: cov,frame=<n>,ee_novel=<distinct entry pcs>,ee_new=<since last line>,misses=<n>,miss_new=<n>,vu_new=<n>,checkpoint=<save|load|->

#include <cstdint>

namespace ps2::coverage {

bool enabled();
void record_ee_entry(std::uint32_t pc);
void record_indirect_miss(std::uint32_t pc);
void record_vu_program(std::uint64_t key, int unit);
void note_checkpoint(const char *what, std::uint64_t frame);  // "save" / "load" / "save+load"
// Called once per guest vblank (system.cpp); emits when due. Cheap no-op when disabled.
void tick(std::uint64_t frame);

}
