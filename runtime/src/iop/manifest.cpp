#include "manifest.hpp"

#include "ps2/os.hpp"
#include "ps2/sha256.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace ps2::iop {
namespace {

std::string sanitize(const std::string &text) {
    std::string out;
    out.reserve(text.size());
    for (const unsigned char ch : text) {
        out += (std::isalnum(ch) || ch == '.' || ch == '_' || ch == '-' || ch == '/' || ch == '\\') ? static_cast<char>(ch) : '_';
        if (out.size() >= 128) break;
    }
    return out.empty() ? std::string{"-"} : out;
}

std::string upper(const std::string &text) {
    std::string out = text;
    for (char &ch : out) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return out;
}

}  // namespace

bool iop_module_excluded(const std::string &module_name) {
    static const char *const kExcluded[] = {"PADMAN", "MCMAN", "MCSERV", "CDVDFSV"};
    const std::string name = upper(module_name);
    for (const char *excluded : kExcluded)
        if (name == excluded) return true;
    return false;
}

void record_iop_module(const std::string &module_name, const std::string &source_path, std::uint32_t base, std::uint32_t size,
                       std::uint32_t entry, std::uint32_t gp, const std::uint8_t *elf, std::size_t elf_size) {
    if (iop_module_excluded(module_name)) return;
    const char *spec = std::getenv("PS2_IOP_MANIFEST");
    if (!spec || !*spec) return;
    const std::string path = std::string(spec) == "1" ? "iop.txt" : spec;
    std::FILE *f = os::open(path, "ab");  // binary: LF endings on every host, file stays plain ASCII
    if (!f) return;
    if (std::fseek(f, 0, SEEK_END) == 0 && std::ftell(f) == 0)
        std::fprintf(f, "# iop.txt -- clean-room IOP module load manifest (Phase 2 M3.1)\n"
                        "# format: <name> <source> <base> <size> <entry> <gp> <sha256 of IRX image> <image size hex>\n"
                        "# addresses, sizes and hashes only -- never module bytes.\n");
    std::fprintf(f, "%s %s %08X %08X %08X %08X %s %08llX\n", sanitize(module_name).c_str(), sanitize(source_path).c_str(), base, size,
                 entry, gp, sha256::hex(elf, elf_size).c_str(), static_cast<unsigned long long>(elf_size));
    std::fclose(f);
}

}
