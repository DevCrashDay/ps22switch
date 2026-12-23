#include "vu_jit_arm64.hpp"
#include "vu_jit_web.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>

namespace ps2::vu::jit::arm64 {
namespace {

constexpr std::uint32_t kMask = 16383u;
constexpr int kAcc = 32;
constexpr std::size_t kArenaSize = 8u << 20;  // 8 MiB RX/RW JIT arena

std::uint32_t vf_off(unsigned reg) { return static_cast<std::uint32_t>(offsetof(Vu0Regs, vf) + reg * 16u); }
std::uint32_t reg_off(int reg) {
    return reg == kAcc ? static_cast<std::uint32_t>(offsetof(Vu0Regs, acc)) : vf_off(static_cast<unsigned>(reg));
}
std::uint32_t vi_off(unsigned reg) { return static_cast<std::uint32_t>(offsetof(Vu0Regs, vi) + (reg & 15u) * 2u); }
constexpr std::uint32_t kOffQ = offsetof(Vu0Regs, q);
constexpr std::uint32_t kOffP = offsetof(Vu0Regs, p);
constexpr std::uint32_t kOffI = offsetof(Vu0Regs, i);
constexpr std::uint32_t kOffR = offsetof(Vu0Regs, r);

// ---------------------------------------------------------------------------
// 1. libnx Dual-Mapped JIT Arena (8 MiB)
// ---------------------------------------------------------------------------
struct JitArena {
    Jit jit{};
    bool ready = false;
    bool failed = false;
    std::size_t used = 0;
    std::uint32_t programs_compiled = 0;
    std::uint32_t dead_flag_elided = 0;
    std::uint64_t native_ops = 0;
    std::uint64_t fallback_ops = 0;

    bool init() {
        if (ready) return true;
        if (failed) return false;
        const Result rc = jitCreate(&jit, kArenaSize);
        if (R_FAILED(rc)) {
            failed = true;
            std::fprintf(stderr, "[vu-jit] jitCreate(%zu) failed: 0x%X\n", kArenaSize, rc);
            return false;
        }
        ready = true;
        return true;
    }

    void *commit(const std::vector<std::uint32_t> &words) {
        if (!init() || words.empty()) return nullptr;
        const std::size_t bytes = words.size() * 4u;
        const std::size_t aligned_off = (used + 15u) & ~std::size_t{15u};
        if (aligned_off + bytes > kArenaSize) {
            std::fprintf(stderr, "[vu-jit] arena full (%zu / %zu bytes)\n", aligned_off + bytes, kArenaSize);
            return nullptr;
        }
        Result rc = jitTransitionToWritable(&jit);
        if (R_FAILED(rc)) {
            std::fprintf(stderr, "[vu-jit] jitTransitionToWritable failed: 0x%X\n", rc);
            return nullptr;
        }
        auto *rw = static_cast<std::uint8_t *>(jitGetRwAddr(&jit)) + aligned_off;
        auto *rx = static_cast<std::uint8_t *>(jitGetRxAddr(&jit)) + aligned_off;
        std::memcpy(rw, words.data(), bytes);
        armDCacheFlush(rw, bytes);
        rc = jitTransitionToExecutable(&jit);
        if (R_FAILED(rc)) {
            std::fprintf(stderr, "[vu-jit] jitTransitionToExecutable failed: 0x%X\n", rc);
            return nullptr;
        }
        armICacheInvalidate(rx, bytes);
        used = aligned_off + bytes;
        return rx;
    }
};

JitArena g_arena;

// ---------------------------------------------------------------------------
// 2. Zero-Dependency AArch64 + NEON Emitter
// ---------------------------------------------------------------------------
enum Cond : std::uint32_t {
    kEQ = 0, kNE = 1, kCS = 2, kCC = 3, kMI = 4, kPL = 5, kVS = 6, kVC = 7,
    kHI = 8, kLS = 9, kGE = 10, kLT = 11, kGT = 12, kLE = 13, kAL = 14
};

struct Arm64Emitter {
    std::vector<std::uint32_t> code;
    struct Fixup {
        std::size_t inst_idx;
        int label_id;
        int kind;  // 0 = B (imm26), 1 = B.cond/CBZ/CBNZ (imm19)
    };
    std::vector<int> labels;
    std::vector<Fixup> fixups;

    int new_label() {
        labels.push_back(-1);
        return static_cast<int>(labels.size() - 1);
    }
    void bind(int lbl) { labels[lbl] = static_cast<int>(code.size()); }
    void emit(std::uint32_t w) { code.push_back(w); }

    void b(int lbl) {
        fixups.push_back({code.size(), lbl, 0});
        emit(0x14000000u);
    }
    void b_cond(Cond c, int lbl) {
        fixups.push_back({code.size(), lbl, 1});
        emit(0x54000000u | static_cast<std::uint32_t>(c));
    }
    void cbz(unsigned wt, int lbl) {
        fixups.push_back({code.size(), lbl, 1});
        emit(0x34000000u | (wt & 31u));
    }
    void cbnz(unsigned wt, int lbl) {
        fixups.push_back({code.size(), lbl, 1});
        emit(0x35000000u | (wt & 31u));
    }
    bool finalize() {
        for (const Fixup &f : fixups) {
            const int target = labels[f.label_id];
            if (target < 0) return false;
            const std::int32_t disp = target - static_cast<std::int32_t>(f.inst_idx);
            if (f.kind == 0) {
                code[f.inst_idx] |= static_cast<std::uint32_t>(disp) & 0x03FFFFFFu;
            } else {
                code[f.inst_idx] |= (static_cast<std::uint32_t>(disp) & 0x7FFFFu) << 5;
            }
        }
        return true;
    }

    // System / Calls / Stack
    void ret() { emit(0xD65F03C0u); }
    void blr_raw(unsigned xn) { emit(0xD63F0000u | ((xn & 31u) << 5)); }
    void blr(unsigned xn) {
        blr_raw(xn);
        // Reload clamp constants v6/v7 using w8 so return value in w0 is preserved
        mov_imm32(8, 0x7F7FFFFFu);
        dup_w(6, 8);
        mov_imm32(8, 0xFF7FFFFFu);
        dup_w(7, 8);
    }
    void stp_pre(unsigned xt1, unsigned xt2, int imm_bytes) {
        const std::uint32_t imm7 = static_cast<std::uint32_t>(imm_bytes >> 3) & 0x7Fu;
        emit(0xA9800000u | (imm7 << 15) | ((xt2 & 31u) << 10) | (31u << 5) | (xt1 & 31u));
    }
    void ldp_post(unsigned xt1, unsigned xt2, int imm_bytes) {
        const std::uint32_t imm7 = static_cast<std::uint32_t>(imm_bytes >> 3) & 0x7Fu;
        emit(0xA8C00000u | (imm7 << 15) | ((xt2 & 31u) << 10) | (31u << 5) | (xt1 & 31u));
    }
    void stp_off(unsigned xt1, unsigned xt2, int imm_bytes) {
        const std::uint32_t imm7 = static_cast<std::uint32_t>(imm_bytes >> 3) & 0x7Fu;
        emit(0xA9000000u | (imm7 << 15) | ((xt2 & 31u) << 10) | (31u << 5) | (xt1 & 31u));
    }
    void ldp_off(unsigned xt1, unsigned xt2, int imm_bytes) {
        const std::uint32_t imm7 = static_cast<std::uint32_t>(imm_bytes >> 3) & 0x7Fu;
        emit(0xA9400000u | (imm7 << 15) | ((xt2 & 31u) << 10) | (31u << 5) | (xt1 & 31u));
    }
    void mrs_fpcr(unsigned xd) { emit(0xD53B4400u | (xd & 31u)); }
    void msr_fpcr(unsigned xd) { emit(0xD51B4400u | (xd & 31u)); }

    // Scalar Moves & ALU
    void mov_x(unsigned xd, unsigned xn) { emit(0xAA0003E0u | ((xn & 31u) << 16) | (xd & 31u)); }
    void mov_w(unsigned wd, unsigned wn) { emit(0x2A0003E0u | ((wn & 31u) << 16) | (wd & 31u)); }
    void movz_w(unsigned wd, std::uint16_t imm, unsigned hw = 0) {
        emit(0x52800000u | ((hw & 3u) << 21) | (static_cast<std::uint32_t>(imm) << 5) | (wd & 31u));
    }
    void movk_w(unsigned wd, std::uint16_t imm, unsigned hw) {
        emit(0x72800000u | ((hw & 3u) << 21) | (static_cast<std::uint32_t>(imm) << 5) | (wd & 31u));
    }
    void mov_imm32(unsigned wd, std::uint32_t v) {
        movz_w(wd, static_cast<std::uint16_t>(v & 0xFFFFu), 0);
        if (v >> 16) movk_w(wd, static_cast<std::uint16_t>(v >> 16), 1);
    }
    void mov_imm64(unsigned xd, std::uint64_t v) {
        emit(0xD2800000u | (static_cast<std::uint32_t>(v & 0xFFFFu) << 5) | (xd & 31u));
        for (unsigned hw = 1; hw < 4; ++hw) {
            const std::uint16_t part = static_cast<std::uint16_t>((v >> (hw * 16u)) & 0xFFFFu);
            if (part) emit(0xF2800000u | (hw << 21) | (static_cast<std::uint32_t>(part) << 5) | (xd & 31u));
        }
    }
    void add_w_imm(unsigned wd, unsigned wn, std::uint32_t imm12) {
        emit(0x11000000u | ((imm12 & 0xFFFu) << 10) | ((wn & 31u) << 5) | (wd & 31u));
    }
    void sub_w_imm(unsigned wd, unsigned wn, std::uint32_t imm12) {
        emit(0x51000000u | ((imm12 & 0xFFFu) << 10) | ((wn & 31u) << 5) | (wd & 31u));
    }
    void add_w(unsigned wd, unsigned wn, unsigned wm) { emit(0x0B000000u | ((wm & 31u) << 16) | ((wn & 31u) << 5) | (wd & 31u)); }
    void sub_w(unsigned wd, unsigned wn, unsigned wm) { emit(0x4B000000u | ((wm & 31u) << 16) | ((wn & 31u) << 5) | (wd & 31u)); }
    void and_w(unsigned wd, unsigned wn, unsigned wm) { emit(0x0A000000u | ((wm & 31u) << 16) | ((wn & 31u) << 5) | (wd & 31u)); }
    void orr_w(unsigned wd, unsigned wn, unsigned wm) { emit(0x2A000000u | ((wm & 31u) << 16) | ((wn & 31u) << 5) | (wd & 31u)); }
    void sxth_w(unsigned wd, unsigned wn) { emit(0x13003C00u | ((wn & 31u) << 5) | (wd & 31u)); }
    void lsl_w_imm(unsigned wd, unsigned wn, unsigned sh) {
        const unsigned r = (32u - sh) & 31u;
        const unsigned s = 31u - sh;
        emit(0x53000000u | (r << 16) | (s << 10) | ((wn & 31u) << 5) | (wd & 31u));
    }
    void cmp_w(unsigned wn, unsigned wm) { emit(0x6B00001Fu | ((wm & 31u) << 16) | ((wn & 31u) << 5)); }
    void cmp_w_imm(unsigned wn, std::uint32_t imm12) { emit(0x7100001Fu | ((imm12 & 0xFFFu) << 10) | ((wn & 31u) << 5)); }

    // Memory
    void ldr_w(unsigned wt, unsigned xn, std::uint32_t off) {
        emit(0xB9400000u | (((off >> 2) & 0xFFFu) << 10) | ((xn & 31u) << 5) | (wt & 31u));
    }
    void str_w(unsigned wt, unsigned xn, std::uint32_t off) {
        emit(0xB9000000u | (((off >> 2) & 0xFFFu) << 10) | ((xn & 31u) << 5) | (wt & 31u));
    }
    void ldrh_w(unsigned wt, unsigned xn, std::uint32_t off) {
        emit(0x79400000u | (((off >> 1) & 0xFFFu) << 10) | ((xn & 31u) << 5) | (wt & 31u));
    }
    void strh_w(unsigned wt, unsigned xn, std::uint32_t off) {
        emit(0x79000000u | (((off >> 1) & 0xFFFu) << 10) | ((xn & 31u) << 5) | (wt & 31u));
    }
    void ldr_q(unsigned qt, unsigned xn, std::uint32_t off) {
        emit(0x3DC00000u | (((off >> 4) & 0xFFFu) << 10) | ((xn & 31u) << 5) | (qt & 31u));
    }
    void str_q(unsigned qt, unsigned xn, std::uint32_t off) {
        emit(0x3D800000u | (((off >> 4) & 0xFFFu) << 10) | ((xn & 31u) << 5) | (qt & 31u));
    }
    void ldr_q_reg(unsigned qt, unsigned xn, unsigned xm) {
        emit(0x3CE06800u | ((xm & 31u) << 16) | ((xn & 31u) << 5) | (qt & 31u));
    }
    void str_q_reg(unsigned qt, unsigned xn, unsigned xm) {
        emit(0x3CA06800u | ((xm & 31u) << 16) | ((xn & 31u) << 5) | (qt & 31u));
    }
    void str_w_reg(unsigned wt, unsigned xn, unsigned xm) {
        emit(0xB8206800u | ((xm & 31u) << 16) | ((xn & 31u) << 5) | (wt & 31u));
    }
    void ldrh_w_reg(unsigned wt, unsigned xn, unsigned xm) {
        emit(0x78606800u | ((xm & 31u) << 16) | ((xn & 31u) << 5) | (wt & 31u));
    }

    // NEON 128-bit 4S
    void mov_v(unsigned vd, unsigned vn) {
        emit(0x4EA01C00u | ((vn & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u));
    }
    void dup_w(unsigned vd, unsigned wn) { emit(0x4E040C00u | ((wn & 31u) << 5) | (vd & 31u)); }
    void dup_lane(unsigned vd, unsigned vn, unsigned lane) {
        emit(0x4E000400u | (((lane * 8u) + 4u) << 16) | ((vn & 31u) << 5) | (vd & 31u));
    }
    void umov_w(unsigned wd, unsigned vn, unsigned lane) {
        emit(0x0E003C00u | (((lane * 8u) + 4u) << 16) | ((vn & 31u) << 5) | (wd & 31u));
    }
    void ins_lane(unsigned vd, unsigned dl, unsigned vn, unsigned sl) {
        emit(0x6E000400u | (((dl * 8u) + 4u) << 16) | ((sl & 3u) << 13) | ((vn & 31u) << 5) | (vd & 31u));
    }
    void fadd(unsigned vd, unsigned vn, unsigned vm) { emit(0x4E20D400u | ((vm & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u)); }
    void fsub(unsigned vd, unsigned vn, unsigned vm) { emit(0x4EA0D400u | ((vm & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u)); }
    void fmul(unsigned vd, unsigned vn, unsigned vm) { emit(0x6E20DC00u | ((vm & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u)); }
    void fmla(unsigned vd, unsigned vn, unsigned vm) { emit(0x4E20CC00u | ((vm & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u)); }
    void fmls(unsigned vd, unsigned vn, unsigned vm) { emit(0x4EA0CC00u | ((vm & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u)); }
    void fabs(unsigned vd, unsigned vn) { emit(0x4EA0F800u | ((vn & 31u) << 5) | (vd & 31u)); }
    void fmax(unsigned vd, unsigned vn, unsigned vm) { emit(0x4E20F400u | ((vm & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u)); }
    void fmin(unsigned vd, unsigned vn, unsigned vm) { emit(0x4EA0F400u | ((vm & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u)); }
    void scvtf(unsigned vd, unsigned vn, int fbits) {
        if (fbits == 0) emit(0x4E21D800u | ((vn & 31u) << 5) | (vd & 31u));
        else emit(0x4F00E400u | ((static_cast<unsigned>(64 - fbits) & 0x3Fu) << 16) | ((vn & 31u) << 5) | (vd & 31u));
    }
    void fcvtzs(unsigned vd, unsigned vn, int fbits) {
        if (fbits == 0) emit(0x4EA1B800u | ((vn & 31u) << 5) | (vd & 31u));
        else emit(0x4F00FC00u | ((static_cast<unsigned>(64 - fbits) & 0x3Fu) << 16) | ((vn & 31u) << 5) | (vd & 31u));
    }
    void ext(unsigned vd, unsigned vn, unsigned vm, unsigned imm4) {
        emit(0x6E000000u | ((vm & 31u) << 16) | ((imm4 & 15u) << 11) | ((vn & 31u) << 5) | (vd & 31u));
    }
    void umin_4s(unsigned vd, unsigned vn, unsigned vm) { emit(0x6EA06C00u | ((vm & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u)); }
    void smin_4s(unsigned vd, unsigned vn, unsigned vm) { emit(0x4EA06C00u | ((vm & 31u) << 16) | ((vn & 31u) << 5) | (vd & 31u)); }
};

// ---------------------------------------------------------------------------
// 3. C++ Runtime Helpers Called by JIT Code
// ---------------------------------------------------------------------------
struct VuJitCtx {
    vuops::FlagPipe fl;
};

VuJitCtx g_ctx;

void helper_start_flags(VuJitCtx *ctx, Vu0Regs *r) {
    ctx->fl.t = 16;
    ctx->fl.q_pending = false;
    ctx->fl.p_ready = 0;
    ctx->fl.start(*r);
}

void helper_init_q(VuJitCtx *ctx) {
    ctx->fl.t = 16;
    ctx->fl.q_pending = false;
    ctx->fl.p_ready = 0;
}

void helper_end_flags(VuJitCtx *ctx, Vu0Regs *r) {
    ctx->fl.flush_q(*r);
    r->mac = ctx->fl.mac();
    r->status = ctx->fl.status();
    r->clip = ctx->fl.clip();
}

void helper_clip(VuJitCtx *ctx, Vu0Regs *r, std::uint32_t fs, std::uint32_t ft) {
    const std::uint32_t c = vuops::clip_value(*r, r->vf[fs], r->vf[ft].w[3]);
    ctx->fl.set_clip(c, ctx->fl.t);
}

void helper_set_mac(VuJitCtx *ctx, Vu0Regs *r, std::uint32_t reg_and_dest) {
    const int target = static_cast<int>(reg_and_dest & 63u);
    const unsigned dest = (reg_and_dest >> 6) & 15u;
    const Reg128 &v = (target == kAcc) ? r->acc : r->vf[target];
    vu::macro_flags(*r, v, dest);
    ctx->fl.set_mac(r->mac, r->status);
}

std::uint32_t helper_flag_read(VuJitCtx *ctx, std::uint32_t op_id) {
    switch (op_id) {
    case 0: return ctx->fl.mac();
    case 1: return ctx->fl.status();
    case 2: return ctx->fl.clip();
    default: return 0;
    }
}

void helper_flag_set(VuJitCtx *ctx, std::uint32_t op_id, std::uint32_t val) {
    if (op_id == 0) {
        ctx->fl.set_clip(val & 0xFFFFFFu, ctx->fl.t - 4u);
    } else if (op_id == 1) {
        ctx->fl.force_mac(ctx->fl.mac(), (ctx->fl.status() & 0x3Fu) | (val & 0xFC0u));
    }
}

void helper_div_val(VuJitCtx *ctx, Vu0Regs *r, std::uint32_t num, std::uint32_t den) {
    const std::uint32_t before = ctx->fl.begin_q(*r);
    vu::div(*r, num, den);
    ctx->fl.end_q(*r, before, 7);
}

void helper_sqrt_val(VuJitCtx *ctx, Vu0Regs *r, std::uint32_t val) {
    const std::uint32_t before = ctx->fl.begin_q(*r);
    vu::sqrt(*r, val);
    ctx->fl.end_q(*r, before, 7);
}

void helper_rsqrt_val(VuJitCtx *ctx, Vu0Regs *r, std::uint32_t num, std::uint32_t den) {
    const std::uint32_t before = ctx->fl.begin_q(*r);
    vu::rsqrt(*r, num, den);
    ctx->fl.end_q(*r, before, 13);
}

void helper_sync_q(VuJitCtx *ctx, Vu0Regs *r) { ctx->fl.sync_q(*r); }
void helper_waitq(VuJitCtx *ctx, Vu0Regs *r) { ctx->fl.flush_q(*r); }

void helper_efu(Vu0Regs *r, std::uint32_t packed) {
    const unsigned index = packed & 0xFFu;
    const unsigned fs = (packed >> 8) & 31u;
    const unsigned fsf = (packed >> 13) & 3u;
    vuops::efu(*r, index, fs, fsf);
}

// Sends the whole packet at once, not in step with later stores as compiled programs do (vuops::Kick). A dry run is recorded by kick itself.
void helper_kick(std::uint32_t addr) { vu::kick(1, addr); }

std::uint32_t helper_top() { return vu::top(); }
std::uint32_t helper_itop() { return vu::itop(); }

void helper_interpret(VuJitCtx *ctx, Vu0Regs *r, std::uint32_t pc) {
    ctx->fl.flush_q(*r);
    if (vu::jit::g_dry) {
        vu::jit::g_escape = static_cast<std::int64_t>(pc);
        return;
    }
    vu::interpret(1, pc);
}

void helper_r_op(Vu0Regs *r, std::uint32_t op_packed) {
    const unsigned kind = op_packed & 3u;
    const unsigned fs = (op_packed >> 2) & 31u;
    const unsigned ft = (op_packed >> 7) & 31u;
    const unsigned fsf = (op_packed >> 12) & 3u;
    const unsigned dest = (op_packed >> 14) & 15u;
    if (kind == 0) {
        r->r = vu::rand_next(r->r);
        if (ft) for (int i = 0; i < 4; ++i) if (dest & (8u >> i)) r->vf[ft].w[i] = r->r | fp::kOne;
    } else if (kind == 1) {
        if (ft) for (int i = 0; i < 4; ++i) if (dest & (8u >> i)) r->vf[ft].w[i] = (r->r & 0x7FFFFFu) | fp::kOne;
    } else if (kind == 2) {
        r->r = r->vf[fs].w[fsf] & 0x7FFFFFu;
    } else if (kind == 3) {
        r->r = (r->r ^ r->vf[fs].w[fsf]) & 0x7FFFFFu;
    }
}

void helper_fallback_upper(Vu0Regs *r, std::uint32_t hi) {
    const unsigned funct = hi & 63u;
    const unsigned dest = (hi >> 21) & 15u;
    const unsigned ft = (hi >> 16) & 31u;
    const unsigned fs = (hi >> 11) & 31u;
    const unsigned fd = (hi >> 6) & 31u;
    if (funct == 0x2Eu && fd) {  // OPMSUB
        const Reg128 s = r->vf[fs], t = r->vf[ft], a = r->acc;
        if (dest & 8u) r->vf[fd].w[0] = fp::sub(a.w[0], fp::mul(s.w[1], t.w[2]));
        if (dest & 4u) r->vf[fd].w[1] = fp::sub(a.w[1], fp::mul(s.w[2], t.w[0]));
        if (dest & 2u) r->vf[fd].w[2] = fp::sub(a.w[2], fp::mul(s.w[0], t.w[1]));
    } else if (funct >= 0x3Cu) {
        const unsigned index = ((hi >> 6) & 31u) * 4u + (funct & 3u);
        if (index == 0x2Eu) {  // OPMULA
            const Reg128 s = r->vf[fs], t = r->vf[ft];
            r->acc.w[0] = fp::mul(s.w[1], t.w[2]);
            r->acc.w[1] = fp::mul(s.w[2], t.w[0]);
            r->acc.w[2] = fp::mul(s.w[0], t.w[1]);
        }
    }
}

// ---------------------------------------------------------------------------
// 4. Register Cache & AArch64 NEON Codegen
// ---------------------------------------------------------------------------
struct RegCache {
    Arm64Emitter &e;
    struct Slot {
        int vreg = -1;
        bool dirty = false;
        std::uint32_t age = 0;
    };
    Slot slots[16]{};
    std::uint32_t tick = 0;

    explicit RegCache(Arm64Emitter &emitter) : e(emitter) {}

    void reset() {
        for (auto &s : slots) {
            s.vreg = -1;
            s.dirty = false;
            s.age = 0;
        }
        tick = 0;
    }

    int find(int vreg) const {
        for (int i = 0; i < 16; ++i)
            if (slots[i].vreg == vreg) return i;
        return -1;
    }

    void flush_all() {
        for (int i = 0; i < 16; ++i) {
            if (slots[i].vreg >= 0 && slots[i].dirty && slots[i].vreg != 0) {
                e.str_q(16u + static_cast<unsigned>(i), 19, reg_off(slots[i].vreg));
            }
            slots[i].vreg = -1;
            slots[i].dirty = false;
            slots[i].age = 0;
        }
    }

    unsigned alloc_slot(int vreg) {
        int idx = find(vreg);
        if (idx >= 0) {
            slots[idx].age = ++tick;
            return 16u + static_cast<unsigned>(idx);
        }
        int victim = 0;
        std::uint32_t oldest = UINT32_MAX;
        for (int i = 0; i < 16; ++i) {
            if (slots[i].vreg < 0) {
                victim = i;
                break;
            }
            if (slots[i].age < oldest) {
                oldest = slots[i].age;
                victim = i;
            }
        }
        if (slots[victim].vreg >= 0 && slots[victim].dirty && slots[victim].vreg != 0) {
            e.str_q(16u + static_cast<unsigned>(victim), 19, reg_off(slots[victim].vreg));
        }
        slots[victim].vreg = vreg;
        slots[victim].dirty = false;
        slots[victim].age = ++tick;
        return 16u + static_cast<unsigned>(victim);
    }

    unsigned read(int vreg) {
        int idx = find(vreg);
        if (idx >= 0) {
            slots[idx].age = ++tick;
            return 16u + static_cast<unsigned>(idx);
        }
        unsigned q = alloc_slot(vreg);
        e.ldr_q(q, 19, reg_off(vreg));
        return q;
    }

    unsigned write_full(int vreg) {
        if (vreg == 0) return 0;
        unsigned q = alloc_slot(vreg);
        slots[q - 16u].dirty = true;
        return q;
    }

    void mark_dirty(int vreg) {
        if (vreg == 0) return;
        int idx = find(vreg);
        if (idx >= 0) slots[idx].dirty = true;
    }
};

void emit_write_masked(Arm64Emitter &e, RegCache &rc, int target_vreg, unsigned dest, unsigned src_q) {
    if (target_vreg == 0 || dest == 0) return;
    if (dest == 0xFu) {
        unsigned dst_q = rc.write_full(target_vreg);
        if (dst_q != src_q) e.mov_v(dst_q, src_q);
        return;
    }
    unsigned dst_q = rc.read(target_vreg);
    rc.mark_dirty(target_vreg);
    for (int lane = 0; lane < 4; ++lane) {
        if (dest & (8u >> lane)) {
            e.ins_lane(dst_q, static_cast<unsigned>(lane), src_q, static_cast<unsigned>(lane));
        }
    }
}

void emit_clamp_out(Arm64Emitter &e, unsigned vd) {
    e.fmin(vd, vd, 6);
    e.fmax(vd, vd, 7);
}

void emit_clamp_in(Arm64Emitter &e, unsigned vd, unsigned src_q) {
    e.umin_4s(vd, src_q, 7);
    e.smin_4s(vd, vd, 6);
}

int upper_target(std::uint32_t hi) {
    const unsigned funct = hi & 63u;
    if (funct < 0x3Cu) return static_cast<int>((hi >> 6) & 31u);
    const unsigned idx = ((hi >> 6) & 31u) * 4u + (funct & 3u);
    if ((idx >= 0x10 && idx <= 0x17) || idx == 0x1D) return static_cast<int>((hi >> 16) & 31u);
    if (idx == 0x1F || idx == 0x2F) return -1;
    return kAcc;
}

bool lower_reads_vf(std::uint32_t lo, std::uint32_t hi, int reg) {
    if (reg <= 0 || reg >= 32 || (hi & 0x80000000u)) return false;
    const unsigned op = lo >> 25;
    if (op == 0x01 || op == 0x05 || op == 0x07) return ((lo >> 11) & 31u) == static_cast<unsigned>(reg);
    if (op == 0x40) {
        const unsigned funct = lo & 63u;
        const unsigned fs = (lo >> 11) & 31u, ft = (lo >> 16) & 31u;
        if (funct < 0x3C) return false;
        const unsigned idx = ((lo >> 6) & 31u) * 4u + (funct & 3u);
        if (idx == 0x30 || idx == 0x31 || idx == 0x35 || idx == 0x37 || idx == 0x3C || idx == 0x42 || idx == 0x43)
            return fs == static_cast<unsigned>(reg);
        if (idx == 0x38 || idx == 0x3A) return fs == static_cast<unsigned>(reg) || ft == static_cast<unsigned>(reg);
        if (idx == 0x39) return ft == static_cast<unsigned>(reg);
        if (idx >= 0x70 && idx <= 0x7E) return fs == static_cast<unsigned>(reg);
    }
    return false;
}

bool program_reads_flags(const std::uint8_t *code, const std::vector<std::uint32_t> &pcs, bool &mac_live) {
    bool any = false;
    mac_live = false;
    for (std::uint32_t pc : pcs) {
        std::uint32_t lo, hi;
        std::memcpy(&lo, code + pc, 4);
        std::memcpy(&hi, code + pc + 4, 4);
        if (hi & 0x80000000u) continue;
        const unsigned op = lo >> 25;
        if (op >= 0x10 && op <= 0x1C) {
            any = true;
            if (op >= 0x14 && op <= 0x1B) mac_live = true;
        }
    }
    return any;
}

bool program_uses_q(const std::uint8_t *code, const std::vector<std::uint32_t> &pcs) {
    for (std::uint32_t pc : pcs) {
        std::uint32_t lo, hi;
        std::memcpy(&lo, code + pc, 4);
        std::memcpy(&hi, code + pc + 4, 4);
        if (hi & 0x80000000u) continue;
        if ((lo >> 25) == 0x40u && (lo & 63u) >= 0x3Cu) {
            const unsigned idx = ((lo >> 6) & 31u) * 4u + (lo & 3u);
            if (idx == 0x38u || idx == 0x39u || idx == 0x3Au) return true;
        }
    }
    return false;
}

void emit_upper(Arm64Emitter &e, RegCache &rc, std::uint32_t hi, bool flags_live, bool mac_live, bool uses_q) {
    const unsigned funct = hi & 63u;
    const unsigned dest = (hi >> 21) & 15u;
    const unsigned ft = (hi >> 16) & 31u;
    const unsigned fs = (hi >> 11) & 31u;
    const unsigned fd = (hi >> 6) & 31u;

    if (funct == 0x3Fu && (((hi >> 6) & 31u) * 4u + 3u) == 0x2Fu) {
        g_arena.native_ops++;
        return;  // NOP
    }

    auto maybe_mac = [&](int target, int kind) {
        // kind 0..4 (add,sub,mul,madd,msub) update MAC/STATUS; 5..6 (max,min) do not
        if (mac_live && kind <= 4) {
            rc.flush_all();
            e.mov_x(0, 21);
            e.mov_x(1, 19);
            e.mov_imm32(2, static_cast<std::uint32_t>(target) | (dest << 6));
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_set_mac));
            e.blr(9);
        }
    };

    auto do_bc_bin = [&](int target, int kind, unsigned bc) {
        unsigned qs = rc.read(static_cast<int>(fs));
        unsigned qt = rc.read(static_cast<int>(ft));
        emit_clamp_in(e, 0, qs);
        e.dup_lane(1, qt, bc);
        emit_clamp_in(e, 1, 1);
        if (kind == 0) { e.fadd(2, 0, 1); emit_clamp_out(e, 2); }
        else if (kind == 1) { e.fsub(2, 0, 1); emit_clamp_out(e, 2); }
        else if (kind == 2) { e.fmul(2, 0, 1); emit_clamp_out(e, 2); }
        else if (kind == 3) { unsigned qa = rc.read(kAcc); e.mov_v(2, qa); e.fmla(2, 0, 1); }
        else if (kind == 4) { unsigned qa = rc.read(kAcc); e.mov_v(2, qa); e.fmls(2, 0, 1); }
        else if (kind == 5) { e.fmax(2, 0, 1); }
        else if (kind == 6) { e.fmin(2, 0, 1); }
        emit_write_masked(e, rc, target, dest, 2);
        maybe_mac(target, kind);
        g_arena.native_ops++;
    };

    auto do_vec_bin = [&](int target, int kind) {
        unsigned qs = rc.read(static_cast<int>(fs));
        unsigned qt = rc.read(static_cast<int>(ft));
        emit_clamp_in(e, 0, qs);
        emit_clamp_in(e, 1, qt);
        if (kind == 0) { e.fadd(2, 0, 1); emit_clamp_out(e, 2); }
        else if (kind == 1) { e.fsub(2, 0, 1); emit_clamp_out(e, 2); }
        else if (kind == 2) { e.fmul(2, 0, 1); emit_clamp_out(e, 2); }
        else if (kind == 3) { unsigned qa = rc.read(kAcc); e.mov_v(2, qa); e.fmla(2, 0, 1); }
        else if (kind == 4) { unsigned qa = rc.read(kAcc); e.mov_v(2, qa); e.fmls(2, 0, 1); }
        else if (kind == 5) { e.fmax(2, 0, 1); }
        else if (kind == 6) { e.fmin(2, 0, 1); }
        emit_write_masked(e, rc, target, dest, 2);
        maybe_mac(target, kind);
        g_arena.native_ops++;
    };

    auto do_scalar_bin = [&](int target, int kind, std::uint32_t reg_off_scalar) {
        if (reg_off_scalar == kOffQ && uses_q) {
            rc.flush_all();
            e.mov_x(0, 21);
            e.mov_x(1, 19);
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_sync_q));
            e.blr(9);
        }
        unsigned qs = rc.read(static_cast<int>(fs));
        emit_clamp_in(e, 0, qs);
        e.ldr_w(0, 19, reg_off_scalar);
        e.dup_w(1, 0);
        emit_clamp_in(e, 1, 1);
        if (kind == 0) { e.fadd(2, 0, 1); emit_clamp_out(e, 2); }
        else if (kind == 1) { e.fsub(2, 0, 1); emit_clamp_out(e, 2); }
        else if (kind == 2) { e.fmul(2, 0, 1); emit_clamp_out(e, 2); }
        else if (kind == 3) { unsigned qa = rc.read(kAcc); e.mov_v(2, qa); e.fmla(2, 0, 1); }
        else if (kind == 4) { unsigned qa = rc.read(kAcc); e.mov_v(2, qa); e.fmls(2, 0, 1); }
        else if (kind == 5) { e.fmax(2, 0, 1); }
        else if (kind == 6) { e.fmin(2, 0, 1); }
        emit_write_masked(e, rc, target, dest, 2);
        maybe_mac(target, kind);
        g_arena.native_ops++;
    };

    if (funct < 0x3Cu) {
        if (funct <= 0x03u) { do_bc_bin(static_cast<int>(fd), 0, funct & 3u); return; }
        if (funct <= 0x07u) { do_bc_bin(static_cast<int>(fd), 1, funct & 3u); return; }
        if (funct <= 0x0Bu) { do_bc_bin(static_cast<int>(fd), 3, funct & 3u); return; }
        if (funct <= 0x0Fu) { do_bc_bin(static_cast<int>(fd), 4, funct & 3u); return; }
        if (funct <= 0x13u) { do_bc_bin(static_cast<int>(fd), 5, funct & 3u); return; }
        if (funct <= 0x17u) { do_bc_bin(static_cast<int>(fd), 6, funct & 3u); return; }
        if (funct <= 0x1Bu) { do_bc_bin(static_cast<int>(fd), 2, funct & 3u); return; }
        switch (funct) {
        case 0x1Cu: do_scalar_bin(static_cast<int>(fd), 2, kOffQ); return;
        case 0x1Du: do_scalar_bin(static_cast<int>(fd), 5, kOffI); return;
        case 0x1Eu: do_scalar_bin(static_cast<int>(fd), 2, kOffI); return;
        case 0x1Fu: do_scalar_bin(static_cast<int>(fd), 6, kOffI); return;
        case 0x20u: do_scalar_bin(static_cast<int>(fd), 0, kOffQ); return;
        case 0x21u: do_scalar_bin(static_cast<int>(fd), 3, kOffQ); return;
        case 0x22u: do_scalar_bin(static_cast<int>(fd), 0, kOffI); return;
        case 0x23u: do_scalar_bin(static_cast<int>(fd), 3, kOffI); return;
        case 0x24u: do_scalar_bin(static_cast<int>(fd), 1, kOffQ); return;
        case 0x25u: do_scalar_bin(static_cast<int>(fd), 4, kOffQ); return;
        case 0x26u: do_scalar_bin(static_cast<int>(fd), 1, kOffI); return;
        case 0x27u: do_scalar_bin(static_cast<int>(fd), 4, kOffI); return;
        case 0x28u: do_vec_bin(static_cast<int>(fd), 0); return;
        case 0x29u: do_vec_bin(static_cast<int>(fd), 3); return;
        case 0x2Au: do_vec_bin(static_cast<int>(fd), 2); return;
        case 0x2Bu: do_vec_bin(static_cast<int>(fd), 5); return;
        case 0x2Cu: do_vec_bin(static_cast<int>(fd), 1); return;
        case 0x2Du: do_vec_bin(static_cast<int>(fd), 4); return;
        case 0x2Fu: do_vec_bin(static_cast<int>(fd), 6); return;
        default: break;
        }
    } else {
        const unsigned index = ((hi >> 6) & 31u) * 4u + (funct & 3u);
        static constexpr int kFrac[4] = {0, 4, 12, 15};
        if (index <= 0x03u) { do_bc_bin(kAcc, 0, index & 3u); return; }
        if (index <= 0x07u) { do_bc_bin(kAcc, 1, index & 3u); return; }
        if (index <= 0x0Bu) { do_bc_bin(kAcc, 3, index & 3u); return; }
        if (index <= 0x0Fu) { do_bc_bin(kAcc, 4, index & 3u); return; }
        if (index >= 0x10u && index <= 0x13u) {
            unsigned qs = rc.read(static_cast<int>(fs));
            e.scvtf(2, qs, kFrac[index & 3u]);
            emit_write_masked(e, rc, static_cast<int>(ft), dest, 2);
            g_arena.native_ops++;
            return;
        }
        if (index >= 0x14u && index <= 0x17u) {
            unsigned qs = rc.read(static_cast<int>(fs));
            emit_clamp_in(e, 0, qs);
            e.fcvtzs(2, 0, kFrac[index & 3u]);
            emit_write_masked(e, rc, static_cast<int>(ft), dest, 2);
            g_arena.native_ops++;
            return;
        }
        if (index >= 0x18u && index <= 0x1Bu) { do_bc_bin(kAcc, 2, index & 3u); return; }
        switch (index) {
        case 0x1Cu: do_scalar_bin(kAcc, 2, kOffQ); return;
        case 0x1Du: {
            unsigned qs = rc.read(static_cast<int>(fs));
            e.fabs(2, qs);
            emit_write_masked(e, rc, static_cast<int>(ft), dest, 2);
            g_arena.native_ops++;
            return;
        }
        case 0x1Eu: do_scalar_bin(kAcc, 2, kOffI); return;
        case 0x1Fu: {  // CLIP
            if (!flags_live) {
                g_arena.native_ops++;
                return;
            }
            rc.flush_all();
            e.mov_x(0, 21);
            e.mov_x(1, 19);
            e.mov_imm32(2, fs);
            e.mov_imm32(3, ft);
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_clip));
            e.blr(9);
            g_arena.native_ops++;
            return;
        }
        case 0x20u: do_scalar_bin(kAcc, 0, kOffQ); return;
        case 0x21u: do_scalar_bin(kAcc, 3, kOffQ); return;
        case 0x22u: do_scalar_bin(kAcc, 0, kOffI); return;
        case 0x23u: do_scalar_bin(kAcc, 3, kOffI); return;
        case 0x24u: do_scalar_bin(kAcc, 1, kOffQ); return;
        case 0x25u: do_scalar_bin(kAcc, 4, kOffQ); return;
        case 0x26u: do_scalar_bin(kAcc, 1, kOffI); return;
        case 0x27u: do_scalar_bin(kAcc, 4, kOffI); return;
        case 0x28u: do_vec_bin(kAcc, 0); return;
        case 0x29u: do_vec_bin(kAcc, 3); return;
        case 0x2Au: do_vec_bin(kAcc, 2); return;
        case 0x2Cu: do_vec_bin(kAcc, 1); return;
        case 0x2Du: do_vec_bin(kAcc, 4); return;
        default: break;
        }
    }

    rc.flush_all();
    e.mov_x(0, 19);
    e.mov_imm32(1, hi);
    e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_fallback_upper));
    e.blr(9);
    g_arena.fallback_ops++;
}

void emit_lower_non_branch(Arm64Emitter &e, RegCache &rc, std::uint32_t lo, std::uint32_t hi, int saved_vf_reg, unsigned saved_vf_q) {
    if (hi & 0x80000000u) {
        e.mov_imm32(0, lo);
        e.str_w(0, 19, kOffI);
        g_arena.native_ops++;
        return;
    }

    const unsigned op = lo >> 25;
    const unsigned dest = (lo >> 21) & 15u;
    const unsigned it = (lo >> 16) & 31u;
    const unsigned is = (lo >> 11) & 31u;
    const unsigned id = (lo >> 6) & 31u;
    const std::int32_t imm11 = static_cast<std::int32_t>(lo << 21) >> 21;

    auto read_vf_with_hazard = [&](unsigned reg) -> unsigned {
        if (saved_vf_reg > 0 && static_cast<int>(reg) == saved_vf_reg) return saved_vf_q;
        return rc.read(static_cast<int>(reg));
    };

    auto store_vi = [&](unsigned reg, unsigned wreg) {
        if (reg != 0) e.strh_w(wreg, 19, vi_off(reg));
    };

    if (op == 0x40u) {
        const unsigned funct = lo & 63u;
        if (funct < 0x3Cu) {
            switch (funct) {
            case 0x30u: {
                e.ldrh_w(0, 19, vi_off(is));
                e.ldrh_w(1, 19, vi_off(it));
                e.add_w(0, 0, 1);
                store_vi(id, 0);
                g_arena.native_ops++;
                return;
            }
            case 0x31u: {
                e.ldrh_w(0, 19, vi_off(is));
                e.ldrh_w(1, 19, vi_off(it));
                e.sub_w(0, 0, 1);
                store_vi(id, 0);
                g_arena.native_ops++;
                return;
            }
            case 0x32u: {
                const std::int32_t imm5 = static_cast<std::int32_t>(lo << 21) >> 27;
                e.ldrh_w(0, 19, vi_off(is));
                e.mov_imm32(1, static_cast<std::uint32_t>(imm5));
                e.add_w(0, 0, 1);
                store_vi(it, 0);
                g_arena.native_ops++;
                return;
            }
            case 0x34u: {
                e.ldrh_w(0, 19, vi_off(is));
                e.ldrh_w(1, 19, vi_off(it));
                e.and_w(0, 0, 1);
                store_vi(id, 0);
                g_arena.native_ops++;
                return;
            }
            case 0x35u: {
                e.ldrh_w(0, 19, vi_off(is));
                e.ldrh_w(1, 19, vi_off(it));
                e.orr_w(0, 0, 1);
                store_vi(id, 0);
                g_arena.native_ops++;
                return;
            }
            default: break;
            }
            return;
        }
        const unsigned index = ((lo >> 6) & 31u) * 4u + (funct & 3u);
        const unsigned fs = is, ft = it;
        const unsigned fsf = (lo >> 21) & 3u, ftf = (lo >> 23) & 3u;
        switch (index) {
        case 0x30u: {
            if (ft) {
                unsigned qs = read_vf_with_hazard(fs);
                emit_write_masked(e, rc, static_cast<int>(ft), dest, qs);
            }
            g_arena.native_ops++;
            return;
        }
        case 0x31u: {
            if (ft) {
                unsigned qs = read_vf_with_hazard(fs);
                e.ext(2, qs, qs, 4);
                emit_write_masked(e, rc, static_cast<int>(ft), dest, 2);
            }
            g_arena.native_ops++;
            return;
        }
        case 0x34u:
        case 0x36u: {
            e.ldrh_w(0, 19, vi_off(is));
            if (index == 0x36u) {
                e.sub_w_imm(0, 0, 1);
                store_vi(is, 0);
            } else {
                e.add_w_imm(1, 0, 1);
                store_vi(is, 1);
            }
            e.mov_imm32(1, 0x3FFu);
            e.and_w(0, 0, 1);
            e.lsl_w_imm(0, 0, 4);
            e.ldr_q_reg(2, 20, 0);
            if (ft) emit_write_masked(e, rc, static_cast<int>(ft), dest, 2);
            g_arena.native_ops++;
            return;
        }
        case 0x35u:
        case 0x37u: {
            unsigned qs = read_vf_with_hazard(fs);
            e.ldrh_w(0, 19, vi_off(it));
            if (index == 0x37u) {
                e.sub_w_imm(0, 0, 1);
                store_vi(it, 0);
            } else {
                e.add_w_imm(1, 0, 1);
                store_vi(it, 1);
            }
            e.mov_imm32(1, 0x3FFu);
            e.and_w(0, 0, 1);
            e.lsl_w_imm(0, 0, 4);
            if (dest == 0xFu) {
                e.str_q_reg(qs, 20, 0);
            } else {
                e.ldr_q_reg(2, 20, 0);
                for (int lane = 0; lane < 4; ++lane)
                    if (dest & (8u >> lane)) e.ins_lane(2, static_cast<unsigned>(lane), qs, static_cast<unsigned>(lane));
                e.str_q_reg(2, 20, 0);
            }
            g_arena.native_ops++;
            return;
        }
        case 0x38u: {  // DIV
            unsigned qs = read_vf_with_hazard(fs);
            unsigned qt = read_vf_with_hazard(ft);
            e.umov_w(2, qs, fsf);
            e.umov_w(3, qt, ftf);
            rc.flush_all();
            e.mov_x(0, 21);
            e.mov_x(1, 19);
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_div_val));
            e.blr(9);
            g_arena.native_ops++;
            return;
        }
        case 0x39u: {  // SQRT
            unsigned qt = read_vf_with_hazard(ft);
            e.umov_w(2, qt, ftf);
            rc.flush_all();
            e.mov_x(0, 21);
            e.mov_x(1, 19);
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_sqrt_val));
            e.blr(9);
            g_arena.native_ops++;
            return;
        }
        case 0x3Au: {  // RSQRT
            unsigned qs = read_vf_with_hazard(fs);
            unsigned qt = read_vf_with_hazard(ft);
            e.umov_w(2, qs, fsf);
            e.umov_w(3, qt, ftf);
            rc.flush_all();
            e.mov_x(0, 21);
            e.mov_x(1, 19);
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_rsqrt_val));
            e.blr(9);
            g_arena.native_ops++;
            return;
        }
        case 0x3Bu: {
            rc.flush_all();
            e.mov_x(0, 21);
            e.mov_x(1, 19);
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_waitq));
            e.blr(9);
            g_arena.native_ops++;
            return;
        }
        case 0x3Cu: {
            unsigned qs = read_vf_with_hazard(fs);
            e.umov_w(0, qs, fsf);
            store_vi(it, 0);
            g_arena.native_ops++;
            return;
        }
        case 0x3Du: {
            if (ft) {
                e.ldrh_w(0, 19, vi_off(is));
                e.sxth_w(0, 0);
                e.dup_w(2, 0);
                emit_write_masked(e, rc, static_cast<int>(ft), dest, 2);
            }
            g_arena.native_ops++;
            return;
        }
        case 0x3Eu: {
            e.ldrh_w(0, 19, vi_off(is));
            e.mov_imm32(1, 0x3FFu);
            e.and_w(0, 0, 1);
            e.lsl_w_imm(0, 0, 4);
            for (int lane = 0; lane < 4; ++lane) {
                if (dest & (8u >> lane)) {
                    if (lane) e.add_w_imm(0, 0, static_cast<std::uint32_t>(lane * 4));
                    e.ldrh_w_reg(1, 20, 0);
                    store_vi(it, 1);
                    break;
                }
            }
            g_arena.native_ops++;
            return;
        }
        case 0x3Fu: {
            e.ldrh_w(0, 19, vi_off(is));
            e.mov_imm32(1, 0x3FFu);
            e.and_w(0, 0, 1);
            e.lsl_w_imm(0, 0, 4);
            e.ldrh_w(2, 19, vi_off(it));
            for (int lane = 0; lane < 4; ++lane) {
                if (dest & (8u >> lane)) {
                    e.add_w_imm(3, 0, static_cast<std::uint32_t>(lane * 4));
                    e.str_w_reg(2, 20, 3);
                }
            }
            g_arena.native_ops++;
            return;
        }
        case 0x40u:
        case 0x41u:
        case 0x42u:
        case 0x43u: {
            rc.flush_all();
            e.mov_x(0, 19);
            e.mov_imm32(1, (index & 3u) | (fs << 2) | (ft << 7) | (fsf << 12) | (dest << 14));
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_r_op));
            e.blr(9);
            g_arena.native_ops++;
            return;
        }
        case 0x64u: {
            if (ft) {
                e.ldr_w(0, 19, kOffP);
                e.dup_w(2, 0);
                emit_write_masked(e, rc, static_cast<int>(ft), dest, 2);
            }
            g_arena.native_ops++;
            return;
        }
        case 0x68u: {
            rc.flush_all();
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_top));
            e.blr(9);
            store_vi(it, 0);
            g_arena.native_ops++;
            return;
        }
        case 0x69u: {
            rc.flush_all();
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_itop));
            e.blr(9);
            store_vi(it, 0);
            g_arena.native_ops++;
            return;
        }
        case 0x6Cu: {
            rc.flush_all();
            e.ldrh_w(0, 19, vi_off(is));
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_kick));
            e.blr(9);
            g_arena.native_ops++;
            return;
        }
        case 0x70u: case 0x71u: case 0x72u: case 0x73u: case 0x74u: case 0x75u: case 0x76u:
        case 0x78u: case 0x79u: case 0x7Au: case 0x7Cu: case 0x7Du: case 0x7Eu: {
            rc.flush_all();
            e.mov_x(0, 19);
            e.mov_imm32(1, index | (fs << 8) | (fsf << 13));
            e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_efu));
            e.blr(9);
            g_arena.native_ops++;
            return;
        }
        case 0x7Bu:
            g_arena.native_ops++;
            return;
        default: break;
        }
    }

    switch (op) {
    case 0x00u: {
        e.ldrh_w(0, 19, vi_off(is));
        e.mov_imm32(1, static_cast<std::uint32_t>(imm11));
        e.add_w(0, 0, 1);
        e.mov_imm32(1, 0x3FFu);
        e.and_w(0, 0, 1);
        e.lsl_w_imm(0, 0, 4);
        e.ldr_q_reg(2, 20, 0);
        if (it) emit_write_masked(e, rc, static_cast<int>(it), dest, 2);
        g_arena.native_ops++;
        return;
    }
    case 0x01u: {
        unsigned qs = read_vf_with_hazard(is);
        e.ldrh_w(0, 19, vi_off(it));
        e.mov_imm32(1, static_cast<std::uint32_t>(imm11));
        e.add_w(0, 0, 1);
        e.mov_imm32(1, 0x3FFu);
        e.and_w(0, 0, 1);
        e.lsl_w_imm(0, 0, 4);
        if (dest == 0xFu) {
            e.str_q_reg(qs, 20, 0);
        } else {
            e.ldr_q_reg(2, 20, 0);
            for (int lane = 0; lane < 4; ++lane)
                if (dest & (8u >> lane)) e.ins_lane(2, static_cast<unsigned>(lane), qs, static_cast<unsigned>(lane));
            e.str_q_reg(2, 20, 0);
        }
        g_arena.native_ops++;
        return;
    }
    case 0x04u: {
        e.ldrh_w(0, 19, vi_off(is));
        e.mov_imm32(1, static_cast<std::uint32_t>(imm11));
        e.add_w(0, 0, 1);
        e.mov_imm32(1, 0x3FFu);
        e.and_w(0, 0, 1);
        e.lsl_w_imm(0, 0, 4);
        for (int lane = 0; lane < 4; ++lane) {
            if (dest & (8u >> lane)) {
                if (lane) e.add_w_imm(0, 0, static_cast<std::uint32_t>(lane * 4));
                e.ldrh_w_reg(1, 20, 0);
                store_vi(it, 1);
                break;
            }
        }
        g_arena.native_ops++;
        return;
    }
    case 0x05u: {
        e.ldrh_w(0, 19, vi_off(is));
        e.mov_imm32(1, static_cast<std::uint32_t>(imm11));
        e.add_w(0, 0, 1);
        e.mov_imm32(1, 0x3FFu);
        e.and_w(0, 0, 1);
        e.lsl_w_imm(0, 0, 4);
        e.ldrh_w(2, 19, vi_off(it));
        for (int lane = 0; lane < 4; ++lane) {
            if (dest & (8u >> lane)) {
                e.add_w_imm(3, 0, static_cast<std::uint32_t>(lane * 4));
                e.str_w_reg(2, 20, 3);
            }
        }
        g_arena.native_ops++;
        return;
    }
    case 0x08u: {
        const std::uint32_t imm15 = ((lo >> 10) & 0x7800u) | (lo & 0x7FFu);
        e.ldrh_w(0, 19, vi_off(is));
        e.mov_imm32(1, imm15);
        e.add_w(0, 0, 1);
        store_vi(it, 0);
        g_arena.native_ops++;
        return;
    }
    case 0x09u: {
        const std::uint32_t imm15 = ((lo >> 10) & 0x7800u) | (lo & 0x7FFu);
        e.ldrh_w(0, 19, vi_off(is));
        e.mov_imm32(1, imm15);
        e.sub_w(0, 0, 1);
        store_vi(it, 0);
        g_arena.native_ops++;
        return;
    }
    case 0x10u: case 0x12u: case 0x13u: {  // FCEQ / FCAND / FCOR -> vi[1]
        rc.flush_all();
        e.mov_x(0, 21);
        e.mov_imm32(1, 2u);
        e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_flag_read));
        e.blr(9);
        const std::uint32_t imm24 = lo & 0xFFFFFFu;
        e.mov_imm32(1, imm24);
        const int lbl_one = e.new_label(), lbl_done = e.new_label();
        if (op == 0x10u) {
            e.cmp_w(0, 1);
            e.b_cond(kEQ, lbl_one);
        } else if (op == 0x12u) {
            e.and_w(0, 0, 1);
            e.cbnz(0, lbl_one);
        } else {
            e.orr_w(0, 0, 1);
            e.mov_imm32(1, 0xFFFFFFu);
            e.and_w(0, 0, 1);
            e.cmp_w(0, 1);
            e.b_cond(kEQ, lbl_one);
        }
        e.movz_w(0, 0);
        e.b(lbl_done);
        e.bind(lbl_one);
        e.movz_w(0, 1);
        e.bind(lbl_done);
        store_vi(1, 0);
        g_arena.native_ops++;
        return;
    }
    case 0x11u:  // FCSET
    case 0x15u: {  // FSSET
        rc.flush_all();
        e.mov_x(0, 21);
        e.mov_imm32(1, op == 0x11u ? 0u : 1u);
        const std::uint32_t val = (op == 0x11u) ? (lo & 0xFFFFFFu) : (((lo >> 10) & 0x800u) | (lo & 0x7FFu));
        e.mov_imm32(2, val);
        e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_flag_set));
        e.blr(9);
        g_arena.native_ops++;
        return;
    }
    case 0x14u: case 0x16u: case 0x17u: {  // FSEQ / FSAND / FSOR -> vi[it]
        rc.flush_all();
        e.mov_x(0, 21);
        e.mov_imm32(1, 1u);
        e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_flag_read));
        e.blr(9);
        const std::uint32_t imm12 = ((lo >> 10) & 0x800u) | (lo & 0x7FFu);
        e.mov_imm32(1, 0xFFFu);
        e.and_w(0, 0, 1);
        e.mov_imm32(1, imm12);
        if (op == 0x14u) {
            const int lbl_one = e.new_label(), lbl_done = e.new_label();
            e.cmp_w(0, 1);
            e.b_cond(kEQ, lbl_one);
            e.movz_w(0, 0);
            e.b(lbl_done);
            e.bind(lbl_one);
            e.movz_w(0, 1);
            e.bind(lbl_done);
        } else if (op == 0x16u) {
            e.and_w(0, 0, 1);
        } else {
            e.orr_w(0, 0, 1);
        }
        store_vi(it, 0);
        g_arena.native_ops++;
        return;
    }
    case 0x18u: case 0x1Au: case 0x1Bu: {  // FMEQ / FMAND / FMOR -> vi[it]
        rc.flush_all();
        e.mov_x(0, 21);
        e.mov_imm32(1, 0u);
        e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_flag_read));
        e.blr(9);
        e.ldrh_w(1, 19, vi_off(is));
        e.mov_imm32(2, 0xFFFFu);
        e.and_w(0, 0, 2);
        if (op == 0x18u) {
            const int lbl_one = e.new_label(), lbl_done = e.new_label();
            e.cmp_w(0, 1);
            e.b_cond(kEQ, lbl_one);
            e.movz_w(0, 0);
            e.b(lbl_done);
            e.bind(lbl_one);
            e.movz_w(0, 1);
            e.bind(lbl_done);
        } else if (op == 0x1Au) {
            e.and_w(0, 0, 1);
        } else {
            e.orr_w(0, 0, 1);
        }
        store_vi(it, 0);
        g_arena.native_ops++;
        return;
    }
    case 0x1Cu:  // FCGET
        rc.flush_all();
        e.mov_x(0, 21);
        e.mov_imm32(1, 2u);
        e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_flag_read));
        e.blr(9);
        e.mov_imm32(1, 0xFFFu);
        e.and_w(0, 0, 1);
        store_vi(it, 0);
        g_arena.native_ops++;
        return;
    default:
        break;
    }
}

void emit_pair_non_branch(Arm64Emitter &e, RegCache &rc, std::uint32_t lo, std::uint32_t hi, bool flags_live, bool mac_live, bool uses_q) {
    int saved_reg = -1;
    const int tgt = upper_target(hi);
    if (tgt > 0 && lower_reads_vf(lo, hi, tgt)) {
        unsigned q = rc.read(tgt);
        e.mov_v(5, q);
        saved_reg = tgt;
    }
    emit_upper(e, rc, hi, flags_live, mac_live, uses_q);
    emit_lower_non_branch(e, rc, lo, hi, saved_reg, 5);
}

// Compute branch target into w23 (0xFFFFFFFF if not taken)
void emit_branch_eval(Arm64Emitter &e, std::uint32_t lo, std::uint32_t pc) {
    const unsigned op = lo >> 25;
    const unsigned it = (lo >> 16) & 31u;
    const unsigned is = (lo >> 11) & 31u;
    const std::int32_t imm11 = static_cast<std::int32_t>(lo << 21) >> 21;
    const std::uint32_t target = (pc + 8u + static_cast<std::uint32_t>(imm11) * 8u) & kMask;

    if (op == 0x20u || op == 0x21u) {  // B / BAL
        if (op == 0x21u && it != 0) {
            e.mov_imm32(0, ((pc + 16u) & kMask) / 8u);
            e.strh_w(0, 19, vi_off(it));
        }
        e.mov_imm32(23, target);
        return;
    }
    if (op == 0x24u || op == 0x25u) {  // JR / JALR
        e.ldrh_w(23, 19, vi_off(is));
        e.lsl_w_imm(23, 23, 3);
        e.mov_imm32(1, kMask);
        e.and_w(23, 23, 1);
        if (op == 0x25u && it != 0) {
            e.mov_imm32(0, ((pc + 16u) & kMask) / 8u);
            e.strh_w(0, 19, vi_off(it));
        }
        return;
    }

    // Conditional integer branches: IBEQ (28), IBNE (29), IBLTZ (2C), IBGTZ (2D), IBLEZ (2E), IBGEZ (2F)
    const int lbl_taken = e.new_label(), lbl_done = e.new_label();
    if (op == 0x28u || op == 0x29u) {
        e.ldrh_w(0, 19, vi_off(is));
        e.ldrh_w(1, 19, vi_off(it));
        e.cmp_w(0, 1);
        e.b_cond(op == 0x28u ? kEQ : kNE, lbl_taken);
    } else {
        e.ldrh_w(0, 19, vi_off(is));
        e.sxth_w(0, 0);
        e.cmp_w_imm(0, 0);
        Cond c = kEQ;
        if (op == 0x2Cu) c = kLT;
        else if (op == 0x2Du) c = kGT;
        else if (op == 0x2Eu) c = kLE;
        else if (op == 0x2Fu) c = kGE;
        e.b_cond(c, lbl_taken);
    }
    e.mov_imm32(23, 0xFFFFFFFFu);
    e.b(lbl_done);
    e.bind(lbl_taken);
    e.mov_imm32(23, target);
    e.bind(lbl_done);
}

// Compile any VU1 program into AArch64 NEON code and return ProgramFn.
ProgramFn compile_program(const std::uint8_t *code, std::uint32_t entry) {
    const std::vector<std::uint32_t> pcs = reachable(code, kMask, entry & kMask);
    if (pcs.empty()) return nullptr;

    bool mac_live = false;
    const bool flags_live = program_reads_flags(code, pcs, mac_live);
    const bool uses_q = program_uses_q(code, pcs);
    if (!flags_live) g_arena.dead_flag_elided++;

    bool has_jr = false;
    std::unordered_set<std::uint32_t> bb_starts;
    bb_starts.insert(entry & kMask);
    for (std::uint32_t pc : pcs) {
        std::uint32_t lo, hi;
        std::memcpy(&lo, code + pc, 4);
        std::memcpy(&hi, code + pc + 4, 4);
        if (!(hi & 0x80000000u) && is_branch(lo)) {
            if (is_jump_register(lo)) {
                has_jr = true;
            } else {
                bb_starts.insert(branch_target(lo, pc, kMask));
            }
            bb_starts.insert((pc + 16u) & kMask);
        }
    }
    if (has_jr) {
        for (std::uint32_t pc : pcs) bb_starts.insert(pc);
    }

    Arm64Emitter e;
    RegCache rc(e);

    std::unordered_map<std::uint32_t, int> lbl_pc;
    for (std::uint32_t pc : pcs) lbl_pc[pc] = e.new_label();
    const int lbl_dispatch = e.new_label();
    const int lbl_escape = e.new_label();
    const int lbl_exit = e.new_label();
    const int lbl_ret = e.new_label();

    // Prologue
    e.stp_pre(29, 30, -80);
    e.stp_off(19, 20, 16);
    e.stp_off(21, 22, 32);
    e.stp_off(23, 24, 48);
    e.stp_off(25, 26, 64);

    e.mov_x(19, 0);  // Vu0Regs *r
    e.mov_x(20, 1);  // uint8_t *mem
    e.mov_imm64(21, reinterpret_cast<std::uint64_t>(&g_ctx));
    e.mrs_fpcr(22);
    e.mov_imm32(0, (1u << 24) | (3u << 22));  // FPCR.FZ | RMode=RZ
    e.orr_w(0, 22, 0);
    e.msr_fpcr(0);
    e.movz_w(26, 0);  // step budget

    // Load clamp constants into v6 (0x7F7FFFFF) and v7 (0xFF7FFFFF)
    e.mov_imm32(0, 0x7F7FFFFFu);
    e.dup_w(6, 0);
    e.mov_imm32(0, 0xFF7FFFFFu);
    e.dup_w(7, 0);

    if (flags_live) {
        e.mov_x(0, 21);
        e.mov_x(1, 19);
        e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_start_flags));
        e.blr(9);
    } else if (uses_q) {
        e.mov_x(0, 21);
        e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_init_q));
        e.blr(9);
    }
    e.b(lbl_pc[entry & kMask]);

    for (std::size_t idx = 0; idx < pcs.size(); ++idx) {
        const std::uint32_t pc = pcs[idx];
        e.bind(lbl_pc[pc]);
        if (bb_starts.count(pc)) rc.reset();

        if (flags_live || uses_q) {
            e.ldr_w(0, 21, 0);
            e.add_w_imm(0, 0, 1);
            e.str_w(0, 21, 0);
        }

        // Loop guard (1,000,000 steps)
        e.add_w_imm(26, 26, 1);
        e.mov_imm32(0, 1000000u);
        e.cmp_w(26, 0);
        e.b_cond(kGE, lbl_exit);

        std::uint32_t lo, hi;
        std::memcpy(&lo, code + pc, 4);
        std::memcpy(&hi, code + pc + 4, 4);

        const bool is_br = !(hi & 0x80000000u) && is_branch(lo);
        const bool is_end = (hi & 0x40000000u) != 0;

        if (is_br) {
            const unsigned br_op = lo >> 25;
            const bool is_static_br = (br_op != 0x24u && br_op != 0x25u);
            const std::uint32_t br_tgt = branch_target(lo, pc, kMask);

            // 1. Evaluate branch before delay slot
            emit_branch_eval(e, lo, pc);
            // 2. Execute upper of branch instruction
            emit_upper(e, rc, hi, flags_live, mac_live, uses_q);
            // 3. Execute delay-slot pair at (pc + 8) & kMask
            if (flags_live || uses_q) {
                e.ldr_w(0, 21, 0);
                e.add_w_imm(0, 0, 1);
                e.str_w(0, 21, 0);
            }
            const std::uint32_t dpc = (pc + 8u) & kMask;
            std::uint32_t dlo, dhi;
            std::memcpy(&dlo, code + dpc, 4);
            std::memcpy(&dhi, code + dpc + 4, 4);
            emit_pair_non_branch(e, rc, dlo, dhi, flags_live, mac_live, uses_q);
            rc.flush_all();

            if (is_end || (dhi & 0x40000000u)) {
                e.b(lbl_exit);
            } else if (is_static_br) {
                const std::uint32_t fall = (pc + 16u) & kMask;
                if (br_op == 0x20u || br_op == 0x21u) {
                    auto tit = lbl_pc.find(br_tgt);
                    if (tit != lbl_pc.end()) e.b(tit->second);
                    else { e.mov_imm32(23, br_tgt); e.b(lbl_escape); }
                } else {
                    const int lbl_not_taken = e.new_label();
                    e.mov_imm32(0, 0xFFFFFFFFu);
                    e.cmp_w(23, 0);
                    e.b_cond(kEQ, lbl_not_taken);
                    auto tit = lbl_pc.find(br_tgt);
                    if (tit != lbl_pc.end()) e.b(tit->second);
                    else { e.mov_imm32(23, br_tgt); e.b(lbl_escape); }
                    e.bind(lbl_not_taken);
                    auto fit = lbl_pc.find(fall);
                    if (fit != lbl_pc.end()) e.b(fit->second);
                    else { e.mov_imm32(23, fall); e.b(lbl_escape); }
                }
            } else {
                const std::uint32_t fall = (pc + 16u) & kMask;
                e.mov_imm32(0, 0xFFFFFFFFu);
                e.cmp_w(23, 0);
                e.b_cond(kNE, lbl_dispatch);
                auto fit = lbl_pc.find(fall);
                if (fit != lbl_pc.end()) {
                    e.b(fit->second);
                } else {
                    e.mov_imm32(23, fall);
                    e.b(lbl_escape);
                }
            }
        } else {
            emit_pair_non_branch(e, rc, lo, hi, flags_live, mac_live, uses_q);
            if (is_end) {
                rc.flush_all();
                if (flags_live || uses_q) {
                    e.ldr_w(0, 21, 0);
                    e.add_w_imm(0, 0, 1);
                    e.str_w(0, 21, 0);
                }
                const std::uint32_t dpc = (pc + 8u) & kMask;
                std::uint32_t dlo, dhi;
                std::memcpy(&dlo, code + dpc, 4);
                std::memcpy(&dhi, code + dpc + 4, 4);
                emit_pair_non_branch(e, rc, dlo, dhi, flags_live, mac_live, uses_q);
                rc.flush_all();
                e.b(lbl_exit);
            } else {
                const std::uint32_t next_pc = (pc + 8u) & kMask;
                if (bb_starts.count(next_pc) || !lbl_pc.count(next_pc)) rc.flush_all();
                auto nit = lbl_pc.find(next_pc);
                if (nit != lbl_pc.end()) {
                    if (idx + 1 >= pcs.size() || pcs[idx + 1] != next_pc) e.b(nit->second);
                } else {
                    e.mov_imm32(23, next_pc);
                    e.b(lbl_escape);
                }
            }
        }
    }

    e.bind(lbl_dispatch);
    for (std::uint32_t pc : pcs) {
        e.mov_imm32(0, pc);
        e.cmp_w(23, 0);
        e.b_cond(kEQ, lbl_pc[pc]);
    }

    e.bind(lbl_escape);
    e.msr_fpcr(22);
    e.mov_x(0, 21);
    e.mov_x(1, 19);
    e.mov_w(2, 23);
    e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_interpret));
    e.blr(9);
    e.b(lbl_ret);

    e.bind(lbl_exit);
    if (flags_live) {
        e.mov_x(0, 21);
        e.mov_x(1, 19);
        e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_end_flags));
        e.blr(9);
    } else if (uses_q) {
        e.mov_x(0, 21);
        e.mov_x(1, 19);
        e.mov_imm64(9, reinterpret_cast<std::uint64_t>(&helper_waitq));
        e.blr(9);
    }

    e.msr_fpcr(22);
    e.bind(lbl_ret);
    e.ldp_off(25, 26, 64);
    e.ldp_off(23, 24, 48);
    e.ldp_off(21, 22, 32);
    e.ldp_off(19, 20, 16);
    e.ldp_post(29, 30, 80);
    e.ret();

    if (!e.finalize()) return nullptr;
    void *rx = g_arena.commit(e.code);
    if (!rx) return nullptr;
    g_arena.programs_compiled++;
    return reinterpret_cast<ProgramFn>(rx);
}

// ---------------------------------------------------------------------------
// 5. Differential Fuzzing Gate (1,000,000 Vectors)
// ---------------------------------------------------------------------------
inline float32x4_t ref_clamp_in(const Reg128 &r) {
    const uint32x4_t x = vld1q_u32(r.w);
    const uint32x4_t low = vminq_u32(x, vdupq_n_u32(0xFF7FFFFFu));
    return vreinterpretq_f32_s32(vminq_s32(vreinterpretq_s32_u32(low), vdupq_n_s32(0x7F7FFFFF)));
}
inline float32x4_t ref_clamp_out(float32x4_t x) {
    const float32x4_t hi = vminq_f32(x, vreinterpretq_f32_u32(vdupq_n_u32(0x7F7FFFFFu)));
    return vmaxq_f32(hi, vreinterpretq_f32_u32(vdupq_n_u32(0xFF7FFFFFu)));
}

void ref_run_test_prog0(Vu0Regs &r, std::uint8_t *mem) {
    // Kernel 0: ADD, SUB, MUL, MADD, ABS, ITOF0, FTOI0, LQ, SQ
    std::uint64_t orig;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(orig));
    std::uint64_t vu = orig | (1ull << 24) | (3ull << 22);
    __asm__ __volatile__("msr fpcr, %0" : : "r"(vu));

    Reg128 v1, v2, v3, v4, v5;
    std::memcpy(&v1, mem + ((r.vi[1] + 0) & 0x3FFu) * 16u, 16);
    std::memcpy(&v2, mem + ((r.vi[1] + 1) & 0x3FFu) * 16u, 16);
    float32x4_t f1 = ref_clamp_in(v1), f2 = ref_clamp_in(v2);
    float32x4_t f3 = ref_clamp_out(vaddq_f32(f1, f2));
    vst1q_f32(v3.f, f3);
    float32x4_t f4 = ref_clamp_out(vsubq_f32(f1, f2));
    vst1q_f32(v4.f, f4);
    float32x4_t f5 = ref_clamp_out(vmulq_f32(f3, f4));
    vst1q_f32(v5.f, f5);
    float32x4_t abs5 = vabsq_f32(vreinterpretq_f32_u32(vld1q_u32(v5.w)));
    vst1q_f32(v5.f, abs5);
    float32x4_t vf0 = ref_clamp_in(r.vf[0]);
    float32x4_t acc = ref_clamp_out(vaddq_f32(ref_clamp_in(v5), vf0));
    vst1q_f32(r.acc.f, acc);
    float32x4_t f6 = vfmaq_f32(acc, ref_clamp_in(v3), ref_clamp_in(v4));
    r.vf[1] = v1; r.vf[2] = v2; r.vf[3] = v3; r.vf[4] = v4; r.vf[5] = v5;
    vst1q_f32(r.vf[6].f, f6);
    std::memcpy(mem + ((r.vi[1] + 2) & 0x3FFu) * 16u, &r.vf[6], 16);

    __asm__ __volatile__("msr fpcr, %0" : : "r"(orig));
}

std::uint32_t enc_upper(unsigned funct, unsigned fd, unsigned fs, unsigned ft, unsigned dest, bool ebit = false) {
    return (ebit ? 0x40000000u : 0u) | (dest << 21) | (ft << 16) | (fs << 11) | (fd << 6) | funct;
}
std::uint32_t enc_upper_sp(unsigned idx, unsigned fs, unsigned ft, unsigned dest, bool ebit = false) {
    return (ebit ? 0x40000000u : 0u) | (dest << 21) | (ft << 16) | (fs << 11) | ((idx >> 2) << 6) | (0x3Cu + (idx & 3u));
}
std::uint32_t enc_lq(unsigned is, unsigned it, std::int32_t imm11, unsigned dest = 0xF) {
    return (0x00u << 25) | (dest << 21) | (it << 16) | (is << 11) | (static_cast<std::uint32_t>(imm11) & 0x7FFu);
}
std::uint32_t enc_sq(unsigned is, unsigned it, std::int32_t imm11, unsigned dest = 0xF) {
    return (0x01u << 25) | (dest << 21) | (it << 16) | (is << 11) | (static_cast<std::uint32_t>(imm11) & 0x7FFu);
}
constexpr std::uint32_t kUpperNop = 0x000002FFu;
constexpr std::uint32_t kLowerNop = 0x8000033Cu;

}  // namespace

bool selftest() {
    Arm64Emitter e;
    e.movz_w(0, 42);
    e.ret();
    void *rx = g_arena.commit(e.code);
    if (!rx) {
        std::fprintf(stderr, "[vu-jit] selftest FAIL (arena commit returned null)\n");
        return false;
    }
    using Fn = int (*)();
    const int got = reinterpret_cast<Fn>(rx)();
    const bool ok = (got == 42);
    std::fprintf(stderr, "[vu-jit] selftest %s (ret=%d, type=%d)\n",
                 ok ? "PASS" : "FAIL", got, static_cast<int>(g_arena.jit.type));
    return ok;
}

bool difftest() {
    static std::uint8_t code[16384]{};
    auto put = [&](std::uint32_t pc, std::uint32_t lo, std::uint32_t hi) {
        std::memcpy(code + pc, &lo, 4);
        std::memcpy(code + pc + 4, &hi, 4);
    };
    // Build test program at 0x0000 matching ref_run_test_prog0:
    // 0x00: LQ vf1, 0(vi1)
    // 0x08: LQ vf2, 1(vi1)
    // 0x10: ADD vf3, vf1, vf2
    // 0x18: SUB vf4, vf1, vf2
    // 0x20: MUL vf5, vf3, vf4
    // 0x28: ABS vf5, vf5 (into acc? No, ABS into vf5, then ADDA acc, vf5, vf0)
    //Wait: use ADDA acc, vf5, vf0 after ABS vf5, vf5!
    put(0x00, enc_lq(1, 1, 0), kUpperNop);
    put(0x08, enc_lq(1, 2, 1), kUpperNop);
    put(0x10, kLowerNop, enc_upper(0x28u, 3, 1, 2, 0xF));       // ADD vf3, vf1, vf2
    put(0x18, kLowerNop, enc_upper(0x2Cu, 4, 1, 2, 0xF));       // SUB vf4, vf1, vf2
    put(0x20, kLowerNop, enc_upper(0x2Au, 5, 3, 4, 0xF));       // MUL vf5, vf3, vf4
    put(0x28, kLowerNop, enc_upper_sp(0x1Du, 5, 5, 0xF));       // ABS vf5, vf5
    put(0x30, kLowerNop, enc_upper_sp(0x28u, 5, 0, 0xF));       // ADDA acc, vf5, vf0
    put(0x38, kLowerNop, enc_upper(0x29u, 6, 3, 4, 0xF));       // MADD vf6, vf3, vf4
    put(0x40, enc_sq(6, 1, 2), kUpperNop | 0x40000000u);        // SQ vf6, 2(vi1) + E-bit
    put(0x48, kLowerNop, kUpperNop);                            // delay slot

    ProgramFn fn = compile_program(code, 0);
    if (!fn) {
        std::fprintf(stderr, "[vu-jit] difftest FAIL (compile returned null)\n");
        return false;
    }

    static constexpr std::uint32_t kEdge[] = {
        0x00000000u, 0x80000000u, 0x3F800000u, 0xBF800000u,
        0x7F7FFFFFu, 0xFF7FFFFFu, 0x00800000u, 0x80800000u,
        0x00000001u, 0x80000001u, 0x7F800000u, 0xFF800000u,
        0x4B800000u, 0xCB800000u, 0x20000000u, 0xA0000000u,
    };

    static std::uint8_t mem_jit[16384]{}, mem_ref[16384]{};
    std::uint64_t rng = 0x9E3779B97F4A7C15ull;
    auto next_u32 = [&]() -> std::uint32_t {
        rng ^= rng >> 12;
        rng ^= rng << 25;
        rng ^= rng >> 27;
        return static_cast<std::uint32_t>((rng * 0x2545F4914F6CDD1Dull) >> 32);
    };

    constexpr std::uint32_t kVectors = 1000000u;
    std::uint32_t mismatches = 0;
    for (std::uint32_t i = 0; i < kVectors; ++i) {
        Vu0Regs r_jit{}, r_ref{};
        r_jit.vf[0].f[3] = 1.0f;
        r_ref.vf[0].f[3] = 1.0f;
        r_jit.vi[1] = static_cast<std::uint16_t>(i & 0xFFu);
        r_ref.vi[1] = r_jit.vi[1];

        Reg128 a{}, b{};
        for (int k = 0; k < 4; ++k) {
            if (i < 4096u) {
                a.w[k] = kEdge[(i + k) & 15u];
                b.w[k] = kEdge[((i >> 4) + k * 3) & 15u];
            } else {
                a.w[k] = next_u32();
                b.w[k] = next_u32();
            }
        }
        std::memcpy(mem_jit + ((r_jit.vi[1] + 0) & 0x3FFu) * 16u, &a, 16);
        std::memcpy(mem_jit + ((r_jit.vi[1] + 1) & 0x3FFu) * 16u, &b, 16);
        std::memcpy(mem_ref + ((r_ref.vi[1] + 0) & 0x3FFu) * 16u, &a, 16);
        std::memcpy(mem_ref + ((r_ref.vi[1] + 1) & 0x3FFu) * 16u, &b, 16);

        fn(r_jit, mem_jit);
        ref_run_test_prog0(r_ref, mem_ref);

        if (std::memcmp(&r_jit.vf[6], &r_ref.vf[6], 16) != 0 ||
            std::memcmp(mem_jit + ((r_jit.vi[1] + 2) & 0x3FFu) * 16u,
                        mem_ref + ((r_ref.vi[1] + 2) & 0x3FFu) * 16u, 16) != 0) {
            if (++mismatches <= 5) {
                std::fprintf(stderr, "[vu-jit] difftest mismatch vec=%u jit=%08X ref=%08X\n",
                             i, r_jit.vf[6].w[0], r_ref.vf[6].w[0]);
            }
        }
    }
    std::fprintf(stderr, "[vu-jit] difftest %s (%u/%u vectors, %u mismatches)\n",
                 mismatches == 0 ? "PASS" : "FAIL", kVectors, kVectors, mismatches);
    return mismatches == 0;
}

ProgramFn compile(const std::uint8_t *code, std::uint32_t entry) {
    return compile_program(code, entry);
}

void log_stats() {
    if (g_arena.programs_compiled == 0 && !g_arena.ready) return;
    const std::uint64_t total = g_arena.native_ops + g_arena.fallback_ops;
    const double pct = total ? (100.0 * static_cast<double>(g_arena.native_ops) / static_cast<double>(total)) : 100.0;
    std::fprintf(stderr, "[vu-jit] compiled=%u dead_flag_elided=%u arena=%zu/%zu bytes native_ops=%llu/%llu (%.1f%%)\n",
                 g_arena.programs_compiled, g_arena.dead_flag_elided, g_arena.used, kArenaSize,
                 static_cast<unsigned long long>(g_arena.native_ops),
                 static_cast<unsigned long long>(total), pct);
}

}  // namespace ps2::vu::jit::arm64

#else  // !__SWITCH__

namespace ps2::vu::jit::arm64 {
bool selftest() { return false; }
bool difftest() { return false; }
ProgramFn compile(const std::uint8_t *, std::uint32_t) { return nullptr; }
void log_stats() {}
}  // namespace ps2::vu::jit::arm64

#endif
