// ioprecomp: lift one recorded IOP module image to C++ (Phase 2 M3.2).
//   ioprecomp <image.bin> <out.cpp> --base <hex> [--entry <hex>] [--name <module>]
//   ioprecomp <module.IRX>  <out.cpp> --elf [--base <hex>] [--entry <hex>] [--name <module>]
// Raw images are RAM snapshots ([base, base+size) after relocation, the form the M3.2 dispatch hash
// verifies); --elf places the PT_LOAD segments at their vaddrs relative to --base (or the lowest vaddr).

#include "ioprecomp_gen.hpp"

#include "ps2/os.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace {

std::uint16_t u16(const std::uint8_t *p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }
std::uint32_t u32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) | (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::vector<std::uint8_t> read_all(const std::string &path) {
    std::ifstream f(ps2::os::path(path), std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

ps2::ioprecomp::Module from_elf(const std::vector<std::uint8_t> &elf, std::uint32_t base_arg, bool have_base,
                                std::uint32_t entry_arg, bool have_entry, const std::string &name) {
    if (elf.size() < 52 || std::memcmp(elf.data(), "\x7f" "ELF", 4) != 0 || elf[4] != 1 || elf[5] != 1)
        throw std::runtime_error("not a 32-bit little-endian ELF");
    const std::uint32_t phoff = u32(elf.data() + 28), phnum = u16(elf.data() + 44), phentsize = u16(elf.data() + 42);
    std::uint32_t base = have_base ? base_arg : 0xFFFFFFFFu, top = 0;
    for (std::uint32_t i = 0; i < phnum; ++i) {
        const std::uint64_t ph = phoff + std::uint64_t{i} * phentsize;
        if (ph + 32 > elf.size() || u32(elf.data() + ph) != 1) continue;
        base = std::min(base, u32(elf.data() + ph + 8));
        top = std::max(top, u32(elf.data() + ph + 8) + u32(elf.data() + ph + 20));
    }
    if (base == 0xFFFFFFFFu || top <= base) throw std::runtime_error("ELF has no PT_LOAD segment");
    ps2::ioprecomp::Module m;
    m.name = name;
    m.base = base;
    m.image.assign(top - base, 0);
    for (std::uint32_t i = 0; i < phnum; ++i) {
        const std::uint64_t ph = phoff + std::uint64_t{i} * phentsize;
        if (ph + 32 > elf.size() || u32(elf.data() + ph) != 1) continue;
        const std::uint32_t off = u32(elf.data() + ph + 4), va = u32(elf.data() + ph + 8), filesz = u32(elf.data() + ph + 16);
        if (off + filesz > elf.size()) throw std::runtime_error("PT_LOAD lies past the end of the file");
        std::memcpy(m.image.data() + (va - base), elf.data() + off, filesz);
    }
    m.entry_offset = have_entry ? entry_arg : (u32(elf.data() + 24) >= base ? u32(elf.data() + 24) - base : 0);
    return m;
}

}  // namespace

int main(int argc, char **argv) {
    std::string input, out_path, name;
    std::uint32_t base = 0, entry = 0;
    bool have_base = false, have_entry = false, elf_mode = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--elf") elf_mode = true;
        else if (arg == "--base" && i + 1 < argc) { base = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 16)); have_base = true; }
        else if (arg == "--entry" && i + 1 < argc) { entry = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 16)); have_entry = true; }
        else if (arg == "--name" && i + 1 < argc) name = argv[++i];
        else if (input.empty()) input = arg;
        else if (out_path.empty()) out_path = arg;
        else {
            std::fprintf(stderr, "usage: ioprecomp <image.bin|module.IRX> <out.cpp> [--elf] [--base <hex>] [--entry <hex>] [--name <module>]\n");
            return 2;
        }
    }
    if (input.empty() || out_path.empty()) {
        std::fprintf(stderr, "usage: ioprecomp <image.bin|module.IRX> <out.cpp> [--elf] [--base <hex>] [--entry <hex>] [--name <module>]\n");
        return 2;
    }
    try {
        const std::vector<std::uint8_t> bytes = read_all(input);
        ps2::ioprecomp::Module m;
        if (elf_mode) m = from_elf(bytes, base, have_base, entry, have_entry, name);
        else {
            m.name = name;
            m.base = base;
            m.image = bytes;
            m.entry_offset = entry;
        }
        const ps2::ioprecomp::Lifted lifted = ps2::ioprecomp::lift_module(m);
        std::ofstream out(ps2::os::path(out_path));
        if (!out) throw std::runtime_error("cannot write " + out_path);
        out << lifted.code;
        std::printf("module %s base=%08X size=%08llX entry=%08X hash=%016llX fn=gen_iop::%s\n", m.name.c_str(), m.base,
                    static_cast<unsigned long long>(m.image.size()), m.entry_offset,
                    static_cast<unsigned long long>(lifted.ram_hash), lifted.function_name.c_str());
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "ioprecomp: %s\n", e.what());
        return 1;
    }
}
