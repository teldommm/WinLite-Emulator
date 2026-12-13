#pragma once
#include "base/owned_descriptor.h"
#include "synth.h"
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <poll.h>
#include <unistd.h>
#include <cerrno>

namespace winlite::midi {
class Server {
    using Fd=ludashi::x11::OwnedDescriptor;
    Fd udp{socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0)};
    Fd wake{eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC)};
public:
    explicit Server(uint16_t port=7942) {
        sockaddr_in addr{};
        addr.sin_family=AF_INET;
        addr.sin_port=htons(port);
        addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        if (!udp || !wake || bind(udp.Get(),reinterpret_cast<sockaddr*>(&addr),sizeof addr))
            throw std::runtime_error("Cannot bind MIDI loopback socket");
    }
    void stop() {
        uint64_t value=1;
        while (write(wake.Get(),&value,sizeof value)<0 && errno==EINTR) {}
    }
    template<class Output> void run(Synth& synth,Output& out) {
        pollfd fds[]={{wake.Get(),POLLIN,0},{udp.Get(),POLLIN,0}};
        uint8_t packet[65536];
        for (;;) {
            int rc=poll(fds,2,synth.active()?0:-1);
            if (rc<0 && errno==EINTR) continue;
            if (rc<0 || (fds[1].revents&(POLLERR|POLLNVAL|POLLHUP)))
                throw std::runtime_error("MIDI poll failed");
            if (fds[0].revents) return;
            if (fds[1].revents&POLLIN) {
                for (int i=0;i<64;i++) {
                    auto n=recv(udp.Get(),packet,sizeof packet,0);
                    if (n<0) {
                        if (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR) break;
                        throw std::runtime_error("MIDI receive failed");
                    }
                    synth.receive({packet,size_t(n)});
                }
            }
            if (synth.active()) out.play(synth);
            else out.close();
        }
    }
};
}
