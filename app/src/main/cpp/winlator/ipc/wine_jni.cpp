#include "../../native_handles.h"
#include "wine_server.h"
#include <jni.h>
#include <memory>

namespace {
using namespace winlite::ipc;
// The calling Java thread stays attached for the lifetime of the loop.
struct AndroidBridge final : Bridge {
    JNIEnv* env;
    jobject owner;
    jmethodID method;
    AndroidBridge(JNIEnv* e, jobject o) : env(e), owner(o) {
        auto type = env->GetObjectClass(owner);
        method = type ? env->GetMethodID(type,"dispatch","(I[B)[B") : nullptr;
        if (type) env->DeleteLocalRef(type);
    }
    bool dispatch(Command op, std::span<const uint8_t> data, Bytes& result) override {
        auto input = env->NewByteArray(data.size());
        if (input && !data.empty())
            env->SetByteArrayRegion(input,0,data.size(),reinterpret_cast<const jbyte*>(data.data()));
        jbyteArray reply = nullptr;
        if (input && !env->ExceptionCheck())
            reply = static_cast<jbyteArray>(env->CallObjectMethod(owner,method,jint(op),input));
        if (input) env->DeleteLocalRef(input);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        if (!reply) return op != ReadClipboard;
        auto n = env->GetArrayLength(reply);
        bool ok = size_t(n) <= MaxText-2;
        if (ok && n) {
            result.resize(n);
            env->GetByteArrayRegion(reply,0,n,reinterpret_cast<jbyte*>(result.data()));
        }
        env->DeleteLocalRef(reply);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return ok;
    }
};

}
#define WINE(name) Java_com_winlator_cmod_core_WineRequestHandler_##name
static winlite::NativeHandles<WineServer, winlite::Resource::Wine> servers;
extern "C" JNIEXPORT jlong JNICALL WINE(nativeCreate)(JNIEnv*,jclass) {
    try {
        auto s = std::make_shared<WineServer>();
        return s->start() ? servers.add(std::move(s)) : 0;
    } catch (...) { return 0; }
}
extern "C" JNIEXPORT jboolean JNICALL WINE(nativeRun)(JNIEnv* e,jobject o,jlong h) {
    try {
        auto server = servers.get(h);
        if (!server) return false;
        AndroidBridge bridge(e,o);
        return bridge.method && server->run(bridge);
    } catch (...) { return false; }
}
extern "C" JNIEXPORT void JNICALL WINE(nativeStop)(JNIEnv*,jclass,jlong h) { if (auto s = servers.get(h)) s->stop(); }
extern "C" JNIEXPORT void JNICALL WINE(nativeDestroy)(JNIEnv*,jclass,jlong h) { if (auto s = servers.take(h)) s->stop(); }
