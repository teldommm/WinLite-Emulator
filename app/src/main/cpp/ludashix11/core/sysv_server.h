#pragma once

#include "base/owned_descriptor.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include "base/joined_thread.h"
#include <string>
#include <sys/types.h>
#include <unordered_map>

namespace ludashi::x11 {

// Single owner of the Wine SysV namespace. Clients share IDs, not socket lifetimes.
class SysvServer final {
public:
    explicit SysvServer(std::string path);
    ~SysvServer();
    SysvServer(const SysvServer&) = delete;
    SysvServer& operator=(const SysvServer&) = delete;
    int Start(); // zero or errno, one start per instance

private:
    struct Client {
        explicit Client(OwnedDescriptor&& fd) : socket(std::move(fd)) {}
        OwnedDescriptor socket;
        std::array<uint8_t, 5> request{};
        size_t used = 0;
        uint32_t reply = 0;
        size_t offset = 0, length = 0;
        // Retain the requested descriptor across EAGAIN and concurrent DELETE.
        std::shared_ptr<OwnedDescriptor> transfer;
    };
    bool Watch(int op, int fd, uint64_t key, uint32_t events);
    void Accept();
    void Loop();
    bool Serve(Client& client);
    bool Prepare(Client& client);
    bool Flush(Client& client);
    uint32_t Create(uint32_t size);
    const std::string path;
    OwnedDescriptor listener, wake, poller;
    dev_t device{};
    ino_t inode{};
    bool bound = false;
    winlite::JoinedThread thread;
    std::atomic_bool stopping{false};
    uint64_t nextClient = 2;
    uint32_t lastId = 0;
    std::unordered_map<uint64_t, Client> clients;
    std::unordered_map<uint32_t, std::shared_ptr<OwnedDescriptor>> segments;
};
}
