#include "lsfg_dll.h"
#include "files/io.h"

#define LSFG_FN(name) Java_com_winlator_cmod_lsfg_LosslessScaling_##name
extern "C" JNIEXPORT jint JNICALL LSFG_FN(nativeInstall)(JNIEnv* env,jclass,jbyteArray dll,jbyteArray dir) {
    try {
        auto source=winlite::files::path(env,dll);
        return lsfg_install(source,winlite::files::path(env,dir));
    } catch (...) { return LSFG_UNREADABLE_FILE; }
}
extern "C" JNIEXPORT jint JNICALL LSFG_FN(nativeInspect)(JNIEnv* env,jclass,jbyteArray file) {
    try {
        LsfgModuleSet set;
        int status=lsfg_load_modules(winlite::files::path(env,file).c_str(),set);
        return status | (int(set.variant)<<8);
    } catch (...) { return LSFG_CACHE_UNUSABLE; }
}
