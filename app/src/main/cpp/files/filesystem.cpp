#include "file_entry.h"
#include <algorithm>
#include <dirent.h>
#include <memory>

namespace winlite::files {
namespace {
struct stat inspect(int dir,const char* name) {
    struct stat st{};
    check(!fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW),"Cannot inspect file");
    return st;
}
void removeTree(int dir,const char* name,bool clear,unsigned depth=0) {
    check(depth<512,"Directory nesting too deep");
    bool folder=S_ISDIR(inspect(dir,name).st_mode);
    if (folder) children(dir,name,[&](int parent,const char* child) {
        removeTree(parent,child,false,depth+1);
        return true;
    });
    if (clear) check(folder,"Cannot clear non-directory");
    else check(!unlinkat(dir,name,folder ? AT_REMOVEDIR : 0),"Cannot remove entry");
}
mode_t outputMode(int dir,const char* name,mode_t fallback=0600) {
    struct stat st{};
    if (fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW)<0) {
        check(errno==ENOENT,"Cannot inspect destination");
        return fallback;
    }
    if (S_ISLNK(st.st_mode)) return fallback; // rename replaces the link itself.
    check(S_ISREG(st.st_mode),"Invalid file destination");
    return st.st_mode&0777;
}
struct Copy {
    JNIEnv* env;
    jobject listener;
    jmethodID method;
    mode_t mode;
    string target;
    std::vector<char> buffer;

    jobject progress;
    jmethodID report;
    int64_t done = 0, last = 0;
    unsigned entries = 0;
    bool newerOnly = false;
    bool moving = false;

    void tick(bool force = false) {
        if (!report || (!force && done - last < 1048576)) return;
        last = done;
        bool more = env->CallBooleanMethod(progress, report, jlong(done));
        check(!env->ExceptionCheck() && more, "Copy cancelled");
    }

    void notify() const {
        if (!method) return;
        auto value=array(env,target);
        env->CallVoidMethod(listener,method,value);
        env->DeleteLocalRef(value);
        check(!env->ExceptionCheck(),"Copy callback failed");
    }
    void run(int from,const char* src,int to,const string& dst,unsigned depth=0) {
        check(depth<512,"Directory nesting too deep");
        auto info=inspect(from,src);
        if (report) {
            check(!S_ISLNK(info.st_mode), "Link appeared during transfer");
            if (!(entries++ % 128)) tick(true);
        }
        if (S_ISLNK(info.st_mode)) {
            check(!moving,"Cannot merge a local save tree containing links");
            return;
        }
        struct stat existing{};
        if (!fstatat(to,dst.c_str(),&existing,AT_SYMLINK_NOFOLLOW))
            check(!same(info,existing),"Cannot copy onto itself");
        else check(errno==ENOENT,"Cannot inspect destination");
        if (S_ISDIR(info.st_mode)) {
            check(!mkdirat(to,dst.c_str(),0771) || errno==EEXIST,"Cannot create directory");
            Fd dest(openat(to,dst.c_str(),directory));
            check(bool(dest),"Invalid directory destination");
            if (mode) check(!fchmod(dest.Get(),mode),"Directory mode failed");
            notify();
            children(from,src,[&](int dir,const char* child) {
                auto end=target.size();
                if (method) target.append("/").append(child);
                run(dir,child,dest.Get(),child,depth+1);
                target.resize(end);
                return true;
            });
            return;
        }
        check(S_ISREG(info.st_mode),"Unsupported file type");
        if (newerOnly && S_ISREG(existing.st_mode)) {
            auto a=existing.st_mtim,b=info.st_mtim;
            if (a.tv_sec>b.tv_sec || (a.tv_sec==b.tv_sec && a.tv_nsec>=b.tv_nsec)) return;
        }
        auto permissions=outputMode(to,dst.c_str(),info.st_mode&0777);
        struct stat opened{};
        auto input=regular(from,src,opened);
        check(same(info,opened),"Source replaced during copy");
        Output out(to);
        if (buffer.empty()) buffer.resize(Block);
        for (off_t left=info.st_size;left>0;) {
            auto n=readBlock(input.Get(),buffer.data(),std::min<off_t>(left,Block));
            check(n>0,"Incomplete source");
            writeAll(out.get(),buffer.data(),n);
            left-=n;
            done += n;
            tick();
        }
        verify(input.Get(),info);
        if (newerOnly) {
            const timespec times[]{opened.st_atim,opened.st_mtim};
            if (futimens(out.get(),times)<0)
                check(!moving && (errno==EPERM || errno==EOPNOTSUPP),"Cannot preserve save time");
        }
        out.commit(dst,mode ? mode : permissions,moving || report != nullptr);
        notify();
    }
};

// Profile operations run while Wine is stopped. All traversal below a root is
// relative to an open directory, never through an existing profile link.
mode_t kind(const Entry& entry) {
    struct stat st{};
    if (!fstatat(entry.parent.Get(),entry.name.c_str(),&st,AT_SYMLINK_NOFOLLOW)) return st.st_mode;
    check(errno==ENOENT,"Cannot inspect profile path");
    return 0;
}
Fd ensureFolder(int parent,const char* name) {
    check(!mkdirat(parent,name,0771) || errno==EEXIST,"Cannot create profile directory");
    Fd fd(openat(parent,name,directory));
    check(bool(fd),"Invalid profile directory");
    return fd;
}
void mirror(int src,int dst,unsigned depth=0) {
    if (depth>8) return;
    children(src,".",[&](int dir,const char* name) {
        if (!S_ISDIR(inspect(dir,name).st_mode)) return true;
        Fd next(openat(dir,name,directory));
        check(bool(next),"Cannot open local saves");
        auto target=ensureFolder(dst,name);
        mirror(next.Get(),target.Get(),depth+1);
        return true;
    });
}
void mergeFolder(const Entry& src,const Entry& dst,bool move) {
    auto from=src.parent.Get(),to=dst.parent.Get();
    auto name=src.name.c_str();
    auto initial=inspect(from,name);
    check(S_ISDIR(initial.st_mode),"Expected save directory");
    auto existing=kind(dst);
    check(!existing || S_ISDIR(existing),"Invalid save destination");
    if (move && !existing) {
        if (!renameat(from,name,to,dst.name.c_str())) return;
        check(errno==EXDEV,"Cannot move local saves");
    }
    Copy copy{};
    copy.newerOnly=true;
    copy.moving=move;
    copy.run(from,name,to,dst.name);
    if (move) {
        check(same(initial,inspect(from,name)),"Save directory changed");
        removeTree(from,name,false);
    }
}
void selectFolder(const string& local,const string& backup,const string& target) {
    Entry point(local,true), stash(backup,true);
    auto type=kind(point), saved=kind(stash);
    check(!saved || S_ISDIR(saved),"Invalid local save stash");
    check(!type || S_ISDIR(type) || S_ISLNK(type),"Unexpected local save file");
    int dir=point.parent.Get();
    auto name=point.name.c_str();
    if (target.empty()) {
        if (S_ISLNK(type)) check(!unlinkat(dir,name,0),"Cannot unlink save profile");
        if (saved) mergeFolder(stash,point,true);
        else ensureFolder(dir,name);
        return;
    }
    Entry profile(target,true);
    auto folder=ensureFolder(profile.parent.Get(),profile.name.c_str());
    const Entry& own=S_ISDIR(type) ? point : stash;
    if (S_ISDIR(kind(own))) {
        Fd src(openat(own.parent.Get(),own.name.c_str(),directory));
        check(bool(src),"Cannot open local save tree");
        mirror(src.Get(),folder.Get());
    }
    // Stage a replacement before moving the local folder or changing a link.
    auto tmp=temporaryName();
    check(!symlinkat(target.c_str(),dir,tmp.c_str()),"Cannot stage profile link");
    try {
        if (S_ISDIR(type)) mergeFolder(point,stash,true);
        if (renameat(dir,tmp.c_str(),dir,name)) {
            if (S_ISDIR(type)) mergeFolder(stash,point,true);
            throw std::runtime_error("Cannot activate save profile");
        }
    } catch (...) {
        unlinkat(dir,tmp.c_str(),0);
        throw;
    }
}
}
}
using namespace winlite::files;
#define FS(name) Java_com_winlator_cmod_core_NativeFiles_##name
#define IO_ERROR(result) catch(const std::exception& ex) { fail(e,ex.what()); return result; }
extern "C" JNIEXPORT void JNICALL FS(copyTree)(JNIEnv* e,jclass,jbyteArray a,jbyteArray b,jobject cb,jint mode,jobject progress) {
    try {
        auto source=path(e,a),target=path(e,b);
        Entry src(source);
        auto st=inspect(src.parent.Get(),src.name.c_str());
        check(!S_ISLNK(st.st_mode),"Cannot copy a symbolic link");
        check(!source.starts_with(target+"/") && !target.starts_with(source+"/"),"Overlapping trees");
        Entry dst(target,true,&st);
        auto method=cb ? e->GetMethodID(e->GetObjectClass(cb),"copied","([B)V") : nullptr;
        check(!cb || method,"Missing copy callback");
        auto report = progress ? e->GetMethodID(e->GetObjectClass(progress),"test","(J)Z") : nullptr;
        check(!progress || report, "Missing transfer callback");
        Copy task{e,cb,method,mode_t(mode&0777),std::move(target),{},progress,report};
        task.run(src.parent.Get(),src.name.c_str(),dst.parent.Get(),dst.name);
        task.tick(true);
    } IO_ERROR()
}
extern "C" JNIEXPORT void JNICALL FS(remove)(JNIEnv* e,jclass,jbyteArray a,jboolean clear) {
    try {
        Entry src(path(e,a));
        removeTree(src.parent.Get(),src.name.c_str(),clear);
    } IO_ERROR()
}
extern "C" JNIEXPORT jboolean JNICALL FS(empty)(JNIEnv* e,jclass,jbyteArray a) {
    try {
        Entry src(path(e,a));
        auto st=inspect(src.parent.Get(),src.name.c_str());
        if (!S_ISDIR(st.st_mode)) return st.st_size==0;
        bool empty=true;
        children(src.parent.Get(),src.name.c_str(),[&](int,const char*) {return empty=false;});
        return empty;
    } IO_ERROR(false)
}
extern "C" JNIEXPORT jboolean JNICALL FS(equal)(JNIEnv* e,jclass,jbyteArray a,jbyteArray b) {
    try {
        return equalFiles(AT_FDCWD,path(e,a).c_str(),AT_FDCWD,path(e,b).c_str());
    } IO_ERROR(false)
}
extern "C" JNIEXPORT void JNICALL FS(store)(JNIEnv* e,jclass,jbyteArray a,jbyteArray data,jobject stream) {
    try {
        Entry dst(path(e,a),true);
        auto mode=outputMode(dst.parent.Get(),dst.name.c_str());
        Output out(dst.parent.Get());
        if (stream) {
            Source src(e,stream);
            for (;;) {
                int n=src.next();
                check(n>=0,"Stream read failed");
                if (!n) break;
                writeAll(out.get(),src.data.data(),n);
            }
        } else {
            check(data,"Missing data");
            jsize length=e->GetArrayLength(data);
            std::vector<jbyte> buffer(std::min<jsize>(length,Block));
            for (jsize offset=0;offset<length;) {
                auto n=std::min<jsize>(length-offset,Block);
                e->GetByteArrayRegion(data,offset,n,buffer.data());
                check(!e->ExceptionCheck(),"Cannot read input bytes");
                writeAll(out.get(),reinterpret_cast<char*>(buffer.data()),n);
                offset+=n;
            }
        }
        out.commit(dst.name,mode,false);
    } IO_ERROR()
}
extern "C" JNIEXPORT jbyteArray JNICALL FS(load)(JNIEnv* e,jclass,jbyteArray a) {
    try {
        struct stat st{};
        auto fd=regular(AT_FDCWD,path(e,a).c_str(),st);
        check(st.st_size>=0 && st.st_size<=INT32_MAX,"File too large");
        string data(st.st_size,0);
        exact(fd.Get(),data.data(),data.size());
        verify(fd.Get(),st);
        return array(e,data);
    } IO_ERROR(nullptr)
}
extern "C" JNIEXPORT jboolean JNICALL FS(contains)(JNIEnv* e,jclass,jbyteArray a,jobjectArray markers) {
    try {
        struct stat st{};
        auto fd=regular(AT_FDCWD,path(e,a).c_str(),st);
        std::vector<string> needles;
        size_t overlap=0;
        auto count=e->GetArrayLength(markers);
        for (jsize i=0;i<count;++i) {
            auto value=static_cast<jbyteArray>(e->GetObjectArrayElement(markers,i));
            auto item=bytes(e,value);
            e->DeleteLocalRef(value);
            if (item.empty() || item.size()>uint64_t(st.st_size)) continue;
            overlap=std::max(overlap,item.size()-1);
            needles.push_back(std::move(item));
        }
        if (needles.empty()) return false;
        std::vector<char> buf(Block+overlap);
        return scanFile(fd.Get(),buf,overlap,[&](string_view chunk,size_t) {
            for (const auto& item:needles) if (chunk.find(item)!=chunk.npos) return true;
            return false;
        });
    } IO_ERROR(false)
}

extern "C" JNIEXPORT void JNICALL FS(linkTo)(JNIEnv* e,jclass,jbyteArray a,jbyteArray b) {
    try {
        auto target=path(e,a);
        Entry dst(path(e,b));
        int dir=dst.parent.Get();
        for (int attempt=0;attempt<64;++attempt) {
            auto temp=temporaryName();
            if (temp==dst.name) continue;
            if (symlinkat(target.c_str(),dir,temp.c_str())<0) {
                check(errno==EEXIST,"Cannot create symbolic link");
                continue;
            }
            if (!renameat(dir,temp.c_str(),dir,dst.name.c_str())) return;
            unlinkat(dir,temp.c_str(),0);
            throw std::runtime_error("Cannot replace symbolic link");
        }
        throw std::runtime_error("Cannot reserve symbolic link");
    } IO_ERROR()
}

#define PROFILE(name) Java_com_winlator_cmod_container_SaveProfiles_##name
extern "C" JNIEXPORT void JNICALL PROFILE(selectFolder)(JNIEnv* e,jclass,jbyteArray local,
        jbyteArray stash,jbyteArray target) {
    try {
        selectFolder(path(e,local),path(e,stash),target ? path(e,target) : string{});
    } IO_ERROR()
}
extern "C" JNIEXPORT void JNICALL PROFILE(seedFolder)(JNIEnv* e,jclass,jbyteArray from,jbyteArray to) {
    try {
        Entry src(path(e,from));
        auto initial=inspect(src.parent.Get(),src.name.c_str());
        Entry dst(path(e,to),true,&initial);
        mergeFolder(src,dst,false);
    } IO_ERROR()
}
