#include "windows_binary.h"
#include <bit>

namespace winlite::files::bmp {
using namespace binary;
void dimensions(int w,int h) {
    check(w>0 && h>0 && w<=65536 && h<=65536 && int64_t(w)*h<=32*1024*1024,
          "Invalid bitmap dimensions");
}
jintArray readBitmap(JNIEnv* e,int fd,off_t length,jintArray size) {
    string header(54,0);
    exact(fd,header.data(),header.size());
    const auto offset=dword(header,10), declared=dword(header,2), dib=dword(header,14);
    const int width=int32_t(dword(header,18)), signedHeight=int32_t(dword(header,22));
    const auto bits=word(header,28);
    check(header.starts_with("BM") && dib>=40 && uint64_t(dib)+14<=offset &&
          word(header,26)==1 && (bits==24 || bits==32) && !dword(header,30) &&
          signedHeight!=INT32_MIN,"Unsupported BMP");
    int height=std::abs(signedHeight);
    dimensions(width,height);
    const int step=bits/8, stride=(width*step+3)&~3;
    const int64_t end=int64_t(offset)+int64_t(height)*stride;
    check(end<=length && (!declared || (declared>=end && declared<=length)) &&
          lseek(fd,offset,SEEK_SET)==off_t(offset),"Invalid BMP length");
    auto pixels=e->NewIntArray(width*height);
    check(pixels,"Cannot allocate pixels");
    string row(stride,0);
    std::vector<jint> colors(width);
    jint first=0;
    bool blank=true;
    for (int y=0;y<height;++y) {
        exact(fd,row.data(),row.size());
        for (int x=0;x<width;++x) {
            auto p=reinterpret_cast<const uint8_t*>(row.data()+step*x);
            colors[x]=jint(0xff000000u | (p[2]<<16) | (p[1]<<8) | p[0]);
            if (!x && !y) first=colors[x];
            if (colors[x]!=first) blank=false;
        }
        int line=signedHeight<0?y:height-y-1;
        e->SetIntArrayRegion(pixels,line*width,width,colors.data());
        check(!e->ExceptionCheck(),"Cannot return pixels");
    }
    if (blank) return nullptr;
    jint dims[]={width,height};
    e->SetIntArrayRegion(size,0,2,dims);
    return pixels;
}

void writeBitmap(JNIEnv* e,int fd,jobject bitmap,int width,int height) {
    dimensions(width,height);
    static_assert(std::endian::native==std::endian::little);
    string header(54,0);
    header.replace(0,2,"BM");
    put(header,2,54+width*height*4);
    put(header,10,54);
    put(header,14,40);
    put(header,18,width);
    put(header,22,height);
    put(header,26,1,2);
    put(header,28,32,2);
    put(header,34,width*height*4);
    writeAll(fd,header.data(),header.size());

    auto type=e->GetObjectClass(bitmap);
    check(type,"Missing bitmap");
    auto getPixels=e->GetMethodID(type,"getPixels","([IIIIIII)V");
    check(getPixels,"Missing pixel reader");
    // Android accepts a negative stride, so each strip arrives bottom-up.
    int rows=std::min(height,int(Block/sizeof(jint))/width);
    auto pixels=e->NewIntArray(width*rows);
    check(pixels,"Cannot allocate pixel strip");
    std::vector<jint> strip(width*rows);
    for (int bottom=height;bottom>0;) {
        int count=std::min(rows,bottom);
        bottom-=count;
        e->CallVoidMethod(bitmap,getPixels,pixels,(count-1)*width,-width,0,bottom,width,count);
        check(!e->ExceptionCheck(),"Cannot read bitmap");
        e->GetIntArrayRegion(pixels,0,count*width,strip.data());
        check(!e->ExceptionCheck(),"Cannot read pixels");
        for (int i=0;i<count*width;++i) strip[i]|=jint(0xff000000u);
        writeAll(fd,reinterpret_cast<const char*>(strip.data()),count*width*sizeof(jint));
    }
}
}
using namespace winlite::files;
extern "C" JNIEXPORT jintArray JNICALL
Java_com_winlator_cmod_core_MSBitmap_decode(JNIEnv* e,jclass,jbyteArray file,jintArray size) {
    try {
        struct stat st{};
        auto fd=regular(AT_FDCWD,path(e,file).c_str(),st);
        return bmp::readBitmap(e,fd.Get(),st.st_size,size);
    } catch (const std::exception& ex) { fail(e,ex.what()); return nullptr; }
}
extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_core_MSBitmap_encode(JNIEnv* e,jclass,jbyteArray file,jobject bitmap,jint w,jint h) {
    try {
        binary::save(path(e,file),[&](int fd){ bmp::writeBitmap(e,fd,bitmap,w,h); });
    } catch (const std::exception& ex) { fail(e,ex.what()); }
}
