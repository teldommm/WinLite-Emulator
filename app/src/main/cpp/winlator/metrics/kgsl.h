#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace winlite::metrics {
struct Activity {
    uint32_t samples{}, busy{};
    bool moved{};
};

class LoadWindow {
    uint64_t stalled{};
    bool live{};
    int last{-1};
public:
    int consume(Activity frame) {
        if (!frame.samples) return last;
        live |= frame.moved;
        if (!live) {
            stalled += frame.samples;
            return -1;
        }
        return last = int(uint64_t(frame.busy) * 100 / frame.samples);
    }
    bool expired() const { return !live && stalled >= 5000; }
};

class KgslMonitor {
    class Session;
    std::unique_ptr<Session> session;
    int64_t retryAt{};
    LoadWindow window;
public:
    KgslMonitor();
    ~KgslMonitor();
    int read(const std::string& root, int64_t now);
    void stop();
};
}
