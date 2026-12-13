#include "core/sysv_server.h"

#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <linux/memfd.h>
#include <limits>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/sharedmem.h>
#endif

namespace ludashi::x11 {
namespace {
constexpr uint64_t Wake = 0, Listen = 1;
constexpr uint8_t Allocate = 0, GetFd = 1, Delete = 2;
static_assert(std::endian::native == std::endian::little);

OwnedDescriptor AllocateMemory(uint32_t size) {
    if (!size || uint64_t(size) > uint64_t(std::numeric_limits<off_t>::max())) return {};
#ifdef __NR_memfd_create
    OwnedDescriptor fd(static_cast<int>(syscall(__NR_memfd_create, "sysvshm",
                                               MFD_CLOEXEC | MFD_ALLOW_SEALING)));
    if (fd) {
        int result;
        do result = ftruncate(fd.Get(), static_cast<off_t>(size)); while (result < 0 && errno == EINTR);
        if (!result) return fd;
    }
#endif
#ifdef __ANDROID__
    // Let Android select the available shared memory backend (including ashmem).
    OwnedDescriptor region(ASharedMemory_create("sysvshm", size));
    if (region && fcntl(region.Get(), F_SETFD, FD_CLOEXEC) != -1) return region;
#endif
    return {};
}
}

SysvServer::SysvServer(std::string name) : path(std::move(name)) {}

SysvServer::~SysvServer() {
    if (thread.joinable()) {
        stopping.store(true);
        while (eventfd_write(wake.Get(), 1) < 0 && errno == EINTR) {}
        thread.join();
    }
    listener.Reset();
    // Never unlink a replacement socket owned by a newer session.
    struct stat st{};
    if (bound && lstat(path.c_str(), &st) == 0 && st.st_dev == device && st.st_ino == inode)
        unlink(path.c_str());
}

bool SysvServer::Watch(int op, int fd, uint64_t key, uint32_t events) {
    epoll_event event{};
    event.events = events;
    event.data.u64 = key;
    return epoll_ctl(poller.Get(), op, fd, &event) == 0;
}

int SysvServer::Start() {
    if (listener) return EALREADY;
    sockaddr_un addr{};
    if (path.empty() || path.find('\0') != std::string::npos) return EINVAL;
    if (path.size() >= sizeof(addr.sun_path)) return ENAMETOOLONG;
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path.c_str(), path.size()+1);
    listener.Reset(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!listener) return errno;
    wake.Reset(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
    if (!wake) return errno;
    poller.Reset(epoll_create1(EPOLL_CLOEXEC));
    if (!poller) return errno;
    // UnixSocketConfig prepares the directory before the environment starts.
    if (bind(listener.Get(), reinterpret_cast<sockaddr*>(&addr),
             offsetof(sockaddr_un, sun_path)+path.size()+1)) return errno;
    struct stat st{};
    if (lstat(path.c_str(), &st)) return errno;
    device = st.st_dev;
    inode = st.st_ino;
    bound = true;
    if (listen(listener.Get(), 128) ||
        !Watch(EPOLL_CTL_ADD, wake.Get(), Wake, EPOLLIN) ||
        !Watch(EPOLL_CTL_ADD, listener.Get(), Listen, EPOLLIN)) return errno;
    return thread.start([](void* arg) -> void* {
        pthread_setname_np(pthread_self(), "WinLite-shm");
        static_cast<SysvServer*>(arg)->Loop();
        return nullptr;
    }, this);
}

void SysvServer::Accept() {
    for (int i = 0; i < 32; ++i) {
        OwnedDescriptor fd(accept4(listener.Get(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK));
        if (!fd) {
            if (errno == EMFILE || errno == ENFILE) {
                // A full descriptor table leaves the listener readable. Avoid a
                // busy loop, but keep the stop event immediately actionable.
                pollfd stop{wake.Get(), POLLIN, 0};
                poll(&stop, 1, 25);
            }
            return;
        }
        ucred peer{};
        socklen_t len = sizeof peer;
        if (getsockopt(fd.Get(), SOL_SOCKET, SO_PEERCRED, &peer, &len) || peer.uid != getuid()) continue;
        // A stale event in the same epoll batch must not target a recycled fd.
        auto key = nextClient++;
        if (!Watch(EPOLL_CTL_ADD, fd.Get(), key, EPOLLIN)) continue;
        try {
            clients.try_emplace(key, std::move(fd));
        } catch (const std::bad_alloc&) {
            return;
        }
    }
}

uint32_t SysvServer::Create(uint32_t size) {
    auto fd = AllocateMemory(size);
    if (!fd) return 0;
    try {
        do lastId = lastId == INT32_MAX ? 1 : lastId+1; while (segments.contains(lastId));
        segments.emplace(lastId, std::make_shared<OwnedDescriptor>(std::move(fd)));
        return lastId;
    } catch (const std::bad_alloc&) {
        return 0;
    }
}

bool SysvServer::Prepare(Client& c) {
    uint32_t argument;
    memcpy(&argument, c.request.data()+1, sizeof argument);
    c.used = c.offset = 0;
    switch (c.request[0]) {
        case Allocate:
            c.reply = Create(argument);
            c.length = 4;
            break;
        case GetFd:
            c.reply = 0;
            c.length = 1;
            if (auto it = segments.find(argument); it != segments.end()) c.transfer = it->second;
            break;
        case Delete:
            segments.erase(argument);
            break;
        default:
            return false;
    }
    return true;
}

bool SysvServer::Flush(Client& c) {
    while (c.offset < c.length) {
        iovec payload{reinterpret_cast<uint8_t*>(&c.reply)+c.offset, c.length-c.offset};
        msghdr message{};
        message.msg_iov = &payload;
        message.msg_iovlen = 1;
        alignas(cmsghdr) uint8_t control[CMSG_SPACE(sizeof(int))]{};
        if (c.transfer) {
            message.msg_control = control;
            message.msg_controllen = sizeof control;
            auto* header = CMSG_FIRSTHDR(&message);
            header->cmsg_level = SOL_SOCKET;
            header->cmsg_type = SCM_RIGHTS;
            header->cmsg_len = CMSG_LEN(sizeof(int));
            int fd = c.transfer->Get();
            memcpy(CMSG_DATA(header), &fd, sizeof fd);
        }
        auto n = sendmsg(c.socket.Get(), &message, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
        if (n <= 0) return false;
        c.transfer.reset();
        c.offset += size_t(n);
    }
    c.length = c.offset = 0;
    return true;
}

bool SysvServer::Serve(Client& c) {
    // At most one outstanding reply. Level-triggered polling resumes the rest.
    for (int i = 0; i < 32; ++i) {
        if (c.length) {
            if (!Flush(c)) return false;
            if (c.length) return true;
        }
        ssize_t n = recv(c.socket.Get(), c.request.data()+c.used, c.request.size()-c.used, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
        if (n <= 0) return false;
        c.used += size_t(n);
        if (c.used == c.request.size() && !Prepare(c)) return false;
    }
    return !c.length || Flush(c);
}

void SysvServer::Loop() {
    epoll_event events[64];
    while (!stopping.load()) {
        int count = epoll_wait(poller.Get(), events, 64, -1);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return;
        for (int i = 0; i < count; ++i) {
            uint64_t key = events[i].data.u64;
            if (key == Wake || stopping.load()) return;
            if (key == Listen) { Accept(); continue; }
            auto it = clients.find(key);
            if (it == clients.end()) continue;
            auto& c = it->second;
            bool pending = c.length != 0;
            bool ok = Serve(c);
            if (ok && pending != (c.length != 0))
                ok = Watch(EPOLL_CTL_MOD, c.socket.Get(), key, c.length ? EPOLLOUT : EPOLLIN);
            if (!ok) {
                if (c.length == 4 && c.reply) segments.erase(c.reply);
                clients.erase(it);
            }
        }
    }
}
}
