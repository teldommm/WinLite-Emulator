#pragma once
#include <cstdint>
#include <span>
#include <cstring>
#include <string_view>
#include <stdexcept>
#include <unordered_map>

namespace winlite::midi {
using Bytes=std::span<const uint8_t>;
inline void ensure(bool ok) {
    if (!ok) throw std::runtime_error("Invalid SF2 sound bank");
}
inline uint16_t word(Bytes b,size_t p) {
    ensure(p+2<=b.size());
    return b[p]|(b[p+1]<<8);
}
inline uint32_t number(Bytes b,size_t p) {
    return word(b,p)|(uint32_t(word(b,p+2))<<16);
}
inline std::string_view tag(Bytes b) {
    ensure(b.size()>=4);
    return {reinterpret_cast<const char*>(b.data()),4};
}
template<class F> void chunks(Bytes b,F visit) {
    while (!b.empty()) {
        auto n=number(b,4);
        ensure(!(n&1) && n<=b.size()-8);
        visit(tag(b),b.subspan(8,n));
        b=b.subspan(8+n);
    }
}
// The synthesizer follows adjacent bag indices and instrument/sample references
// directly. Check them against the exact table sizes before passing it the bank.
inline void validate(Bytes b) {
    ensure(b.size()>=12 && tag(b)=="RIFF" && number(b,4)==b.size()-8 && tag(b.subspan(8))=="sfbk");
    Bytes samples;
    std::unordered_map<std::string_view,Bytes> tables;
    bool pdta=false;
    chunks(b.subspan(12),[&](auto kind,Bytes list) {
        ensure(kind=="LIST");
        auto name=tag(list);
        if (name=="sdta") chunks(list.subspan(4),[&](auto id,Bytes data) {
            if (id=="smpl") { ensure(samples.empty()); samples=data; }
        });
        if (name=="pdta") {
            ensure(!pdta);
            pdta=true;
            chunks(list.subspan(4),[&](auto id,Bytes data) {
                ensure(id!="LIST" && id!="RIFF" && tables.emplace(id,data).second);
            });
        }
    });
    ensure(samples.size()>=4);
    auto table=[&](auto name,size_t stride) {
        auto data=tables[name];
        ensure(!data.empty() && data.size()%stride==0 && data.size()/stride<=65536);
        return data;
    };
    auto ph=table("phdr",38), pb=table("pbag",4), pg=table("pgen",4);
    auto in=table("inst",22), ib=table("ibag",4), ig=table("igen",4), sh=table("shdr",46);
    table("pmod",10);
    table("imod",10);
    ensure(ph.size()>=76 && ph.size()/38<=4096 && in.size()>=44 && sh.size()>=92);
    auto chain=[](Bytes rows,size_t width,size_t field,size_t count) {
        size_t last=0;
        for (size_t i=field;i<rows.size();i+=width) {
            size_t value=word(rows,i);
            ensure(value>=last && value<count);
            last=value;
        }
    };
    chain(ph,38,36,pb.size()/4);
    chain(pb,4,0,pg.size()/4);
    chain(in,22,20,ib.size()/4);
    chain(ib,4,0,ig.size()/4);
    size_t work=0;
    for (size_t i=0;i<pg.size();i+=4) if (word(pg,i)==41) {
        size_t index=word(pg,i+2);
        ensure(index+1<in.size()/22);
        size_t start=word(in,index*22+20), end=word(in,index*22+42);
        work+=end-start+word(ib,end*4)-word(ib,start*4);
        ensure(work<=1000000);
    }
    for (size_t i=0;i<ig.size();i+=4) if (word(ig,i)==53)
        ensure(size_t(word(ig,i+2))+1<sh.size()/46);
    for (size_t i=0;i+46<sh.size();i+=46) {
        ensure(number(sh,i+20)<=number(sh,i+24) && number(sh,i+24)<=samples.size()/2);
        ensure(number(sh,i+36)>0 && number(sh,i+36)<=384000);
    }
}
}
