#pragma once

// Dynamic module capture (Phase 2 M4.1, modeled on VP2S_Recomp's overlay dumps): PC-build instrumentation
// that saves runtime-decrypted/decompressed module images (IOP IRX links, EE live overlays) to
// PS2_CAPTURE_MODULES=<dir> (or ./captured_modules when set to "1") together with a clean-room manifest
// line per image. The raw dumps are copyrighted game bytes: the directory is gitignored (see .gitignore)
// and only the manifest (VA, size, SHA-256, provenance) may ever leave this machine. Off by default and
// compiled out on Switch/web (no-op stubs there).

#include <cstdint>
#include <string>

namespace ps2::overlay_capture {

void capture(const char *kind, std::uint32_t base, const std::uint8_t *image, std::size_t size, const std::string &provenance);
bool enabled();

}
