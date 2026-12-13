#include "process_runtime.h"
#include "pipeline_cache.h"
#include "proc_reader.h"
#include "files/io.h"
#include <chrono>
#include <thread>
#include <csignal>

using namespace winlite::guest;
#define PROCESS(name) Java_com_winlator_cmod_core_GuestProcesses_##name

extern "C" JNIEXPORT jlong JNICALL PROCESS(session)(JNIEnv*, jclass) {
    return processRuntime().session();
}

extern "C" JNIEXPORT jint JNICALL PROCESS(savePipelineCache)(JNIEnv* env, jclass, jlong session, jobject thread) {
    try {
        auto& runtime = processRuntime();
        auto directory = runtime.pipelineDirectory(session);
        if (directory.empty()) return pipeline::Skipped;
        auto type = env->GetObjectClass(thread);
        if (!type) return pipeline::Failed;
        auto interrupted = env->GetMethodID(type, "isInterrupted", "()Z");
        if (!interrupted) return pipeline::Failed;
        return pipeline::save(directory, [&] {
            if (runtime.session() != uint64_t(session)) return true;
            bool stop = env->CallBooleanMethod(thread, interrupted);
            return env->ExceptionCheck() || stop;
        });
    } catch (const std::exception&) { return pipeline::Failed; }
}

extern "C" JNIEXPORT void JNICALL PROCESS(shutdown)(JNIEnv*, jclass, jlong session) {
    using namespace std::chrono;
    auto& runtime = processRuntime();
    if (!session || runtime.control(SIGTERM, 0, session) < 0) return;
    proc::File root(AT_FDCWD, "/proc", O_DIRECTORY);
    if (root.fd < 0) return;
    auto deadline = steady_clock::now() + milliseconds(1500);
    while (runtime.session() == uint64_t(session) && runtime.running(root.fd)) {
        if (steady_clock::now() >= deadline) {
            runtime.control(SIGKILL, 0, session);
            return;
        }
        std::this_thread::sleep_for(milliseconds(50));
    }
}

// A stale audio daemon can outlive the app. Require a same-UID identity
// and an exact argv[0] match before targeting it, even for a cached PID.
extern "C" JNIEXPORT jboolean JNICALL PROCESS(daemon)(
        JNIEnv* env, jclass, jint pid, jbyteArray executable, jboolean stop) {
    try {
        auto path = winlite::files::path(env, executable);
        proc::Directory root(opendir("/proc"));
        if (!root) return false;
        int fd = dirfd(root.get());
        if (pid > 1) return ProcessRuntime::daemon(fd, pid, path, stop);
        if (pid != 0 || !stop) return false;
        bool killed = false;
        while (auto entry = readdir(root.get())) {
            auto id = proc::number(entry->d_name);
            if (id > 1 && ProcessRuntime::daemon(fd, id, path, true)) killed = true;
        }
        return killed;
    } catch (const std::exception& ex) { winlite::files::fail(env, ex.what()); return false; }
}

extern "C" JNIEXPORT jint JNICALL PROCESS(controlSession)(JNIEnv*,jclass,jint action,jint pid,jlong session) {
    constexpr int signals[] = {SIGSTOP,SIGCONT,SIGTERM,SIGKILL};
    if (action < 0 || action >= 4 || pid < 0) return -1;
    return processRuntime().control(signals[action],pid,session);
}
extern "C" JNIEXPORT jintArray JNICALL PROCESS(pids)(JNIEnv* env,jclass) {
    proc::File root(AT_FDCWD,"/proc",O_DIRECTORY);
    std::vector<Sample> entries;
    if (root.fd >= 0) processRuntime().snapshot(root.fd,true,entries);
    auto result = env->NewIntArray(jsize(entries.size()));
    if (result && !entries.empty()) {
        std::vector<jint> ids;
        ids.reserve(entries.size());
        for (const auto& s : entries) ids.push_back(s.id);
        env->SetIntArrayRegion(result,0,jsize(ids.size()),ids.data());
    }
    return result;
}
extern "C" JNIEXPORT jboolean JNICALL PROCESS(running)(JNIEnv*,jclass) {
    proc::File root(AT_FDCWD,"/proc",O_DIRECTORY);
    return root.fd < 0 || processRuntime().running(root.fd);
}
