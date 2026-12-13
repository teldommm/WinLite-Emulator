#include "integrity.h"
using namespace winlite::files;

extern "C" JNIEXPORT jbyteArray JNICALL
Java_com_winlator_cmod_core_Sha256Util_stream(JNIEnv* e,jclass,jobject input) try {
    check(input,"Missing input");
    Source source(e,input);
    Sha256 hash;
    int n;
    while ((n=source.next())>0) hash.update({source.data.data(),size_t(n)});
    check(n==0,"Invalid stream read");
    return array(e,hash.finish());
} catch (const std::exception& ex) { fail(e,ex.what()); return nullptr; }

extern "C" JNIEXPORT jstring JNICALL
Java_com_winlator_cmod_core_Sha256Util_hex(JNIEnv* e,jclass,jbyteArray data) try {
    Sha256 hash;
    hash.update(bytes(e,data));
    return e->NewStringUTF(hash.hex().c_str());
} catch (const std::exception& ex) { fail(e,ex.what()); return nullptr; }

extern "C" JNIEXPORT jstring JNICALL
Java_com_winlator_cmod_core_Sha256Util_fileHex(JNIEnv* e,jclass,jbyteArray file) try {
    return e->NewStringUTF(fileHash(AT_FDCWD,path(e,file).c_str()).c_str());
} catch (const std::exception& ex) { fail(e,ex.what()); return nullptr; }

extern "C" JNIEXPORT jboolean JNICALL
Java_com_winlator_cmod_core_Sha256Util_marker(JNIEnv* e,jclass,jbyteArray file,jbyteArray expected) try {
    struct stat st{};
    auto fd=regular(AT_FDCWD,path(e,file).c_str(),st);
    if (st.st_size!=32 || e->GetArrayLength(expected)!=32) return false;
    char data[32];
    exact(fd.Get(),data,sizeof(data));
    verify(fd.Get(),st);
    return string_view(data,32)==bytes(e,expected);
} catch (const std::exception&) { return false; }

extern "C" JNIEXPORT jboolean JNICALL
Java_com_winlator_cmod_core_Sha256Util_verify(JNIEnv* e,jclass,jbyteArray data,jbyteArray expected) try {
    auto hex=bytes(e,expected);
    if (hex.size()!=64) return false;
    for (char& c:hex) if (c>='A' && c<='F') c+='a'-'A';
    Sha256 hash;
    hash.update(bytes(e,data));
    return hash.hex()==hex;
} catch (const std::exception& ex) { fail(e,ex.what()); return false; }
