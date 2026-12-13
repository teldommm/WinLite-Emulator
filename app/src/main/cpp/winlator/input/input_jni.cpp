#include "../../native_handles.h"
#include "processing.h"
#include <jni.h>
#include <bit>
using namespace winlite::input;
#define INPUT(method) Java_com_winlator_cmod_math_NativeInput_##method
extern "C" JNIEXPORT void JNICALL INPUT(physical)(JNIEnv* e,jclass,jfloatArray axes,jfloat dead) {
    if (!axes || e->GetArrayLength(axes)<10) return;
    float v[10];
    e->GetFloatArrayRegion(axes,0,10,v);
    for (int i : {0,2}) {
        auto p=physical(v[i],v[i+1],v[i+4],v[i+5],dead);
        v[i]=p.x; v[i+1]=p.y;
    }
    for (int i : {8,9}) v[i]=std::max(0.f,axis(v[i]));
    e->SetFloatArrayRegion(axes,0,10,v);
}
extern "C" JNIEXPORT jint JNICALL INPUT(stick)(JNIEnv* e,jclass,jfloatArray out,jfloat x,jfloat y,
        jfloat radius,jfloat dead,jfloat sensitivity,jfloat cross,jfloat curve,jboolean pad) {
    if (!out || e->GetArrayLength(out)<6) return 0;
    auto delta=normalized(x,y,radius);
    x=delta.x;
    y=delta.y;
    float sx=std::abs(x)<std::abs(y)*cross ? 0 : x;
    float sy=std::abs(y)<std::abs(x)*cross ? 0 : y;
    Pair p{};
    if (pad) p=virtualStick(x,y,dead,sensitivity);
    else {
        float scale=mouseScale(x,y,dead,curve);
        p={x*scale,y*scale};
    }
    float v[]={p.x,p.y,sx,sy,x,y};
    e->SetFloatArrayRegion(out,0,6,v);
    return directions(sx,sy,dead,0);
}
extern "C" JNIEXPORT jint JNICALL INPUT(dpad)(JNIEnv* e,jclass,jfloatArray out,jfloat x,jfloat y,
        jfloat radius,jfloat threshold,jint held) {
    if (!out || e->GetArrayLength(out)<2) return 0;
    auto p=normalized(x,y,radius);
    float v[]={p.x,p.y};
    e->SetFloatArrayRegion(out,0,2,v);
    return directions(p.x,p.y,threshold,held);
}
extern "C" JNIEXPORT jint JNICALL INPUT(directions)(JNIEnv*,jclass,jfloat x,jfloat y,jfloat threshold,jint held) {
    return directions(x,y,threshold,held);
}
extern "C" JNIEXPORT void JNICALL INPUT(trackpad)(JNIEnv* e,jclass,jfloatArray state,jfloat x,jfloat y,
        jfloat dt,jfloat density,jfloat fullSpeed,jboolean decay) {
    if (!state || e->GetArrayLength(state)<4) return;
    float v[4];
    e->GetFloatArrayRegion(state,0,2,v);
    Pair velocity{v[0],v[1]};
    auto p=trackpad(velocity,x,y,dt,density,fullSpeed,decay);
    v[0]=velocity.x; v[1]=velocity.y; v[2]=p.x; v[3]=p.y;
    e->SetFloatArrayRegion(state,0,4,v);
}
extern "C" JNIEXPORT jlong JNICALL INPUT(motion)(JNIEnv* e,jclass,jfloatArray state,jfloat x,jfloat y,
        jfloat rawX,jfloat rawY,jfloat dt,jfloat density) {
    if (!state || e->GetArrayLength(state)<3) return 0;
    float v[3];
    e->GetFloatArrayRegion(state,0,3,v);
    float k=density>0 ? gain(rawX,rawY,dt,density,v[2]) : 1.f;
    auto dx=uint32_t(step(x*k,v[0])), dy=uint32_t(step(y*k,v[1]));
    e->SetFloatArrayRegion(state,0,3,v);
    return std::bit_cast<jlong>((uint64_t(dx)<<32)|dy);
}

#include "stick_mouse.h"
#include <new>
static winlite::NativeHandles<StickMouse, winlite::Resource::Mouse> mice;
extern "C" JNIEXPORT jlong JNICALL INPUT(openMouse)(JNIEnv*,jclass) {
    try { return mice.create(); } catch (...) { return 0; }
}
extern "C" JNIEXPORT void JNICALL INPUT(closeMouse)(JNIEnv*,jclass,jlong handle) {
    mice.take(handle);
}
extern "C" JNIEXPORT jboolean JNICALL INPUT(mouseSource)(JNIEnv* env,jclass,jlong handle,jint index,
        jfloat x,jfloat y,jlong keys,jfloat rx,jfloat ry,jfloat hx,jfloat hy,jfloat dead,jfloat curve) {
    auto mouse = mice.get(handle);
    if (!mouse || index<0) return false;
    Pair p{x,y};
    if (keys) {
        const float axes[]{x,y,rx,ry,hx,hy};
        p=StickMouse::joystick(axes,keys,dead,curve);
    }
    try { return mouse->update(index,p); }
    catch (const std::bad_alloc&) {
        auto type=env->FindClass("java/lang/OutOfMemoryError");
        if (type) env->ThrowNew(type,"Stick mouse source");
        return false;
    }
}
extern "C" JNIEXPORT jlong JNICALL INPUT(mouseFrame)(JNIEnv*,jclass,jlong handle,jlong now,jfloat speed) {
    auto mouse = mice.get(handle);
    return mouse ? mouse->frame(now,speed) : StickMouse::Idle;
}

#include "touch_router.h"
static winlite::NativeHandles<TouchRouter, winlite::Resource::Touch> routers;
extern "C" JNIEXPORT jlong JNICALL INPUT(openTouch)(JNIEnv*,jclass) {
    try { return routers.create(); } catch (...) { return 0; }
}
extern "C" JNIEXPORT void JNICALL INPUT(closeTouch)(JNIEnv*,jclass,jlong id) {
    routers.take(id);
}
extern "C" JNIEXPORT jboolean JNICALL INPUT(routeTouch)(JNIEnv* e,jclass,jlong id,jint action,
        jfloatArray layout,jint n,jfloatArray points,jint count,jintArray output,jint width,jint height) {
    auto router=routers.get(id);
    if (!router || n<0 || n>INT32_MAX/TouchRouter::Fields || count<1 || count>32 ||
        action<0 || action>2 || (action!=TouchRouter::Move && count!=1) ||
        !points || !output || e->GetArrayLength(points)<3*count || e->GetArrayLength(output)<1+n+3*count)
        return false;
    float input[3*32];
    e->GetFloatArrayRegion(points,0,3*count,input);
    if (e->ExceptionCheck()) return false;
    uint32_t seen=0;
    for (int i=0;i<count;++i) {
        float p=input[i*3];
        if (!(p>=0 && p<32) || (seen & (1u<<int(p)))) return false;
        seen|=1u<<int(p);
    }
    try {
        if (layout) {
            if (e->GetArrayLength(layout)<n*TouchRouter::Fields) return false;
            auto data=e->GetFloatArrayElements(layout,nullptr);
            if (!data) return false;
            try { router->layout(data,n); }
            catch (...) { e->ReleaseFloatArrayElements(layout,data,JNI_ABORT); throw; }
            e->ReleaseFloatArrayElements(layout,data,JNI_ABORT);
        }
        if (router->size()!=n) return false;
        router->route(action,input,count,width,height);
        e->SetIntArrayRegion(output,0,jsize(router->result.size()),router->result.data());
        return !e->ExceptionCheck();
    } catch (const std::exception&) { return false; }
}

// Caller retains the centre between frames. The view owns animation scheduling.
extern "C" JNIEXPORT jboolean JNICALL INPUT(anchor)(JNIEnv* e, jclass, jfloatArray centre,
        jfloat x, jfloat y, jfloat homeX, jfloat homeY, jfloat radius, jfloat zone,
        jint width, jint height, jfloat speed, jfloat elapsedMs, jboolean spawn) {
    if (!centre || e->GetArrayLength(centre)<2 || !(radius>0)) return false;
    float p[2];
    e->GetFloatArrayRegion(centre,0,2,p);
    auto limit = [=](float v, float home, float extent) {
        float half = radius*zone;
        float low = std::min(home, std::max(0.f,home-half)+radius);
        float high = std::max(home, std::min(extent,home+half)-radius);
        return std::clamp(v,low,high);
    };
    float dx=x-p[0], dy=y-p[1];
    float distance=std::hypot(dx,dy);
    float slack=radius*(1.6f-.45f*speed);
    if (!spawn && (speed<=0 || distance<=slack)) return false;
    float pull=spawn ? 1.f : (distance-slack)/distance;
    float tx=limit(p[0]+pull*dx,homeX,width);
    float ty=limit(p[1]+pull*dy,homeY,height);
    float dt=std::clamp(elapsedMs,0.f,50.f);
    float alpha=spawn ? 1.f : 1.f-std::exp(-dt/(160.f-120.f*speed));
    if (!spawn && speed<.5f) {
        float rate=.5f*std::min(speed/.1f,1.f)+std::clamp((speed-.1f)/.15f,0.f,1.f);
        float cap=radius*rate*dt/1000.f;
        float step=std::hypot(tx-p[0],ty-p[1])*alpha;
        if (step>cap) alpha*=(cap+(step-cap)*std::max(0.f,(speed-.25f)/.25f))/step;
    }
    p[0]+=(tx-p[0])*alpha;
    p[1]+=(ty-p[1])*alpha;
    e->SetFloatArrayRegion(centre,0,2,p);
    return std::hypot(tx-p[0],ty-p[1])>.5f;
}

extern "C" JNIEXPORT jfloat JNICALL INPUT(pinch)(JNIEnv*, jclass, jfloat dx, jfloat dy,
        jfloat startDistance, jfloat scale, jfloat low, jfloat high) {
    float distance=std::hypot(dx,dy);
    if (!(startDistance>0)) return distance;
    return std::clamp(std::round(scale*distance/startDistance*20.f)/20.f,low,high);
}

extern "C" JNIEXPORT jboolean JNICALL INPUT(tap)(JNIEnv*, jclass, jfloat dx, jfloat dy,
        jfloat density, jfloat slop, jlong elapsed, jlong timeout) {
    return elapsed>=0 && elapsed<timeout && std::hypot(dx,dy)<density*slop;
}

extern "C" JNIEXPORT jint JNICALL INPUT(tapAction)(JNIEnv*, jclass, jint count,
        jboolean firstTap, jboolean allTap, jboolean enabled) {
    if (count==4 && allTap) return 4;
    return enabled && firstTap && (count==1 || count==2) ? count : 0;
}

// Independent residuals for trackpad and smooth physical wheels.
extern "C" JNIEXPORT jint JNICALL INPUT(scroll)(JNIEnv* e, jclass, jfloatArray state,
        jint source, jfloat delta, jfloat dx, jfloat dy, jfloat extent, jfloat density) {
    if (source<0 || source>1 || !state || e->GetArrayLength(state)<2 || !std::isfinite(delta)) return 0;
    float v;
    e->GetFloatArrayRegion(state,source,1,&v);
    int steps=0;
    if (source==1) {
        if (delta*v<0) v=0;
        v=std::clamp(v+delta,-1024.f,1024.f);
        steps=static_cast<int>(v);
        v-=steps;
    } else {
        if (std::hypot(dx,dy)*1000.f>=350.f*extent) return 2; // wide pair: drag
        if (!(density>0)) return 0;
        v+=delta*.5f/density;
        if (std::abs(v)>36.f) {
            steps=v>0 ? 1 : -1;
            v=0;
        }
    }
    e->SetFloatArrayRegion(state,source,1,&v);
    return steps;
}

// Primary and secondary IDs are stored plus one, leaving zero for an empty slot.
// The remaining slots hold the secondary down time, last midpoint, residual and scroll flag.
extern "C" JNIEXPORT jint JNICALL INPUT(screenGesture)(JNIEnv* e, jclass, jlongArray state,
        jint action, jint id, jlong time, jfloatArray positions, jint present, jfloat density) {
    if (!state || e->GetArrayLength(state)<6 || !positions || e->GetArrayLength(positions)<32 ||
            id<0 || id>=32 || !(density>0)) return 0;
    jlong s[6];
    e->GetLongArrayRegion(state,0,6,s);
    if (s[0]<0 || s[0]>32 || s[1]<0 || s[1]>32) return 0;
    float y[32];
    e->GetFloatArrayRegion(positions,0,32,y);
    auto active = [&](int slot) { return s[slot] && (uint32_t(present)&(1u<<(s[slot]-1))); };
    auto midpoint = [&] { return (y[s[0]-1]+y[s[1]-1])*.5f/density; };
    int result=0;
    if (action==0 || action==5) { // down, pointer down
        if (!s[0]) {
            s[0]=id+1;
            result=1;
        } else if (!s[1] && active(0) && s[0]!=id+1) {
            s[1]=id+1;
            s[2]=time;
            s[3]=std::bit_cast<int32_t>(midpoint());
            s[4]=s[5]=0;
        }
    } else if (action==2 && active(0)) {
        if (!s[1]) result=32+int(s[0]-1); // move this pointer
        else if (active(1)) {
            float mid=midpoint();
            float delta=std::bit_cast<float>(int32_t(s[4]))+mid-std::bit_cast<float>(int32_t(s[3]));
            s[3]=std::bit_cast<int32_t>(mid);
            if (std::abs(delta)>=36.f) {
                result=delta>0 ? 2 : 3;
                s[5]=1;
                delta=0;
            }
            s[4]=std::bit_cast<int32_t>(delta);
        }
    } else if (action==1 || action==6) { // up, pointer up
        if (s[1]==id+1) {
            if (!s[5] && time>=s[2] && time-s[2]<300) result=4;
            s[1]=0;
        } else if (s[0]==id+1) {
            result=5;
            s[0]=s[1]=0;
        }
        if (action==1) s[0]=s[1]=0;
    }
    e->SetLongArrayRegion(state,0,6,s);
    return result;
}

extern "C" JNIEXPORT jfloat JNICALL INPUT(rangeScroll)(JNIEnv*, jclass, jfloat offset,
        jfloat delta, jfloat span, jfloat slop) {
    if (!(span>0) || std::abs(delta)<slop) return NAN;
    float next=std::fmod(offset-delta,span);
    return next<0 ? next+span : next;
}

extern "C" JNIEXPORT jint JNICALL INPUT(rangeIndex)(JNIEnv*, jclass, jfloat position,
        jfloat size, jint count) {
    if (!(size>0) || count<=0 || !std::isfinite(position/size)) return 0;
    int index=int(std::floor(std::fmod(position/size,float(count))));
    return index<0 ? index+count : index;
}
