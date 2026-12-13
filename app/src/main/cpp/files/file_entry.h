#pragma once
#include "file_access.h"

namespace winlite::files {
struct Entry {
    Fd parent;
    string name;
    // Open ancestors for traversal only. Android can grant search without listing.
    Entry(const string& full,bool create=false,const struct stat* exclude=nullptr,bool allowMissing=false) {
        check(full.starts_with('/') && full!="/","Expected a non-root path");
        parent.Reset(open("/",O_PATH|O_DIRECTORY|O_CLOEXEC));
        check(bool(parent),"Cannot open root");
        for (size_t pos=1;;) {
            auto end=full.find('/',pos);
            name=full.substr(pos,end-pos);
            check(!name.empty() && name!=".." && name!=".","Invalid path component");
            if (end==string::npos) break;
            auto descend=[&] {
                return openat(parent.Get(),name.c_str(),O_PATH|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
            };
            int child=descend();
            if (child<0 && errno==ENOENT && create) {
                check(!mkdirat(parent.Get(),name.c_str(),0771) || errno==EEXIST,"Cannot create parent");
                child=descend();
            }
            if (child<0 && errno==ENOENT && allowMissing) {
                parent.Reset();
                return;
            }
            check(child>=0,"Cannot open parent");
            parent.Reset(child);
            if (exclude) {
                struct stat st{};
                check(!fstat(child,&st) && (st.st_dev!=exclude->st_dev || st.st_ino!=exclude->st_ino),
                      "Destination inside source");
            }
            pos=end+1;
        }
    }
};
}
