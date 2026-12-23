// EE FPU tiers (Phase 2 M2.5): the exact model (fp::ee, Tier 2) against the fast host path (fp::ee::*_fast, Tier 1).
// On exact-representable dyadic values the two must agree bit-exactly, flags included, over 1M random operations.
// Adversarial classes are asserted to diverge exactly as documented: overflow clamps to 0x7F7FFFFF in the fast
// path (exact gives the 0x7FFFFFFF-class result), while exponent-255 operands fall back to the exact model in
// both. No game needed: ninja ps2fptest
#include "ps2/fpu.hpp"

#include <cstdio>
#if defined(__x86_64__)
#include <immintrin.h>
#endif
#include <cstring>
#include <random>

using namespace ps2::fp::ee;

namespace {

int failures = 0;
void check(bool ok, const char *what, std::uint32_t a = 0, std::uint32_t b = 0, std::uint32_t got = 0, std::uint32_t want = 0) {
    if (!ok) {
        std::printf("FAIL %s a=%08X b=%08X got=%08X want=%08X\n", what, a, b, got, want);
        ++failures;
    }
}

// dyadic values: k * 2^-8 for small k, plus pool constants -- products stay exact in float32, no overflow.
std::uint32_t dyadic(std::mt19937_64 &rng) {
    // Magnitudes stay <= 4 so madd/msub sums (acc + product) fit in 24 mantissa bits and RN agrees with chop.
    static constexpr std::uint32_t kPool[] = {0u, 0x3F800000u, 0xBF800000u, 0x40000000u, 0xC0000000u, 0x40400000u,
                                              0xC0400000u, 0x40800000u, 0xC0800000u, 0x3F000000u, 0xBF000000u,
                                              0x3E800000u, 0xBE800000u, 0x3E000000u, 0xBE000000u, 0x00000001u, 0x00800000u};
    if (rng() % 4 == 0) return kPool[rng() % (sizeof(kPool) / sizeof(kPool[0]))];
    const float v = static_cast<float>(static_cast<int>(rng() % 513) - 256) * 0.00390625f;
    std::uint32_t bits;
    std::memcpy(&bits, &v, 4);
    return bits;
}

void agree(std::mt19937_64 &rng, int rounds) {
    for (int i = 0; i < rounds; ++i) {
        const std::uint32_t a = dyadic(rng), b = dyadic(rng), acc = dyadic(rng);
        const std::uint32_t f0 = static_cast<std::uint32_t>(rng());
        std::uint32_t f1 = f0, f2 = f0;
        std::uint32_t r1 = add(f1, a, b), r2 = add_fast(f2, a, b);
        check(r1 == r2 && f1 == f2, "add dyadic agree", a, b, r2, r1);
        f1 = f0; f2 = f0;
        r1 = sub(f1, a, b); r2 = sub_fast(f2, a, b);
        check(r1 == r2 && f1 == f2, "sub dyadic agree", a, b, r2, r1);
        f1 = f0; f2 = f0;
        r1 = mul(f1, a, b); r2 = mul_fast(f2, a, b);
        check(r1 == r2 && f1 == f2, "mul dyadic agree", a, b, r2, r1);
        f1 = f0; f2 = f0;
        r1 = madd(f1, acc, a, b); r2 = madd_fast(f2, acc, a, b);
        check(r1 == r2 && (f1 | kStickyUnderflow) == (f2 | kStickyUnderflow),  // the host's sum hides a product that underflowed
              "madd dyadic agree", a, b, r2, r1);
        f1 = f0; f2 = f0;
        r1 = msub(f1, acc, a, b); r2 = msub_fast(f2, acc, a, b);
        check(r1 == r2 && (f1 | kStickyUnderflow) == (f2 | kStickyUnderflow),  // the host's sum hides a product that underflowed
              "msub dyadic agree", a, b, r2, r1);
        if (failures > 5) return;
    }
}

}  // namespace

int main() {
    // denormals flushed, as on the threads that run EE code (system.cpp)
#if defined(__aarch64__)
    unsigned long v;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(v));
    __asm__ __volatile__("msr fpcr, %0" : : "r"(v | (1ul << 24)));
#elif defined(__x86_64__)
    _mm_setcsr(_mm_getcsr() | 0x8040u);
#endif
    std::mt19937_64 rng(0xF17E5u);
    agree(rng, 200000);  // 200k rounds x 5 ops = 1M operations

    // Documented divergence 1: overflow -- fast clamps to the largest finite, exact keeps the 0x7FFFFFFF class.
    {
        std::uint32_t f1 = 0, f2 = 0;
        const std::uint32_t big = 0x7F7FFFFFu;
        const std::uint32_t exact = add(f1, big, big);
        const std::uint32_t fast = add_fast(f2, big, big);
        check(fast == 0x7F7FFFFFu && (f2 & kFlagOverflow), "fast overflow clamps + flags", big, big, fast, 0x7F7FFFFFu);
        // exact model: exponent 255 is an ordinary number here, so no overflow flag at 0x7FFFFFFF (pack()).
        check(exact == 0x7FFFFFFFu && !(f1 & kFlagOverflow), "exact exponent-255 result, no flag", big, big, exact, 0x7FFFFFFFu);
    }
    // Documented agreement 2: exponent-255 operands fall back to the exact model in the fast path.
    {
        std::uint32_t f1 = 0, f2 = 0;
        const std::uint32_t a = 0x7F800001u, b = 0x3F800000u;
        check(add_fast(f2, a, b) == add(f1, a, b) && f1 == f2, "expoff operand falls back exact", a, b, add_fast(f2, a, b), add(f1, a, b));
        f1 = f2 = 0;
        check(mul_fast(f2, a, b) == mul(f1, a, b) && f1 == f2, "expoff mul falls back exact", a, b, mul_fast(f2, a, b), mul(f1, a, b));
    }
    // Documented agreement 3: zero divisor / zero numerator handling is shared prelude code.
    {
        std::uint32_t f1 = 0, f2 = 0;
        check(div_fast(f2, 0x3F800000u, 0u) == div(f1, 0x3F800000u, 0u) && f1 == f2, "div by zero agrees", 0x3F800000u, 0, div_fast(f2, 0x3F800000u, 0u), div(f1, 0x3F800000u, 0u));
        f1 = f2 = 0;
        check(sqrt_fast(f2, 0xBF800000u) == sqrt(f1, 0xBF800000u) && f1 == f2, "sqrt negative agrees", 0xBF800000u, 0, sqrt_fast(f2, 0xBF800000u), sqrt(f1, 0xBF800000u));
    }
    std::printf(failures ? "fp_tiers: %d FAILURES\n" : "fp_tiers: all checks passed (1M dyadic ops agree)\n", failures);
    return failures != 0;
}
