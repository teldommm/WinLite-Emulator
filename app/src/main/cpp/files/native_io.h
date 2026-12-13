#pragma once
#include "base/owned_descriptor.h"
#include <atomic>
#include <algorithm>
#include <span>
#include <vector>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace winlite::files {
using Fd = ludashi::x11::OwnedDescriptor;
using std::string;
using std::string_view;

inline void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}
inline void writeAll(int fd, const char* bytes, size_t count) {
    while (count) {
        ssize_t n=write(fd,bytes,count);
        if (n<0 && errno==EINTR) continue;
        check(n>0,"File write failed");
        bytes+=n;
        count-=n;
    }
}
inline string temporaryName() {
    static std::atomic_uint64_t serial{};
    return ".winlite-"+std::to_string(getpid())+"-"+std::to_string(++serial);
}
// The temporary file lives in the destination directory. Only a successful close
// can publish it. The caller retains the directory descriptor until destruction.
class Output {
    int dir;
    string name;
    Fd fd;
public:
    explicit Output(int parent,bool readable=false) : dir(parent) {
        for (int i=0;i<64;++i) {
            name=temporaryName();
            fd.Reset(openat(dir,name.c_str(),(readable ? O_RDWR : O_WRONLY)|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600));
            if (fd) return;
            check(errno==EEXIST,"Cannot create temporary file");
        }
        throw std::runtime_error("Cannot reserve temporary file");
    }
    ~Output() { if (!name.empty()) unlinkat(dir,name.c_str(),0); }
    int get() const { return fd.Get(); }
    void commit(const string& target, mode_t mode, bool sync) {
        if (fchmod(get(),mode)<0) check(!sync && (errno==EPERM || errno==EOPNOTSUPP),"Cannot set file mode");
        if (sync) check(fsync(get())==0,"File sync failed");
        check(close(fd.Take())==0,"File close failed");
        check(renameat(dir,name.c_str(),dir,target.c_str())==0,"File replacement failed");
        name.clear();
    }
};
inline size_t readBlock(int fd,char* data,size_t count) {
    ssize_t n;
    do { n=read(fd,data,count); } while (n<0 && errno==EINTR);
    check(n>=0,"Read failed");
    return size_t(n);
}
template<class Match>
bool scanFile(int fd,std::span<char> buffer,size_t overlap,Match match) {
    check(buffer.size()>overlap,"Insufficient scan buffer");
    size_t carry=0,offset=0;
    while (auto n=readBlock(fd,buffer.data()+carry,buffer.size()-carry)) {
        string_view chunk(buffer.data(),carry+n);
        if (match(chunk,offset-carry)) return true;
        offset+=n;
        carry=std::min(overlap,chunk.size());
        memmove(buffer.data(),chunk.data()+chunk.size()-carry,carry);
    }
    return false;
}
}
