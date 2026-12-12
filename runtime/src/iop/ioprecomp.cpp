#include "ioprecomp.hpp"

#include <algorithm>
#include <atomic>
#include <vector>

namespace ps2::iop {
namespace {

struct Active {
    IopCompiledModule desc;
    bool verified = false;
};

std::vector<IopCompiledModule> g_pending;
std::vector<Active> g_active;
std::atomic<std::uint64_t> g_compiled_calls{0};
std::atomic<std::uint64_t> g_interpreted_calls{0};
std::atomic<std::uint64_t> g_rejected{0};

std::uint32_t phys_of(std::uint32_t a) { return a & 0x1FFFFFFFu; }

bool name_matches(const char *desc, const std::string &module_name) {
    if (!desc || !*desc) return true;  // unnamed recordings match any module at the recorded address
    std::string want = desc;
    for (char &ch : want) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    std::string got = module_name;
    for (char &ch : got) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    // Module names in the descriptor may carry the .IRX suffix; the linked name usually does not.
    const auto strip = [](std::string s) {
        if (s.size() > 4 && s.compare(s.size() - 4, 4, ".IRX") == 0) s.resize(s.size() - 4);
        return s;
    };
    return strip(want) == strip(got);
}

}  // namespace

std::uint64_t iop_ram_hash(std::uint32_t base, std::uint32_t size) {
    std::uint64_t h = 1469598103934665603ull;
    const std::uint32_t start = phys_of(base) & (kRamSize - 1);
    for (std::uint32_t i = 0; i < size; ++i) {
        h ^= g_ram[(start + i) & (kRamSize - 1)];
        h *= 1099511628211ull;
    }
    return h;
}

void register_ioprecomp(const IopCompiledModule *modules, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) g_pending.push_back(modules[i]);
}

bool ioprecomp_on_module_linked(const std::string &module_name, std::uint32_t base, std::uint32_t size) {
    for (std::size_t i = 0; i < g_pending.size();) {
        const IopCompiledModule &d = g_pending[i];
        if (d.base != base || d.size != size || !name_matches(d.name, module_name)) {
            ++i;
            continue;
        }
        g_pending.erase(g_pending.begin() + static_cast<std::ptrdiff_t>(i));
        if (d.fn && iop_ram_hash(base, size) == d.ram_hash) {
            g_active.push_back(Active{d, true});
            return true;
        }
        g_rejected.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    // No recording for this module: not a rejection, just nothing compiled to activate.
    return false;
}

int try_ioprecomp(Cpu &c, std::int64_t &budget) {
    if (g_active.empty()) return 0;
    const std::uint32_t pc = phys_of(c.pc);
    for (std::size_t i = 0; i < g_active.size(); ++i) {
        Active &a = g_active[i];
        const std::uint32_t lo = phys_of(a.desc.base) & (kRamSize - 1);
        const std::uint32_t off = pc - lo;
        if (pc < lo || off >= a.desc.size) continue;
        const std::uint32_t addr = a.desc.base + off;
        if (off == a.desc.entry_offset) {
            // Entry-point verification: base is right (range check above on phys), now the bytes must be.
            if (iop_ram_hash(a.desc.base, a.desc.size) != a.desc.ram_hash) {
                g_active.erase(g_active.begin() + static_cast<std::ptrdiff_t>(i));
                g_interpreted_calls.fetch_add(1, std::memory_order_relaxed);
                g_rejected.fetch_add(1, std::memory_order_relaxed);
                return 0;
            }
            a.verified = true;
        }
        c.pc = addr;
        g_compiled_calls.fetch_add(1, std::memory_order_relaxed);
        if (a.desc.fn(c, budget)) return 1;
        g_interpreted_calls.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    return 0;
}

std::uint64_t iop_compiled_calls() { return g_compiled_calls.load(std::memory_order_relaxed); }
std::uint64_t iop_interpreted_calls() { return g_interpreted_calls.load(std::memory_order_relaxed); }
std::uint64_t interpreted_calls() { return iop_interpreted_calls(); }
std::uint64_t compiled_calls() { return iop_compiled_calls(); }
std::uint64_t ioprecomp_rejected() { return g_rejected.load(std::memory_order_relaxed); }

}  // namespace ps2::iop

// Weak registrar at global scope, like register_generated_vu in vu_micro.cpp: a game's generated
// ioprecomp_table.cpp provides the strong definition (or the weak no-op stands when nothing is lifted).
__attribute__((weak)) void register_generated_ioprecomp() {}
