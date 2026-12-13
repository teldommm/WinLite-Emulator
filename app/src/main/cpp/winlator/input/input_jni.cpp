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
