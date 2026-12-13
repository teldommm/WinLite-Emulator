#pragma once
#include "native_io.h"
namespace winlite::files {
inline string clean(string_view input) {
    check(!input.starts_with('/') && input.size()<4096,"Invalid archive path");
    string result;
    while (!input.empty()) {
        auto end=input.find('/');
        auto part=input.substr(0,end);
        check(part!=".." && part.size()<=255,"Invalid archive component");
        if (!part.empty() && part!=".") {
            if (!result.empty()) result+='/';
            result+=part;
        }
        if (end==input.npos) break;
        input.remove_prefix(end+1);
    }
    return result;
}
// Resolve each component from an already opened directory. Never traverse
// symlinks, including links created by earlier entries in this archive.
inline Fd parent(int root,string& leaf,bool create=true,std::vector<string>* created=nullptr) {
    Fd fd(openat(root,".",O_RDONLY|O_DIRECTORY|O_CLOEXEC));
    check(bool(fd),"Cannot open extraction root");
    size_t pos=0, slash;
    while ((slash=leaf.find('/',pos))!=string::npos) {
        auto segment=leaf.substr(pos,slash-pos);
        if (create) {
            if (mkdirat(fd.Get(),segment.c_str(),0771)==0) {
                if (created) created->emplace_back(leaf,0,slash);
            } else check(errno==EEXIST,"Cannot create directory");
        }
        fd.Reset(openat(fd.Get(),segment.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
        check(bool(fd),"Invalid parent directory");
        pos=slash+1;
    }
    leaf.erase(0,pos);
    return fd;
}
}
