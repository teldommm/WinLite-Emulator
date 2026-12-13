#include "lsfg_dll.h"
#include "lsfg_dxbc.h"
#include "files/pe_resources.h"
#include "files/replacements.h"
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <tuple>

namespace {
using namespace winlite::files;
constexpr uint32_t Magic=0x4746534c, Version=2, Spirv=0x07230203;
constexpr size_t MaxModule=64u<<20, MaxCache=256u<<20;
using Resources=std::array<pe::Resource,LSFG_SHADER_PERF_LAST+99>;
using Words=std::span<uint32_t>;

struct Decoration { uint32_t target, value; size_t index; };
struct Scanner {
    std::vector<Decoration> bindings, sets;
    bool scan(Words words,bool renumber) {
        if (words.size()<5 || words[0]!=Spirv || !words[3] || words[4]) return false;
        bindings.clear();
        sets.clear();
        bool function=false, compute=false, end=false;
        for (size_t i=5;i<words.size();) {
            uint32_t n=words[i]>>16, op=words[i]&0xffff;
            if (!n || n>words.size()-i) return false;
            if (op==15 && n>=4 && words[i+1]==5) compute=true;
            if (op==54) function=true;
            if (op==56) end=true;
            if (!function && op==71) {
                if (n<3) return false;
                uint32_t kind=words[i+2];
                if (kind==33 || kind==34) {
                    if (n!=4 || words[i+1]>=words[3]) return false;
                    if (renumber) {
                        auto& list=kind==33 ? bindings : sets;
                        if (list.size()>=65536) return false;
                        list.push_back({words[i+1],words[i+3],i+3});
                    }
                }
            }
            i+=n;
        }
        if (!compute || !function || !end) return false;
        if (bindings.empty()) return true;
        std::ranges::sort(sets,{},&Decoration::target);
        for (auto& b:bindings) {
            auto it=std::ranges::lower_bound(sets,b.target,{},&Decoration::target);
            b.target=(it!=sets.end() && it->target==b.target) ? it->value : 0;
        }
        std::ranges::sort(bindings,[](const auto& a,const auto& b) {
            return std::tie(a.target,a.value,a.index)<std::tie(b.target,b.value,b.index);
        });
        for (uint32_t i=0;i<bindings.size();++i) words[bindings[i].index]=i;
        return true;
    }
};

struct Import {
    pe::Image image;
    Resources resources{};
    Scanner scanner;
    std::vector<uint32_t> scratch;
    explicit Import(const string& path):image(path,2*MaxCache+(32u<<20)) {
        image.resources([](uint32_t type){return type==10;},[&](uint32_t,pe::Resource r) {
            if (r.id<resources.size() && !resources[r.id].size) resources[r.id]=r;
        });
    }
    bool complete(uint32_t offset) {
        for (auto id:LsfgIds) {
            auto r=resources[id+offset];
            if (r.size<(offset ? 20u : 32u) || r.size>MaxModule || (offset && r.size%4)) return false;
            uint32_t magic{};
            image.readInto(image.map(r.rva,r.size),{reinterpret_cast<uint8_t*>(&magic),4});
            if (magic!=(offset ? Spirv : 0x43425844u)) return false;
        }
        return true;
    }
    void build(Output& file,LsfgVariant variant,uint32_t offset) {
        size_t total=0;
        auto write=[&](std::span<const uint32_t> data) {
            total+=data.size_bytes();
            check(total<=MaxCache,"Shader cache too large");
            writeAll(file.get(),reinterpret_cast<const char*>(data.data()),data.size_bytes());
        };
        write(std::array<uint32_t,4>{Magic,Version,LSFG_SHADER_COUNT,uint32_t(variant)});
        for (auto id:LsfgIds) {
            auto r=resources[id+offset];
            scratch.resize((r.size+3)/4);
            auto* data=reinterpret_cast<uint8_t*>(scratch.data());
            image.readInto(image.map(r.rva,r.size),{data,r.size});
            Words words=scratch;
            std::unique_ptr<uint32_t,decltype(&std::free)> translated(nullptr,&std::free);
            if (variant==LSFG_VARIANT_DXBC) {
                uint32_t* result=nullptr;
                uint32_t count=0;
                bool ok=lsfg_translate_dxbc(data,r.size,&result,&count);
                translated.reset(result);
                if (!ok || !result || count>MaxModule/4) throw LSFG_TRANSLATION_FAILED;
                words={result,count};
            }
            if (!scanner.scan(words,variant!=LSFG_VARIANT_DXBC)) throw LSFG_INVALID_SHADERS;
            write(std::array<uint32_t,2>{id,uint32_t(words.size())});
            write(words);
        }
    }
};
}

LsfgStatus lsfg_install(const std::string& dll,const std::string& directory) noexcept {
    try {
        Import source(dll);
        bool fp32=source.complete(98), fp16=source.complete(49);
        if (!fp32 && !fp16 && !source.complete(0)) return LSFG_MISSING_SHADERS;
        Fd dir(open(directory.c_str(),O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW));
        if (!dir) return LSFG_CACHE_UNUSABLE;
        Replacements changes;
        auto publish=[&](const string& name,LsfgVariant variant,uint32_t offset) {
            if (variant==LSFG_VARIANT_NONE) {
                changes.erase(dir.Get(),name);
                return;
            }
            Output cache(dir.Get());
            source.build(cache,variant,offset);
            changes.publish(dir.Get(),name,cache);
        };
        publish("shaders-fp32.cache",fp32 ? LSFG_VARIANT_FP32 :
                (fp16 ? LSFG_VARIANT_NONE : LSFG_VARIANT_DXBC),fp32 ? 98 : 0);
        publish("shaders-fp16.cache",fp16 ? LSFG_VARIANT_FP16 : LSFG_VARIANT_NONE,49);
        changes.commit();
        return LSFG_OK;
    } catch (LsfgStatus status) { return status; }
      catch (pe::MissingResources&) { return LSFG_MISSING_SHADERS; }
      catch (pe::Unreadable&) { return LSFG_UNREADABLE_FILE; }
      catch (pe::Invalid&) { return LSFG_NOT_PORTABLE_EXECUTABLE; }
      catch (...) { return LSFG_CACHE_UNUSABLE; }
}

LsfgStatus lsfg_load_modules(const char* path,LsfgModuleSet& out) noexcept {
    out=LsfgModuleSet{};
    try {
        Fd fd(open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
        if (!fd) return errno==ENOENT ? LSFG_NOT_INSTALLED : LSFG_CACHE_UNUSABLE;
        struct stat st{};
        if (fstat(fd.Get(),&st) || !S_ISREG(st.st_mode) || st.st_size<16 ||
            uint64_t(st.st_size)>MaxCache || st.st_size%4) return LSFG_CACHE_UNUSABLE;
        LsfgModuleSet set;
        set.storage.resize(st.st_size/4);
        auto* data=reinterpret_cast<char*>(set.storage.data());
        for (off_t pos=0;pos<st.st_size;) {
            auto n=read(fd.Get(),data+pos,st.st_size-pos);
            if (n<0 && errno==EINTR) continue;
            if (n<=0) return LSFG_CACHE_UNUSABLE;
            pos+=n;
        }
        Words words=set.storage;
        if (words[0]!=Magic || words[1]!=Version || words[2]!=LsfgIds.size() ||
            words[3]<LSFG_VARIANT_FP16 || words[3]>LSFG_VARIANT_DXBC) return LSFG_CACHE_UNUSABLE;
        set.variant=LsfgVariant(words[3]);
        words=words.subspan(4);
        Scanner scanner;
        for (size_t i=0;i<LsfgIds.size();++i) {
            if (words.size()<2 || words[0]!=LsfgIds[i]) return LSFG_CACHE_UNUSABLE;
            uint32_t count=words[1];
            words=words.subspan(2);
            if (count>MaxModule/4 || count>words.size() || !scanner.scan(words.first(count),false))
                return LSFG_CACHE_UNUSABLE;
            set.modules[i]={LsfgIds[i],words.data(),count};
            words=words.subspan(count);
        }
        if (!words.empty()) return LSFG_CACHE_UNUSABLE;
        out=std::move(set);
        return LSFG_OK;
    } catch (...) { return LSFG_CACHE_UNUSABLE; }
}
