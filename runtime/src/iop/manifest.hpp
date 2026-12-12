#pragma once

// Clean-room IOP load manifest (Phase 2 M3.1): one line per game-shipped IRX module linked into IOP RAM,
// recording only module name, source path, relocated base/size, entry/gp and the SHA-256 of the image --
// never any module bytes. Appended only when PS2_IOP_MANIFEST is set (a path, or "1" for ./iop.txt);
// modules handled by native C++ HLE (PADMAN/MCMAN/MCSERV/CDVDFSV and the other registered HLE modules)
// are excluded by the caller never reaching the recorder, plus the explicit list below.

#include <cstdint>
#include <string>

namespace ps2::iop {

// True for the natively handled modules that must never appear in iop.txt (case-insensitive).
bool iop_module_excluded(const std::string &module_name);

// Append one manifest line for a module just linked at `base` (entry/gp are relocated addresses).
// No-op when the manifest is not enabled or the module is excluded.
void record_iop_module(const std::string &module_name, const std::string &source_path, std::uint32_t base, std::uint32_t size,
                       std::uint32_t entry, std::uint32_t gp, const std::uint8_t *elf, std::size_t elf_size);

}
