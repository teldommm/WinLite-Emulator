#include "kgsl.h"
#include "../gpu_busy_core.h"
#include "base/owned_descriptor.h"
#include <atomic>
#include <chrono>
#include <fcntl.h>
#include <limits>
#include <new>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

namespace winlite::metrics {
namespace {
struct Property { unsigned type; void* value; size_t bytes; };
struct Shadow { unsigned long offset; size_t bytes; unsigned flags; };
constexpr unsigned DeviceShadow = 0x05;
constexpr auto GetProperty = _IOWR(0x09, 0x2, Property);
int64_t clockMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
}

// Only the serial metrics consumer owns sessions. The worker publishes each
// sample as one atomic update so reads cannot split a busy/total pair.
class KgslMonitor::Session {
    ludashi::x11::OwnedDescriptor fd;
    void* mapping{MAP_FAILED};
    size_t bytes{};
    int base{};
    pthread_t thread{};
    bool started{};
    std::atomic<bool> quit{};
    std::atomic<int64_t> heartbeat{};
    std::atomic<uint64_t> counts{};
    static constexpr uint64_t Movement = uint64_t{1} << 63;
    static constexpr uint64_t BusyUnit = uint64_t{1} << 32;

    void run() {
        pthread_setname_np(pthread_self(), "gpu-busy");
        setpriority(PRIO_PROCESS, 0, 10);
        auto* store = static_cast<const volatile uint32_t*>(mapping);
        gb_watch watch{};
        bool rings = false;
        int scan = 0;
        while (!quit.load(std::memory_order_relaxed)) {
            if (clockMs() - heartbeat.load() > 5000) {
                usleep(10000);
                continue;
            }
            if (!rings && scan-- <= 0) {
                rings = gb_ringbuffer_in_use(store, base);
                if (rings) gb_watch_ringbuffers(&watch, store, base);
                else gb_watch_contexts(&watch, store, base);
                scan = 199;
            }
            int moved = 0;
            bool busy = gb_sample(store, &watch, &moved);
            uint64_t old = counts.load(std::memory_order_relaxed);
            while (!counts.compare_exchange_weak(old,
                    (old + 1 + (busy ? BusyUnit : 0)) | (moved ? Movement : 0),
                    std::memory_order_relaxed)) {}
            usleep(1000);
        }
    }
public:
    ~Session() {
        if (started) {
            quit.store(true);
            pthread_join(thread, nullptr);
        }
        if (mapping != MAP_FAILED) munmap(mapping, bytes);
    }
    bool start(const std::string& path) {
        fd.Reset(open(path.c_str(), O_RDWR | O_CLOEXEC));
        if (!fd) return false;
        Shadow shadow{};
        Property request{DeviceShadow, &shadow, sizeof(shadow)};
        if (ioctl(fd.Get(), GetProperty, &request) != 0 ||
            shadow.bytes > 16 * 1024 * 1024 ||
            shadow.offset > static_cast<unsigned long>(std::numeric_limits<off_t>::max())) return false;
        bytes = shadow.bytes;
        base = gb_ringbuffer_base(bytes);
        if (base < 0) return false;
        mapping = mmap(nullptr, bytes, PROT_READ, MAP_SHARED, fd.Get(), off_t(shadow.offset));
        if (mapping == MAP_FAILED) return false;
        heartbeat.store(clockMs());
        started = pthread_create(&thread, nullptr, [](void* self) -> void* {
            static_cast<Session*>(self)->run();
            return nullptr;
        }, this) == 0;
        return started;
    }
    Activity take() {
        heartbeat.store(clockMs());
        auto bits = counts.exchange(0);
        return {uint32_t(bits), uint32_t((bits & ~Movement) >> 32), bool(bits & Movement)};
    }
};

KgslMonitor::KgslMonitor() = default;
KgslMonitor::~KgslMonitor() = default;
void KgslMonitor::stop() {
    session.reset();
    window = {};
}
int KgslMonitor::read(const std::string& root, int64_t now) {
    if (now < retryAt) return -1;
    if (!session) {
        session.reset(new (std::nothrow) Session);
        if (session && session->start(root + "/dev/kgsl-3d0")) return -1;
    } else {
        int value = window.consume(session->take());
        if (!window.expired()) return value;
    }
    stop();
    retryAt = now + 30000;
    return -1;
}
}
