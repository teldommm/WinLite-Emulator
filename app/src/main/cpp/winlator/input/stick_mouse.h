#pragma once
#include "processing.h"
#include <bit>
#include <vector>

namespace winlite::input {
// Serialized by the view lock. The key list and this compact vector have the
// same indices. Only registration can grow them. Frames read the cached sum.
class StickMouse {
    std::vector<Pair> sources;
    Pair movement{}, fraction{};
    int64_t previous{};
    void resetClock() { previous=0; fraction={}; }
public:
    static constexpr int64_t Idle=INT64_MIN;
    static Pair joystick(const float* axes,uint64_t keys,float dead,float curve) {
        Pair sum{};
        for (int i=0;i<6;i+=2,keys>>=16) {
            float x=(keys&255) ? axis(axes[i]) : 0;
            float y=(keys&65280) ? axis(axes[i+1]) : 0;
            float scale=i==4 ? 1.f : mouseScale(x,y,dead,curve);
            auto add=[&](float v,unsigned mapping) {
                unsigned dir=(mapping>>(v>0 ? 4 : 0))&15;
                float m=std::abs(v)*scale;
                if (dir==1) sum.y-=m;
                if (dir==2) sum.x+=m;
                if (dir==4) sum.y+=m;
                if (dir==8) sum.x-=m;
            };
            add(x,keys);
            add(y,keys>>8);
        }
        return {axis(sum.x),axis(sum.y)};
    }
    bool update(size_t index,Pair p) {
        p={axis(p.x),axis(p.y)};
        bool active=p.x!=0 || p.y!=0;
        if (index>sources.size()) return false;
        if (index==sources.size()) {
            if (!active) return false;
            sources.push_back(p);
        } else if (active) sources[index]=p;
        else sources.erase(sources.begin()+index);
        Pair sum{};
        for (auto v:sources) { sum.x+=v.x; sum.y+=v.y; }
        movement={axis(sum.x),axis(sum.y)};
        if (movement.x==0 && movement.y==0) resetClock();
        return active;
    }
    int64_t frame(int64_t now,float sensitivity) {
        if (movement.x==0 && movement.y==0) return Idle;
        if (now<=previous) return 0;
        float dt=previous ? std::min(float(now-previous)*1e-9f,.05f) : 1.f/60.f;
        previous=now;
        float pixels=600.f*std::max(0.f,finite(sensitivity))*dt;
        auto dx=uint32_t(step(movement.x*pixels,fraction.x));
        auto dy=uint32_t(step(movement.y*pixels,fraction.y));
        return std::bit_cast<int64_t>((uint64_t(dx)<<32)|dy);
    }
};
}
