#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include "../ludashix11/base/joined_thread.h"

struct APerformanceHintManager;
struct APerformanceHintSession;

namespace winlite::guest {
struct Frame {
    uint64_t frames{};
    uint32_t window{};
    float refresh{};
};

// Implemented next to the X11 session registry. No server reference escapes.
std::optional<Frame> readFrame(int64_t display);

struct AdpfApi {
    using Manager = APerformanceHintManager;
    using Session = APerformanceHintSession;
    Manager* (*manager)(){};
    int64_t (*preferredRate)(Manager*){};
    Session* (*create)(Manager*, const int32_t*, size_t, int64_t){};
    int (*report)(Session*, int64_t){};
    void (*close)(Session*){};

    static const AdpfApi& system();
    Manager* get() const;
    bool available() const;
};

// One worker per guest. UI calls publish commands without waiting for X11,
// procfs or ADPF. A separate cleanup thread owns the final join.
class GuestWorker final {
public:
    explicit GuestWorker(int cpus, const AdpfApi& api = AdpfApi::system());
    ~GuestWorker();
    GuestWorker(const GuestWorker&) = delete;
    GuestWorker& operator=(const GuestWorker&) = delete;
    void placement(bool enabled);
    void hints(int64_t display, bool limited);
    void power(bool limited);
    void stop();

private:
    void run();
    static void* entry(void* arg) noexcept;
    const int cpus_;
    const AdpfApi api_;
    std::mutex mutex_;
    pthread_cond_t wake_{};
    JoinedThread thread_;
    std::atomic_bool cancelPlacement_{false};
    bool quit_{}, placement_{}, limited_{};
    int64_t display_{};
    uint64_t placementEpoch_{}, hintsEpoch_{};
};
} // namespace winlite::guest
