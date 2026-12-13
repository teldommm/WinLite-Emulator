#pragma once
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace winlite {
// Separate tags also distinguish IDs created in different shared libraries.
enum class Resource : uint8_t {
    Display = 1, SysV, Guest, Input, Mouse, Wine, Midi, Registry, Slots, Writer, Touch
};

// One table per resource. Java still serializes operations on mutable objects.
// A lookup pins the resource until the call returns, even across a blocking poll.
// Taking a handle invalidates it before shutdown, callbacks or joins can run.
template<class T, Resource Tag>
class NativeHandles {
    using Id = std::int64_t;
    std::mutex mutex;
    std::unordered_map<Id, std::shared_ptr<T>> live;
    Id next = static_cast<Id>(Tag);
public:
    Id add(std::shared_ptr<T> value) {
        if (!value) return 0;
        std::lock_guard lock(mutex);
        if (next > std::numeric_limits<Id>::max() - 256)
            throw std::overflow_error("Native handle space exhausted");
        const Id id = next;
        // Keep the caller's reference until after unlock, including allocation failure.
        live.emplace(id, value);
        next += 256;
        return id;
    }

    template<class... Args>
    Id create(Args&&... args) {
        return add(std::make_shared<T>(std::forward<Args>(args)...));
    }

    std::shared_ptr<T> get(Id id) {
        if (!id) return {};
        std::lock_guard lock(mutex);
        auto it = live.find(id);
        return it == live.end() ? nullptr : it->second;
    }

    std::shared_ptr<T> take(Id id) {
        std::lock_guard lock(mutex);
        auto it = live.find(id);
        if (it == live.end()) return {};
        auto owner = std::move(it->second);
        live.erase(it);
        return owner;
    }
};
}
