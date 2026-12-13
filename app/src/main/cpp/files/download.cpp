#include "integrity.h"
#include "file_entry.h"

using namespace winlite::files;
namespace {
enum Status { Ok, Canceled, SizeMismatch, HashMismatch, StorageError };
struct Frame {
    JNIEnv* env;
    explicit Frame(JNIEnv* e):env(e) { check(!e->PushLocalFrame(8),"No JNI frame"); }
    ~Frame() { env->PopLocalFrame(nullptr); }
};
}

extern "C" JNIEXPORT jint JNICALL
Java_com_winlator_cmod_core_Downloader_00024Transfer_save(
        JNIEnv* e,jobject self,jbyteArray file,jlongArray sizes,jlong total,jbyteArray expected) try {
    auto type=e->GetObjectClass(self);
    check(type,"Missing transfer");
    auto method=[&](const char* name,const char* signature) {
        auto id=e->GetMethodID(type,name,signature);
        check(id,"Missing transfer callback");
        return id;
    };
    auto openPart=method("open","(I)Ljava/io/InputStream;");
    auto length=method("length","()J");
    auto cancel=method("canceled","()Z");
    auto progress=method("progress","(I)V");
    auto canceled=[&] {
        auto stop=e->CallBooleanMethod(self,cancel);
        return e->ExceptionCheck() || stop;
    };
    if (canceled()) return Canceled;
    jsize count=e->GetArrayLength(sizes);
    std::vector<jlong> parts(count);
    e->GetLongArrayRegion(sizes,0,count,parts.data());
    check(!e->ExceptionCheck() && count>0,"Invalid parts");
    if (total<=0) {
        total=0;
        for (auto size:parts) {
            if (size<=0) { total=0; break; }
            if (size>INT64_MAX-total) return SizeMismatch;
            total+=size;
        }
    }
    Entry dst(path(e,file),true);
    Output out(dst.parent.Get());
    Sha256 hash;
    jlong written=0;
    int last=-2;
    auto report=[&] {
        int value=total>0 ? int(100.0*written/total) : -1;
        if (value!=last && value<100) {
            e->CallVoidMethod(self,progress,jint(value));
            check(!e->ExceptionCheck(),"Progress callback failed");
            last=value;
        }
    };
    report();
    for (jsize i=0;i<count;++i) {
        if (canceled()) return Canceled;
        Frame frame(e);
        auto stream=e->CallObjectMethod(self,openPart,i);
        check(!e->ExceptionCheck() && stream,"Missing response");
        jlong declared=e->CallLongMethod(self,length);
        check(!e->ExceptionCheck(),"Missing response length");
        if (declared>=0 && parts[i]>0 && declared!=parts[i]) return SizeMismatch;
        jlong limit=parts[i]>0 ? parts[i] : declared;
        if (!total && count==1 && declared>0) total=declared;
        Source source(e,stream);
        jlong current=0;
        for (;;) {
            if (canceled()) return Canceled;
            int n=source.next();
            check(n>=0,"Stream read failed");
            if (!n) break;
            if (n>INT64_MAX-written || (total>0 && n>total-written) ||
                    (limit>=0 && n>limit-current)) return SizeMismatch;
            writeAll(out.get(),source.data.data(),n);
            if (expected) hash.update({source.data.data(),size_t(n)});
            current+=n;
            written+=n;
            report();
        }
        if (limit>=0 && limit!=current) return SizeMismatch;
    }
    if (total>0 && written!=total) return SizeMismatch;
    if (expected && hash.hex()!=bytes(e,expected)) return HashMismatch;
    if (canceled()) return Canceled;
    out.commit(dst.name,0600,false);
    return Ok;
} catch (const std::exception&) {
    // Pending Java exceptions keep their original network or HTTP cause.
    return StorageError;
}
