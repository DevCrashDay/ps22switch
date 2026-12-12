#include "overlay_capture.hpp"

#include "ps2/os.hpp"
#include "ps2/sha256.hpp"

#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

#if defined(__SWITCH__) || defined(__EMSCRIPTEN__)
namespace ps2::overlay_capture {
bool enabled() { return false; }
void capture(const char *, std::uint32_t, const std::uint8_t *, std::size_t, const std::string &) {}
}
#else
namespace ps2::overlay_capture {
namespace {

std::string dir_of() {
    static const std::string dir = [] {
        const char *v = std::getenv("PS2_CAPTURE_MODULES");
        if (!v || !*v) return std::string{};
        return std::string(v) == "1" ? std::string{"captured_modules"} : std::string{v};
    }();
    return dir;
}

std::string sanitize(const std::string &text) {
    std::string out;
    for (const unsigned char ch : text) out += (std::isalnum(ch) || ch == '.' || ch == '_' || ch == '-') ? static_cast<char>(ch) : '_';
    return out.empty() ? std::string{"-"} : out;
}

}  // namespace

bool enabled() { return !dir_of().empty(); }

void capture(const char *kind, std::uint32_t base, const std::uint8_t *image, std::size_t size, const std::string &provenance) {
    const std::string dir = dir_of();
    if (dir.empty() || !image || !size) return;
    static std::set<std::pair<std::uint32_t, std::string>> seen;
    const std::string hash = sha256::hex(image, size);
    if (!seen.emplace(base, hash).second) return;
    std::error_code ec;
    std::filesystem::create_directories(os::path(dir), ec);
    char file_name[256];
    std::snprintf(file_name, sizeof file_name, "%s_%08X_%s.bin", kind, base, hash.substr(0, 8).c_str());
    if (std::FILE *f = os::open(dir + "/" + file_name, "wb")) {
        std::fwrite(image, 1, size, f);
        std::fclose(f);
    }
    if (std::FILE *f = os::open(dir + "/manifest.txt", "ab")) {
        std::fprintf(f, "%s %08X %08llX %s %s\n", sanitize(kind).c_str(), base, static_cast<unsigned long long>(size), hash.c_str(),
                     sanitize(provenance).c_str());
        std::fclose(f);
    }
    std::fprintf(stderr, "[capture] %s at 0x%08X size 0x%zX (%s) -> %s/manifest.txt\n", kind, base, size, provenance.c_str(), dir.c_str());
}

}
#endif
