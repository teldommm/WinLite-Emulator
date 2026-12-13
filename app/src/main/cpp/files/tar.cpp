#include "archive_path.h"
#include "io.h"
#include <archive.h>
#include <archive_entry.h>
#include <filesystem>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace winlite::files {
namespace fs=std::filesystem;
namespace {
constexpr int Tar=0, Xz=1, Zstd=2;
la_ssize_t pull(archive*,void* opaque,const void** out) noexcept {
    auto& src=*static_cast<Source*>(opaque);
    *out=src.data.data();
    return src.next();
}
void extract(JNIEnv* e,jobject owner,jobject stream,const string& root,int codec,int links,bool mapping) {
    Fd dest(open(root.c_str(),O_DIRECTORY|O_CLOEXEC|O_RDONLY));
    check(bool(dest),"Missing archive destination");
    auto map=mapping ? e->GetMethodID(e->GetObjectClass(owner),"map","([BJ)[B") : nullptr;
    check(!mapping || map,"No entry callback");
    Source src(e,stream);
    std::unique_ptr<archive,decltype(&archive_read_free)> reader(archive_read_new(),archive_read_free);
    auto a=reader.get();
    check(a && archive_read_support_format_tar(a)==ARCHIVE_OK,"Cannot start TAR reader");
    int filter=ARCHIVE_FILTER_NONE;
    if (codec==Xz) {
        check(archive_read_support_filter_xz(a)==ARCHIVE_OK,"XZ unavailable");
        filter=ARCHIVE_FILTER_XZ;
    } else if (codec==Zstd) {
        check(archive_read_support_filter_zstd(a)==ARCHIVE_OK,"Zstandard unavailable");
        filter=ARCHIVE_FILTER_ZSTD;
    } else check(codec==Tar,"Unknown codec");
    check(archive_read_open(a,&src,nullptr,pull,nullptr)==ARCHIVE_OK &&
          archive_filter_code(a,0)==filter,"Archive format mismatch");
    std::unordered_map<string,string> regular;
    archive_entry* entry=nullptr;
    int status;
    while ((status=archive_read_next_header(a,&entry))!=ARCHIVE_EOF) {
        check(status==ARCHIVE_OK && archive_entry_pathname(entry),"Invalid TAR header");
        string original=clean(archive_entry_pathname(entry)), relative=original;
        auto type=archive_entry_filetype(entry);
        auto size=archive_entry_size(entry);
        check(size>=0,"Negative TAR size");
        if (relative.empty() && type==AE_IFDIR) continue;
        if (map) {
            auto name=array(e,relative);
            auto mapped=static_cast<jbyteArray>(e->CallObjectMethod(owner,map,name,jlong(size)));
            e->DeleteLocalRef(name);
            check(!e->ExceptionCheck(),"Mapping failed");
            if (!mapped) continue;
            relative=clean(bytes(e,mapped));
            e->DeleteLocalRef(mapped);
        }
        if (relative.empty() && type==AE_IFDIR) continue;
        check(!relative.empty(),"Empty TAR path");
        string leaf=relative;
        auto dir=parent(dest.Get(),leaf);
        int fd=dir.Get();
        if (const char* hard=archive_entry_hardlink(entry)) {
            auto i=regular.find(clean(hard));
            check(links && i!=regular.end(),"Unknown hard link target");
            string from=i->second;
            auto origin=parent(dest.Get(),from);
            struct stat st{};
            check(!fstatat(origin.Get(),from.c_str(),&st,AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode),
                  "Invalid hard link target");
            if (i->second!=relative) {
                if (unlinkat(fd,leaf.c_str(),0)<0) check(errno==ENOENT,"Cannot replace hard link");
                check(!linkat(origin.Get(),from.c_str(),fd,leaf.c_str(),0),"Cannot create hard link");
            }
            regular[original]=relative;
        } else if (type==AE_IFDIR) {
            if (mkdirat(fd,leaf.c_str(),0771)<0) check(errno==EEXIST,"Cannot create directory");
            Fd child(openat(fd,leaf.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
            check(bool(child),"Unexpected directory link");
        } else if (type==AE_IFLNK) {
            const char* target=archive_entry_symlink(entry);
            check(links && target && *target,"Invalid symbolic link");
            if (links!=2) {
                auto p=(fs::path(relative).parent_path()/target).lexically_normal();
                check(!p.is_absolute() && (p.empty() || *p.begin()!=".."),"External symbolic link");
            }
            if (unlinkat(fd,leaf.c_str(),0)<0) check(errno==ENOENT,"Cannot replace symbolic link");
            check(!symlinkat(target,fd,leaf.c_str()),"Cannot create symbolic link");
        } else {
            check(type==AE_IFREG,"Unsupported TAR entry");
            Output output(fd);
            check(archive_read_data_into_fd(a,output.get())==ARCHIVE_OK,"Incomplete TAR data");
            struct stat st{};
            check(!fstat(output.get(),&st) && st.st_size==size,"TAR size mismatch");
            output.commit(leaf,0771,false);
            if (links) regular[original]=relative;
        }
    }
    check(archive_read_close(a)==ARCHIVE_OK,"Archive close failed");
}

struct Writer {
    JNIEnv* env;
    jobject owner;
    jmethodID include;
    archive* a;
    struct stat destination{};
    std::vector<char> buffer=std::vector<char>(Block);
    void add(const fs::path& file,const string& name) {
        check(!name.empty() && name.size()<4096,"Invalid archive name");
        if (include) {
            auto arg=array(env,file.native());
            auto keep=env->CallBooleanMethod(owner,include,arg);
            env->DeleteLocalRef(arg);
            check(!env->ExceptionCheck(),"Archive filter failed");
            if (!keep) return;
        }
        struct stat st{};
        check(!lstat(file.c_str(),&st),"Cannot stat archive input");
        if (st.st_dev==destination.st_dev && st.st_ino==destination.st_ino) return;
        std::unique_ptr<archive_entry,decltype(&archive_entry_free)> entry(archive_entry_new(),archive_entry_free);
        auto p=entry.get();
        check(p,"Cannot create TAR entry");
        archive_entry_copy_stat(p,&st);
        archive_entry_set_pathname(p,name.c_str());
        if (!S_ISREG(st.st_mode)) archive_entry_set_size(p,0);
        if (S_ISLNK(st.st_mode)) archive_entry_set_symlink(p,fs::read_symlink(file).c_str());
        else check(S_ISDIR(st.st_mode)||S_ISREG(st.st_mode),"Unsupported archive input");
        check(archive_write_header(a,p)==ARCHIVE_OK,"Cannot write TAR header");
        if (S_ISREG(st.st_mode)) {
            Fd input(open(file.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW));
            check(bool(input),"Cannot open archive input");
            for (off_t left=st.st_size;left>0;) {
                ssize_t n=read(input.Get(),buffer.data(),std::min<off_t>(left,Block));
                if (n<0 && errno==EINTR) continue;
                check(n>0 && archive_write_data(a,buffer.data(),n)==n,"Cannot copy archive input");
                left-=n;
            }
        }
        check(archive_write_finish_entry(a)==ARCHIVE_OK,"Cannot finish TAR entry");
        if (S_ISDIR(st.st_mode)) for (auto& child:fs::directory_iterator(file))
            add(child.path(),name+"/"+child.path().filename().native());
    }
};
void create(JNIEnv* e,jobject owner,jobjectArray files,const fs::path& target,int codec,int level,bool filter) {
    Fd dir(open(target.parent_path().c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC));
    check(bool(dir),"Cannot open archive output directory");
    Output output(dir.Get());
    std::unique_ptr<archive,decltype(&archive_write_free)> writer(archive_write_new(),archive_write_free);
    auto a=writer.get();
    check(a && archive_write_set_format_gnutar(a)==ARCHIVE_OK,"Cannot start TAR writer");
    if (codec!=Tar) {
        check((codec==Xz ? archive_write_add_filter_xz(a) : archive_write_add_filter_zstd(a))==ARCHIVE_OK,
              "Codec unavailable");
        check(archive_write_set_filter_option(a,nullptr,"compression-level",std::to_string(level).c_str())==ARCHIVE_OK,
              "Invalid compression level");
    }
    archive_write_set_bytes_per_block(a,Block);
    archive_write_set_bytes_in_last_block(a,1);
    check(archive_write_open_fd(a,output.get())==ARCHIVE_OK,"Cannot open TAR writer");
    auto method=filter ? e->GetMethodID(e->GetObjectClass(owner),"include","([B)Z") : nullptr;
    check(!filter || method,"Missing filter");
    Writer w{e,owner,method,a};
    check(!fstat(output.get(),&w.destination),"Cannot stat output");
    for (jsize i=0;i<e->GetArrayLength(files);++i) {
        auto arg=static_cast<jbyteArray>(e->GetObjectArrayElement(files,i));
        fs::path file=path(e,arg);
        e->DeleteLocalRef(arg);
        w.add(file,clean(file.filename().native()));
    }
    check(archive_write_close(a)==ARCHIVE_OK,"Cannot finish archive");
    output.commit(target.filename().native(),0600,false);
}
}
}
#define TAR(name) Java_com_winlator_cmod_core_NativeArchive_##name
using namespace winlite::files;
extern "C" JNIEXPORT void JNICALL TAR(read)(JNIEnv* e,jobject o,jobject src,jbyteArray dest,jint codec,jint links,jboolean map) {
    try { extract(e,o,src,path(e,dest),codec,links,map); }
    catch (const std::exception& ex) { fail(e,ex.what()); }
}
extern "C" JNIEXPORT void JNICALL TAR(write)(JNIEnv* e,jobject o,jobjectArray inputs,jbyteArray dest,jint codec,jint level,jboolean filter) {
    try { create(e,o,inputs,path(e,dest),codec,level,filter); }
    catch (const std::exception& ex) { fail(e,ex.what()); }
}
