#include "fp_tiers.hpp"

#include "ps2/os.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace recomp::fptiers {

std::set<std::uint64_t> read_vu_exact_keys(const std::string &path) {
    std::set<std::uint64_t> keys;
    std::ifstream file(ps2::os::path(path));
    if (!file) throw std::runtime_error("cannot open VU exact-keys file " + path);
    std::string line;
    std::size_t lineno = 0;
    while (std::getline(file, line)) {
        ++lineno;
        if (const auto hash = line.find('#'); hash != std::string::npos) line.erase(hash);
        std::istringstream tokens(line);
        std::string key_s, extra;
        if (!(tokens >> key_s)) continue;
        if (tokens >> extra) throw std::runtime_error(path + ":" + std::to_string(lineno) + ": expected one key per line");
        try {
            keys.insert(std::stoull(key_s, nullptr, 16));
        } catch (const std::exception &) {
            throw std::runtime_error(path + ":" + std::to_string(lineno) + ": bad key '" + key_s + "'");
        }
    }
    return keys;
}

}  // namespace recomp::fptiers
