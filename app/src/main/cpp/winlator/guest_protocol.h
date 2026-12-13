#pragma once
#include "input_runtime.h"
#include <string_view>

namespace winlite::input {
// Wire layout matches winhandler.c. Length fields count UTF-8 bytes.
inline bool encode(Packet& p,int code,std::string_view text,int32_t pid,int32_t mask,int64_t window) {
    if (text.find('\0')!=text.npos) return false;
    p.fill(0);
    p[0]=uint8_t(code);
    auto copy=[&](size_t at,std::string_view s) {
        if (!s.empty()) memcpy(p.data()+at,s.data(),s.size());
    };
    switch (code) {
        case 2: { // EXEC
            std::string_view name=text,args;
            auto quote=text.starts_with('"') ? text.find('"',1) : text.npos;
            if (quote!=text.npos) {
                name=text.substr(1,quote-1);
                args=text.substr(quote+1);
                while (!args.empty() && uint8_t(args.front())<=32) args.remove_prefix(1);
            } else if (auto pos=text.find(' ');pos!=text.npos) {
                name=text.substr(0,pos);
                args=text.substr(pos+1);
            }
            if (name.empty() || name.size()+args.size()>51) return false;
            put<uint32_t>(p,1,8+name.size()+args.size());
            put<uint32_t>(p,5,name.size());
            put<uint32_t>(p,9,args.size());
            copy(13,name);
            copy(13+name.size(),args);
            return true;
        }
        case 3: // KILL_PROCESS
        case 12: // BRING_TO_FRONT: length excludes the trailing HWND.
            if (text.size()>(code==3 ? 59u : 51u)) return false;
            put<uint32_t>(p,1,text.size());
            copy(5,text);
            if (code==12) put(p,5+text.size(),window);
            return true;
        case 4: return text.empty(); // LIST_PROCESSES
        case 6: // SET_PROCESS_AFFINITY
            if (text.size()>50 || (pid && !text.empty())) return false;
            put<uint32_t>(p,1,9+text.size());
            put(p,5,pid);
            put(p,9,mask);
            p[13]=uint8_t(text.size());
            copy(14,text);
            return true;
        default: return false;
    }
}
}
