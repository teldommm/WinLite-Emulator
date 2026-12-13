#include "../../native_handles.h"
#include "core/sysv_server.h"
#include <jni.h>
#include <cerrno>
#include <cstring>
#include <memory>

#define SHM_JNI(name) Java_com_winlator_cmod_xenvironment_components_SysVSharedMemoryComponent_##name
using ludashi::x11::SysvServer;

static winlite::NativeHandles<SysvServer, winlite::Resource::SysV> servers;
extern "C" JNIEXPORT jlong JNICALL SHM_JNI(nativeStart)(JNIEnv* env, jclass, jstring path) {
    auto text = env->GetStringUTFChars(path, nullptr);
    if (!text) return 0;
    std::shared_ptr<SysvServer> server;
    try {
        server = std::make_shared<SysvServer>(text);
    } catch (const std::bad_alloc&) {}
    env->ReleaseStringUTFChars(path, text);
    int error = server ? server->Start() : ENOMEM;
    if (!error) {
        try { return servers.add(std::move(server)); }
        catch (const std::exception&) { error = ENOMEM; }
    }
    auto type = env->FindClass("java/lang/IllegalStateException");
    if (type) env->ThrowNew(type, strerror(error));
    return 0;
}

extern "C" JNIEXPORT void JNICALL SHM_JNI(nativeStop)(JNIEnv*, jclass, jlong handle) {
    servers.take(handle);
}
