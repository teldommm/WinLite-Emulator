#include "install_io.h"
#include <set>
#include <strings.h>

using namespace winlite::files;
#define STEAM(name) Java_com_winlator_cmod_steam_SteamGoldberg_##name
namespace {
constexpr string_view suffix=".winlite-original";

bool api(const string& name) {
    return !strcasecmp(name.c_str(),"steam_api.dll") || !strcasecmp(name.c_str(),"steam_api64.dll");
}

void collect(int parent,const char* dir,const string& prefix,std::set<string>& files,unsigned depth) {
    check(depth<256,"Game directory nesting too deep");
    children(parent,dir,[&](int fd,const char* name) {
        struct stat st{};
        if (fstatat(fd,name,&st,AT_SYMLINK_NOFOLLOW)) {
            check(errno==ENOENT,"Cannot inspect game file");
            return true;
        }
        if (S_ISDIR(st.st_mode)) collect(fd,name,prefix+name+"/",files,depth+1);
        if (S_ISREG(st.st_mode)) {
            string leaf=name;
            if (leaf.ends_with(suffix)) leaf.resize(leaf.size()-suffix.size());
            if (api(leaf)) files.insert(prefix+leaf);
        }
        return true;
    });
}

std::set<string> scan(const string& root) {
    Entry game(root,false,nullptr,true);
    std::set<string> result;
    if (S_ISDIR(statusOf(game).st_mode))
        collect(game.parent.Get(),game.name.c_str(),root+"/",result,0);
    return result;
}
}

extern "C" JNIEXPORT jbyteArray JNICALL STEAM(findApis)(JNIEnv* e,jobject,jbyteArray root) try {
    string names;
    for (const auto& file:scan(path(e,root))) names.append(file).push_back(0);
    return array(e,names);
} catch (const std::exception& ex) { fail(e,ex.what()); return nullptr; }

extern "C" JNIEXPORT void JNICALL STEAM(restoreApis)(JNIEnv* e,jobject,jbyteArray root,jboolean cleanup) try {
    for (const auto& file:scan(path(e,root))) {
        Entry saved(file+string(suffix));
        if (!S_ISREG(statusOf(saved).st_mode)) continue;
        if (cleanup) {
            check(!unlinkat(saved.parent.Get(),saved.name.c_str(),0),"Cannot remove Steam backup");
        } else {
            Entry dst(file);
            installCopy(saved,dst);
        }
    }
} catch (const std::exception& ex) { fail(e,ex.what()); }

extern "C" JNIEXPORT void JNICALL STEAM(prepareApi)(
        JNIEnv* e,jobject,jbyteArray target,jbyteArray bundle,jint id) try {
    auto file=path(e,target);
    Entry dll(file),saved(file+string(suffix));
    check(api(dll.name) && S_ISREG(statusOf(dll).st_mode),"Invalid Steam DLL");
    auto mode=statusOf(saved).st_mode;
    if (!mode) installCopy(dll,saved);
    else check(S_ISREG(mode),"Invalid Steam backup");
    bool x64=!strcasecmp(dll.name.c_str(),"steam_api64.dll");
    Entry src(path(e,bundle)+(x64 ? "/regular/x64/steam_api64.dll" : "/regular/x86/steam_api.dll"));
    installCopy(src,dll);
    string value=std::to_string(id);
    Output out(dll.parent.Get());
    writeAll(out.get(),value.data(),value.size());
    out.commit("steam_appid.txt",0600,false);
} catch (const std::exception& ex) { fail(e,ex.what()); }
