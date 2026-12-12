#include "vurecomp_gen.hpp"
#include "fp_tiers.hpp"
#include "ps2/sha256.hpp"

#include "ps2/os.hpp"

#include <map>
#include <set>
#include <sstream>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

namespace fs = std::filesystem;

int main(int argc, char **argv) {
#ifdef _WIN32
    // argv is in the ANSI code page and loses every character outside it: take the UTF-16 command line and use it as UTF-8
    std::vector<std::string> utf8_args;
    std::vector<char *> utf8_argv;
    int wide_argc = 0;
    if (wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &wide_argc)) {
        for (int i = 0; i < wide_argc; ++i) utf8_args.push_back(ps2::os::utf8(wide[i]));
        LocalFree(wide);
        for (std::string &a : utf8_args) utf8_argv.push_back(a.data());
        utf8_argv.push_back(nullptr);
        argc = wide_argc;
        argv = utf8_argv.data();
    }
#endif
    std::string vu1_dir, vu0_dir, recipes1, recipes0, fp_exact_path;
    std::vector<std::string> positional;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--vu0-dir" && i + 1 < argc) vu0_dir = argv[++i];
        else if (arg == "--recipes" && i + 1 < argc) recipes1 = argv[++i];
        else if (arg == "--recipes0" && i + 1 < argc) recipes0 = argv[++i];
        else if (arg == "--fp-exact" && i + 1 < argc) fp_exact_path = argv[++i];
        else if (!arg.starts_with("--")) positional.push_back(arg);
        else {
            std::fprintf(stderr, "usage: vurecomp <recorded VU1 dir | -> <out dir> [--vu0-dir <dir>] [--recipes <vu1.txt>] [--recipes0 <vu0.txt>]\n");
            return 1;
        }
    }
    if (positional.size() != 2 || (positional[0] == "-" && positional.size() != 2)) {
        std::fprintf(stderr, "usage: vurecomp <recorded VU1 dir | -> <out dir> [--vu0-dir <dir>] [--recipes <vu1.txt>] [--recipes0 <vu0.txt>]\n");
        return 1;
    }
    const fs::path out_dir = ps2::os::path(positional[1]);
    // Clean-room recipe verification (Phase 2 M2.1/M2.6): <key16> <entry8> <sha256> <size8> <source> per line.
    const auto read_recipes = [](const std::string &path) {
        std::map<std::pair<std::uint64_t, std::uint32_t>, std::string> want;
        std::ifstream file(ps2::os::path(path));
        if (!file) throw std::runtime_error("cannot open recipes file " + path);
        std::string line;
        while (std::getline(file, line)) {
            if (const auto hash = line.find('#'); hash != std::string::npos) line.erase(hash);
            std::istringstream tokens(line);
            std::string key_s, entry_s, sha, size_s;
            if (!(tokens >> key_s)) continue;
            if (!(tokens >> entry_s >> sha >> size_s))
                throw std::runtime_error(path + ": recipe lines are '<key> <entry> <sha256> <size> <source>'");
            const auto key = std::stoull(key_s, nullptr, 16);
            const auto entry = static_cast<std::uint32_t>(std::stoul(entry_s, nullptr, 16));
            want.emplace(std::make_pair(key, entry), sha);
        }
        return want;
    };
    const std::map<std::pair<std::uint64_t, std::uint32_t>, std::string> want1 =
        recipes1.empty() ? std::map<std::pair<std::uint64_t, std::uint32_t>, std::string>{} : read_recipes(recipes1);
    const std::map<std::pair<std::uint64_t, std::uint32_t>, std::string> want0 =
        recipes0.empty() ? std::map<std::pair<std::uint64_t, std::uint32_t>, std::string>{} : read_recipes(recipes0);
    std::vector<ps2::vurecomp::Input> inputs;
    // VU1: the key does not hold the address of the code, so a folder of recordings holds one program many times over (Killzone: a piece of
    // code at hundreds of addresses, each its own file; 282,078 files of 16 KiB in one report). One copy of each program is kept while the
    // folder is read, the earliest recorded, so that the memory is not the size of the folder.
    std::unordered_map<std::uint64_t, std::size_t> copy_of;
    const auto load = [&](const fs::path &dir, int unit) {
        std::error_code error;
        if (!fs::is_directory(dir, error)) {
            std::fprintf(stderr, "VU%d recording directory is unavailable: %s\n", unit, ps2::os::utf8(dir).c_str());
            return false;
        }
        for (const auto &e : fs::directory_iterator(dir)) {
            if (e.path().extension() != ".bin" || !e.is_regular_file()) continue;
            unsigned long long key = 0;
            unsigned entry = 0;
            int consumed = 0;
            const std::string stem = ps2::os::utf8(e.path().stem());
            const unsigned bytes = unit == 0 ? 4096u : 16384u;
            if (std::sscanf(stem.c_str(), "%llx_%x%n", &key, &entry, &consumed) != 2 || static_cast<std::size_t>(consumed) != stem.size() || entry >= bytes || (entry & 7u)) {
                std::fprintf(stderr, "VU%d invalid recording name: %s\n", unit, ps2::os::utf8(e.path()).c_str());
                continue;
            }
            ps2::vurecomp::Input in{key, entry, std::vector<std::uint8_t>(bytes), unit};
            // the recording order (Input::order). The file clock's count is signed and its epoch differs between libraries (libstdc++'s is in
            // 2174, so every real time is negative there): moving the sign bit keeps the order for any count; 0 stays "unknown".
            std::error_code time_error;
            const auto written = fs::last_write_time(e.path(), time_error);
            if (!time_error) in.order = std::max<std::uint64_t>(static_cast<std::uint64_t>(written.time_since_epoch().count()) ^ (1ull << 63), 1);
            std::ifstream f(e.path(), std::ios::binary);
            if (!f.read(reinterpret_cast<char *>(in.code.data()), bytes) || f.peek() != std::ifstream::traits_type::eof()) {
                std::fprintf(stderr, "VU%d recording must contain %u bytes: %s\n", unit, bytes, ps2::os::utf8(e.path()).c_str());
                continue;
            }
            const auto &want = unit == 0 ? want0 : want1;
            if (!want.empty()) {
                const auto it = want.find({key, entry});
                if (it == want.end()) {
                    std::fprintf(stderr, "VU%d recording not in recipe, skipped: %s\n", unit, ps2::os::utf8(e.path()).c_str());
                    continue;
                }
                if (ps2::sha256::hex(in.code.data(), bytes) != it->second) {
                    std::fprintf(stderr, "VU%d recording hash mismatch vs recipe, skipped: %s\n", unit, ps2::os::utf8(e.path()).c_str());
                    continue;
                }
            }
            if (unit == 1)
                if (const std::uint64_t k = ps2::vurecomp::input_key(in)) {
                    const auto [at, fresh] = copy_of.emplace(k, inputs.size());
                    if (fresh) inputs.push_back(std::move(in));
                    else if (ps2::vurecomp::better_input(in, inputs[at->second])) inputs[at->second] = std::move(in);
                    continue;
                }
            inputs.push_back(std::move(in));
        }
        return true;
    };
    if (positional[0] != "-" && !load(ps2::os::path(positional[0]), 1)) return 1;
    if (!vu0_dir.empty() && !load(ps2::os::path(vu0_dir), 0)) return 1;
    const std::set<std::uint64_t> exact_keys =
        fp_exact_path.empty() ? std::set<std::uint64_t>{} : recomp::fptiers::read_vu_exact_keys(fp_exact_path);
    const ps2::vurecomp::Result result =
        ps2::vurecomp::generate_files(std::move(inputs), out_dir, 0, 16, true, fp_exact_path.empty() ? nullptr : &exact_keys);
    std::printf("%zu VU programs, %zu of them jump targets%s\n", result.programs, result.jump_targets, result.skipped ? ", the rest left to the interpreter" : "");
    return 0;
}
