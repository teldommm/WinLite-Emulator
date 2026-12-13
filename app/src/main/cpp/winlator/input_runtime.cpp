#include "../native_handles.h"
#include "guest_protocol.h"
#include <jni.h>
#include <string>

using winlite::input::Runtime;
using winlite::input::Packet;
#define INPUT_JNI(method) Java_com_winlator_cmod_winhandler_WinHandler_##method

static winlite::NativeHandles<Runtime, winlite::Resource::Input> runtimes;
extern "C" JNIEXPORT jlong JNICALL INPUT_JNI(nativeCreate)(JNIEnv*, jclass) {
    try { return runtimes.create(); } catch (...) { return 0; }
}
extern "C" JNIEXPORT jint JNICALL INPUT_JNI(nativeStart)(JNIEnv*, jclass, jlong h, jlong id, jboolean rumble) {
    auto runtime = runtimes.get(h);
    if (!runtime || !runtime->start(id)) return 0;
    return rumble && !runtime->startRumble() ? 2 : 1;
}
extern "C" JNIEXPORT void JNICALL INPUT_JNI(nativeMouse)(JNIEnv*, jclass, jlong h,
        jint flags, jfloat x, jfloat y, jint wheel) {
    if (auto runtime = runtimes.get(h)) runtime->mouse(flags, x, y, wheel);
}
extern "C" JNIEXPORT jboolean JNICALL INPUT_JNI(nativeCommand)(JNIEnv* env, jclass,
        jlong h, jint code, jbyteArray name, jint pid, jint mask, jlong window) {
    auto runtime = runtimes.get(h);
    if (!runtime) return false;
    try {
        jsize n = name ? env->GetArrayLength(name) : 0;
        if (code != 2 && n > 59) return false;
        std::string text(n, 0);
        if (n) env->GetByteArrayRegion(name, 0, n, reinterpret_cast<jbyte*>(text.data()));
        Packet p;
        return !env->ExceptionCheck() && winlite::input::encode(p,code,text,pid,mask,window)
                && runtime->command(p);
    } catch (const std::bad_alloc&) { return false; }
}
extern "C" JNIEXPORT jint JNICALL INPUT_JNI(nativePoll)(JNIEnv* env, jclass, jlong h, jintArray feedback) {
    Packet p;
    auto runtime = runtimes.get(h);
    if (!runtime) return 0;
    int n = runtime->poll(p);
    if (!n) return 0;
    if (n == 1 && p[0] == 5) return 5; // Completed process batch.
    if (!feedback || env->GetArrayLength(feedback) < 4) return 0;
    using winlite::input::get;
    jint values[4];
    if (n == 8) {
        // Local evdev feedback carries the guest's full duration, including zero.
        for (int i = 0; i < 4; ++i) values[i] = get<uint16_t>(p, 2*i);
    } else if (n == 12 && p[0] == 14) {
        values[0] = get<uint16_t>(p,6);
        values[1] = get<uint16_t>(p,8);
        values[2] = std::min<int>(get<uint16_t>(p,10),3000);
        values[3] = p[5];
    } else return 0;
    env->SetIntArrayRegion(feedback,0,4,values);
    return n == 8 ? 15 : 14;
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
