// Native implementations of the guest CRT's string/memory routines (Phase 2 M1.5), called from translated code when the
// recompiler hooks a jal/jump to a proved memcpy/memmove/memset/memcmp/strncpy/strlen (PS2_RECOMP_CRT=1; ELF FUNC symbol
// name or a per-title --crt-hooks address file -- retail ELFs are stripped, so titles need the hooks file, addresses only).
//
// Fast path: both ranges land in one host block (main RAM or the scratchpad, mirrors included via fast<>) and the copy fits
// without wrapping past the block end: one host call. Everything else (aliases the inline path does not take, copies that
// wrap the RAM mirror, scratchpad<->RAM straddles) falls back to a byte loop through ld8/st8, whose physical() mapping is
// exactly what the guest's own routine would observe. The result register and pc follow the guest convention: v0 (r2) is
// the return value and c.pc the return address, as after `jr ra; (delay slot already executed by the caller)`.

#include "ps2/generated.hpp"

#include <cstring>

namespace ps2 {

namespace {

std::uint8_t *guest_ptr(std::uint32_t a) { return fast<std::uint8_t>(a); }

// Bytes from p to the end of its host block (main RAM or scratchpad), 0 when p is in neither.
std::size_t region_left(const std::uint8_t *p) {
    if (p >= PS2_RAM && p < PS2_RAM + kRamSize) return static_cast<std::size_t>(PS2_RAM + kRamSize - p);
    if (p >= PS2_SPR && p < PS2_SPR + kScratchpadSize) return static_cast<std::size_t>(PS2_SPR + kScratchpadSize - p);
    return 0;
}

std::uint32_t arg(const Cpu &c, unsigned r) { return c.r[r].w[0]; }
void result(Cpu &c, std::uint32_t ret, std::uint32_t v) {
    c.r[2].w[0] = v;
    c.pc = ret;
}

}  // namespace

void crt_memcpy(Cpu &c, std::uint32_t ret) {
    const std::uint32_t dst = arg(c, 4), src = arg(c, 5), n = arg(c, 6);
    std::uint8_t *d = guest_ptr(dst), *s = guest_ptr(src);
    if (d && s && n <= region_left(d) && n <= region_left(s)) {
        std::memcpy(d, s, n);
    } else {
        for (std::uint32_t i = 0; i < n; ++i) st8(dst + i, ld8(src + i));
    }
    result(c, ret, dst);
}

void crt_memmove(Cpu &c, std::uint32_t ret) {
    const std::uint32_t dst = arg(c, 4), src = arg(c, 5), n = arg(c, 6);
    std::uint8_t *d = guest_ptr(dst), *s = guest_ptr(src);
    if (d && s && n <= region_left(d) && n <= region_left(s)) {
        std::memmove(d, s, n);
    } else if (dst < src) {
        for (std::uint32_t i = 0; i < n; ++i) st8(dst + i, ld8(src + i));
    } else {
        for (std::uint32_t i = n; i-- > 0;) st8(dst + i, ld8(src + i));
    }
    result(c, ret, dst);
}

void crt_memset(Cpu &c, std::uint32_t ret) {
    const std::uint32_t dst = arg(c, 4), v = arg(c, 5) & 0xFFu, n = arg(c, 6);
    if (std::uint8_t *d = guest_ptr(dst); d && n <= region_left(d)) {
        std::memset(d, static_cast<int>(v), n);
    } else {
        for (std::uint32_t i = 0; i < n; ++i) st8(dst + i, static_cast<std::uint8_t>(v));
    }
    result(c, ret, dst);
}

void crt_memcmp(Cpu &c, std::uint32_t ret) {
    const std::uint32_t a = arg(c, 4), b = arg(c, 5), n = arg(c, 6);
    std::uint8_t *pa = guest_ptr(a), *pb = guest_ptr(b);
    std::int32_t v = 0;
    if (pa && pb && n <= region_left(pa) && n <= region_left(pb)) {
        v = std::memcmp(pa, pb, n);
    } else {
        for (std::uint32_t i = 0; i < n; ++i) {
            const auto x = ld8(a + i), y = ld8(b + i);
            if (x != y) {
                v = static_cast<std::int32_t>(x) - static_cast<std::int32_t>(y);
                break;
            }
        }
    }
    result(c, ret, static_cast<std::uint32_t>(v));
}

void crt_strncpy(Cpu &c, std::uint32_t ret) {
    const std::uint32_t dst = arg(c, 4), src = arg(c, 5), n = arg(c, 6);
    std::uint8_t *d = guest_ptr(dst), *s = guest_ptr(src);
    bool done = false;
    if (d && s && n <= region_left(d) && n <= region_left(s)) {
        std::size_t i = 0;
        for (; i < n && s[i]; ++i) d[i] = s[i];
        for (; i < n; ++i) d[i] = 0;
        done = true;
    }
    if (!done) {
        std::uint32_t i = 0;
        for (; i < n; ++i) {
            const auto ch = ld8(src + i);
            st8(dst + i, ch);
            if (!ch) break;
        }
        for (++i; i < n; ++i) st8(dst + i, 0);
    }
    result(c, ret, dst);
}

void crt_strlen(Cpu &c, std::uint32_t ret) {
    const std::uint32_t src = arg(c, 4);
    std::uint32_t len = 0;
    if (std::uint8_t *s = guest_ptr(src)) {
        if (const void *hit = std::memchr(s, 0, region_left(s))) {
            len = static_cast<std::uint32_t>(static_cast<const std::uint8_t *>(hit) - s);
            result(c, ret, len);
            return;
        }
    }
    while (ld8(src + len)) ++len;
    result(c, ret, len);
}

}  // namespace ps2
