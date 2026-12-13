#include "install_io.h"
#include "integrity.h"
#include "archive_path.h"
#include <strings.h>

using namespace winlite::files;
#define PREFIX(name) Java_com_winlator_cmod_components_offline_PrefixPlacer_##name

namespace {
bool matchesName(JNIEnv* e,jclass type,const string& name,const char* other) {
    if (!strcasecmp(name.c_str(),other)) return true;
    auto ascii=[](string_view s) {
        return std::all_of(s.begin(),s.end(),[](unsigned char c){return c<128;});
    };
    if (ascii(name) && ascii(other)) return false;
    auto compare=e->GetStaticMethodID(type,"sameName","([B[B)Z");
    check(compare,"Missing Unicode comparison");
    auto a=array(e,name);
    auto b=array(e,other);
    auto equal=e->CallStaticBooleanMethod(type,compare,a,b);
    e->DeleteLocalRef(a);
    e->DeleteLocalRef(b);
    check(!e->ExceptionCheck(),"Name comparison failed");
    return equal;
}
}

extern "C" JNIEXPORT jbyteArray JNICALL PREFIX(resolvePath)(
        JNIEnv* e,jclass type,jbyteArray prefix,jbyteArray relative) try {
    string result=path(e,prefix), rel=path(e,relative);
    check(clean(rel)==rel,"Invalid component path");
    Fd dir(open(result.c_str(),directory));
    check(dir || errno==ENOENT,"Cannot open prefix");
    for (size_t pos=0;;) {
        auto end=rel.find('/',pos);
        auto part=rel.substr(pos,end-pos);
        struct stat st{};
        if (dir && fstatat(dir.Get(),part.c_str(),&st,AT_SYMLINK_NOFOLLOW)) {
            check(errno==ENOENT,"Cannot inspect prefix");
            children(dir.Get(),".",[&](int,const char* name) {
                if (!matchesName(e,type,part,name)) return true;
                part=name;
                return false;
            });
        }
        result+="/"+part;
        if (end==string::npos) break;
        if (dir) {
            int child=openat(dir.Get(),part.c_str(),directory);
            check(child>=0 || errno==ENOENT,"Invalid component directory");
            dir.Reset(child);
        }
        pos=end+1;
    }
    return array(e,result);
} catch (const std::exception& ex) { fail(e,ex.what()); return nullptr; }

extern "C" JNIEXPORT jboolean JNICALL PREFIX(install)(
        JNIEnv* e,jclass,jbyteArray source,jbyteArray target) try {
    Entry src(path(e,source)),dst(path(e,target),true);
    if (S_ISREG(statusOf(dst).st_mode) &&
        equalFiles(src.parent.Get(),src.name.c_str(),dst.parent.Get(),dst.name.c_str())) return false;
    installCopy(src,dst);
    return true;
} catch (const std::exception& ex) { fail(e,ex.what()); return false; }

extern "C" JNIEXPORT void JNICALL PREFIX(backup)(
        JNIEnv* e,jclass,jbyteArray source,jbyteArray target) try {
    Entry src(path(e,source)),dst(path(e,target),true);
    check(S_ISREG(statusOf(src).st_mode),"Invalid backup source");
    if (linkat(src.parent.Get(),src.name.c_str(),dst.parent.Get(),dst.name.c_str(),0)) {
        check(errno!=EEXIST,"Backup already exists");
        installCopy(src,dst);
    }
} catch (const std::exception& ex) { fail(e,ex.what()); }

extern "C" JNIEXPORT jboolean JNICALL PREFIX(rollback)(
        JNIEnv* e,jclass,jbyteArray target,jbyteArray backup,jbyteArray link,
        jlong size,jbyteArray hash,jlong mtime) try {
    auto full=path(e,target);
    Entry current(full,false,nullptr,true);
    auto st=statusOf(current);
    if (st.st_mode && !S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode)) return false;
    if (size!=-2) {
        if ((S_ISREG(st.st_mode) ? st.st_size : -1)!=size) return false;
        if (size>=0) {
            if (hash) {
                if (fileHash(current.parent.Get(),current.name.c_str())!=bytes(e,hash)) return false;
            } else if (mtime!=-1 && st.st_mtime!=mtime) return false;
        }
    }
    if (!backup && !link) {
        if (S_ISREG(st.st_mode))
            check(!unlinkat(current.parent.Get(),current.name.c_str(),0),"Cannot remove component");
        return true;
    }
    Entry dst(full,true);
    int dir=dst.parent.Get();
    if (backup) {
        Entry src(path(e,backup),false,nullptr,true);
        if (!S_ISREG(statusOf(src).st_mode)) return false;
        check(!renameat(src.parent.Get(),src.name.c_str(),dir,dst.name.c_str()),"Cannot restore component");
    } else {
        auto tmp=temporaryName();
        check(!symlinkat(path(e,link).c_str(),dir,tmp.c_str()),"Cannot create Wine link");
        if (renameat(dir,tmp.c_str(),dir,dst.name.c_str())) {
            unlinkat(dir,tmp.c_str(),0);
            throw std::runtime_error("Cannot restore Wine link");
        }
    }
    return true;
} catch (const std::exception& ex) { fail(e,ex.what()); return false; }
