#include "../native_handles.h"
#include "input_runtime.h"
#include <jni.h>

using winlite::input::Runtime;
using winlite::input::Packet;
#define INPUT_JNI(method) Java_com_winlator_cmod_winhandler_WinHandler_##method

static winlite::NativeHandles<Runtime, winlite::Resource::Input> runtimes;
extern "C" JNIEXPORT jlong JNICALL INPUT_JNI(nativeCreate)(JNIEnv*, jclass) {
    try { return runtimes.create(); } catch (...) { return 0; }
}
extern "C" JNIEXPORT jboolean JNICALL INPUT_JNI(nativeStart)(JNIEnv*, jclass, jlong h, jlong id) {
    auto runtime = runtimes.get(h);
    return runtime && runtime->start(id);
}
extern "C" JNIEXPORT void JNICALL INPUT_JNI(nativeMouse)(JNIEnv*, jclass, jlong h,
        jint flags, jfloat x, jfloat y, jint wheel) {
    if (auto runtime = runtimes.get(h)) runtime->mouse(flags, x, y, wheel);
}
extern "C" JNIEXPORT jboolean JNICALL INPUT_JNI(nativeCommand)(JNIEnv* env, jclass,
        jlong h, jbyteArray bytes, jint n) {
    if (n <= 0 || n > 64 || n > env->GetArrayLength(bytes)) return false;
    Packet p{};
    env->GetByteArrayRegion(bytes, 0, n, reinterpret_cast<jbyte*>(p.data()));
    auto runtime = runtimes.get(h);
    return runtime && runtime->command(p);
}
extern "C" JNIEXPORT jint JNICALL INPUT_JNI(nativePoll)(JNIEnv* env, jclass, jlong h, jbyteArray bytes) {
    Packet p;
    auto runtime = runtimes.get(h);
    if (!runtime) return 0;
    int n = runtime->poll(p);
    if (n) env->SetByteArrayRegion(bytes, 0, n, reinterpret_cast<const jbyte*>(p.data()));
    return n;
}
extern "C" JNIEXPORT void JNICALL INPUT_JNI(nativeEnable)(JNIEnv*, jclass, jlong h, jboolean enabled) {
    if (auto runtime = runtimes.get(h)) runtime->enable(enabled);
}
extern "C" JNIEXPORT void JNICALL INPUT_JNI(nativeStop)(JNIEnv*, jclass, jlong h) {
    if (auto runtime = runtimes.get(h)) runtime->stop();
}
extern "C" JNIEXPORT void JNICALL INPUT_JNI(nativeDestroy)(JNIEnv*, jclass, jlong h) {
    if (auto runtime = runtimes.take(h)) runtime->stop();
}
extern "C" JNIEXPORT jbyteArray JNICALL INPUT_JNI(nativeTakeProcesses)(JNIEnv* env, jclass, jlong h) {
    auto runtime = runtimes.get(h);
    if (!runtime) return nullptr;
    auto snapshot = runtime->takeProcesses();
    if (!snapshot) return nullptr;
    auto bytes = env->NewByteArray(jsize(snapshot->size()));
    if (bytes && !snapshot->empty()) env->SetByteArrayRegion(bytes,0,jsize(snapshot->size()),
            reinterpret_cast<const jbyte*>(snapshot->data()));
    return bytes;
}
extern "C" JNIEXPORT void JNICALL INPUT_JNI(nativeCancelProcesses)(JNIEnv*, jclass, jlong h) {
    if (auto runtime = runtimes.get(h)) runtime->cancelProcesses();
}
