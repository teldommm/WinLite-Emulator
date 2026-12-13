#include "direct_xinput.h"
#include "../files/io.h"
#include <atomic>
#include <chrono>
#include <memory>
#include <sys/mman.h>

namespace winlite::pad {
using namespace winlite::files;
namespace {
using Word=std::atomic_ref<uint32_t>;
static_assert(Word::is_always_lock_free && Word::required_alignment<=4);
constexpr uint32_t FileBytes=4096,HeaderBytes=256,CopyBytes=128,Copies=4;
constexpr size_t Retired=48/4,Published=68/4,Flags=1,Unplugs=2,Buttons=4,Axis=15;
constexpr const char* names[]{"pad0","pad1","pad2","pad3"};
uint32_t get(uint32_t& word) { return Word(word).load(std::memory_order_relaxed); }
void put(uint32_t& word,uint32_t value) { Word(word).store(value,std::memory_order_relaxed); }
uint32_t* copyAt(uint32_t* map,uint32_t index) {
    return map+(HeaderBytes+(index%Copies)*CopyBytes)/4;
}
}

// Format 1, shared with winlite-xinput/src/reader.rs. One writer per slot.
// Readers may still be consuming an older copy when the ring wraps.
void publish(uint32_t* map,bool connected,uint32_t buttons,const Axes& axes) noexcept {
    if (!map) return;
    uint32_t index=get(map[Published]);
    auto* prev=copyAt(map,index)+1;
    auto flags=get(prev[Flags]);
    uint32_t unplug=get(prev[Unplugs])+(flags && !connected);
    uint32_t pressed=(buttons&0xff)|((buttons&0x300)<<1);
    std::array<uint32_t,11> counts;
    bool changed=flags!=connected;
    for (size_t i=0;i<counts.size();++i) {
        auto old=get(prev[Buttons+i]);
        counts[i]=old+((old^(pressed>>i))&1);
        changed|=counts[i]!=old;
    }
    for (size_t i=0;i<axes.size();++i) changed|=get(prev[Axis+i])!=uint32_t(axes[i]);
    if (!changed) return;
    auto* copy=copyAt(map,++index);
    auto seq=get(*copy);
    put(*copy,seq+1);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    auto* state=copy+1;
    put(state[0],index);
    put(state[Flags],connected);
    put(state[Unplugs],unplug);
    for (size_t i=0;i<counts.size();++i) put(state[Buttons+i],counts[i]);
    for (size_t i=0;i<axes.size();++i) put(state[Axis+i],uint32_t(axes[i]));
    Word(*copy).store(seq+2,std::memory_order_release);
    Word(map[Published]).store(index,std::memory_order_release);
}

void Session::Slot::create(int dir,unsigned index) {
    Fd fd(openat(dir,names[index],O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW|O_RDWR,0600));
    check(bool(fd),"Cannot create XInput slot");
    directory=dir;
    name=names[index];
    check(ftruncate(fd.Get(),FileBytes)==0,"Cannot size XInput slot");
    void* memory=mmap(nullptr,FileBytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd.Get(),0);
    check(memory!=MAP_FAILED,"Cannot map XInput slot");
    map=static_cast<uint32_t*>(memory);
    using namespace std::chrono;
    uint64_t id=duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
    id^=uint64_t(getpid())<<32;
    if (!id) id=1;
    put(map[2],1);
    put(map[4],FileBytes);
    put(map[5],HeaderBytes);
    put(map[6],CopyBytes);
    put(map[7],Copies);
    put(map[8],256);
    put(map[9],index);
    put(map[10],uint32_t(id));
    put(map[11],uint32_t(id>>32));
    put(map[13],getpid());
    put(map[1],0x31455449);
    Word(map[0]).store(0x4c4e4957,std::memory_order_release);
}
Session::Slot::~Slot() {
    if (map) {
        publish(map,false,0,{});
        Word(map[Retired]).store(1,std::memory_order_release);
        munmap(map,FileBytes);
    }
    if (name) unlinkat(directory,name,0);
}
Session::Session(const std::string& path)
    :directory(open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW)) {
    check(bool(directory),"Cannot open XInput directory");
    for (unsigned i=0;i<slots.size();++i) slots[i].create(directory.Get(),i);
}
}

#define SLOT_JNI(name) Java_com_winlator_cmod_inputcontrols_DirectXInputSlots_##name
extern "C" JNIEXPORT jlong JNICALL SLOT_JNI(nativeOpen)(JNIEnv* env,jclass,jbyteArray path) {
    try {
        return winlite::pad::sessions.create(winlite::files::path(env,path));
    } catch (const std::exception& e) {
        winlite::files::fail(env,e.what());
        return 0;
    }
}
extern "C" JNIEXPORT void JNICALL SLOT_JNI(nativeClose)(JNIEnv*,jclass,jlong handle) {
    winlite::pad::sessions.take(handle);
}
