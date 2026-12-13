#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace winlite::files::cloud {
// Steam Cloud specifies SHA-1 for comparing save contents.
class SteamSha1 {
    std::array<uint32_t,5> state{0x67452301,0xefcdab89,0x98badcfe,0x10325476,0xc3d2e1f0};
    std::array<unsigned char,64> tail{};
    uint64_t length=0;

    void compress(const unsigned char* block) {
        uint32_t w[80]{};
        for (int i=0;i<64;++i) w[i/4]=(w[i/4]<<8)|block[i];
        for (int i=16;i<80;++i) w[i]=std::rotl(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);
        auto [a,b,c,d,e]=state;
        for (int i=0;i<80;++i) {
            uint32_t mix;
            if (i<20) mix=((b&c)|(~b&d))+0x5a827999u;
            else if (i<40) mix=(b^c^d)+0x6ed9eba1u;
            else if (i<60) mix=((b&c)|(b&d)|(c&d))+0x8f1bbcdcu;
            else mix=(b^c^d)+0xca62c1d6u;
            auto next=std::rotl(a,5)+mix+e+w[i];
            e=d; d=c; c=std::rotl(b,30); b=a; a=next;
        }
        state[0]+=a; state[1]+=b; state[2]+=c; state[3]+=d; state[4]+=e;
    }
public:
    void update(std::string_view input) {
        size_t used=length%64;
        length+=input.size();
        if (used) {
            auto take=std::min(input.size(),64-used);
            std::memcpy(tail.data()+used,input.data(),take);
            input.remove_prefix(take);
            if (used+take<64) return;
            compress(tail.data());
        }
        while (input.size()>=64) {
            compress(reinterpret_cast<const unsigned char*>(input.data()));
            input.remove_prefix(64);
        }
        if (!input.empty()) std::memcpy(tail.data(),input.data(),input.size());
    }

    std::string finish() {
        size_t pos=length%64;
        tail[pos++]=0x80;
        std::fill(tail.begin()+pos,tail.end(),0);
        if (pos>56) {
            compress(tail.data());
            tail.fill(0);
        }
        for (int i=0;i<8;++i) tail[63-i]=uint8_t((length*8)>>(8*i));
        compress(tail.data());
        std::string hex;
        for (auto v:state)
            for (int shift=28;shift>=0;shift-=4) hex+="0123456789abcdef"[(v>>shift)&15];
        return hex;
    }
};
}
