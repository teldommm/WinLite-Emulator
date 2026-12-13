#pragma once
#include "file_access.h"

namespace winlite::files::binary {
inline string_view slice(string_view data,size_t at,size_t length) {
    check(at<=data.size() && length<=data.size()-at,"Truncated binary record");
    return data.substr(at,length);
}
inline uint16_t word(string_view b,size_t at) {
    auto s=slice(b,at,2);
    return uint8_t(s[0]) | (uint8_t(s[1])<<8);
}
inline uint32_t dword(string_view b,size_t at) {
    return word(b,at) | (uint32_t(word(b,at+2))<<16);
}
inline void put(string& b,size_t at,uint32_t value,size_t count=4) {
    for (size_t i=0;i<count;++i) b.at(at+i)=char(value>>(8*i));
}
inline void append16(string& b,uint16_t value) {
    b+=char(value);
    b+=char(value>>8);
}
template<class Write>
void save(const string& file,Write write) {
    auto slash=file.rfind('/');
    check(slash!=string::npos,"Expected absolute path");
    Fd parent(open(file.substr(0,slash+1).c_str(),directory));
    check(bool(parent),"Cannot open destination");
    Output output(parent.Get());
    write(output.get());
    output.commit(file.substr(slash+1),0600,false);
}
}
