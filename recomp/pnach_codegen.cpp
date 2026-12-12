#include "pnach_codegen.hpp"

#include "ps2/os.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace recomp::pnach {
namespace {

std::string trim(const std::string &s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

std::vector<std::string> split(const std::string &s, char sep) {
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string part;
    while (std::getline(ss, part, sep)) out.push_back(trim(part));
    return out;
}

[[noreturn]] void fail(const std::string &path, std::size_t lineno, const std::string &why) {
    throw std::runtime_error(path + ":" + std::to_string(lineno) + ": " + why);
}

std::uint32_t parse_hex(const std::string &s, const std::string &path, std::size_t lineno) {
    try {
        std::size_t used = 0;
        const auto v = std::stoull(s, &used, 16);
        if (used != s.size() || v > 0xFFFFFFFFull) fail(path, lineno, "bad hex value '" + s + "'");
        return static_cast<std::uint32_t>(v);
    } catch (const std::runtime_error &) {
        throw;
    } catch (...) {
        fail(path, lineno, "bad hex value '" + s + "'");
    }
}

}  // namespace

std::map<std::uint32_t, Site> read_pnach(const std::string &path) {
    std::ifstream in(ps2::os::path(path));
    if (!in) throw std::runtime_error("cannot read " + path);
    // Raw full-word patches by address first (both file shapes), grouped afterwards.
    std::map<std::uint32_t, std::uint32_t> words;
    std::string line;
    std::size_t lineno = 0;
    while (std::getline(in, line)) {
        ++lineno;
        const std::string t = trim(line.substr(0, line.find('#')));
        if (t.empty()) continue;
        if (t.rfind("patch=", 0) == 0) {
            // PCSX2: patch=1,EE,00345678,word,12345678 (extended codes are rejected below by type).
            const auto f = split(t.substr(6), ',');
            if (f.size() != 5) fail(path, lineno, "expected patch=<p>,EE,<addr>,<type>,<value>");
            if (f[0] != "1" || f[1] != "EE") fail(path, lineno, "only patch=1,EE lines can switch instructions");
            if (f[3] != "word") fail(path, lineno, "only full-word patches can switch instructions (got '" + f[3] + "')");
            const std::uint32_t addr = parse_hex(f[2], path, lineno);
            if (addr % 4 != 0) fail(path, lineno, "patch address is not instruction-aligned");
            if (!words.emplace(addr, parse_hex(f[4], path, lineno)).second) fail(path, lineno, "duplicate patch address");
        } else {
            // code-patches.txt (runtime patches.txt): <place> <addr hex> <bytes> <value hex>
            std::istringstream fields(t);
            std::string place_s, addr_s, bytes_s, value_s, extra;
            if (!(fields >> place_s >> addr_s >> bytes_s >> value_s) || (fields >> extra))
                fail(path, lineno, "expected '<place> <addr> <bytes> <value>' or a .pnach patch= line");
            if (std::stoul(bytes_s, nullptr, 10) != 4) fail(path, lineno, "only 4-byte patches can switch instructions");
            const std::uint32_t addr = parse_hex(addr_s, path, lineno);
            if (addr % 4 != 0) fail(path, lineno, "patch address is not instruction-aligned");
            if (!words.emplace(addr, parse_hex(value_s, path, lineno)).second) fail(path, lineno, "duplicate patch address");
        }
    }
    std::map<std::uint32_t, Site> sites;
    unsigned bit = 0;
    for (const auto &[addr, word] : words) {
        if (!sites.empty()) {
            auto &[first, site] = *sites.rbegin();
            if (addr == first + 4 * static_cast<std::uint32_t>(site.words.size())) {
                site.words.push_back(word);
                continue;
            }
        }
        if (bit >= 32) throw std::runtime_error(path + ": more than 32 patch groups (one toggle bit each)");
        sites[addr] = Site{{word}, bit++};
    }
    return sites;
}

}
