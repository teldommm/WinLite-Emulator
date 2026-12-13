#include "file_entry.h"
#include "steam_sha1.h"
#include <strings.h>

namespace winlite::files::cloud {
constexpr off_t MaxFile=64*1024*1024;

struct Saves {
    bool recursive;
    int visited;
    string paths;

    void scan(int parent,const char* dir,const string& prefix,unsigned depth=0) {
        check(depth<=256,"Save directory nesting too deep");
        children(parent,dir,[&](int fd,const char* name) {
            check(++visited<=10000,"UFS pattern scans too many files");
            struct stat st{};
            check(!fstatat(fd,name,&st,AT_SYMLINK_NOFOLLOW),"Cannot inspect local save");
            string relative=prefix+name;
            check(relative.size()<4096,"Save path too long");
            if (recursive && S_ISDIR(st.st_mode)) {
                scan(fd,name,relative+"/",depth+1);
            } else if (S_ISREG(st.st_mode) && strcasecmp(name,"steam_autocloud.vdf") &&
                       !relative.ends_with(".winlite-cloud-tmp")) {
                paths.append(relative).push_back(0);
            }
            return true;
        });
    }
};

// Read one stable version. Optional consumers receive the exact bytes being hashed.
string readSave(JNIEnv* env,const Entry& entry,jbyteArray* upload=nullptr,int output=-1) {
    if (!entry.parent) return {};
    struct stat initial{};
    int parent=entry.parent.Get();
    const auto* name=entry.name.c_str();
    if (fstatat(parent,name,&initial,AT_SYMLINK_NOFOLLOW)) {
        check(errno==ENOENT,"Cannot inspect local save");
        return {};
    }
    struct stat st{};
    auto fd=regular(parent,name,st);
    check(same(initial,st),"Save replaced while opening");
    check(st.st_size>=0 && st.st_size<=MaxFile,"Save exceeds 64 MiB");
    if (upload) {
        *upload=env->NewByteArray(st.st_size);
        check(*upload,"Cannot allocate upload");
    }
    SteamSha1 digest;
    string buffer(std::min<off_t>(Block,st.st_size),0);
    for (off_t pos=0;pos<st.st_size;) {
        auto n=std::min<off_t>(buffer.size(),st.st_size-pos);
        exact(fd.Get(),buffer.data(),n);
        digest.update({buffer.data(),size_t(n)});
        if (output>=0) writeAll(output,buffer.data(),n);
        if (upload) {
            env->SetByteArrayRegion(*upload,pos,n,reinterpret_cast<const jbyte*>(buffer.data()));
            check(!env->ExceptionCheck(),"Cannot prepare upload");
        }
        pos+=n;
    }
    verify(fd.Get(),st);
    check(!fstatat(parent,name,&initial,AT_SYMLINK_NOFOLLOW) && same(initial,st),
          "Save replaced while reading");
    return digest.finish();
}

#define CLOUD(name) Java_com_winlator_cmod_core_NativeCloudFiles_##name
#define ON_ERROR(result) catch (const std::exception& ex) { fail(e,ex.what()); return result; }

extern "C" JNIEXPORT jbyteArray JNICALL CLOUD(listFiles)(JNIEnv* e,jclass,jbyteArray folder,jboolean recursive) {
    try {
        Entry root(path(e,folder),false,nullptr,true);
        Saves saves{bool(recursive),recursive?1:0,{}};
        if (root.parent) {
            struct stat st{};
            if (fstatat(root.parent.Get(),root.name.c_str(),&st,AT_SYMLINK_NOFOLLOW))
                check(errno==ENOENT,"Cannot inspect UFS folder");
            else if (S_ISDIR(st.st_mode)) saves.scan(root.parent.Get(),root.name.c_str(),"");
        }
        return array(e,saves.paths);
    } ON_ERROR(nullptr)
}
extern "C" JNIEXPORT jstring JNICALL CLOUD(checksum)(JNIEnv* e,jclass,jbyteArray file) {
    try {
        auto hash=readSave(e,Entry(path(e,file),false,nullptr,true));
        return hash.empty()?nullptr:e->NewStringUTF(hash.c_str());
    } ON_ERROR(nullptr)
}
extern "C" JNIEXPORT jbyteArray JNICALL CLOUD(upload)(JNIEnv* e,jclass,jbyteArray file,jbyteArray expected) {
    try {
        jbyteArray result=nullptr;
        auto hash=readSave(e,Entry(path(e,file)),&result);
        check(result && hash==bytes(e,expected),"Save changed during sync");
        return result;
    } ON_ERROR(nullptr)
}
extern "C" JNIEXPORT void JNICALL CLOUD(stage)(JNIEnv* e,jclass,jbyteArray file,jbyteArray data,jbyteArray expected) {
    try {
        check(data,"Missing download");
        const auto size=e->GetArrayLength(data);
        check(size<=MaxFile,"Cloud file exceeds 64 MiB");
        Entry target(path(e,file),true);
        Output out(target.parent.Get());
        string buffer(std::min<size_t>(Block,size),0);
        SteamSha1 digest;
        for (jsize pos=0;pos<size;) {
            auto n=std::min<jsize>(buffer.size(),size-pos);
            e->GetByteArrayRegion(data,pos,n,reinterpret_cast<jbyte*>(buffer.data()));
            check(!e->ExceptionCheck(),"Cannot read download");
            digest.update({buffer.data(),size_t(n)});
            writeAll(out.get(),buffer.data(),n);
            pos+=n;
        }
        check(digest.finish()==bytes(e,expected),"Cloud checksum mismatch; originals preserved");
        out.commit(target.name,0600,true);
    } ON_ERROR()
}
extern "C" JNIEXPORT void JNICALL CLOUD(copyChecked)(JNIEnv* e,jclass,jbyteArray from,jbyteArray to,
        jbyteArray expected,jbyteArray previous) {
    try {
        Entry source(path(e,from)),target(path(e,to),true);
        Output out(target.parent.Get());
        auto hash=readSave(e,source,nullptr,out.get());
        check(!hash.empty() && hash==bytes(e,expected),"Source changed during sync");
        // An empty expected destination hash means the file must still be absent.
        auto before=previous?bytes(e,previous):string{};
        check(readSave(e,target)==before,"Local save changed during transfer; originals retained");
        out.commit(target.name,0600,true);
    } ON_ERROR()
}
}
