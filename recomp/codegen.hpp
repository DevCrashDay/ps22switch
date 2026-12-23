#pragma once

#include "analysis.hpp"
#include "elf.hpp"
#include "pnach_codegen.hpp"
#include "snr2.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace recomp {

// An instruction the game's patch file (PCSX2 .pnach) switches at run time: the translation holds both versions, and the one
// that runs depends on a 16-bit game variable (see scripts/pnach.py, "toggle"). `word` is the version used while the
// variable at `cond_addr` equals `value`; the other version is the instruction in the ELF.
struct Toggle {
    std::uint32_t word{};
    std::uint32_t cond_addr{};
    std::uint16_t value{};
};

struct CodegenOptions {
    std::string output;
    std::uint32_t unit_bits = 14;
    std::set<std::uint32_t> probes;
    std::map<std::uint32_t, Toggle> toggles;
    // Dual-path .pnach sites (Phase 2 M3.3, recomp/pnach_codegen.hpp): first patched address -> group.
    // Both versions are emitted behind ps2::pnach's frame-latched bit (site.bit); originals come from the ELF.
    std::map<std::uint32_t, pnach::Site> pnach;
    // Guest CRT routines to replace with native implementations (PS2_RECOMP_CRT=1, runtime/src/crt_overrides.cpp):
    // guest address -> canonical name (memcpy/memmove/memset/memcmp/strncpy/strlen), from a per-title --crt-hooks file
    // (retail ELFs are stripped, so symbol names alone do not reach them). Symbol names in the ELF are used as a
    // fallback when no hooks entry names the address.
    std::map<std::uint32_t, std::string> crt_hooks;
    // EE functions whose FPU arithmetic uses the fast host path (fp::ee::*_fast, Phase 2 M2.5 Tier 1) instead of the
    // exact model: guest function start addresses (from --fp-fast; function ends come from Program::function_ends when
    // a functions.txt manifest named them, else the next listed start / next entry bounds the range -- conservative).
    std::set<std::uint32_t> fp_fast;
    // Not 0: the translation becomes a loadable library of the runner (runtime/src/ee_live.cpp) and table.cpp exports its
    // ps2_ee_live_stamp() and ps2_ee_live_init() instead of register_generated_code().
    std::uint64_t live_stamp = 0;
    bool quiet = false;  // no line on stdout
    // True when the caller already ran prepare_entries() so Generator::run() need not scan for required entries again.
    bool entries_prepared = false;
};

struct Translation {
    const Image *image{};
    Program *program{};
    const Links *links{};
    std::string prefix;
    bool relocatable{};
    std::string name;
    std::uint32_t size{};
    std::vector<std::pair<std::uint32_t, std::uint32_t>> checks;
    // A translation of a code window the game itself rewrites. It is emitted
    // into the module table like a relocatable module's, but its addresses are
    // absolute: every image of that window is precompiled for the one base it
    // occupies.
    bool fixed_module{};
    std::uint32_t fixed_base{};
    // Live libraries only: soft checks for words outside `checks` (speculative entries from Program::weak and unproven continuations
    // past the 16-word hard heads). They do not decide whether the module is in place; each guarded entry validates its group on demand
    // (cached per epoch in native code), and a changed word only takes out the entries that depend on it. See ps2::soft_ok for the layout
    // shared by the library and the dispatcher.
    std::vector<std::uint32_t> soft{};
};

// A branch with a branch or syscall in its slot can inline words outside the walk.
struct ComplexSlotEdges {
    std::set<std::uint32_t> fetched;
    std::set<std::uint32_t> reached;
    bool indirect_jump = false;
};
using Slots = std::map<std::uint32_t, ComplexSlotEdges>;

// Add the entries that the generated units require before deciding which words to check.
Slots prepare_entries(const Translation &t, const CodegenOptions &options);

void generate(const std::vector<Translation> &translations, const CodegenOptions &options);

}
