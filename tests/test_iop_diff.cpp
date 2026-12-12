// Differential gate (Phase 2 M3.2): the IOP interpreter (runtime/src/iop/cpu.cpp) vs ioprecomp-lifted
// modules over hand-encoded R3000A programs and seeded register/memory states. Two-stage like
// tests/test_vu_diff.py: built with IOP_DIFF_GENERATOR it lifts the cases below into C++ bodies; built
// as the runner it executes every case through execute() with the registry off (interpreter) and on
// (compiled dispatch), in small budget slices, and prints a final-state hash per run. The driver also
// runs the negative modes: a 1-byte RAM tamper after activation and a relocation shift must both fall
// back to the interpreter (counted) and still reach the identical final state.
//
// Registers: 0 zero, 2 v0, 3 v1, 4 a0, 5 a1, 6 a2, 8 t0, 9 t1, 10 t2, 11 t3, 16 s0, 17 s1, 25 t9, 29 sp, 31 ra.

#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace iopdiff {

static constexpr std::uint32_t R(int rs, int rt, int rd, int sa, int fn) {
    return static_cast<std::uint32_t>((rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn);
}
static constexpr std::uint32_t I(std::uint32_t op, int rs, int rt, std::uint16_t imm) {
    return (op << 26) | (static_cast<std::uint32_t>(rs) << 21) | (static_cast<std::uint32_t>(rt) << 16) | imm;
}
static constexpr std::uint32_t J(std::uint32_t op, std::uint32_t word_addr) { return (op << 26) | (word_addr & 0x03FFFFFFu); }

struct Asm {
    std::vector<std::uint32_t> w;
    std::map<std::string, std::uint32_t> labels;  // byte offsets
    std::vector<std::pair<std::size_t, std::string>> fixups;
    std::size_t here() const { return w.size(); }
    void at(const std::string &name) { labels[name] = static_cast<std::uint32_t>(w.size() * 4); }
    void e(std::uint32_t word) { w.push_back(word); }
    void branch(std::uint32_t op, int rs, int rt, const std::string &to) {
        fixups.emplace_back(w.size(), to);
        w.push_back((op << 26) | (static_cast<std::uint32_t>(rs) << 21) | (static_cast<std::uint32_t>(rt) << 16));
    }
    void regimm(int rs, std::uint32_t rt, const std::string &to) {
        fixups.emplace_back(w.size(), to);
        w.push_back((1u << 26) | (static_cast<std::uint32_t>(rs) << 21) | (rt << 16));
    }
    void jal_to(std::uint32_t base, const std::string &to) {
        fixups.emplace_back(w.size(), to + "@jal");
        w.push_back(0);
        (void)base;
    }
    std::vector<std::uint8_t> finish(std::uint32_t base) {
        for (const auto &[idx, name] : fixups) {
            const bool jal = name.size() > 4 && name.compare(name.size() - 4, 4, "@jal") == 0;
            const std::string label = jal ? name.substr(0, name.size() - 4) : name;
            const std::uint32_t target = base + labels.at(label);
            if (jal) w[idx] = J(3, target >> 2);
            else {
                const std::int32_t imm = static_cast<std::int32_t>(target - (base + 4 * static_cast<std::uint32_t>(idx) + 4)) / 4;
                w[idx] |= static_cast<std::uint16_t>(imm);
            }
        }
        std::vector<std::uint8_t> bytes(w.size() * 4);
        std::memcpy(bytes.data(), w.data(), bytes.size());
        return bytes;
    }
};

struct Case {
    std::string name;
    std::uint32_t base;
    std::vector<std::uint8_t> image;
    bool expect_fallback = false;
};

inline std::uint32_t base_of(int idx) { return 0x00100000u + static_cast<std::uint32_t>(idx) * 0x00010000u; }

inline std::vector<Case> build_cases() {
    std::vector<Case> cases;
    const auto add = [&](const char *name, int idx, Asm a, bool fb = false) {
        cases.push_back(Case{name, base_of(idx), a.finish(base_of(idx)), fb});
    };
    {  // arith: register ops, shifts, multiply/divide, hi/lo moves
        Asm a;
        a.e(I(0x0F, 0, 8, 0x1234));            // lui t0
        a.e(I(0x0D, 8, 8, 0x5678));            // ori t0
        a.e(I(0x09, 8, 8, 0xFFF0));            // addiu t0,t0,-16
        a.e(R(8, 9, 10, 0, 33));               // addu t2,t0,t1
        a.e(R(8, 9, 11, 0, 35));               // subu t3,t0,t1
        a.e(R(8, 9, 16, 0, 36));               // and s0
        a.e(R(8, 9, 17, 0, 37));               // or s1
        a.e(R(8, 9, 2, 0, 38));                // xor v0
        a.e(R(8, 9, 3, 0, 39));                // nor v1
        a.e(R(8, 9, 4, 0, 42));                // slt a0
        a.e(R(8, 9, 5, 0, 43));                // sltu a1
        a.e(R(0, 8, 6, 5, 0));                 // sll a2,t0,5
        a.e(R(0, 8, 7, 3, 2));                 // srl a3,t0,3
        a.e(R(9, 8, 18, 0, 4));                // sllv s2,t0,t1
        a.e(R(8, 9, 0, 0, 24));                // mult t0,t1
        a.e(R(0, 0, 19, 0, 16));               // mfhi s3
        a.e(R(0, 0, 20, 0, 18));               // mflo s4
        a.e(R(8, 9, 0, 0, 26));                // div t0,t1
        a.e(R(0, 0, 21, 0, 16));               // mfhi s5
        a.e(R(0, 0, 22, 0, 18));               // mflo s6
        a.e(R(20, 0, 0, 0, 17));               // mthi s4
        a.e(R(21, 0, 0, 0, 19));               // mtlo s5
        a.e(I(0x0A, 8, 23, 0x1000));           // slti (signed)
        a.e(I(0x0B, 8, 24, 0xFFFF));           // sltiu (imm sign-extended)
        a.e(I(0x0C, 8, 26, 0x0FF0));           // andi
        a.e(I(0x0E, 8, 27, 0xFFFF));           // xori
        a.e(R(31, 0, 0, 0, 8));                // jr ra
        a.e(0);                                // nop delay
        add("arith", 0, a);
    }
    {  // mem: round-trip through the scratch page at 0x00080000
        Asm a;
        a.e(I(0x0F, 0, 16, 0x0008));           // s0 = 0x00080000
        a.e(I(0x0D, 16, 16, 0x0010));          // s0 += 0x10
        a.e(I(0x2B, 16, 8, 0));                // sw t0,0(s0)
        a.e(I(0x23, 16, 9, 0));                // lw t1
        a.e(I(0x28, 16, 8, 4));                // sb t0,4(s0)
        a.e(I(0x24, 16, 10, 4));               // lbu t2
        a.e(I(0x20, 16, 11, 4));               // lb t3
        a.e(I(0x29, 16, 8, 6));                // sh t0,6(s0)
        a.e(I(0x25, 16, 17, 6));               // lhu s1
        a.e(I(0x21, 16, 18, 6));               // lh s2
        a.e(I(0x23, 16, 19, 4));               // lw s3 (bytes incl. sb/sh)
        a.e(R(31, 0, 0, 0, 8));
        a.e(0);
        add("mem", 1, a);
    }
    {  // loop: sum 1..a0 with bne and a working delay slot
        Asm a;
        a.e(I(0x09, 0, 9, 1));                 // t1 = 1 (i)
        a.e(I(0x09, 0, 2, 0));                 // v0 = 0 (sum)
        a.e(I(0x09, 0, 3, 0));                 // v1 = 0 (iterations)
        a.e(I(0x09, 4, 17, 1));                // s1 = a0+1 (limit)
        a.at("loop");
        a.e(R(9, 2, 2, 0, 33));                // addu v0,t1,v0 (sum += i)
        a.e(I(0x09, 9, 9, 1));                 // addiu t1,t1,1
        a.branch(0x05, 9, 17, "loop");         // bne t1,s1,loop
        a.e(I(0x09, 3, 3, 1));                 // delay: addiu v1,v1,1
        a.e(R(31, 0, 0, 0, 8));
        a.e(0);
        add("loop", 2, a);
    }
    {  // call: jal sub, sub returns with jr ra; main then exits through s7 (jal overwrote the sentinel ra)
        Asm a;
        const std::uint32_t sentinel3 = base_of(3) - 0x4000;
        a.jal_to(0, "sub");
        a.e(I(0x09, 0, 3, 7));                 // delay: v1 = 7
        a.e(I(0x0F, 0, 23, static_cast<std::uint16_t>(sentinel3 >> 16)));     // lui s7
        a.e(I(0x0D, 23, 23, static_cast<std::uint16_t>(sentinel3 & 0xFFFFu)));  // ori s7
        a.e(R(23, 0, 0, 0, 8));                // jr s7
        a.e(0);
        a.at("sub");
        a.e(R(4, 5, 2, 0, 33));                // addu v0,a0,a1
        a.e(R(31, 0, 0, 0, 8));                // jr ra
        a.e(0);
        add("call", 3, a);
    }
    {  // jalr: t9 = sub address (lui/ori patched below); exit through s7 (jalr overwrote ra)
        Asm a;
        const std::uint32_t sentinel4 = base_of(4) - 0x4000;
        a.e(I(0x0F, 0, 25, 0x0010));           // lui t9, hi(base+sub) -- patched below
        a.e(I(0x0D, 25, 25, 0x0000));          // ori t9 (low half patched below)
        a.e(R(25, 0, 31, 0, 9));               // jalr t9 (rd=ra)
        a.e(0);
        a.e(I(0x0F, 0, 23, static_cast<std::uint16_t>(sentinel4 >> 16)));     // lui s7
        a.e(I(0x0D, 23, 23, static_cast<std::uint16_t>(sentinel4 & 0xFFFFu)));  // ori s7
        a.e(R(23, 0, 0, 0, 8));                // jr s7
        a.e(0);
        a.at("sub");
        a.e(R(4, 5, 2, 0, 33));                // addu v0,a0,a1
        a.e(R(31, 0, 0, 0, 8));
        a.e(0);
        // Patch lui/ori to base+sub: base_of(4)=0x140000, sub offset computed from label.
        Asm fixed = a;
        const std::uint32_t sub_addr = base_of(4) + fixed.labels.at("sub");
        fixed.w[0] = I(0x0F, 0, 25, static_cast<std::uint16_t>(sub_addr >> 16));
        fixed.w[1] = I(0x0D, 25, 25, static_cast<std::uint16_t>(sub_addr & 0xFFFFu));
        add("jalr", 4, fixed);
    }
    {  // regimm: bltz taken, bgezal taken (link), bltzal not taken (link still set, as in cpu.cpp).
       // Exits through s7 (the sentinel), because the link forms overwrite ra on purpose.
        Asm a;
        const std::uint32_t sentinel = base_of(5) - 0x4000;
        a.e(I(0x0F, 0, 23, static_cast<std::uint16_t>(sentinel >> 16)));   // s7 = sentinel hi
        a.e(I(0x0D, 23, 23, static_cast<std::uint16_t>(sentinel & 0xFFFFu)));  // s7 |= lo
        a.e(I(0x09, 0, 8, static_cast<std::uint16_t>(-3)));  // t0 = -3
        a.e(I(0x09, 0, 9, 5));                 // t1 = 5
        a.regimm(8, 0x00, "L1");               // bltz t0,L1
        a.e(I(0x09, 0, 16, 111));              // delay: s0 = 111 (runs either way)
        a.e(I(0x09, 0, 16, 222));              // fallthrough (skipped when taken)
        a.at("L1");
        a.regimm(9, 0x11, "L2");               // bgezal t1,L2 (taken, ra = pc+8)
        a.e(I(0x09, 0, 17, 33));               // delay: s1 = 33
        a.e(I(0x09, 0, 17, 44));               // fallthrough (skipped)
        a.at("L2");
        a.regimm(9, 0x10, "L3");               // bltzal t1,L3 (not taken, ra still linked)
        a.e(I(0x09, 0, 18, 55));               // delay: s2 = 55
        a.at("L3");
        a.e(R(23, 0, 0, 0, 8));                // jr s7 (sentinel; ra holds a link value by design)
        a.e(0);
        add("regimm", 5, a);
    }
    {  // divedge: divide-by-zero and INT_MIN/-1 shapes, both signed and unsigned
        Asm a;
        a.e(R(8, 0, 0, 0, 35));                // placeholder replaced below (subu t1,zero,zero)
        a.w[0] = R(0, 0, 9, 0, 35);            // subu t1,0,0
        a.e(R(8, 9, 0, 0, 26));                // div t0,0
        a.e(R(0, 0, 16, 0, 18));               // mflo s0
        a.e(R(0, 0, 17, 0, 16));               // mfhi s1
        a.e(R(8, 9, 0, 0, 27));                // divu t0,0
        a.e(R(0, 0, 18, 0, 18));               // mflo s2
        a.e(I(0x0F, 0, 10, 0x8000));           // t2 = INT_MIN
        a.e(I(0x09, 0, 11, static_cast<std::uint16_t>(-1)));  // t3 = -1
        a.e(R(10, 11, 0, 0, 26));              // div INT_MIN,-1
        a.e(R(0, 0, 19, 0, 18));               // mflo s3
        a.e(R(0, 0, 20, 0, 16));               // mfhi s4
        a.e(R(31, 0, 0, 0, 8));
        a.e(0);
        add("divedge", 6, a);
    }
    {  // fallback_lwl: unaligned transfers are not lifted; the interpreter must finish the case
        Asm a;
        a.e(I(0x0F, 0, 16, 0x0008));           // s0 = scratch
        a.e(I(0x22, 16, 8, 1));                // lwl t0,1(s0)  -> fallback
        a.e(I(0x26, 16, 8, 1));                // lwr t0,1(s0)  -> fallback
        a.e(I(0x2B, 16, 9, 8));                // sw t1,8(s0)
        a.e(R(31, 0, 0, 0, 8));
        a.e(0);
        add("fallback_lwl", 7, a, true);
    }
    {  // syscall_fb: syscall hands back to the interpreter (stub adds 7 to v0 there)
        Asm a;
        a.e(0x0000000C);                       // syscall
        a.e(I(0x09, 2, 2, 1));                 // addiu v0,v0,1
        a.e(R(31, 0, 0, 0, 8));
        a.e(0);
        add("syscall_fb", 8, a, true);
    }
    {  // delay_load: a load in a branch delay slot, taken and not-taken arms
        Asm a;
        a.e(I(0x0F, 0, 16, 0x0008));           // s0 = scratch
        a.e(I(0x0D, 16, 16, 0x0020));          // s0 += 0x20
        a.e(I(0x09, 0, 8, 0));                 // t0 = 0
        a.branch(0x04, 8, 0, "skip");          // beq t0,zero,skip (taken)
        a.e(I(0x23, 16, 9, 0));                // delay: lw t1,0(s0)
        a.e(I(0x09, 0, 9, 77));                // skipped
        a.at("skip");
        a.branch(0x05, 8, 0, "done");          // bne t0,zero,done (not taken)
        a.e(I(0x23, 16, 10, 4));               // delay: lw t2,4(s0)
        a.at("done");
        a.e(R(31, 0, 0, 0, 8));
        a.e(0);
        add("delay_load", 9, a);
    }
    return cases;
}

}  // namespace iopdiff

#ifdef IOP_DIFF_GENERATOR

#define main ioprecomp_main
#include "recomp/ioprecomp_gen.cpp"
#undef main

#include <cstdio>
#include <filesystem>
#include <fstream>

int main(int, char **argv) {
    const std::filesystem::path out = argv[1];
    std::string text = "#include \"iop/ioprecomp.hpp\"\n\n";
    std::string table = "extern const ps2::iop::IopCompiledModule kIopDiffModules[] = {\n";
    int failures = 0;
    const auto cases = iopdiff::build_cases();
    for (const auto &c : cases) {
        const ps2::ioprecomp::Module m{c.name, c.base, c.image, 0};
        try {
            const auto lifted = ps2::ioprecomp::lift_module(m);
            text += lifted.code;
            text += "extern \"C\" const ps2::iop::IopCompiledModule kIoprecomp_" + lifted.function_name + ";\n";
            table += "    {\"" + c.name + "\", 0x" + [&] { char b[16]; std::snprintf(b, sizeof b, "%08X", c.base); return std::string(b); }() +
                     "u, " + std::to_string(c.image.size()) + "u, 0u, 0x" +
                     [&] { char b[32]; std::snprintf(b, sizeof b, "%016llX", static_cast<unsigned long long>(lifted.ram_hash)); return std::string(b); }() +
                     "ull, &gen_iop::" + lifted.function_name + "},\n";
        } catch (const std::exception &e) {
            std::printf("FAIL case %s: %s\n", c.name.c_str(), e.what());
            ++failures;
        }
    }
    table += "};\nunsigned kIopDiffCount = " + std::to_string(cases.size()) + "u;\n";
    text += table;
    std::ofstream f(out);
    f << text;
    return failures ? 1 : 0;
}

#else  // runner

#include "iop/ioprecomp.hpp"
#include "iop/kernel.hpp"

#include <cstdio>
#include <cstdlib>
#include <random>

namespace ps2::iop {
void execute(Cpu &c, std::int64_t &budget);
std::uint32_t g_watch_lo = 0, g_watch_hi = 0;
std::uint8_t read8(std::uint32_t a) { return *ram_ptr(a); }
std::uint16_t read16(std::uint32_t a) { std::uint16_t v; std::memcpy(&v, ram_ptr(a), 2); return v; }
std::uint32_t read32(std::uint32_t a) { return ram32(a); }
void write8(std::uint32_t a, std::uint8_t v) { *ram_ptr(a) = v; }
void write16(std::uint32_t a, std::uint16_t v) { std::memcpy(ram_ptr(a), &v, 2); }
void write32(std::uint32_t a, std::uint32_t v) { set_ram32(a, v); }
void call_hle(Cpu &c, std::uint32_t) { c.r[2] += 11; }
}  // namespace ps2::iop

namespace ps2::iop::kernel {
bool g_switch = false;
int g_nesting = 0;
bool g_nested_done = false;
Thread *current() { return nullptr; }
std::uint64_t now() { return 0; }
void fault(const char *) { std::fprintf(stderr, "stub fault\n"); }
std::uint32_t fetch_special(std::uint32_t) { return 0; }
void syscall(Cpu &c, std::uint32_t) { c.r[2] += 7; }
void set_status(Cpu &, std::uint32_t) {}
}  // namespace ps2::iop::kernel

extern const ps2::iop::IopCompiledModule kIopDiffModules[];
extern unsigned kIopDiffCount;

namespace {

std::uint64_t fnv64(const void *data, std::size_t n, std::uint64_t h = 1469598103934665603ull) {
    const auto *p = static_cast<const std::uint8_t *>(data);
    for (std::size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}

struct RunOut { std::uint64_t hash; std::uint32_t pc; };

RunOut run_case(const iopdiff::Case &c, std::uint32_t seed, std::uint32_t place_base, bool tamper_entry_byte, std::int64_t slice_budget) {
    using namespace ps2::iop;
    std::memset(g_ram, 0, kRamSize);
    std::mt19937 rng(seed * 2654435761u + c.base);
    for (std::uint32_t i = 0x80000; i < 0x81000; ++i) g_ram[i] = static_cast<std::uint8_t>(rng());
    const std::uint32_t place = place_base & 0x1FFFFFFFu;
    std::memcpy(g_ram + place, c.image.data(), c.image.size());
    if (tamper_entry_byte) g_ram[place + 8] ^= 0xFF;
    Cpu cpu{};
    const std::uint32_t sentinel = c.base - 0x4000;
    {  // exit trap at the sentinel: `j sentinel; nop` forever, so an interpreter slice that overshoots
       // the exit jump lands here and stops instead of marching through zeroed RAM.
        const std::uint32_t trap = iopdiff::J(2, sentinel >> 2);
        std::memcpy(g_ram + (sentinel & 0x1FFFFFFFu), &trap, 4);
        const std::uint32_t nop = 0;
        std::memcpy(g_ram + ((sentinel + 4) & 0x1FFFFFFFu), &nop, 4);
    }
    for (int i = 1; i < 31; ++i) cpu.r[i] = rng();
    cpu.r[0] = 0;
    cpu.r[31] = sentinel;
    cpu.r[4] = (seed % 61) + 1;  // a0: loop bound / call operand, always sane
    cpu.hi = rng();
    cpu.lo = rng();
    cpu.pc = place;
    cpu.npc = place + 4;
    std::int64_t slices = 0;
    const bool trace = std::getenv("IOPDIFF_TRACE") != nullptr;
    const auto at_sentinel = [&](std::uint32_t pc) { return pc == sentinel || pc == sentinel + 4; };
    while (!at_sentinel(cpu.pc) && slices < 100000) {
        std::int64_t budget = slice_budget;
        execute(cpu, budget);
        ++slices;
        if (trace && slices <= 12) std::fprintf(stderr, "slice %lld pc=%08X npc=%08X budget_left=%lld v0=%08X s7=%08X ra=%08X\n",
                                                static_cast<long long>(slices), cpu.pc, cpu.npc, static_cast<long long>(budget),
                                                cpu.r[2], cpu.r[23], cpu.r[31]);
        if (budget == slice_budget && !at_sentinel(cpu.pc)) break;  // no progress (fault path) -- hash still comparable
        cpu.r[0] = 0;
    }
    cpu.pc = sentinel;
    cpu.npc = sentinel + 4;
    std::uint64_t h = 1469598103934665603ull;
    h = fnv64(cpu.r, sizeof cpu.r, h);
    h = fnv64(&cpu.hi, 4, h);
    h = fnv64(&cpu.lo, 4, h);
    h = fnv64(&cpu.pc, 4, h);
    h = fnv64(g_ram + 0x80000, 0x1000, h);
    h = fnv64(g_ram + place, c.image.size(), h);
    return {h, cpu.pc};
}

}  // namespace

int main(int argc, char **argv) {
    using namespace ps2::iop;
    if (argc < 4) { std::fprintf(stderr, "usage: test_iop_diff <interp|compiled|neg-tamper|neg-shift> <case> <seed>\n"); return 2; }
    const std::string mode = argv[1];
    const auto cases = iopdiff::build_cases();
    const iopdiff::Case *found = nullptr;
    unsigned idx = 0;
    for (const auto &c : cases) { if (c.name == argv[2]) { found = &c; idx = static_cast<unsigned>(&c - &cases[0]); break; } }
    if (!found) return 2;
    const std::uint32_t seed = static_cast<std::uint32_t>(std::strtoul(argv[3], nullptr, 10));
    const IopCompiledModule &desc = kIopDiffModules[idx];
    bool activated = false;
    if (mode == "compiled" || mode == "neg-tamper" || mode == "neg-shift") {
        // Activation hashes the RAM image, so place it first (run_case places it again identically).
        const std::uint32_t at = mode == "neg-shift" ? found->base + 0x20000 : found->base;
        std::memcpy(g_ram + (at & 0x1FFFFFFFu), found->image.data(), found->image.size());
        register_ioprecomp(&desc, 1);
        activated = ioprecomp_on_module_linked(desc.name, at, static_cast<std::uint32_t>(found->image.size()));
    }
    const std::uint32_t place = mode == "neg-shift" ? found->base + 0x20000 : found->base;
    const std::int64_t slice_budget = argc > 4 ? std::strtoll(argv[4], nullptr, 10) : 37;
    const RunOut out = run_case(*found, seed, place, mode == "neg-tamper", slice_budget);
    std::printf("hash=%016llX pc=%08X activated=%d compiled=%llu interpreted=%llu rejected=%llu\n",
                static_cast<unsigned long long>(out.hash), out.pc, activated ? 1 : 0,
                static_cast<unsigned long long>(iop_compiled_calls()), static_cast<unsigned long long>(iop_interpreted_calls()),
                static_cast<unsigned long long>(ioprecomp_rejected()));
    return 0;
}

#endif
