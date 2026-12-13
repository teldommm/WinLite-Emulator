#pragma once
#include "io.h"
#include <dirent.h>
#include <memory>

namespace winlite::files {
constexpr int directory=O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW;
inline bool same(const struct stat& a,const struct stat& b) {
    return a.st_dev==b.st_dev && a.st_ino==b.st_ino;
}
inline Fd regular(int dir,const char* name,struct stat& st) {
    Fd f(openat(dir,name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
    check(f && !fstat(f.Get(),&st) && S_ISREG(st.st_mode),"Cannot open regular file");
    return f;
}

inline void exact(int fd,char* data,size_t count) {
    while (count) {
        auto n=readBlock(fd,data,count);
        check(n!=0,"Unexpected end of file");
        data+=n;
        count-=n;
    }
}
inline void verify(int fd,const struct stat& initial) {
    struct stat st{};
    char extra;
    check(!readBlock(fd,&extra,1) && !fstat(fd,&st) && initial.st_size==st.st_size &&
          initial.st_mtim.tv_sec==st.st_mtim.tv_sec && initial.st_mtim.tv_nsec==st.st_mtim.tv_nsec,
          "Source changed during transfer");
}
struct CloseDir { void operator()(DIR* d) const { closedir(d); } };
template<class Visit>
void children(int dir,const char* name,Visit visit) {
    Fd fd(openat(dir,name,directory));
    check(bool(fd),"Cannot open directory");
    std::unique_ptr<DIR,CloseDir> listing(fdopendir(fd.Get()));
    check(bool(listing),"Cannot list directory");
    int current=fd.Take();
    for (;;) {
        errno=0;
        auto* item=readdir(listing.get());
        if (!item) {
            check(errno==0,"Directory read failed");
            break;
        }
        string_view n=item->d_name;
        if (n!="." && n!=".." && !visit(current,item->d_name)) break;
    }
}
inline bool equalFiles(int left,const char* a,int right,const char* b) {
    struct stat x{},y{};
    auto f=regular(left,a,x);
    auto g=regular(right,b,y);
    if (x.st_size!=y.st_size) return false;
    if (same(x,y)) return true;
    std::vector<char> buf(std::min<off_t>(x.st_size,Block/2)*2);
    for (off_t left=x.st_size;left>0;) {
        size_t n=std::min<off_t>(left,Block/2);
        exact(f.Get(),buf.data(),n);
        exact(g.Get(),buf.data()+n,n);
        if (memcmp(buf.data(),buf.data()+n,n)) return false;
        left-=n;
    }
    verify(f.Get(),x);
    verify(g.Get(),y);
    return true;
}
}
