#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>

// Render-thread only. Times describe successful vkQueuePresentKHR returns.
// Preserve the preceding timestamp across reports but never across swapchains.
class NativePresentHistory {
    struct Sample { uint32_t us; bool generated; };
    std::array<Sample,256> samples{};
    size_t count{};
    using Clock=std::chrono::steady_clock;
    Clock::time_point previous{};
    bool initialized=false;
public:
    template<class Emit> void flush(Emit emit) {
        if (!count) return;
        // A decimal uint32, a kind and a separator fit in 12 bytes per sample.
        char line[12*256+1];
        size_t used=0;
        for (size_t i=0;i<count;i++) {
            int n=std::snprintf(line+used,sizeof(line)-used,"%c%u,",
                    samples[i].generated?'G':'R',unsigned(samples[i].us));
            if (n<=0 || size_t(n)>=sizeof(line)-used) break;
            used+=size_t(n);
        }
        if (used) { line[used-1]=0; emit(line); }
        count=0;
    }
    template<class Emit> void record(Clock::time_point now,bool generated,Emit emit) {
        if (initialized && now>=previous) {
            auto us=std::chrono::duration_cast<std::chrono::microseconds>(now-previous).count();
            if (us<=UINT32_MAX) samples[count++]={uint32_t(us),generated};
        }
        initialized=true;
        previous=now;
        if (count==samples.size()) flush(emit);
    }
    void reset() { initialized=false; count=0; }
};
