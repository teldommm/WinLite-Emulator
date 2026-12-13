#pragma once
#include "base/owned_descriptor.h"
#include <poll.h>
#include <algorithm>
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <span>
#include <unordered_map>
#include <vector>

namespace winlite::ipc {
using ludashi::x11::OwnedDescriptor;
using Bytes = std::vector<uint8_t>;
using Clock = std::chrono::steady_clock;
constexpr size_t MaxText = 1024 * 1024, MaxUrl = 8192, MaxClients = 16;
enum Command : uint32_t { OpenUrl = 1, WriteClipboard = 2, ReadClipboard = 3 };
struct Bridge {
    virtual bool dispatch(Command op, std::span<const uint8_t> data, Bytes& result) = 0;
    virtual ~Bridge() = default;
};

// One big-endian request per TCP connection. Only the event loop owns clients.
class WineServer {
    struct Client {
        OwnedDescriptor fd;
        Clock::time_point deadline;
        Bytes data;
        size_t used = 0;
        bool sending = false;
        Client(OwnedDescriptor socket, Clock::time_point end)
            : fd(std::move(socket)), deadline(end), data(4) {}
        uint32_t word(size_t pos) const {
            uint32_t x;
            memcpy(&x, data.data()+pos, sizeof x);
            return ntohl(x);
        }
    };
    OwnedDescriptor listener, wake, poller;
    std::atomic_bool stopping{false};
    std::unordered_map<uint64_t,Client> clients;
    uint64_t next = 2;
    const std::chrono::milliseconds timeout;

    bool watch(int fd, uint64_t key, bool writing = false) {
        epoll_event event{};
        event.events = writing ? EPOLLOUT : EPOLLIN;
        event.data.u64 = key;
        return epoll_ctl(poller.Get(), writing ? EPOLL_CTL_MOD : EPOLL_CTL_ADD, fd, &event) == 0;
    }
    void acceptClients() {
        for (size_t i=0; i<MaxClients; ++i) {
            OwnedDescriptor fd(accept4(listener.Get(),nullptr,nullptr,SOCK_NONBLOCK|SOCK_CLOEXEC));
            if (!fd) {
                if (errno == EMFILE || errno == ENFILE) {
                    pollfd stop{wake.Get(), POLLIN, 0};
                    poll(&stop,1,25);
                }
                return;
            }
            if (clients.size() >= MaxClients) continue;
            const auto key = next++;
            if (watch(fd.Get(),key)) clients.try_emplace(key,std::move(fd),Clock::now()+timeout);
        }
    }
    bool serve(Client& c, uint64_t key, Bridge& bridge) {
        // Bound each turn so a large transfer cannot starve the other clients.
        size_t budget = 65536;
        while (budget && !stopping.load()) {
            auto* p = c.data.data()+c.used;
            auto size = std::min(budget,c.data.size()-c.used);
            auto n = c.sending ? send(c.fd.Get(),p,size,MSG_NOSIGNAL) : recv(c.fd.Get(),p,size,0);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK;
            if (!n) return false;
            c.used += n;
            budget -= n;
            if (c.used < c.data.size()) continue;
            if (c.sending) return false;
            auto code = c.word(0);
            if (code < OpenUrl || code > ReadClipboard) return false;
            auto op = static_cast<Command>(code);
            size_t header = op == OpenUrl ? 8 : op == WriteClipboard ? 12 : 4;
            if (c.used < header) { c.data.resize(header); continue; }
            if (op == WriteClipboard && c.word(4) != 13) return false;
            size_t len = op == ReadClipboard ? 0 : c.word(header-4);
            if (op == OpenUrl ? (!len || len > MaxUrl) : (len > MaxText || len%2)) return false;
            if (c.used < header+len) { c.data.resize(header+len); continue; }
            Bytes reply;
            if (!bridge.dispatch(op,{c.data.data()+header,len},reply) || op != ReadClipboard)
                return false;
            if (reply.size() > MaxText-2 || reply.size()%2) return false;
            c.data.resize(10+reply.size());
            uint32_t meta[] = {htonl(13),htonl(static_cast<uint32_t>(reply.size()+2))};
            memcpy(c.data.data(),meta,8);
            if (!reply.empty()) memcpy(c.data.data()+8,reply.data(),reply.size());
            c.used = 0;
            c.sending = true;
            return watch(c.fd.Get(),key,true);
        }
        return true;
    }
public:
    explicit WineServer(std::chrono::milliseconds limit = std::chrono::seconds(5)) : timeout(limit) {}
    bool start(uint16_t port = 20000) {
        listener.Reset(socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0));
        wake.Reset(eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC));
        poller.Reset(epoll_create1(EPOLL_CLOEXEC));
        if (!listener || !wake || !poller) return false;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        int yes = 1;
        return !setsockopt(listener.Get(),SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes)
            && !bind(listener.Get(),reinterpret_cast<sockaddr*>(&addr),sizeof addr)
            && !listen(listener.Get(),MaxClients) && watch(listener.Get(),0) && watch(wake.Get(),1);
    }
    uint16_t port() const {
        sockaddr_in addr{};
        socklen_t len = sizeof addr;
        return getsockname(listener.Get(),reinterpret_cast<sockaddr*>(&addr),&len) ? 0 : ntohs(addr.sin_port);
    }
    void stop() {
        stopping.store(true);
        while (eventfd_write(wake.Get(),1)<0 && errno == EINTR) {}
    }
    bool run(Bridge& bridge) {
        epoll_event events[MaxClients+2];
        while (!stopping.load()) {
            int n = epoll_wait(poller.Get(),events,MaxClients+2,clients.empty() ? -1 : 100);
            if (n<0 && errno == EINTR) continue;
            if (n<0) return false;
            std::erase_if(clients, [now=Clock::now()](const auto& pair){return pair.second.deadline <= now;});
            for (int i=0; i<n && !stopping.load(); ++i) {
                const uint64_t key = events[i].data.u64;
                if (key == 0) { acceptClients(); continue; }
                auto it = clients.find(key);
                if (it != clients.end() && !serve(it->second,key,bridge)) clients.erase(it);
            }
        }
        return true;
    }
};
}
