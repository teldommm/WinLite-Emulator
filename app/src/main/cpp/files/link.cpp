#include "windows_text.h"

namespace winlite::files::link {
using namespace binary;
constexpr string_view clsid("\x01\x14\x02\0\0\0\0\0\xc0\0\0\0\0\0\0\x46",16);
enum Flag { IdList=1, Info=2, Name=4, Relative=8, Working=16, Args=32, Icon=64, Unicode=128 };

// StringData lengths count UTF-16 code units for Unicode links, bytes otherwise.
string decode(string_view data,bool wide,bool terminated) {
    constexpr char16_t cp1252[]=u"€\u0081‚ƒ„…†‡ˆ‰Š‹Œ\u008dŽ\u008f\u0090‘’“”•–—˜™š›œ\u009džŸ";
    string result;
    for (size_t i=0;i<data.size();i+=wide?2:1) {
        uint16_t ch=wide?word(data,i):uint8_t(data[i]);
        if (!ch && terminated) return result;
        check(ch && ch!='\r' && ch!='\n',"Invalid shortcut string");
        if (!wide && ch>=128 && ch<160) ch=cp1252[ch-128];
        append16(result,ch);
    }
    check(!terminated,"Missing string terminator");
    return result;
}
void join(string& base,const string& part) {
    if (part.empty()) return;
    if (!base.empty() && word(base,base.size()-2)!='\\' && word(part,0)!='\\') append16(base,'\\');
    base+=part;
}
string idPath(string_view ids) {
    string result;
    bool network=false;
    while (auto n=word(ids,0)) {
        check(n>=3,"Invalid shell item");
        auto item=slice(ids,2,n-2);
        unsigned type=uint8_t(item[0]);
        if (type==0x2f || type==0xc3) {
            network=type==0xc3;
            result=decode(item.substr(network?3:1),false,true);
        } else if (!network && (type&0x70)==0x30 && !result.empty()) {
            join(result,decode(item.substr(12),type&4,true));
        }
        ids.remove_prefix(n);
    }
    return result;
}
string infoPath(string_view info) {
    auto header=dword(info,4), flags=dword(info,8);
    check(header>=28 && header<=info.size(),"Invalid LinkInfo header");
    auto field=[&](size_t ansi,size_t unicode) {
        size_t offset=header>=36?dword(info,unicode):0;
        bool wide=offset!=0;
        if (!wide) offset=dword(info,ansi);
        if (!offset) return string{};
        check(offset>=header,"Invalid path offset");
        return decode(info.substr(offset),wide,true);
    };
    string result;
    if (flags&1) result=field(16,28);
    if (result.empty() && (flags&2)) {
        auto at=dword(info,20);
        check(at>=header,"Invalid network offset");
        auto network=slice(info,at,dword(info,at));
        auto offset=dword(network,8);
        bool wide=offset>20 && dword(network,20)!=0;
        result=decode(network.substr(wide?dword(network,20):offset),wide,true);
    }
    if (!result.empty()) {
        auto suffix=field(24,32);
        if (!result.ends_with(suffix)) join(result,suffix);
    }
    return result;
}
std::pair<string,string> parse(string_view data) {
    check(dword(data,0)==76 && slice(data,4,16)==clsid,"Invalid Shell Link");
    auto flags=dword(data,20);
    data=data.substr(76);
    string_view ids;
    if (flags&IdList) {
        ids=slice(data,2,word(data,0));
        data.remove_prefix(2+ids.size());
    }
    string target,args;
    if (flags&Info) {
        auto info=slice(data,0,dword(data,0));
        target=infoPath(info);
        data.remove_prefix(info.size());
    }
    if (target.empty() && !ids.empty()) target=idPath(ids);
    for (int bit : {Name,Relative,Working,Args,Icon}) {
        if (!(flags&bit)) continue;
        auto raw=slice(data,2,word(data,0)*((flags&Unicode)?2:1));
        if (bit==Relative && target.empty()) target=decode(raw,flags&Unicode,false);
        if (bit==Args) args=decode(raw,flags&Unicode,false);
        data.remove_prefix(2+raw.size());
    }
    check(!target.empty(),"Missing shortcut target");
    return {std::move(target),std::move(args)};
}
string build(string target,const string& args,const string& icon,int index,int size,int show) {
    check(!target.empty(),"Missing target");
    for (size_t i=0;i<target.size();i+=2)
        if (word(target,i)=='/') target[i]='\\';
    string out(76,0);
    put(out,0,76);
    out.replace(4,16,clsid);
    unsigned flags=Unicode | (args.empty()?0:Args) | (icon.empty()?0:Icon);
    put(out,24,word(target,target.size()-2)=='\\'?16:32);
    put(out,52,size);
    put(out,56,index);
    put(out,60,show);
    auto counted=[&](const string& value) {
        check(value.size()/2<=65535,"Shortcut string too long");
        append16(out,value.size()/2);
        out+=value;
    };
    auto ansi=[](string_view value) {
        string result;
        for (size_t i=0;i<value.size();i+=2) {
            auto ch=word(value,i);
            result+=ch<128?char(ch):'?';
        }
        result+='\0';
        return result;
    };
    bool local=target.size()>=6 && word(target,2)==':' && word(target,4)=='\\';
    bool unc=target.size()>=4 && word(target,0)=='\\' && word(target,2)=='\\';
    if (local || unc) {
        flags|=Info;
        string info(36,0),suffix;
        put(info,4,36);
        if (local) {
            // VolumeID with an empty label on a fixed drive.
            put(info,8,1);
            put(info,12,36);
            info.append(17,0);
            put(info,36,17);
            put(info,40,3);
            put(info,48,16);
            put(info,16,info.size());
            info+=ansi(target);
        } else {
            // CommonNetworkRelativeLink stores the server and share separately from the suffix.
            size_t end=4;
            int separators=0;
            for (;end<target.size();end+=2)
                if (word(target,end)=='\\' && ++separators==2) break;
            auto share=target.substr(0,end);
            if (end<target.size()) suffix=target.substr(end+2);
            string network(28,0);
            put(network,8,28);
            network+=ansi(share);
            if (network.size()%2) network+='\0';
            put(network,20,network.size());
            network+=share;
            append16(network,0);
            put(network,0,network.size());
            put(info,8,2);
            put(info,20,info.size());
            info+=network;
        }
        put(info,24,info.size());
        info+=ansi(suffix);
        if (info.size()%2) info+='\0';
        if (local) {
            put(info,28,info.size());
            info+=target;
            append16(info,0);
        }
        put(info,32,info.size());
        info+=suffix;
        append16(info,0);
        put(info,0,info.size());
        out+=info;
    } else {
        flags|=Relative;
        counted(target);
    }
    put(out,20,flags);
    if (!args.empty()) counted(args);
    if (!icon.empty()) counted(icon);
    out.append(4,0);
    return out;
}
}
using namespace winlite::files;
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_winlator_cmod_core_NativeWindows_readLink(JNIEnv* e,jclass,jbyteArray file) {
    try {
        struct stat st{};
        auto fd=regular(AT_FDCWD,path(e,file).c_str(),st);
        check(st.st_size>=76 && st.st_size<=4*1024*1024,"Invalid shortcut size");
        string data(st.st_size,0);
        exact(fd.Get(),data.data(),data.size());
        verify(fd.Get(),st);
        auto [target,args]=link::parse(data);
        return strings(e,{wideText(target),wideText(args)});
    } catch (const std::exception& ex) { fail(e,ex.what()); return nullptr; }
}
extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_core_NativeWindows_writeLink(JNIEnv* e,jclass,jbyteArray file,jstring target,
        jstring args,jstring icon,jint index,jint size,jint show) {
    try {
        auto field=[&](jstring value) {
            check(!value || e->GetStringLength(value)<=65535,"Shortcut string too long");
            auto data=text(e,value);
            for (auto ch:data) check(ch && ch!='\r' && ch!='\n',"Invalid shortcut string");
            return littleEndian(data);
        };
        auto data=link::build(field(target),field(args),field(icon),index,size,show);
        binary::save(path(e,file),[&](int fd){ writeAll(fd,data.data(),data.size()); });
    } catch (const std::exception& ex) { fail(e,ex.what()); }
}
