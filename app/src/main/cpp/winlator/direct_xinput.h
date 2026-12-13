#pragma once
#include "../native_handles.h"
#include "base/owned_descriptor.h"
#include <array>
#include <cstdint>
#include <string>

namespace winlite::pad {
using Axes=std::array<int32_t,8>;
void publish(uint32_t* map,bool connected,uint32_t buttons,const Axes& axes) noexcept;

class Session {
    struct Slot {
        int directory{-1};
        const char* name{};
        uint32_t* map{};
        void create(int dir,unsigned index);
        ~Slot();
    };
    ludashi::x11::OwnedDescriptor directory;
    std::array<Slot,4> slots{};
public:
    explicit Session(const std::string& path);
    uint32_t* at(unsigned slot) const noexcept {
        return slot<slots.size() ? slots[slot].map : nullptr;
    }
};
inline NativeHandles<Session, Resource::Slots> sessions;
}
