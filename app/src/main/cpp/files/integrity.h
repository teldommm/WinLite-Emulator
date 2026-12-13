#pragma once
#include "file_access.h"
#include <cstdlib>

#include "sha_bridge.h"

namespace winlite::files {
class Sha256 {
    std::unique_ptr<void,decltype(&std::free)> state{wl_hash_new(),std::free};
public:
    Sha256() { check(bool(state),"Cannot allocate SHA-256 state"); }
    void update(string_view chunk) { wl_hash_update(state.get(),chunk.data(),chunk.size()); }
    string finish() {
        string digest(32,0);
        wl_hash_finish(state.get(),digest.data());
        return digest;
    }
    string hex() {
        constexpr char digits[]="0123456789abcdef";
        string result;
        for (unsigned char c:finish()) {
            result+=digits[c>>4];
            result+=digits[c&15];
        }
        return result;
    }
};
inline string fileHash(int dir,const char* name) {
    struct stat st{};
    auto fd=regular(dir,name,st);
    Sha256 hash;
    std::vector<char> data(Block);
    while (auto n=readBlock(fd.Get(),data.data(),data.size())) hash.update({data.data(),n});
    verify(fd.Get(),st);
    return hash.hex();
}
}
