#pragma once
#include "native_io.h"
#include <array>

namespace winlite::files::pe {
using Bytes = std::vector<uint8_t>;
struct Invalid {};
struct Unreadable : Invalid {};
struct MissingResources : Invalid {};
inline void require(bool ok) { if (!ok) throw Invalid{}; }
inline uint16_t u16(std::span<const uint8_t> b, size_t i) {
    require(i <= b.size() && b.size()-i >= 2);
    return b[i] | (b[i+1]<<8);
}
inline uint32_t u32(std::span<const uint8_t> b, size_t i) {
    return u16(b,i) | (uint32_t(u16(b,i+2))<<16);
}

struct Resource { uint32_t id, language, rva, size; };
struct Entry { uint32_t id, offset; };
struct Image {
    Fd fd;
    uint64_t length;
    Bytes sections;
    uint64_t base;
    uint32_t limit;
    size_t entriesLeft=32768, bytesLeft=32*1024*1024;
    template<size_t N> std::array<uint8_t,N> fixed(uint64_t at) {
        std::array<uint8_t,N> data;
        readInto(at,data);
        return data;
    }
    Bytes read(uint64_t at, size_t n) {
        require(n<=bytesLeft);
        Bytes data(n);
        readInto(at,data);
        return data;
    }
    void readInto(uint64_t at, std::span<uint8_t> data) {
        const auto n=data.size();
        require(at<=length && n<=length-at && n<=bytesLeft);
        bytesLeft-=n;
        size_t pos=0;
        while (pos<n) {
            auto r=pread(fd.Get(),data.data()+pos,n-pos,at+pos);
            if (r<0 && errno==EINTR) continue;
            require(r>0);
            pos+=r;
        }
    }
    uint64_t map(uint32_t rva, uint32_t n) const {
        require(uint64_t(rva)+n <= (uint64_t{1}<<32));
        for (size_t i=0;i<sections.size();i+=40) {
            uint32_t start=u32(sections,i+12), size=u32(sections,i+16);
            if (rva>=start && uint64_t(rva-start)+n<=size)
                return uint64_t(u32(sections,i+20))+(rva-start);
        }
        throw Invalid{};
    }
    explicit Image(const string& filename, size_t budget=32*1024*1024):fd(open(filename.c_str(),O_RDONLY|O_CLOEXEC|O_NONBLOCK)), bytesLeft(budget) {
        struct stat st{};
        if (!fd || fstat(fd.Get(),&st) || !S_ISREG(st.st_mode)) throw Unreadable{};
        length=st.st_size;
        auto dos=fixed<64>(0);
        require(u16(dos,0)==0x5a4d);
        uint64_t pe=u32(dos,60);
        auto header=fixed<24>(pe);
        auto count=u16(header,6), size=u16(header,20);
        require(u32(header,0)==0x4550 && count && count<=96);
        auto opt=read(pe+24,size);
        auto magic=u16(opt,0);
        require(magic==0x10b || magic==0x20b);
        size_t dd=magic==0x10b ? 96 : 112;
        if (u32(opt,dd-4)<3) throw MissingResources{};
        sections=read(pe+24+size,count*40);
        limit=u32(opt,dd+20);
        if (!limit || !u32(opt,dd+16)) throw MissingResources{};
        require(limit>=16);
        base=map(u32(opt,dd+16),limit);
    }
    auto meta(uint64_t offset) {
        require(offset+16<=limit);
        return fixed<16>(base+offset);
    }
    std::vector<Entry> directory(uint32_t ref) {
        require(ref&0x80000000u);
        uint64_t off=ref&0x7fffffffu;
        auto header=meta(off);
        size_t count=u16(header,12)+u16(header,14);
        require(count<=entriesLeft);
        entriesLeft-=count;
        require(off+16+count*8<=limit);
        auto data=read(base+off+16,count*8);
        std::vector<Entry> result;
        result.reserve(count);
        for (size_t i=0;i<data.size();i+=8) result.push_back({u32(data,i),u32(data,i+4)});
        return result;
    }
    Bytes load(Resource r) {
        require(r.size>0 && r.size<=4194304);
        return read(map(r.rva,r.size),r.size);
    }
    template<class Select, class Visit>
    void resources(Select select, Visit visit) {
        for (auto type:directory(0x80000000u)) {
            if (!select(type.id)) continue;
            for (auto item:directory(type.offset)) {
                for (auto lang:directory(item.offset)) {
                    if (lang.offset&0x80000000u) continue;
                    auto d=meta(lang.offset);
                    visit(type.id,Resource{item.id,lang.id,u32(d,0),u32(d,4)});
                }
            }
        }
    }
};
}
