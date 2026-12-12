#include "coverage_stream.hpp"

#include "ps2/os.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <unordered_set>

#if defined(__SWITCH__) || defined(__EMSCRIPTEN__)
namespace ps2::coverage {
bool enabled() { return false; }
void record_ee_entry(std::uint32_t) {}
void record_indirect_miss(std::uint32_t) {}
void record_vu_program(std::uint64_t, int) {}
void note_checkpoint(const char *, std::uint64_t) {}
void tick(std::uint64_t) {}
}
#else
#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace ps2::coverage {
namespace {

struct Sink {
    bool use_tcp = false;
    std::string file_path;
    int sock = -1;
};

Sink &sink() {
    static Sink s = [] {
        Sink out;
        const char *v = std::getenv("PS2_COVERAGE_STREAM");
        if (!v || !*v) return out;
        if (std::string(v).rfind("tcp:", 0) == 0) {
            out.use_tcp = true;
            const std::string hp = v + 4;
            const auto colon = hp.rfind(':');
            if (colon == std::string::npos) return out;
            const std::string host = hp.substr(0, colon), port = hp.substr(colon + 1);
#if defined(_WIN32)
            WSAData wsa{};
            if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return out;
#endif
            addrinfo hints{};
            hints.ai_socktype = SOCK_STREAM;
            addrinfo *res = nullptr;
            if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) == 0 && res) {
                out.sock = static_cast<int>(socket(res->ai_family, res->ai_socktype, res->ai_protocol));
#if defined(_WIN32)
                if (out.sock >= 0 && connect(out.sock, res->ai_addr, static_cast<int>(res->ai_addrlen)) != 0) out.sock = -1;
#else
                if (out.sock >= 0 && connect(out.sock, res->ai_addr, res->ai_addrlen) != 0) out.sock = -1;
#endif
                freeaddrinfo(res);
            }
        } else {
            out.file_path = v;
        }
        return out;
    }();
    return s;
}

bool active() {
    static const bool on = [] {
        const char *v = std::getenv("PS2_COVERAGE_STREAM");
        return v && *v;
    }();
    return on;
}

std::mutex &lock() {
    static std::mutex m;
    return m;
}
std::unordered_set<std::uint32_t> &ee_seen() {
    static std::unordered_set<std::uint32_t> s;
    return s;
}
std::set<std::uint32_t> &miss_seen() {
    static std::set<std::uint32_t> s;
    return s;
}
std::set<std::pair<std::uint64_t, int>> &vu_seen() {
    static std::set<std::pair<std::uint64_t, int>> s;
    return s;
}
std::uint64_t &cnt_ee_new() { static std::uint64_t n = 0; return n; }
std::uint64_t &cnt_miss_new() { static std::uint64_t n = 0; return n; }
std::uint64_t &cnt_vu_new() { static std::uint64_t n = 0; return n; }

void emit(std::uint64_t frame, const char *checkpoint) {
    char line[256];
    std::snprintf(line, sizeof line, "cov,frame=%llu,ee_novel=%zu,ee_new=%llu,misses=%zu,miss_new=%llu,vu_new=%llu,checkpoint=%s\n",
                  static_cast<unsigned long long>(frame), ee_seen().size(), static_cast<unsigned long long>(cnt_ee_new()),
                  miss_seen().size(), static_cast<unsigned long long>(cnt_miss_new()), static_cast<unsigned long long>(cnt_vu_new()),
                  checkpoint);
    cnt_ee_new() = cnt_miss_new() = cnt_vu_new() = 0;
    Sink &s = sink();
    if (s.use_tcp) {
        if (s.sock >= 0) send(s.sock, line, static_cast<int>(std::strlen(line)), 0);
    } else if (!s.file_path.empty()) {
        if (std::FILE *f = os::open(s.file_path, "ab")) {
            std::fwrite(line, 1, std::strlen(line), f);
            std::fclose(f);
        }
    }
}

}  // namespace

bool enabled() { return active(); }

void record_ee_entry(std::uint32_t pc) {
    if (!active()) return;
    std::lock_guard<std::mutex> guard(lock());
    if (ee_seen().insert(pc).second) ++cnt_ee_new();
}

void record_indirect_miss(std::uint32_t pc) {
    if (!active()) return;
    std::lock_guard<std::mutex> guard(lock());
    if (miss_seen().insert(pc).second) ++cnt_miss_new();
}

void record_vu_program(std::uint64_t key, int unit) {
    if (!active()) return;
    std::lock_guard<std::mutex> guard(lock());
    if (vu_seen().emplace(key, unit).second) ++cnt_vu_new();
}

void note_checkpoint(const char *what, std::uint64_t frame) {
    if (!active()) return;
    std::lock_guard<std::mutex> guard(lock());
    emit(frame, what);
}

void tick(std::uint64_t frame) {
    if (!active()) return;
    if (frame % 30 != 0) return;
    std::lock_guard<std::mutex> guard(lock());
    emit(frame, "-");
}

}
#endif
