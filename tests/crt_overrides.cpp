// Native guest-CRT overrides (runtime/src/crt_overrides.cpp) against guest memory: memcpy/memmove/memset/memcmp/
// strncpy/strlen through the EE o32 register convention, including the RAM mirrors and the scratchpad, overlap, and
// the byte-loop fallback for ranges the inline host path does not take. No game needed: ninja ps2crttest
#include "ps2/generated.hpp"

#include <cstdio>
#include <cstring>
#include <string>

using namespace ps2;

namespace {

int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

Cpu cpu;
void setup(std::uint32_t a0, std::uint32_t a1, std::uint32_t a2) {
    std::memset(&cpu, 0, sizeof cpu);
    cpu.r[4].w[0] = a0;
    cpu.r[5].w[0] = a1;
    cpu.r[6].w[0] = a2;
    cpu.pc = 0xDEAD0000u;
}
bool pc_ok() { return cpu.pc == 0xDEAD0000u; }
std::uint8_t ram_at(std::uint32_t a) { return g_ram[a & (kRamSize - 1)]; }
void put_ram(std::uint32_t a, const char *s) { std::memcpy(g_ram + a, s, std::strlen(s)); }

}  // namespace

int main() {
    // memcpy within RAM, and through the 0x20000000 mirror on the source side
    put_ram(0x1000, "hello world");
    setup(0x2000, 0x1000, 11);
    crt_memcpy(cpu, 0xDEAD0000u);
    check(pc_ok() && cpu.r[2].w[0] == 0x2000 && std::memcmp(g_ram + 0x2000, "hello world", 11) == 0, "memcpy ram");
    setup(0x3000, 0x20001000u, 5);
    crt_memcpy(cpu, 0xDEAD0000u);
    check(std::memcmp(g_ram + 0x3000, "hello", 5) == 0, "memcpy mirror src");

    // memmove with overlap (dst > src)
    put_ram(0x4000, "0123456789");
    setup(0x4002, 0x4000, 8);
    crt_memmove(cpu, 0xDEAD0000u);
    check(std::memcmp(g_ram + 0x4000, "0101234567", 10) == 0, "memmove overlap");

    // memset into the scratchpad; byte is the low byte of a1
    setup(0x70000010u, 0x1AB, 4);
    crt_memset(cpu, 0xDEAD0000u);
    check(cpu.r[2].w[0] == 0x70000010u && g_spr[0x10] == 0xAB && g_spr[0x13] == 0xAB && g_spr[0x14] == 0, "memset scratchpad");

    // memcmp: equal, less, greater (unsigned byte order)
    put_ram(0x5000, "abc");
    put_ram(0x5100, "abd");
    setup(0x5000, 0x5100, 3);
    crt_memcmp(cpu, 0xDEAD0000u);
    check(static_cast<std::int32_t>(cpu.r[2].w[0]) < 0, "memcmp less");
    setup(0x5100, 0x5000, 3);
    crt_memcmp(cpu, 0xDEAD0000u);
    check(static_cast<std::int32_t>(cpu.r[2].w[0]) > 0, "memcmp greater");
    setup(0x5000, 0x5000, 3);
    crt_memcmp(cpu, 0xDEAD0000u);
    check(cpu.r[2].w[0] == 0, "memcmp equal");

    // strncpy pads with NUL to n; stops copying at the source NUL
    put_ram(0x6000, "xy");
    setup(0x6100, 0x6000, 6);
    crt_strncpy(cpu, 0xDEAD0000u);
    check(cpu.r[2].w[0] == 0x6100 && g_ram[0x6100] == 'x' && g_ram[0x6102] == 0 && g_ram[0x6105] == 0, "strncpy pad");

    // strlen in RAM mirror and scratchpad
    setup(0x20006000u, 0, 0);
    crt_strlen(cpu, 0xDEAD0000u);
    check(cpu.r[2].w[0] == 2, "strlen mirror");
    std::memcpy(g_spr + 0x100, "scratch", 8);
    setup(0x70000100u, 0, 0);
    crt_strlen(cpu, 0xDEAD0000u);
    check(cpu.r[2].w[0] == 7, "strlen scratchpad");

    // Fallback path: a copy that wraps the end of RAM (dst near the top, source at 0) goes byte by byte through the
    // mirror mapping instead of one host memcpy.
    put_ram(0, "wrap!");
    setup(kRamSize - 2, 0, 5);
    crt_memcpy(cpu, 0xDEAD0000u);
    check(ram_at(kRamSize - 2) == 'w' && ram_at(kRamSize - 1) == 'r' && ram_at(0) == 'a' && ram_at(1) == 'p' && ram_at(2) == '!',
          "memcpy wrap fallback");

    std::printf(failures ? "crt_overrides: %d FAILURES\n" : "crt_overrides: all checks passed\n", failures);
    return failures != 0;
}
