#pragma once
#include "base/owned_descriptor.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace winlite::input {
// fakeinput.cpp sends one little-endian record per abstract stream connection.
// Only the input consumer accesses the listener and clients after setup.
class RumbleServer {
    using Fd = ludashi::x11::OwnedDescriptor;
    using Clock = std::chrono::steady_clock;
    struct Client {
        Fd socket;
        Clock::time_point deadline;
        std::array<uint16_t,4> values{};
        size_t used{};
    };
    Fd listener;
    std::array<Client,16> clients{};
    unsigned active{};

    static bool watch(int poller,int fd) {
        epoll_event event{};
        event.events=EPOLLIN;
        event.data.fd=fd;
        return epoll_ctl(poller,EPOLL_CTL_ADD,fd,&event)==0;
    }
    void drop(Client& c) {
        c.socket.Reset();
        --active;
    }
    void acceptOne(int poller) {
        Fd next(accept4(listener.Get(),nullptr,nullptr,SOCK_NONBLOCK|SOCK_CLOEXEC));
        if (!next || active==clients.size()) return;
        ucred peer{};
        socklen_t len=sizeof(peer);
        if (getsockopt(next.Get(),SOL_SOCKET,SO_PEERCRED,&peer,&len) || peer.uid!=getuid()) return;
        for (auto& c:clients) {
            if (c.socket) continue;
            if (!watch(poller,next.Get())) return;
            c.socket=std::move(next);
            c.used=0;
            c.deadline=Clock::now()+std::chrono::milliseconds(500);
            ++active;
            return;
        }
    }
public:
    bool start(int poller) {
        if (listener) return true;
        Fd fd(socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0));
        if (!fd) return false;
        constexpr char name[]="winlator_vibration";
        sockaddr_un addr{};
        addr.sun_family=AF_UNIX;
        memcpy(addr.sun_path+1,name,sizeof(name)-1);
        if (bind(fd.Get(),reinterpret_cast<sockaddr*>(&addr),offsetof(sockaddr_un,sun_path)+sizeof(name))
                || listen(fd.Get(),32) || !watch(poller,fd.Get())) return false;
        listener=std::move(fd);
        return true;
    }

    int timeout(int current) {
        if (!active) return current;
        auto now=Clock::now();
        for (auto& c:clients) {
            if (!c.socket) continue;
            if (now>=c.deadline) { drop(c); continue; }
            int ms=int(std::chrono::ceil<std::chrono::milliseconds>(c.deadline-now).count());
            if (current<0 || ms<current) current=ms;
        }
        return current;
    }

    bool receive(int poller,int fd,uint8_t* result) {
        if (fd==listener.Get()) {
            acceptOne(poller);
            return false;
        }
        for (auto& c:clients) {
            if (c.socket.Get()!=fd) continue;
            if (Clock::now()>=c.deadline) { drop(c); return false; }
            auto* data=reinterpret_cast<unsigned char*>(c.values.data());
            auto n=recv(fd,data+c.used,8-c.used,0);
            if (n<0 && (errno==EAGAIN || errno==EINTR)) return false;
            if (n<=0) { drop(c); return false; }
            c.used+=size_t(n);
            if (c.used<8) return false;
            drop(c);
            if (c.values[3]>=4) return false;
            memcpy(result,data,8);
            return true;
        }
        return false;
    }
};
}
