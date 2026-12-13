#pragma once
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include "task_manager/process_batch.h"
#include "input/processing.h"
#include "input/rumble_server.h"
#include "base/owned_descriptor.h"

namespace winlite::input {
static_assert(std::endian::native == std::endian::little);
using Packet = std::array<uint8_t, 64>;
template<class T> T get(const Packet& p, int offset) {
    T value;
    memcpy(&value, p.data() + offset, sizeof value);
    return value;
}
template<class T> void put(Packet& p, int offset, T value) {
    memcpy(p.data() + offset, &value, sizeof value);
}

constexpr int Move = 1, Mouse = 7, Down = 2 | 8 | 32;
inline Packet mousePacket(int flags, int x, int y, int wheel) {
    Packet p{Mouse, 10};
    put(p, 5, flags);
    put<int16_t>(p, 9, x);
    put<int16_t>(p, 11, y);
    put<int16_t>(p, 13, wheel);
    p[15] = flags & Move;
    return p;
}

void cursor(int64_t display, int x, int y);

// One consumer, multiple producers. Only the consumer resolves the display ID.
class Runtime {
    std::mutex lock;
    tasks::Batch processes;
    RumbleServer rumble;
    ludashi::x11::OwnedDescriptor socketFd, wakeFd, pollFd;
    sockaddr_in guest{};
    int64_t display = 0;
    bool ready = false, stopped = false, enabled = true;
    int held = 0;
    float fractionX = 0, fractionY = 0;
    std::array<Packet, 512> queue{};
    size_t head = 0, size = 0;

    void signal() {
        if (wakeFd.Get() >= 0) while (eventfd_write(wakeFd.Get(), 1) < 0 && errno == EINTR) {}
    }
    Packet& at(size_t n) { return queue[(head + n) % queue.size()]; }
    bool flush(size_t limit) {
        while (ready && size && limit--) {
            auto& p = at(0);
            ssize_t n;
            do {
                n = sendto(socketFd.Get(), p.data(), p.size(), 0,
                           reinterpret_cast<sockaddr*>(&guest), sizeof guest);
            } while (n < 0 && errno == EINTR);
            if (n < 0 && (errno == EAGAIN || errno == ENOBUFS)) return false;
            if (p[0] == 4) processes.sent(n > 0);
            if (n > 0 && p[0] == Mouse) {
                int flags = get<int>(p, 5);
                held = (held | (flags & Down)) & ~((flags >> 1) & Down);
            }
            head = (head + 1) % queue.size();
            --size;
        }
        return true;
    }

    void append(const Packet& packet) {
        at(size++) = packet;
        if (ready && size == 1) signal();
    }

    void resetMouse() {
        fractionX = fractionY = 0;
        size_t keep = 0;
        for (size_t i = 0; i < size; ++i)
            if (at(i)[0] != Mouse) { at(keep) = at(i); ++keep; }
        size = keep;
        if (held) append(mousePacket(held << 1, 0, 0, 0));
    }

public:
    bool start(int64_t id, int localPort = 7947, int guestPort = 7946) {
        std::lock_guard guard(lock);
        if (stopped || socketFd) return false;
        display = id;
        socketFd.Reset(socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
        wakeFd.Reset(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
        pollFd.Reset(epoll_create1(EPOLL_CLOEXEC));
        if (!socketFd || !wakeFd || !pollFd) return false;
        guest.sin_family = AF_INET;
        guest.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        guest.sin_port = htons(localPort);
        if (bind(socketFd.Get(), reinterpret_cast<sockaddr*>(&guest), sizeof guest)) return false;
        guest.sin_port = htons(guestPort);
        for (int fd : {socketFd.Get(), wakeFd.Get()}) {
            epoll_event event{};
            event.events = EPOLLIN;
            event.data.fd = fd;
            if (epoll_ctl(pollFd.Get(), EPOLL_CTL_ADD, fd, &event)) return false;
        }
        return true;
    }

    // Called after the UDP transport starts, before the consumer is published.
    bool startRumble() { return rumble.start(pollFd.Get()); }

    bool command(const Packet& p) {
        std::lock_guard guard(lock);
        if (stopped || size >= queue.size() - 16 || p[0] == Mouse) return false;
        if (p[0] == 4 && !processes.queue()) return false;
        append(p);
        return true;
    }

    auto takeProcesses() {
        std::lock_guard guard(lock);
        return processes.take();
    }

    void cancelProcesses() {
        std::lock_guard guard(lock);
        processes.cancel();
        size_t keep = 0;
        for (size_t i = 0; i < size; ++i)
            if (at(i)[0] != 4) { at(keep) = at(i); ++keep; }
        size = keep;
    }

    void mouse(int flags, float dx, float dy, int wheel) {
        std::lock_guard guard(lock);
        if (!ready || !enabled || stopped || !std::isfinite(dx) || !std::isfinite(dy)) return;
        dx = std::clamp(dx, -32768.f, 32767.f);
        dy = std::clamp(dy, -32768.f, 32767.f);
        bool move = flags == Move && !wheel;
        int x = move ? step(dx, fractionX) : int(dx);
        int y = move ? step(dy, fractionY) : int(dy);
        if (move) {
            if (!x && !y) return;
            if (size) {
                auto& last = at(size - 1);
                if (last[0] == Mouse && get<int>(last, 5) == Move && !get<int16_t>(last, 13)) {
                    int sx = get<int16_t>(last, 9) + x, sy = get<int16_t>(last, 11) + y;
                    if (sx >= -32768 && sx <= 32767 && sy >= -32768 && sy <= 32767) {
                        put<int16_t>(last, 9, sx);
                        put<int16_t>(last, 11, sy);
                        return;
                    }
                }
            }
            if (size >= queue.size() - 16) return;
        }
        if (size == queue.size()) flush(16);
        // If even the reserved edge slots fill, release held buttons instead of sticking.
        if (size == queue.size()) { resetMouse(); return; }
        append(mousePacket(flags, x, y, std::clamp(wheel, -32768, 32767)));
    }

    void enable(bool value) {
        std::lock_guard guard(lock);
        enabled = value;
        if (!value) resetMouse();
    }
    void stop() {
        std::lock_guard guard(lock);
        if (stopped) return;
        size = 0;
        resetMouse();
        flush(1);
        stopped = true;
        signal();
    }

    int poll(Packet& p) {
        for (;;) {
            int timeout;
            {
                std::lock_guard guard(lock);
                if (stopped) return 0;
                // Poll feedback between batches. Back off only when the socket
                // could not take a packet, never just because the budget ran out.
                bool writable = flush(64);
                timeout = ready && size ? (writable ? 0 : 1) : -1;
            }
            // Consume one ready descriptor per turn. epoll rotates the ready list,
            // so returning a feedback event cannot starve the next ready source.
            epoll_event event{};
            int count = epoll_wait(pollFd.Get(), &event, 1, rumble.timeout(timeout));
            if (count < 0 && errno != EINTR) return 0;
            if (count <= 0) continue;
            if (event.data.fd == wakeFd.Get()) {
                eventfd_t value;
                while (eventfd_read(wakeFd.Get(), &value) < 0 && errno == EINTR) {}
                continue;
            }
            if (event.data.fd != socketFd.Get()) {
                if (rumble.receive(pollFd.Get(), event.data.fd, p.data())) return 8;
                continue;
            }
            // Yield to outgoing input even during a flood of feedback.
            for (int j = 0; j < 32; ++j) {
                sockaddr_in src{};
                socklen_t len = sizeof src;
                auto n = recvfrom(socketFd.Get(), p.data(), p.size(), MSG_TRUNC,
                                  reinterpret_cast<sockaddr*>(&src), &len);
                if (n < 0) break;
                if (!n || n > 64 || src.sin_addr.s_addr != guest.sin_addr.s_addr) continue;
                if (p[0] == 14 && n == 12 && get<uint32_t>(p, 1) == 0x31525857 && p[5] < 4)
                    return 12;
                if (src.sin_port != guest.sin_port) continue;
                if (p[0] == 1) {
                    std::lock_guard guard(lock);
                    ready = true;
                } else if (p[0] == 13 && n >= 5) {
                    cursor(display, get<int16_t>(p, 1), get<int16_t>(p, 3));
                } else if (p[0] == 5) {
                    std::lock_guard guard(lock);
                    if (processes.push(p.data(), size_t(n))) return 1;
                }
            }
        }
    }
};
}
