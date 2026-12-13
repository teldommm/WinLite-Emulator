#include "thread_worker.h"
#include "thread_controller.h"

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <dlfcn.h>
#include <limits>
#include <memory>
#include <system_error>
#include <sys/resource.h>
#ifdef __ANDROID__
#include <android/log.h>
#define GUEST_LOG(...) __android_log_print(ANDROID_LOG_DEBUG, "GameThreadHints", __VA_ARGS__)
#else
#define GUEST_LOG(...) ((void)0)
#endif

namespace winlite::guest {
namespace {
constexpr int64_t Second = 1'000'000'000;
constexpr int64_t Idle = std::numeric_limits<int64_t>::max();
constexpr int64_t ReportInterval = 50'000'000;
constexpr int64_t TargetNs = 10'000'000;
// Preserve the guest boost policy. The Vulkan session has independent timings.
constexpr int64_t ReportedNs = 15'000'000;

int64_t nowNs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * Second + ts.tv_nsec;
}

struct CloseLibrary {
    void operator()(void* lib) const { dlclose(lib); }
};

// Dynamically resolve NDK 33 so libludashix11 can still load at minSdk 28.
struct Library {
    std::unique_ptr<void, CloseLibrary> lib{dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL)};
    AdpfApi api;
    Library() {
        if (!lib) return;
        auto bind = [this]<typename T>(T& dst, const char* symbol) {
            dst = reinterpret_cast<T>(dlsym(lib.get(), symbol));
        };
        bind(api.manager, "APerformanceHint_getManager");
        bind(api.preferredRate, "APerformanceHint_getPreferredUpdateRateNanos");
        bind(api.create, "APerformanceHint_createSession");
        bind(api.report, "APerformanceHint_reportActualWorkDuration");
        bind(api.close, "APerformanceHint_closeSession");
    }
};

class GuestHints {
    const AdpfApi& api;
    std::unique_ptr<AdpfApi::Session, decltype(AdpfApi::close)> session;
    Selection active{};
    Frame previous{};
    int64_t previousTime{};
public:
    int64_t reportAt{Idle};
    int64_t sampleAt{Idle};
    explicit GuestHints(const AdpfApi& functions) : api(functions), session(nullptr, api.close) {}

    void close() {
        session.reset();
        active = {};
        reportAt = Idle;
    }

    void reset() {
        close();
        previous = {};
        previousTime = 0;
    }

    void report() {
        // Never replay missed reports in a burst after a slow scan.
        if (!session || api.report(session.get(), ReportedNs)) close();
        else reportAt = nowNs() + ReportInterval;
    }

    void update(Controller& controller, Frame frame, int64_t sampled, bool limited) {
        double fps = 0;
        if (frame.window && frame.window == previous.window &&
                frame.frames >= previous.frames && sampled > previousTime)
            fps = (frame.frames - previous.frames) * 1e9 / (sampled - previousTime);
        previous = frame;
        previousTime = sampled;
        auto next = controller.select(fps, frame.refresh, limited, active);
        if (next == active) return;
        close();
        if (!next[0].id) return;
        auto* manager = api.get();
        if (!manager) return;
        std::array<int32_t, MaxHints> tids{next[0].id, next[1].id};
        session.reset(api.create(manager, tids.data(), tids[1] ? 2 : 1, TargetNs));
        if (session) {
            GUEST_LOG("Guest ADPF NDK tids=%d,%d", tids[0], tids[1]);
            active = next;
            reportAt = nowNs();
        }
    }
};

void check(int error) {
    if (error) throw std::system_error(error, std::generic_category());
}
} // namespace

const AdpfApi& AdpfApi::system() {
    static const Library library;
    return library.api;
}

AdpfApi::Manager* AdpfApi::get() const {
    return manager && preferredRate && create && report && close ? manager() : nullptr;
}

bool AdpfApi::available() const {
    auto* m = get();
    return m && preferredRate(m) >= 0;
}

GuestWorker::GuestWorker(int cpus, const AdpfApi& api) : cpus_(cpus), api_(api) {
    pthread_condattr_t attr;
    check(pthread_condattr_init(&attr));
    int err = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    if (!err) err = pthread_cond_init(&wake_, &attr);
    pthread_condattr_destroy(&attr);
    check(err);
    err = thread_.start(entry, this);
    if (err) {
        pthread_cond_destroy(&wake_);
        check(err);
    }
}

GuestWorker::~GuestWorker() {
    stop();
    thread_.join();
    pthread_cond_destroy(&wake_);
}

void* GuestWorker::entry(void* arg) noexcept {
#ifdef __ANDROID__
    pthread_setname_np(pthread_self(), "WinLiteGuest");
#endif
    setpriority(PRIO_PROCESS, 0, 10);
    try {
        static_cast<GuestWorker*>(arg)->run();
    } catch (const std::exception& e) {
        GUEST_LOG("Guest worker stopped: %s", e.what());
    } catch (...) {
        GUEST_LOG("Guest worker stopped");
    }
    return nullptr;
}

void GuestWorker::run() {
    Controller controller(cpus_);
    controller.cancelPlacement = &cancelPlacement_;
    GuestHints hints(api_);
    int64_t placeAt = Idle;
    uint64_t placementEpoch = 0, hintsEpoch = 0;
    std::unique_lock lock(mutex_);
    while (!quit_) {
        const auto now = nowNs();
        if (placementEpoch != placementEpoch_) {
            placementEpoch = placementEpoch_;
            controller.lastPlace = 0;
            placeAt = placement_ && !controller.disabled ? now + 2 * Second : Idle;
            if (placeAt != Idle && hints.sampleAt != Idle) placeAt = hints.sampleAt + Second;
        }
        // Generation changes catch stop/start pairs coalesced during a slow scan.
        if (hintsEpoch != hintsEpoch_) {
            hintsEpoch = hintsEpoch_;
            controller.resetHints();
            hints.sampleAt = display_ ? now : Idle;
            if (display_ && placeAt != Idle) {
                auto remaining = std::max<int64_t>(0, placeAt - now);
                placeAt = now + ((remaining + Second / 2) / Second) * Second;
            }
            lock.unlock();
            hints.reset();
            lock.lock();
            continue;
        }
        if (limited_ && hints.reportAt != Idle) {
            lock.unlock();
            hints.close();
            lock.lock();
            continue;
        }
        const auto scanAt = std::min(placeAt, hints.sampleAt);
        const auto due = std::min(scanAt, hints.reportAt);
        if (due == Idle) {
            check(pthread_cond_wait(&wake_, mutex_.native_handle()));
            continue;
        }
        if (due > now) {
            timespec until{static_cast<time_t>(due / Second), static_cast<long>(due % Second)};
            int err = pthread_cond_timedwait(&wake_, mutex_.native_handle(), &until);
            if (err != ETIMEDOUT) check(err);
            continue;
        }
        if (hints.reportAt < scanAt) {
            lock.unlock();
            hints.report();
            lock.lock();
            continue;
        }
        bool place = now >= placeAt, hint = now >= hints.sampleAt;
        if (place) cancelPlacement_.store(false);
        const auto display = display_;
        lock.unlock();
        const auto frame = hint ? readFrame(display) : std::nullopt;
        lock.lock();
        if (quit_ || hintsEpoch != hintsEpoch_ || placementEpoch != placementEpoch_) continue;
        lock.unlock();
        const auto sampled = nowNs();
        controller.scan(place, hint, sampled);
        if (hint) {
            hints.sampleAt = sampled + Second;
            if (placeAt != Idle) placeAt = hints.sampleAt + (place ? Second : 0);
        } else if (place) placeAt = nowNs() + 2 * Second;
        if (controller.disabled) placeAt = Idle;
        lock.lock();
        if (hint && !quit_ && hintsEpoch == hintsEpoch_) {
            bool limited = limited_ || !frame;
            lock.unlock();
            hints.update(controller, frame.value_or(Frame{}), sampled, limited);
            lock.lock();
        }
    }
}

void GuestWorker::placement(bool enabled) {
    std::lock_guard lock(mutex_);
    if (placement_ == enabled) return;
    placement_ = enabled;
    if (!enabled) cancelPlacement_.store(true);
    ++placementEpoch_;
    pthread_cond_signal(&wake_);
}

void GuestWorker::hints(int64_t display, bool limited) {
    std::lock_guard lock(mutex_);
    display_ = display;
    limited_ = limited;
    ++hintsEpoch_;
    pthread_cond_signal(&wake_);
}

void GuestWorker::power(bool limited) {
    std::lock_guard lock(mutex_);
    if (limited_ == limited) return;
    limited_ = limited;
    pthread_cond_signal(&wake_);
}

void GuestWorker::stop() {
    std::lock_guard lock(mutex_);
    quit_ = true;
    cancelPlacement_.store(true);
    pthread_cond_signal(&wake_);
}
} // namespace winlite::guest
