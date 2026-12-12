// A VU0 micromode program with no compiled version runs in the interpreter, and the fallback is counted
// (runtime/src/vu_micro.cpp interpreted_calls_vu0, Phase 2 M2.2). No game needed: ninja ps2vu0fallbacktest
#include "hw.hpp"
#include "ps2/generated.hpp"
#include "ps2/system.hpp"
#include "vu_micro.hpp"

#include <cstdio>
#include <cstring>

int main() {
    using namespace ps2;
    // One upper NOP with the E bit set (program end) over a lower NOP: terminates immediately.
    const std::uint32_t pairs[][2] = {{0x800002FFu, 0x8000033Cu}};
    std::memcpy(g_vu0_code, pairs, sizeof pairs);
    vu::code_changed(0);

    const std::uint64_t before = vu::interpreted_calls_vu0();
    vu::run(0, 0);
    const std::uint64_t after_one = vu::interpreted_calls_vu0();
    vu::run(0, 0);  // still no compiled program registered: the interpreter takes it again
    const std::uint64_t after_two = vu::interpreted_calls_vu0();

    if (after_one != before + 1 || after_two != before + 2) {
        std::fprintf(stderr, "VU0 interpreter fallback not counted per call: before=%llu one=%llu two=%llu\n",
                     static_cast<unsigned long long>(before), static_cast<unsigned long long>(after_one),
                     static_cast<unsigned long long>(after_two));
        return 1;
    }
    if (vu0_interpreted_calls() != after_two) {
        std::fprintf(stderr, "vu0_interpreted_calls() passthrough disagrees with vu::interpreted_calls_vu0()\n");
        return 2;
    }
    std::printf("vu0 fallback counter: %llu -> %llu -> %llu (one interpreted call each)\n",
                static_cast<unsigned long long>(before), static_cast<unsigned long long>(after_one),
                static_cast<unsigned long long>(after_two));
    return 0;
}
