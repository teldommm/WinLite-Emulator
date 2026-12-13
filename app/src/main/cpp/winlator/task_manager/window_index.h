#pragma once
#include "process_batch.h"
#include <array>
#include <map>
#include <memory>
#include <string>

namespace winlite::tasks {
using Key = std::array<int64_t,4>;
struct Plane {
    int64_t id{}, revision{};
    size_t width{}, height{}, stride{};
    std::shared_ptr<const std::vector<uint8_t>> pixels;
    bool valid() const {
        return pixels && width && height && width <= 1024 && height <= 1024 &&
               stride >= width * 4 && pixels->size() / stride >= height;
    }
};
struct Icon {
    Plane color, mask;
    Key key() const {
        return {color.id,color.revision,mask.id,mask.revision};
    }
    std::vector<uint8_t> rgba() const {
        const uint32_t w = color.width, h = color.height;
        std::vector<uint8_t> bytes(8 + w*h*4);
        memcpy(bytes.data(), &w, 4);
        memcpy(bytes.data()+4, &h, 4);
        auto* out = bytes.data()+8;
        for (size_t y=0; y<h; ++y) {
            for (size_t x=0; x<w; ++x) {
                auto* p = color.pixels->data() + y*color.stride + x*4;
                *out++ = p[2];
                *out++ = p[1];
                *out++ = p[0];
                *out++ = !mask.pixels || (*mask.pixels)[y*mask.stride+x*4] ? 255 : 0;
            }
        }
        return bytes;
    }
};
inline std::string normalize(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    if (s.ends_with(".exe")) s.resize(s.size()-4);
    return s;
}
struct Window {
    uint32_t xid;
    std::string classes;
    Icon icon;
};
class WindowIndex {
    std::map<std::string,const Window*> exact, matches;
public:
    // The vector and its immutable pixel references live through this lookup.
    explicit WindowIndex(std::vector<Window>& windows) {
        for (auto& w : windows) {
            for (size_t start=0; start<w.classes.size();) {
                auto end = w.classes.find('\0',start);
                auto name = normalize(w.classes.substr(start,end-start));
                if (!name.empty()) {
                    auto& slot = exact[name];
                    if (!slot || w.xid < slot->xid) slot = &w;
                }
                if (end == std::string::npos) break;
                start = end+1;
            }
        }
    }
    const Window* find(std::string raw) {
        auto name = normalize(std::move(raw));
        if (name.empty()) return nullptr;
        if (auto i=exact.find(name); i!=exact.end()) return i->second;
        auto [it, fresh] = matches.emplace(name,nullptr);
        if (fresh) {
            auto& best = it->second;
            for (auto& [part,w] : exact)
                if ((!best || w->xid < best->xid) && part.find(name)!=std::string::npos) best = w;
        }
        return it->second;
    }
};
}
