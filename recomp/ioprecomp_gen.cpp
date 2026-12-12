#include "ioprecomp_gen.hpp"

#include <cstdio>
#include <cstring>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace ps2::ioprecomp {
namespace {

std::uint32_t word_at(const Module &m, std::uint32_t off) {
    std::uint32_t w;
    std::memcpy(&w, m.image.data() + off, 4);
    return w;
}

std::string hex32(std::uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%08Xu", v);
    return buf;
}
std::string hexs32(std::uint32_t v) {  // as a signed 32-bit literal expression
    return "static_cast<std::uint32_t>(static_cast<std::int32_t>(" + hex32(v) + "))";
}
std::string simm_of(std::uint32_t w) { return hexs32(static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(w & 0xFFFFu)))); }

std::string sanitize(const std::string &name) {
    std::string out;
    for (char ch : name)
        out += (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_') ? ch : '_';
    return out.empty() ? std::string{"module"} : out;
}

enum class Flow { None, Branch, Jump, JumpRegister, Unsupported };

struct DecodedInfo {
    Flow flow = Flow::None;
    std::uint32_t target = 0;   // absolute guest target for Branch/Jump (already computed)
    bool link = false;          // jal / jalr / b<cond>al forms set r31
    int jalr_rd = 31;
};

// The interpreter's decode (cpu.cpp), reduced to what lifting needs. Anything it would route to a call
// out of the interpreter (syscall, break, HLE, COP0), the unaligned word transfers, or an unknown opcode
// is Unsupported here: the emitted code falls back at that instruction.
DecodedInfo classify(std::uint32_t w, std::uint32_t pc) {
    DecodedInfo info;
    const std::uint32_t op = w >> 26;
    const std::uint32_t simm = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(w & 0xFFFFu)));
    switch (op) {
    case 0x00: {
        const std::uint32_t f = w & 63u;
        if (f == 8u) info.flow = Flow::JumpRegister;
        else if (f == 9u) { info.flow = Flow::JumpRegister; info.link = true; info.jalr_rd = (w >> 11) & 31u; }
        else if (f == 0u || f == 2u || f == 3u || f == 4u || f == 6u || f == 7u || f == 16u || f == 17u || f == 18u || f == 19u ||
                 f == 24u || f == 25u || f == 26u || f == 27u || f == 32u || f == 33u || f == 34u || f == 35u || f == 36u || f == 37u ||
                 f == 38u || f == 39u || f == 42u || f == 43u || f == 15u)
            info.flow = Flow::None;
        else info.flow = Flow::Unsupported;
        break;
    }
    case 0x01:  // regimm: bit 0 of rt picks >=0 when set, <0 when clear; bits 1..4 == 0x10 link
        info.flow = Flow::Branch;
        info.link = ((w >> 16) & 0x1Eu) == 0x10u;
        info.target = pc + 4 + (simm << 2);
        break;
    case 0x02: info.flow = Flow::Jump; info.target = (pc & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2); break;
    case 0x03: info.flow = Flow::Jump; info.link = true; info.target = (pc & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2); break;
    case 0x04: case 0x05: case 0x06: case 0x07:
        info.flow = Flow::Branch;
        info.target = pc + 4 + (simm << 2);
        break;
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F:
    case 0x20: case 0x21: case 0x23: case 0x24: case 0x25: case 0x28: case 0x29: case 0x2B:
        info.flow = Flow::None;
        break;
    default: info.flow = Flow::Unsupported; break;
    }
    return info;
}

std::string reg(int i) { return "r[" + std::to_string(i) + "]"; }

// One plain instruction as statements. `next_expr` is what c.npc must hold if this instruction falls
// back (pc+4 normally, the branch target for a delay-slot instruction). Returns false when the lifter
// cannot emit it at all (the caller then emits the fallback itself).
bool emit_plain(std::string &out, const Module &m, std::uint32_t w, std::uint32_t pc, const std::string &next_expr) {
    const std::uint32_t op = w >> 26, rs = (w >> 21) & 31u, rt = (w >> 16) & 31u, rd = (w >> 11) & 31u;
    const std::uint32_t sa = (w >> 6) & 31u;
    const std::string fallback = "{ c.pc = " + hex32(pc) + "; c.npc = " + next_expr + "; return false; }";
    const std::string ram_check_tail = " & 0x1FFFFFFFu";
    auto loads = [&](const char *type, const std::string &cast, std::uint32_t bits) {
        out += "{ const std::uint32_t a_ = (" + reg(static_cast<int>(rs)) + " + " + simm_of(w) + ");\n";
        out += "const std::uint32_t p_ = a_" + ram_check_tail + ";\n";
        out += "if (p_ >= 0x00800000u) " + fallback + "\n";
        out += type;
        out += " v_; std::memcpy(&v_, ps2::iop::g_ram + (p_ & (ps2::iop::kRamSize - 1u)), " + std::to_string(bits / 8) + "); ";
        out += reg(static_cast<int>(rt)) + " = " + cast + ";\n";
        out += "}\n";
    };
    auto stores = [&](const char *type, std::uint32_t bits) {
        out += "{ const std::uint32_t a_ = (" + reg(static_cast<int>(rs)) + " + " + simm_of(w) + ");\n";
        out += "const std::uint32_t p_ = a_" + ram_check_tail + ";\n";
        out += "if (p_ >= 0x00800000u) " + fallback + "\n";
        // A store into the module's own words would desynchronize the lifted text: hand that instruction
        // to the interpreter (which re-decodes from RAM) instead of performing it here.
        const std::uint32_t lo = m.base & 0x1FFFFFFFu;
        out += "if (p_ - " + hex32(lo) + " < " + hex32(static_cast<std::uint32_t>(m.image.size())) + ") " + fallback + "\n";
        out += type;
        out += " v_ = static_cast<" + std::string(type) + ">(" + reg(static_cast<int>(rt)) + ");\n";
        out += "std::memcpy(ps2::iop::g_ram + (p_ & (ps2::iop::kRamSize - 1u)), &v_, " + std::to_string(bits / 8) + "); }\n";
    };
    switch (op) {
    case 0x00: {
        const std::uint32_t f = w & 63u;
        const bool to_rd = (f == 0u || f == 2u || f == 3u || f == 4u || f == 6u || f == 7u || f == 16u || f == 18u || f >= 32u);
        if (to_rd && rd == 0) return true;  // the interpreter decodes it as a nop
        switch (f) {
        case 0: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rt)) + " << " + std::to_string(sa) + "u; "; break;
        case 2: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rt)) + " >> " + std::to_string(sa) + "u; "; break;
        case 3: out += reg(static_cast<int>(rd)) + " = static_cast<std::uint32_t>(static_cast<std::int32_t>(" + reg(static_cast<int>(rt)) + ") >> " + std::to_string(sa) + "); "; break;
        case 4: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rt)) + " << (" + reg(static_cast<int>(rs)) + " & 31u); "; break;
        case 6: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rt)) + " >> (" + reg(static_cast<int>(rs)) + " & 31u); "; break;
        case 7: out += reg(static_cast<int>(rd)) + " = static_cast<std::uint32_t>(static_cast<std::int32_t>(" + reg(static_cast<int>(rt)) + ") >> (" + reg(static_cast<int>(rs)) + " & 31u)); "; break;
        case 15: return false;  // sync: decodes as nop in cpu.cpp, but handing it back is equally correct
        case 16: out += reg(static_cast<int>(rd)) + " = c.hi; "; break;
        case 17: out += "c.hi = " + reg(static_cast<int>(rs)) + "; "; return true;
        case 18: out += reg(static_cast<int>(rd)) + " = c.lo; "; break;
        case 19: out += "c.lo = " + reg(static_cast<int>(rs)) + "; "; return true;
        case 24: case 25: {
            if (f == 24) out += "{ const std::int64_t m_ = static_cast<std::int64_t>(static_cast<std::int32_t>(" + reg(static_cast<int>(rs)) + ")) * static_cast<std::int32_t>(" + reg(static_cast<int>(rt)) + "); c.lo = static_cast<std::uint32_t>(m_); c.hi = static_cast<std::uint32_t>(static_cast<std::uint64_t>(m_) >> 32); } ";
            else out += "{ const std::uint64_t m_ = static_cast<std::uint64_t>(" + reg(static_cast<int>(rs)) + ") * " + reg(static_cast<int>(rt)) + "; c.lo = static_cast<std::uint32_t>(m_); c.hi = static_cast<std::uint32_t>(m_ >> 32); } ";
            return true;
        }
        case 26: out += "{ const std::int32_t n_ = static_cast<std::int32_t>(" + reg(static_cast<int>(rs)) + "), q_ = static_cast<std::int32_t>(" + reg(static_cast<int>(rt)) + "); if (q_ == 0) { c.lo = n_ < 0 ? 1u : 0xFFFFFFFFu; c.hi = static_cast<std::uint32_t>(n_); } else if (n_ == INT32_MIN && q_ == -1) { c.lo = static_cast<std::uint32_t>(INT32_MIN); c.hi = 0; } else { c.lo = static_cast<std::uint32_t>(n_ / q_); c.hi = static_cast<std::uint32_t>(n_ % q_); } } "; return true;
        case 27: out += "{ if (" + reg(static_cast<int>(rt)) + " == 0) { c.lo = 0xFFFFFFFFu; c.hi = " + reg(static_cast<int>(rs)) + "; } else { c.lo = " + reg(static_cast<int>(rs)) + " / " + reg(static_cast<int>(rt)) + "; c.hi = " + reg(static_cast<int>(rs)) + " % " + reg(static_cast<int>(rt)) + "; } } "; return true;
        case 32: case 33: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rs)) + " + " + reg(static_cast<int>(rt)) + "; "; break;
        case 34: case 35: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rs)) + " - " + reg(static_cast<int>(rt)) + "; "; break;
        case 36: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rs)) + " & " + reg(static_cast<int>(rt)) + "; "; break;
        case 37: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rs)) + " | " + reg(static_cast<int>(rt)) + "; "; break;
        case 38: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rs)) + " ^ " + reg(static_cast<int>(rt)) + "; "; break;
        case 39: out += reg(static_cast<int>(rd)) + " = ~(" + reg(static_cast<int>(rs)) + " | " + reg(static_cast<int>(rt)) + "); "; break;
        case 42: out += reg(static_cast<int>(rd)) + " = static_cast<std::int32_t>(" + reg(static_cast<int>(rs)) + ") < static_cast<std::int32_t>(" + reg(static_cast<int>(rt)) + "); "; break;
        case 43: out += reg(static_cast<int>(rd)) + " = " + reg(static_cast<int>(rs)) + " < " + reg(static_cast<int>(rt)) + "; "; break;
        default: return false;
        }
        out += "r[0] = 0; ";
        return true;
    }
    case 0x08: case 0x09:
        if (rt == 0) return true;
        out += reg(static_cast<int>(rt)) + " = " + reg(static_cast<int>(rs)) + " + " + simm_of(w) + "; r[0] = 0; ";
        return true;
    case 0x0A:
        if (rt == 0) return true;
        out += reg(static_cast<int>(rt)) + " = static_cast<std::int32_t>(" + reg(static_cast<int>(rs)) + ") < static_cast<std::int32_t>(" + simm_of(w) + "); r[0] = 0; ";
        return true;
    case 0x0B:
        if (rt == 0) return true;
        out += reg(static_cast<int>(rt)) + " = " + reg(static_cast<int>(rs)) + " < " + simm_of(w) + "; r[0] = 0; ";
        return true;
    case 0x0C:
        if (rt == 0) return true;
        out += reg(static_cast<int>(rt)) + " = " + reg(static_cast<int>(rs)) + " & " + hex32(w & 0xFFFFu) + "; r[0] = 0; ";
        return true;
    case 0x0D:
        if (rt == 0) return true;
        out += reg(static_cast<int>(rt)) + " = " + reg(static_cast<int>(rs)) + " | " + hex32(w & 0xFFFFu) + "; r[0] = 0; ";
        return true;
    case 0x0E:
        if (rt == 0) return true;
        out += reg(static_cast<int>(rt)) + " = " + reg(static_cast<int>(rs)) + " ^ " + hex32(w & 0xFFFFu) + "; r[0] = 0; ";
        return true;
    case 0x0F:
        if (rt == 0) return true;
        out += reg(static_cast<int>(rt)) + " = " + hex32(w << 16) + "; r[0] = 0; ";
        return true;
    case 0x20: loads("std::uint8_t", "static_cast<std::uint32_t>(static_cast<std::int8_t>(v_))", 8); return true;
    case 0x21: loads("std::uint16_t", "static_cast<std::uint32_t>(static_cast<std::int16_t>(v_))", 16); return true;
    case 0x23: loads("std::uint32_t", "v_", 32); return true;
    case 0x24: loads("std::uint8_t", "v_", 8); return true;
    case 0x25: loads("std::uint16_t", "v_", 16); return true;
    case 0x28: stores("std::uint8_t", 8); return true;
    case 0x29: stores("std::uint16_t", 16); return true;
    case 0x2B: stores("std::uint32_t", 32); return true;
    default: return false;
    }
}

std::string condition_of(std::uint32_t w) {
    const std::uint32_t op = w >> 26, rs = (w >> 21) & 31u, rt = (w >> 16) & 31u;
    switch (op) {
    case 0x01: return ((w >> 16) & 1u) ? "(static_cast<std::int32_t>(" + reg(static_cast<int>(rs)) + ") >= 0)" : "(static_cast<std::int32_t>(" + reg(static_cast<int>(rs)) + ") < 0)";
    case 0x04: return "(" + reg(static_cast<int>(rs)) + " == " + reg(static_cast<int>(rt)) + ")";
    case 0x05: return "(" + reg(static_cast<int>(rs)) + " != " + reg(static_cast<int>(rt)) + ")";
    case 0x06: return "(static_cast<std::int32_t>(" + reg(static_cast<int>(rs)) + ") <= 0)";
    case 0x07: return "(static_cast<std::int32_t>(" + reg(static_cast<int>(rs)) + ") > 0)";
    default: return "false";
    }
}

}  // namespace

std::uint64_t image_hash(const std::uint8_t *data, std::size_t size) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::size_t i = 0; i < size; ++i) {
        h ^= data[i];
        h *= 1099511628211ull;
    }
    return h;
}

Lifted lift_module(const Module &m) {
    if (m.image.empty() || m.image.size() % 4 != 0) throw std::runtime_error("ioprecomp: image size must be a multiple of 4");
    if (m.entry_offset % 4 != 0 || m.entry_offset >= m.image.size()) throw std::runtime_error("ioprecomp: entry outside image");
    const std::uint32_t size = static_cast<std::uint32_t>(m.image.size());
    const std::uint32_t base_phys = m.base & 0x1FFFFFFFu;

    // Leaders: the entry, every static branch/jump target inside the image, and the instruction after
    // each branch+delay-slot pair.
    std::set<std::uint32_t> leaders{m.entry_offset};
    std::vector<std::uint32_t> work{m.entry_offset};
    std::set<std::uint32_t> seen;
    while (!work.empty()) {
        const std::uint32_t off = work.back();
        work.pop_back();
        if (!seen.insert(off).second || off + 4 > size) continue;
        std::uint32_t pc = off;
        for (;;) {
            const std::uint32_t w = word_at(m, pc);
            const DecodedInfo info = classify(w, m.base + pc);
            if (info.flow == Flow::Branch || info.flow == Flow::Jump) {
                const std::uint32_t toff = (info.target & 0x1FFFFFFFu) - base_phys;
                if (toff < size && (info.target & 0x1FFFFFFFu) >= base_phys) leaders.insert(toff), work.push_back(toff);
                if (pc + 8 < size) leaders.insert(pc + 8), work.push_back(pc + 8);
                break;
            }
            if (info.flow == Flow::JumpRegister) {
                // The instruction after the delay slot is where a call through jr/jalr returns to.
                if (pc + 8 < size) leaders.insert(pc + 8), work.push_back(pc + 8);
                break;
            }
            if (info.flow != Flow::None || pc + 4 >= size) break;
            pc += 4;
            if (leaders.count(pc)) break;
        }
        (void)work;
    }

    const std::string fname = "iop_" + sanitize(m.name);
    std::string out = "#include \"iop/ioprecomp.hpp\"\n#include <cstdint>\n#include <cstring>\n\nnamespace gen_iop {\n\n";
    out += "// Lifted by ioprecomp (Phase 2 M3.2) from the recorded RAM image at " + hex32(m.base) + ".\n";
    out += "bool " + fname + "(ps2::iop::Cpu &c, std::int64_t &budget) {\n";
    out += "    std::uint32_t *const r = c.r;\n";
    out += "    [[maybe_unused]] const std::uint32_t B = " + hex32(m.base) + ";\n";
    out += "    switch (((c.pc & 0x1FFFFFFFu) - " + hex32(base_phys) + ")) {\n";
    for (const std::uint32_t leader : leaders) out += "    case " + hex32(leader) + ": goto L" + std::to_string(leader) + ";\n";
    out += "    default: c.npc = c.pc + 4u; return false;\n";
    out += "    }\n";

    for (const std::uint32_t leader : leaders) {
        // Walk this block: plain instructions, then at most one terminator (with its delay slot).
        std::vector<std::uint32_t> plain;
        std::uint32_t term_pc = leader;
        DecodedInfo term;
        bool has_term = false;
        for (std::uint32_t pc = leader; pc + 4 <= size;) {
            const std::uint32_t w = word_at(m, pc);
            const DecodedInfo info = classify(w, m.base + pc);
            if (info.flow != Flow::None) { term_pc = pc; term = info; has_term = true; break; }
            plain.push_back(pc);
            pc += 4;
            if (leaders.count(pc) && pc != leader) break;
        }
        std::uint32_t count = static_cast<std::uint32_t>(plain.size());
        if (has_term) {
            count += 1;
            if (term.flow == Flow::Branch || term.flow == Flow::Jump || term.flow == Flow::JumpRegister) count += 1;  // delay slot
        }
        out += "\nL" + std::to_string(leader) + ":\n";
        // Slice tail, exactly like the interpreter's blocks: too little budget for the whole block hands
        // the block start back so cpu.cpp steps it one instruction at a time and spends the budget.
        out += "    if (budget < " + std::to_string(count) + ") { c.pc = " + hex32(m.base + leader) + "; c.npc = " + hex32(m.base + leader + 4) + "; return false; }\n";
        out += "    budget -= " + std::to_string(count) + ";\n";
        for (const std::uint32_t pc : plain) {
            std::string stmts;
            if (!emit_plain(stmts, m, word_at(m, pc), m.base + pc, hex32(m.base + pc + 4)))
                stmts = "{ c.pc = " + hex32(m.base + pc) + "; c.npc = " + hex32(m.base + pc + 4) + "; return false; }";
            out += "    " + stmts + "\n";
        }
        if (!has_term) {
            const std::uint32_t after = leader + 4 * static_cast<std::uint32_t>(plain.size());
            if (after < size) out += "    goto L" + std::to_string(after) + ";\n";
            else out += "    c.pc = " + hex32(m.base + after) + "; c.npc = " + hex32(m.base + after + 4) + "; return true;\n";
            continue;
        }
        const std::uint32_t w = word_at(m, term_pc);
        const std::uint32_t pc = m.base + term_pc;
        if (term.flow == Flow::Unsupported) {
            out += "    { c.pc = " + hex32(pc) + "; c.npc = " + hex32(pc + 4) + "; return false; }\n";
            continue;
        }
        // Delay slot: must itself be a plain instruction the lifter covers; otherwise the whole
        // branch hands back at the branch (the interpreter then runs branch + slot itself).
        std::string delay;
        const bool delay_ok = term_pc + 8 <= size && classify(word_at(m, term_pc + 4), pc + 4).flow == Flow::None;
        if (term.flow == Flow::JumpRegister) {
            const std::uint32_t rs = (w >> 21) & 31u;
            out += "    { const std::uint32_t t_ = " + reg(static_cast<int>(rs)) + ";\n";
            if (term.link) out += "    if (" + std::to_string(term.jalr_rd) + "u) r[" + std::to_string(term.jalr_rd) + "] = " + hex32(pc + 8) + "; r[0] = 0;\n";
            if (!delay_ok) out += "    c.pc = " + hex32(pc) + "; c.npc = " + hex32(pc + 4) + "; return false; }\n";
            else {
                if (!emit_plain(delay, m, word_at(m, term_pc + 4), pc + 4, "t_"))
                    delay = "{ c.pc = " + hex32(pc + 4) + "; c.npc = t_; return false; }";
                out += "    " + delay + "\n";
                out += "    switch ((t_ & 0x1FFFFFFFu) - " + hex32(base_phys) + ") {\n";
                for (const std::uint32_t leader : leaders) out += "    case " + hex32(leader) + ": goto L" + std::to_string(leader) + ";\n";
                out += "    default: c.pc = t_; c.npc = t_ + 4u; return true;\n";
                out += "    } }\n";
            }
            continue;
        }
        if (!delay_ok) {
            out += "    { c.pc = " + hex32(pc) + "; c.npc = " + hex32(pc + 4) + "; return false; }\n";
            continue;
        }
        const std::uint32_t fall_off = term_pc + 8;
        const std::uint32_t tgt_phys = term.target & 0x1FFFFFFFu;
        const bool tgt_in = tgt_phys >= base_phys && tgt_phys - base_phys < size && ((tgt_phys - base_phys) % 4 == 0);
        const std::uint32_t tgt_off = tgt_in ? tgt_phys - base_phys : 0;
        std::string taken_goto;
        if (tgt_in && leaders.count(tgt_off)) taken_goto = "goto L" + std::to_string(tgt_off);
        else taken_goto = "{ c.pc = " + hex32(term.target) + "; c.npc = " + hex32(term.target + 4) + "; return true; }";
        std::string fall_goto;
        if (fall_off < size) fall_goto = "goto L" + std::to_string(fall_off);
        else fall_goto = "{ c.pc = " + hex32(m.base + fall_off) + "; c.npc = " + hex32(m.base + fall_off + 4) + "; return true; }";
        if (!emit_plain(delay, m, word_at(m, term_pc + 4), pc + 4, "tgt_"))
            delay = "{ c.pc = " + hex32(pc + 4) + "; c.npc = tgt_; return false; }";
        if (term.flow == Flow::Jump) {
            if (term.link) out += "    r[31] = " + hex32(pc + 8) + "; r[0] = 0;\n";
            out += "    { const std::uint32_t tgt_ = " + hex32(term.target) + "; " + delay + " }\n";
            out += "    " + taken_goto + ";\n";
        } else {  // conditional branch
            out += "    { const bool taken_ = " + condition_of(w) + ";\n";
            // REGIMM link forms: cpu.cpp sets r31 whether or not the branch is taken (before the delay slot).
            if (term.link) out += "    { r[31] = " + hex32(pc + 8) + "; r[0] = 0; }\n";
            out += "    const std::uint32_t tgt_ = taken_ ? " + hex32(term.target) + " : " + hex32(pc + 8) + ";\n";
            out += "    " + delay + "\n";
            out += "    if (taken_) { " + taken_goto + "; } else { " + fall_goto + "; } }\n";
        }
    }
    out += "}\n\n}  // namespace gen_iop\n";
    const std::uint64_t hash = image_hash(m.image.data(), m.image.size());
    char hash_buf[32];
    std::snprintf(hash_buf, sizeof hash_buf, "0x%016llXull", static_cast<unsigned long long>(hash));
    out += "\nextern \"C\" const ps2::iop::IopCompiledModule kIoprecomp_" + fname + " = {" +
           [&] { std::string q = "\""; for (char ch : m.name) { if (ch == '"' || ch == '\\') q += '\\'; q += ch; } return q + "\""; }() +
           ", " + hex32(m.base) + ", " + std::to_string(size) + "u, " + std::to_string(m.entry_offset) + "u, " + hash_buf +
           ", &gen_iop::" + fname + "};\n";
    return Lifted{fname, out, hash};
}

}
