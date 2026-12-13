#include "../native_handles.h"
#include "thread_worker.h"
#include <jni.h>

using winlite::guest::AdpfApi;
using winlite::guest::GuestWorker;

// Java serializes commands and transfers the handle exactly once to the join thread.
static winlite::NativeHandles<GuestWorker, winlite::Resource::Guest> workers;
#define GUEST_JNI(type, name) extern "C" JNIEXPORT type JNICALL Java_com_winlator_cmod_core_ThreadAffinity_##name

GUEST_JNI(jlong, create)(JNIEnv*, jclass, jint cpus) {
    try {
        return workers.create(cpus);
    } catch (...) {
        return 0;
    }
}

GUEST_JNI(jboolean, hintsAvailable)(JNIEnv*, jclass) {
    return AdpfApi::system().available();
}

GUEST_JNI(void, placement)(JNIEnv*, jclass, jlong handle, jboolean enabled) {
    if (auto worker = workers.get(handle)) worker->placement(enabled);
}

GUEST_JNI(void, hints)(JNIEnv*, jclass, jlong handle, jlong display, jboolean limited) {
    if (auto worker = workers.get(handle)) worker->hints(display, limited);
}

GUEST_JNI(void, power)(JNIEnv*, jclass, jlong handle, jboolean limited) {
    if (auto worker = workers.get(handle)) worker->power(limited);
}

GUEST_JNI(void, stop)(JNIEnv*, jclass, jlong handle) {
    if (auto worker = workers.get(handle)) worker->stop();
}

GUEST_JNI(void, destroy)(JNIEnv*, jclass, jlong handle) {
    workers.take(handle);
}
