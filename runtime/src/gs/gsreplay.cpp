// gsreplay: standalone replay of a recorded render-queue stream (PS2_GS_CAPTURE, gs.cpp).
// The feeder runs on the emulation thread where the guest would: it posts the recorded
// messages (type, arg0, arg1, payload) back into the render ring in order, looping the
// trace until the present target is met. The ring's own flow control paces the posts, so
// the wall time between kPresent posts returning is the drawing thread's frame cadence;
// those deltas go to the CSV as frame times.
#include "ps2/gsreplay.hpp"

#include "queue.hpp"
#include "gpu/gpu.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace ps2 {

int gsreplay_run(const char *path, std::uint32_t frames, const char *csv_path) {
    std::FILE *f = std::fopen(path, "rb");
    if (!f) {
        std::fprintf(stderr, "[gsreplay] cannot open %s\n", path);
        return 2;
    }
    char magic[4] = {};
    if (std::fread(magic, 1, 4, f) != 4) {
        std::fprintf(stderr, "[gsreplay] %s is not a gsreplay trace\n", path);
        std::fclose(f);
        return 2;
    }
    if (std::memcmp(magic, "GSR2", 4) == 0 || std::memcmp(magic, "GSR3", 4) == 0) {  // submit-level trace: the gpu replay (gpu.cpp)
        std::fclose(f);
        return gs::gpu::gsreplay2_run(path, frames, csv_path) ? 0 : 2;
    }
    if (std::memcmp(magic, "GSR1", 4) != 0) {
        std::fprintf(stderr, "[gsreplay] %s is not a GSR1 trace\n", path);
        std::fclose(f);
        return 2;
    }
    if (std::fseek(f, 0, SEEK_END) != 0 || std::ftell(f) <= 4) {
        std::fprintf(stderr, "[gsreplay] %s is empty\n", path);
        std::fclose(f);
        return 2;
    }
    std::fseek(f, 4, SEEK_SET);
    std::fprintf(stderr, "[gsreplay] replaying %s: target %u presents, csv %s\n", path, frames, csv_path);

    std::vector<double> frame_ms;
    frame_ms.reserve(frames);
    std::vector<std::uint8_t> payload;
    std::uint32_t presents = 0;
    auto last = std::chrono::steady_clock::now();
    bool first = true;
    while (presents < frames) {
        std::uint32_t rec[4];
        if (std::fread(rec, 4, 4, f) != 4) {  // end of trace: loop it
            std::fseek(f, 4, SEEK_SET);
            continue;
        }
        payload.resize(rec[3]);
        if (rec[3] && std::fread(payload.data(), 1, rec[3], f) != rec[3]) {
            std::fprintf(stderr, "[gsreplay] truncated record at present %u\n", presents);
            break;
        }
        const auto type = static_cast<gs::queue::Type>(rec[0] & ~gs::queue::Ring::kSpilled & ~gs::queue::Ring::kLent);
        gs::queue::render().post(type, rec[1], rec[2], rec[3] ? payload.data() : nullptr, rec[3]);
        if (type == gs::queue::kPresent) {
            const auto now = std::chrono::steady_clock::now();
            if (!first) frame_ms.push_back(std::chrono::duration<double, std::milli>(now - last).count());
            first = false;
            last = now;
            ++presents;
        }
    }
    std::fclose(f);
    while (!gs::queue::render().empty() && gs::queue::render().active()) std::this_thread::sleep_for(std::chrono::milliseconds(2));

    if (std::FILE *c = std::fopen(csv_path, "wb")) {
        std::fprintf(c, "frame,ms\n");
        for (std::size_t i = 0; i < frame_ms.size(); ++i) std::fprintf(c, "%zu,%.3f\n", i + 1, frame_ms[i]);
        std::fclose(c);
    } else {
        std::fprintf(stderr, "[gsreplay] cannot write csv %s\n", csv_path);
    }
    std::fprintf(stderr, "[gsreplay] done: %u presents\n", presents);
    return 0;
}

}
