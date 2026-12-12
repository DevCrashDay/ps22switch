#pragma once

// Per-program VU FP tiers (Phase 2 M2.5): programs whose key is listed in a keys file are compiled with the
// exact truncating ops (their generated files, vu1x_*.cpp, get -DPS2_VU4_EXACT=1 from CMakeLists.txt), all
// others keep the fast RN ops. Selection is by content key (the registry key vurecomp computes), never by
// address, and there is no runtime branch: the tier is baked into which file a program lands in.
//
// The shipped list (recomp/vu_exact_keys.txt) holds the vu/games-triace program(s): with it, the default
// (RN) build passes triace on hardware while game programs keep RN speed -- the configuration that makes
// the default build 54/55 (see PS2_PROJECT_STATE.md M2.5/M2.6).

#include <cstdint>
#include <set>
#include <string>

namespace recomp::fptiers {

// One 16-hex-digit program key per line, '#' comments. Throws std::runtime_error on a malformed line.
std::set<std::uint64_t> read_vu_exact_keys(const std::string &path);

}  // namespace recomp::fptiers
