#pragma once

// Dual-path .pnach parsing for recompile-time emission (Phase 2 M3.3): reads PCSX2 .pnach patch lines
// and this project's code-patches.txt lines, groups consecutive full-word patches into one toggle bit
// each, and hands the groups to eerecomp (recomp/codegen.hpp PnachSite), which emits original+patched
// sequences behind ps2::pnach's frame-latched bitmask. Sub-word patches (byte/short) cannot switch an
// instruction safely and are rejected here rather than silently mangled.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace recomp::pnach {

struct Site {
    std::vector<std::uint32_t> words;  // patched instruction words, in address order
    unsigned bit = 0;                  // toggle bit in ps2::pnach's mask
};

// One toggle group per run of consecutive patch addresses, bits assigned in file order (0, 1, 2, ...).
// Keyed by the first patched address. Throws std::runtime_error on malformed lines, sub-word patches,
// overlapping sites, or more than 32 groups.
std::map<std::uint32_t, Site> read_pnach(const std::string &path);

}
