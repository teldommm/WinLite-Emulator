#pragma once
#include "file_access.h"
#include <cwchar>
#include <cwctype>
#include <numeric>
#include <set>

namespace winlite::files::zip {
class RootFinder {
    using Text=std::wstring;
    std::vector<Text> ids;
    std::vector<std::pair<int,string>> hits;
    std::vector<size_t> row;

    static Text normalize(string_view name) {
        Text result;
        std::mbstate_t state{};
        while (!name.empty()) {
            wchar_t c{};
            size_t n=std::mbrtowc(&c,name.data(),name.size(),&state);
            if (!n || n>name.size()) return {};
            if (std::iswalnum(c)) result+=std::towlower(c);
            name.remove_prefix(n);
        }
        return result;
    }
    int score(const Text& id,const Text& name) {
        if (id==name) return 100;
        if (id.find(name)!=id.npos || name.find(id)!=name.npos) return 70;
        auto limit=std::max(id.size(),name.size())*15/100;
        if (std::max(id.size(),name.size())-std::min(id.size(),name.size())>limit) return 0;
        row.resize(name.size()+1);
        std::iota(row.begin(),row.end(),size_t{0});
        for (auto c:id) {
            auto diagonal=row[0]++;
            for (size_t j=1;j<row.size();++j) {
                auto above=row[j];
                row[j]=std::min({above+1,row[j-1]+1,diagonal+(c!=name[j-1])});
                diagonal=above;
            }
        }
        return row.back()<=limit ? 50 : 0;
    }
    void descend(int parent,const char* folder,const string& prefix,bool second) {
        struct stat st{};
        if (fstatat(parent,folder,&st,AT_SYMLINK_NOFOLLOW) || !S_ISDIR(st.st_mode)) return;
        children(parent,folder,[&](int dir,const char* child) {
            if (fstatat(dir,child,&st,AT_SYMLINK_NOFOLLOW) || !S_ISDIR(st.st_mode)) return true;
            auto key=normalize(child);
            int best=0;
            if (!key.empty()) for (const auto& id:ids) best=std::max(best,score(id,key));
            auto relative=prefix+"/"+child;
            if (best) hits.emplace_back(best,relative);
            if (second) descend(dir,child,relative,false);
            return true;
        });
    }
public:
    void identify(string_view raw) {
        auto key=normalize(raw);
        if (!key.empty() && std::find(ids.begin(),ids.end(),key)==ids.end()) ids.push_back(std::move(key));
    }
    string search(const string& profile) {
        if (ids.empty()) return {};
        Fd root(open(profile.c_str(),directory));
        check(bool(root),"Cannot open save profile");
        for (string base:{"Documents/My Games","Saved Games","AppData/Roaming","Documents",
                          "AppData/Local","AppData/LocalLow","Public Documents"}) {
            auto slash=base.find('/');
            if (slash==base.npos) descend(root.Get(),base.c_str(),base,true);
            else {
                Fd parent(openat(root.Get(),base.substr(0,slash).c_str(),directory));
                if (parent) descend(parent.Get(),base.c_str()+slash+1,base,true);
            }
        }
        std::stable_sort(hits.begin(),hits.end(),[](const auto& a,const auto& b){return a.first>b.first;});
        std::set<string,std::less<>> accepted;
        string result;
        for (const auto& hit:hits) {
            string_view part=hit.second;
            bool nested=false;
            while (!part.empty()) {
                if (accepted.contains(part)) { nested=true; break; }
                auto slash=part.rfind('/');
                if (slash==part.npos) break;
                part=part.substr(0,slash);
            }
            if (nested) continue;
            accepted.insert(hit.second);
            if (!result.empty()) result+='\0';
            result+=hit.second;
        }
        return result;
    }
};
}
