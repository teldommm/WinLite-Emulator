#pragma once
#include "native_io.h"
#include <jni.h>

namespace winlite::files {
inline void fail(JNIEnv* env, const char* message) {
    if (env->ExceptionCheck()) return;
    auto type = env->FindClass("java/io/IOException");
    if (type) env->ThrowNew(type, message);
}
inline string bytes(JNIEnv* env, jbyteArray array) {
    check(array != nullptr, "Missing byte array");
    string data(env->GetArrayLength(array), '\0');
    if (!data.empty()) env->GetByteArrayRegion(array,0,data.size(),reinterpret_cast<jbyte*>(data.data()));
    check(!env->ExceptionCheck(),"Cannot read byte array");
    return data;
}
inline string path(JNIEnv* env, jbyteArray array) {
    auto s=bytes(env,array);
    check(!s.empty() && s.find('\0')==string::npos,"Invalid path");
    return s;
}
inline jbyteArray array(JNIEnv* env, string_view value) {
    check(value.size()<=INT32_MAX,"Value is too large");
    auto result=env->NewByteArray(value.size());
    if (result && !value.empty()) env->SetByteArrayRegion(result,0,value.size(),reinterpret_cast<const jbyte*>(value.data()));
    check(result && !env->ExceptionCheck(),"Cannot create byte array");
    return result;
}
constexpr size_t Block=256*1024;
struct Source {
    JNIEnv* env;
    jobject stream;
    jmethodID read;
    jbyteArray block;
    std::vector<char> data;
    Source(JNIEnv* e,jobject input):env(e),stream(input),data(Block) {
        auto type=e->GetObjectClass(input);
        check(type,"No input stream");
        read=e->GetMethodID(type,"read","([BII)I");
        check(read,"No stream reader");
        block=e->NewByteArray(Block);
        check(block,"Cannot allocate stream buffer");
    }
    int next() noexcept {
        if (env->ExceptionCheck()) return -1;
        int n=env->CallIntMethod(stream,read,block,0,jint(Block));
        if (env->ExceptionCheck() || !n || n>int(Block) || n < -1) return -1;
        if (n==-1) return 0;
        env->GetByteArrayRegion(block,0,n,reinterpret_cast<jbyte*>(data.data()));
        return env->ExceptionCheck() ? -1 : n;
    }
};
}
