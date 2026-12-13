#pragma once
#include "file_entry.h"

namespace winlite::files {
inline struct stat statusOf(const Entry& file) {
    struct stat st{};
    if (!file.parent) return st;
    if (fstatat(file.parent.Get(),file.name.c_str(),&st,AT_SYMLINK_NOFOLLOW))
        check(errno==ENOENT,"Cannot inspect installation file");
    return st;
}

inline void installCopy(const Entry& src,const Entry& dst) {
    struct stat st{};
    auto input=regular(src.parent.Get(),src.name.c_str(),st);
    Output out(dst.parent.Get());
    std::vector<char> buf(Block);
    while (auto n=readBlock(input.Get(),buf.data(),buf.size())) writeAll(out.get(),buf.data(),n);
    verify(input.Get(),st);
    out.commit(dst.name,st.st_mode&0777,false);
}
}
