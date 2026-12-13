#include "sampler.h"
#include <jni.h>
#include <chrono>

static winlite::metrics::Sampler sampler;

extern "C" JNIEXPORT void JNICALL Java_com_winlator_cmod_core_NativeMetrics_stopGpu(
        JNIEnv*, jclass) {
    sampler.stopGpu();
}

extern "C" JNIEXPORT void JNICALL Java_com_winlator_cmod_core_NativeMetrics_read(
        JNIEnv* env, jclass, jint mask, jlongArray output) {
    using namespace std::chrono;
    using namespace winlite::metrics;
    if (!output || env->GetArrayLength(output) < Count) return;
    auto now = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    const auto& values = sampler.sample(mask,now);
    jlong result[Count];
    for (int i=0; i<Count; ++i) result[i] = values[i];
    env->SetLongArrayRegion(output,0,Count,result);
}
