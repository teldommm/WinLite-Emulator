#include "../native_handles.h"
#include "server.h"
#include "../files/io.h"
#include <android/asset_manager_jni.h>
#include <aaudio/AAudio.h>
#include <algorithm>
#include <array>

namespace winlite::midi {
using namespace winlite::files;
class OutputStream {
    AAudioStream* stream=nullptr;
    std::array<float,2048> buffer{};
    int frames=0, pending=0;
    void open(Synth& synth) {
        AAudioStreamBuilder* raw=nullptr;
        check(AAudio_createStreamBuilder(&raw)==AAUDIO_OK,"Cannot create MIDI output");
        std::unique_ptr<AAudioStreamBuilder,decltype(&AAudioStreamBuilder_delete)> builder(raw,AAudioStreamBuilder_delete);
        AAudioStreamBuilder_setDirection(raw,AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setFormat(raw,AAUDIO_FORMAT_PCM_FLOAT);
        AAudioStreamBuilder_setChannelCount(raw,2);
        AAudioStreamBuilder_setPerformanceMode(raw,AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setUsage(raw,AAUDIO_USAGE_GAME);
        check(AAudioStreamBuilder_openStream(raw,&stream)==AAUDIO_OK,"Cannot open MIDI output");
        frames=std::clamp(AAudioStream_getFramesPerBurst(stream),64,1024);
        AAudioStream_setBufferSizeInFrames(stream,frames*2);
        synth.configure(AAudioStream_getSampleRate(stream));
        check(AAudioStream_requestStart(stream)==AAUDIO_OK,"Cannot start MIDI output");
    }
public:
    ~OutputStream() { close(); }
    void close() {
        if (stream) AAudioStream_close(stream);
        stream=nullptr;
        pending=0;
    }
    void play(Synth& synth) {
        if (!stream) open(synth);
        if (!pending) {
            synth.render(buffer.data(),frames);
            pending=frames;
        }
        auto n=AAudioStream_write(stream,buffer.data()+2*(frames-pending),pending,20000000);
        if (n==AAUDIO_ERROR_DISCONNECTED) { close(); return; }
        check(n>=0 && n<=pending,"MIDI output failed");
        pending-=n;
    }
};

constexpr size_t MaxBank=128*1024*1024;
static Synth fileBank(const string& filename) {
    Fd file(open(filename.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
    struct stat st{};
    check(file && !fstat(file.Get(),&st) && S_ISREG(st.st_mode) &&
          st.st_size>0 && uint64_t(st.st_size)<=MaxBank,"Cannot open SF2 bank or bank exceeds 128 MiB");
    std::vector<uint8_t> data(st.st_size);
    for (size_t pos=0;pos<data.size();) {
        auto n=read(file.Get(),data.data()+pos,data.size()-pos);
        if (n<0 && errno==EINTR) continue;
        check(n>0,"Incomplete SoundFont");
        pos+=n;
    }
    return Synth(data);
}
static Synth assetBank(JNIEnv* e,jobject assets,const string& name) {
    auto manager=AAssetManager_fromJava(e,assets);
    check(manager,"Missing asset manager");
    std::unique_ptr<AAsset,decltype(&AAsset_close)> asset(
        AAssetManager_open(manager,name.c_str(),AASSET_MODE_BUFFER),AAsset_close);
    check(bool(asset),"Cannot open bundled SoundFont");
    size_t size=AAsset_getLength64(asset.get());
    check(size>0 && size<=MaxBank,"Invalid SoundFont size");
    auto data=static_cast<const uint8_t*>(AAsset_getBuffer(asset.get()));
    check(data,"Cannot read SoundFont");
    return Synth({data,size});
}
}
using namespace winlite::midi;
#define MIDI(name) Java_com_winlator_cmod_midi_MidiHandler_##name
static winlite::NativeHandles<Server, winlite::Resource::Midi> servers;
extern "C" JNIEXPORT jlong JNICALL MIDI(create)(JNIEnv* e,jclass) {
    try { return servers.create(); }
    catch (const std::exception& ex) { winlite::files::fail(e,ex.what()); return 0; }
}
extern "C" JNIEXPORT void JNICALL MIDI(run)(JNIEnv* e,jclass,jlong handle,jobject assets,jbyteArray name) {
    try {
        auto server = servers.get(handle);
        if (!server) return;
        auto filename=winlite::files::path(e,name);
        auto synth=assets ? assetBank(e,assets,filename) : fileBank(filename);
        OutputStream out;
        server->run(synth,out);
    } catch (const std::exception& ex) { winlite::files::fail(e,ex.what()); }
}
extern "C" JNIEXPORT void JNICALL MIDI(signal)(JNIEnv*,jclass,jlong handle) {
    if (auto server = servers.get(handle)) server->stop();
}
extern "C" JNIEXPORT void JNICALL MIDI(destroy)(JNIEnv*,jclass,jlong handle) {
    if (auto server = servers.take(handle)) server->stop();
}
extern "C" JNIEXPORT jboolean JNICALL MIDI(valid)(JNIEnv* e,jclass,jbyteArray name) {
    try { fileBank(winlite::files::path(e,name)); return true; }
    catch (const std::exception&) { return false; }
}
