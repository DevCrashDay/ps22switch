#pragma once

#include <cstdint>

namespace ps2 {

// gsreplay: feed a recorded render-queue stream (see PS2_GS_CAPTURE in runtime/src/gs/gs.cpp)
// back into the drawing thread, `frames` presents worth (the trace loops if it runs out),
// measuring per-present wall times into a CSV (frame,ms) at csv_path. Runs on the emulation
// thread in place of the guest program; returns 0 when the target count is replayed and the
// ring has drained, 2 on a bad/unreadable trace.
int gsreplay_run(const char *path, std::uint32_t frames, const char *csv_path);

}
