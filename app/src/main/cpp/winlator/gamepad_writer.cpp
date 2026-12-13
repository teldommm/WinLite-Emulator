#include "../native_handles.h"
#include "base/owned_descriptor.h"
#include "../files/io.h"
#include <sys/time.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>

#include "direct_xinput.h"

namespace winlite::pad {
struct Event {
    int64_t seconds, micros;
    uint16_t type, code;
    int32_t value;
};
static_assert(sizeof(Event) == 24 && std::endian::native == std::endian::little);
constexpr uint16_t keys[]{0x130,0x131,0x133,0x134,0x136,0x137,0x13a,0x13b,0x13d,0x13e};
constexpr uint16_t codes[]{0,1,3,4,10,9,16,17};

struct State {
    int buttons{};
    Axes axes{};
    bool operator==(const State&) const = default;
};

float axis(float v) { return std::isfinite(v) ? std::clamp(v, -1.f, 1.f) : 0.f; }
State convert(int buttons, float lx, float ly, float rx, float ry, float lt, float rt,
              int hx, int hy, float sensitivity, float dead) {
    rx = axis(rx);
    ry = axis(ry);
    float scale = 1.f;
    if (sensitivity != 1 && sensitivity > 0 && std::isfinite(sensitivity)) {
        float magnitude = float(std::hypot(double(rx), double(ry)));
        if (magnitude > dead && magnitude < 1.f) {
            float t = (magnitude - dead) / (1.f - dead);
            float adjusted = t * sensitivity / (1.f + (sensitivity - 1.f) * t);
            scale = (dead + adjusted * (1.f - dead)) / magnitude;
        }
    }
    return {buttons & 1023, {int(axis(lx)*32767), int(axis(ly)*32767),
            int(axis(rx*scale)*32767), int(axis(ry*scale)*32767),
            int(std::max(0.f,axis(lt))*255), int(std::max(0.f,axis(rt))*255), hx, hy}};
}

struct Writer {
    std::mutex mutex;
    bool closed = false;
    std::string path;
    ludashi::x11::OwnedDescriptor fd;
    State previous{};
    explicit Writer(std::string name) : path(std::move(name)) {}

    bool publish(uint32_t* direct, const State& state) {
        pad::publish(direct, true, state.buttons, state.axes);
        if (!fd) fd.Reset(open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
        if (!fd) return false;
        if (previous == state) return true;
        Event batch[2 * std::size(keys) + std::size(codes) + 1];
        size_t count = 0;
        timeval now{};
        gettimeofday(&now, nullptr);
        auto emit = [&](uint16_t type, uint16_t code, int value) {
            batch[count++] = {now.tv_sec, now.tv_usec, type, code, value};
        };
        for (size_t i = 0; i < std::size(keys); ++i) {
            if ((previous.buttons ^ state.buttons) & (1 << i)) {
                emit(4, 4, keys[i]);
                emit(1, keys[i], (state.buttons >> i) & 1);
            }
        }
        for (size_t i = 0; i < std::size(codes); ++i)
            if (previous.axes[i] != state.axes[i]) emit(3, codes[i], state.axes[i]);
        emit(0, 0, 0);

        auto data = reinterpret_cast<const char*>(batch);
        size_t remaining = count * sizeof(Event);
        while (remaining) {
            ssize_t n = write(fd.Get(), data, remaining);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) {
                // One writer per slot. Never advance the diff baseline on failure.
                auto end = lseek(fd.Get(), 0, SEEK_END);
                auto partial = count * sizeof(Event) - remaining;
                if (partial && end >= off_t(partial)) (void)ftruncate(fd.Get(), end - partial);
                fd.Reset();
                return false;
            }
            data += n;
            remaining -= n;
        }
        previous = state;
        return true;
    }
};
}
using winlite::pad::Writer;
#define PAD_JNI(name) Java_com_winlator_cmod_inputcontrols_FakeInputWriter_##name
static winlite::NativeHandles<Writer, winlite::Resource::Writer> writers;
extern "C" JNIEXPORT jlong JNICALL PAD_JNI(nativeCreate)(JNIEnv* env, jclass, jbyteArray path) {
    try {
        return writers.create(winlite::files::path(env,path));
    } catch (const std::exception&) {
        return 0;
    }
}
extern "C" JNIEXPORT jboolean JNICALL PAD_JNI(nativeWrite)(JNIEnv*, jclass, jlong handle,
        jlong direct, jint slot, jint buttons, jfloat lx, jfloat ly, jfloat rx, jfloat ry, jfloat lt,
        jfloat rt, jint hx, jint hy, jfloat sensitivity, jfloat dead) {
    auto session = winlite::pad::sessions.get(direct);
    auto writer = writers.get(handle);
    if (!writer) return false;
    std::lock_guard lock(writer->mutex);
    return !writer->closed && writer->publish(session ? session->at(slot) : nullptr, winlite::pad::convert(
            buttons, lx, ly, rx, ry, lt, rt, hx, hy, sensitivity, dead));
}
extern "C" JNIEXPORT void JNICALL PAD_JNI(nativeDestroy)(JNIEnv*, jclass, jlong handle, jlong direct, jint slot) {
    auto writer = writers.take(handle);
    if (!writer) return;
    std::lock_guard lock(writer->mutex);
    writer->closed = true;
    if (auto session = winlite::pad::sessions.get(direct))
        winlite::pad::publish(session->at(slot), false, 0, {});
    writer->publish(0, {});
    unlink(writer->path.c_str());
}
