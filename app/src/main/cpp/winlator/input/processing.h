#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace winlite::input {
struct Pair { float x, y; };
inline float finite(float x) { return std::isfinite(x) ? x : 0.f; }
inline float axis(float x) { return std::clamp(finite(x),-1.f,1.f); }
inline Pair normalized(float x,float y,float radius) {
    if (!(radius>0) || !std::isfinite(radius)) return {};
    x=finite(x);
    y=finite(y);
    float squared=x*x+y*y;
    if (squared>radius*radius) {
        float k=radius/std::sqrt(squared);
        x*=k;
        y*=k;
    }
    return {axis(x/radius),axis(y/radius)};
}
inline Pair physical(float x,float y,float flatX,float flatY,float dead) {
    x = std::abs(x) > flatX ? axis(x) : 0;
    y = std::abs(y) > flatY ? axis(y) : 0;
    // Do not stretch the remaining range: games often apply their own curve.
    return x*x+y*y >= dead*dead ? Pair{x,y} : Pair{};
}
inline float mouseScale(float x,float y,float dead,float curve) {
    float magnitude = std::sqrt(x*x+y*y);
    if (!(magnitude > dead) || dead >= 1) return 0;
    float t = (std::min(magnitude,1.f)-dead)/(1.f-dead);
    return float(std::pow(double(t),double(curve)))/magnitude;
}
inline Pair virtualStick(float x,float y,float dead,float sensitivity) {
    float magnitude = std::sqrt(x*x+y*y);
    if (!(magnitude > dead)) return {};
    float scale = std::clamp((magnitude-.01f)*sensitivity,0.f,1.f);
    return {x/magnitude*scale,y/magnitude*scale};
}
inline int directions(float x,float y,float threshold,int held) {
    auto limit = [&](int bit){return threshold-((held&bit) ? .05f : 0.f);};
    return (y<=-limit(1)) | ((x>=limit(2))<<1) | ((y>=limit(4))<<2) | ((x<=-limit(8))<<3);
}
inline float seconds(float dt) { return std::clamp(finite(dt),.004f,.05f); }
inline float gain(float x,float y,float dt,float density,float& velocity) {
    float instant = float(std::hypot(double(finite(x)),double(finite(y)))) /
                    (density>0 ? density : 1.f) / seconds(dt);
    velocity = velocity==0 ? instant : (velocity+instant)*.5f;
    float k = std::clamp((velocity-150.f)/250.f,0.f,1.f);
    return 1.f+.25f*(k*k*(3.f-2.f*k));
}
inline int32_t step(float delta,float& remainder) {
    float value = std::clamp(finite(delta)+remainder,-2147483648.f,2147483520.f);
    auto whole = int32_t(value);
    remainder = value-whole;
    return whole;
}
// Same cubic control points and Newton stopping criterion as the touch editor.
inline float response(float time) {
    constexpr float cx=3*.075f, bx=3*(.45f-.075f)-cx, ax=1-cx-bx;
    constexpr float cy=3*.95f, by=-cy, ay=1-cy-by;
    float t=time;
    for (int i=0;i<13;++i) {
        float z=t*(cx+t*(bx+t*ax))-time;
        if (std::abs(z)<1e-3f) break;
        t-=z/(cx+t*(2*bx+3*ax*t));
    }
    return t*(cy+t*(by+t*ay));
}
inline Pair trackpad(Pair& velocity,float dx,float dy,float dt,float density,
                     float fullSpeed,bool decay) {
    if (decay) {
        float k=float(std::exp(double(-std::max(dt,0.f)/.05f)));
        velocity.x*=k;
        velocity.y*=k;
    } else {
        float d=density>0 ? density : 1.f;
        velocity.x=(velocity.x+finite(dx)/d/seconds(dt))*.5f;
        velocity.y=(velocity.y+finite(dy)/d/seconds(dt))*.5f;
    }
    float speed=float(std::hypot(double(velocity.x),double(velocity.y)));
    if (decay && speed<5.f) { velocity={}; return {}; }
    if (speed<=.001f || fullSpeed<=0) return {};
    float m=response(std::min(1.f,speed/fullSpeed));
    return {velocity.x/speed*m,velocity.y/speed*m};
}
}
