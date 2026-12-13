#pragma once
#include "native_io.h"

namespace winlite::files {
// Retain the previous inode until the whole batch succeeds. All directory
// descriptors are borrowed and must outlive the transaction.
class Replacements {
    struct Undo { int dir; string name, saved; };
    std::vector<Undo> undo;
    bool done{};
    void remember(int dir, const string& name) {
        undo.push_back({dir,name,temporaryName()});
        auto& step=undo.back();
        if (linkat(dir,name.c_str(),dir,step.saved.c_str(),0)==0) return;
        if (errno==ENOENT) step.saved.clear();
        else {
            undo.pop_back();
            throw std::runtime_error("Cannot preserve previous file");
        }
    }
public:
    Replacements()=default;
    Replacements(const Replacements&)=delete;
    Replacements& operator=(const Replacements&)=delete;
    ~Replacements() {
        for (auto i=undo.rbegin();i!=undo.rend();++i) {
            if (i->saved.empty()) {
                if (!done) unlinkat(i->dir,i->name.c_str(),0);
            } else {
                // A failed rollback must leave the saved inode recoverable.
                if (!done && renameat(i->dir,i->saved.c_str(),i->dir,i->name.c_str())) continue;
                unlinkat(i->dir,i->saved.c_str(),0);
            }
        }
    }
    void publish(int dir,const string& name,Output& output) {
        remember(dir,name);
        output.commit(name,0600,true);
    }
    void erase(int dir,const string& name) {
        remember(dir,name);
        if (!undo.back().saved.empty())
            check(unlinkat(dir,name.c_str(),0)==0,"Cannot remove file");
    }
    void backup(int from,int to,const string& name) {
        undo.push_back({to,name,{}});
        if (linkat(from,name.c_str(),to,name.c_str(),0)) {
            undo.pop_back();
            throw std::runtime_error("Cannot back up DLL");
        }
    }
    void restore(int from,int to,const string& name) {
        remember(to,name);
        remember(from,name);
        check(!undo.back().saved.empty() &&
              renameat(from,name.c_str(),to,name.c_str())==0,"Cannot restore DLL");
    }
    void commit() noexcept { done=true; }
};
}
