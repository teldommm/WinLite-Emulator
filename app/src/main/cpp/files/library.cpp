#include "file_access.h"
#include <charconv>

namespace winlite::files::library {
enum Kind { Containers, Desktop, Installed, SteamShortcut };

bool numeric(string_view value) {
    if (value.empty() || (value.size()>1 && value.front()=='0')) return false;
    int id;
    auto parsed=std::from_chars(value.data(),value.data()+value.size(),id);
    return parsed.ec==std::errc{} && parsed.ptr==value.data()+value.size() && id>=0;
}
string load(int dir,const char* name) {
    struct stat st{};
    auto fd=regular(dir,name,st);
    check(st.st_size>=0 && st.st_size<=32*1024*1024,"Library record too large");
    string data(st.st_size,0);
    exact(fd.Get(),data.data(),data.size());
    verify(fd.Get(),st);
    return data;
}
bool matches(string_view text,string_view key) {
    bool extra=false,found=false;
    while (!text.empty()) {
        auto end=text.find_first_of("\r\n");
        auto line=text.substr(0,end);
        text.remove_prefix(end==text.npos?text.size():end+1);
        while (!line.empty() && uint8_t(line.front())<=32) line.remove_prefix(1);
        while (!line.empty() && uint8_t(line.back())<=32) line.remove_suffix(1);
        if (line.starts_with("[")) extra=line=="[Extra Data]";
        else if (extra && line.starts_with("steamAppId=")) found=line==key;
    }
    return found;
}

// Stream the scan so a large Steam library never needs a second in-memory copy.
struct Scan {
    JNIEnv* env;
    jobject sink;
    jmethodID accept;
    int kind;
    string filter;
    bool strict;

    void emit(string_view name,const string* data) {
        auto key=array(env,name);
        auto value=data?array(env,*data):nullptr;
        env->CallVoidMethod(sink,accept,key,value);
        env->DeleteLocalRef(key);
        if (value) env->DeleteLocalRef(value);
        check(!env->ExceptionCheck(),"Library visitor failed");
    }
    bool visit(int dir,const char* name) {
        string_view n=name;
        string data;
        try {
            if (kind==Containers) {
                if (!n.starts_with(filter) || !numeric(n.substr(filter.size()))) return true;
                Fd child(openat(dir,name,directory));
                if (!child) return true;
                data=load(child.Get(),".container");
                if (data.empty()) return true;
            } else if (kind==Installed) {
                if (!n.ends_with(".json") || !numeric(n.substr(0,n.size()-5))) return true;
                data=load(dir,name);
            } else if (kind==Desktop && n.ends_with(".lnk")) {
                struct stat st{};
                string desktop=string(n.substr(0,n.size()-4))+".desktop";
                if (fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode) ||
                    !fstatat(dir,desktop.c_str(),&st,AT_SYMLINK_NOFOLLOW) || errno!=ENOENT) return true;
            } else {
                if (!n.ends_with(".desktop")) return true;
                data=load(dir,name);
                if (kind==SteamShortcut && !matches(data,filter)) return true;
            }
        } catch (const std::runtime_error&) {
            if (strict) throw;
            if (kind!=Installed) return true;
        }
        emit(n,n.ends_with(".lnk")?nullptr:&data);
        return kind!=SteamShortcut;
    }
};
}
using namespace winlite::files;
extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_core_NativeLibraryIndex_scan(JNIEnv* e,jclass,jbyteArray folder,jint kind,
        jbyteArray filter,jboolean strict,jobject sink) {
    try {
        auto root=path(e,folder);
        auto type=e->FindClass("java/util/function/BiConsumer");
        check(type,"Missing library visitor");
        auto method=e->GetMethodID(type,"accept","(Ljava/lang/Object;Ljava/lang/Object;)V");
        check(method && sink,"Invalid library visitor");
        library::Scan scan{e,sink,method,kind,bytes(e,filter),bool(strict)};
        Fd dir(open(root.c_str(),directory));
        if (!dir && errno==ENOENT) return;
        check(bool(dir),"Cannot open library folder");
        children(dir.Get(),".",[&](int fd,const char* name){ return scan.visit(fd,name); });
    } catch (const std::exception& ex) { fail(e,ex.what()); }
}
