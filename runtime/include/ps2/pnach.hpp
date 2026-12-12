#pragma once

// Dual-path .pnach toggles (Phase 2 M3.3): eerecomp emits both the original and the patched instruction
// sequence at each patch site, gated on this bitmask. The toggles are plain read-mostly globals:
//   - g_desired_mask: written by the menu/config (host, Switch config PS2_PNACH_MASK, set_pnach_enabled).
//   - g_frame_mask:   latched from desired once per guest frame (system.cpp vblank); generated code reads
//                     only this, and a multi-instruction patch copies it into a local first, so a toggle
//                     flipped mid-frame can never execute half-original/half-patched instructions.
// No mutexes, no function-local statics, no getenv in generated code: the Phase 1 __cxa_guard lesson was
// that per-op runtime gates inside hot loops cost Tekken 5 ~6 fps. With every bit clear the generated
// gate is one predictable branch at the patch site only (patched sites are never in hot loops by design;
// eerecomp rejects patch sites inside delay slots).

#include <cstdint>

namespace ps2::pnach {

inline std::uint32_t g_desired_mask = 0;
inline std::uint32_t g_frame_mask = 0;

inline void latch_frame() { g_frame_mask = g_desired_mask; }

inline void set_enabled(unsigned bit, bool on) {
    if (bit >= 32) return;
    g_desired_mask = on ? (g_desired_mask | (1u << bit)) : (g_desired_mask & ~(1u << bit));
}
inline bool desired(unsigned bit) { return bit < 32 && (g_desired_mask & (1u << bit)) != 0; }
inline std::uint32_t frame_mask() { return g_frame_mask; }
inline bool frame_enabled(unsigned bit) { return bit < 32 && (g_frame_mask & (1u << bit)) != 0; }

}
