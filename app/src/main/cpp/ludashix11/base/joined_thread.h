#pragma once
#include <cerrno>
#include <pthread.h>
#include <exception>

namespace winlite {
// Owners must signal their own wait primitive before join, while state is alive.
class JoinedThread {
    pthread_t id{};
    bool active = false;
public:
    JoinedThread() = default;
    JoinedThread(const JoinedThread&) = delete;
    JoinedThread& operator=(const JoinedThread&) = delete;
    ~JoinedThread() { join(); }
    int start(void* (*entry)(void*), void* arg) noexcept {
        if (active) return EBUSY;
        int error = pthread_create(&id,nullptr,entry,arg);
        active = error == 0;
        return error;
    }
    bool joinable() const noexcept { return active; }
    void join() noexcept {
        if (!active) return;
        if (pthread_join(id,nullptr)) std::terminate();
        active = false;
    }
};
}
