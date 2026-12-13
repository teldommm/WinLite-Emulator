#include "windows_binary.h"
#include <bit>

namespace winlite::files::bmp {
using namespace binary;
void dimensions(int w,int h) {
    check(w>0 && h>0 && w<=65536 && h<=65536 && int64_t(w)*h<=32*1024*1024,
          "Invalid bitmap dimensions");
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

    auto getPixels=callbackMethod(e,bitmap,"getPixels","([IIIIIII)V");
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
extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_core_MSBitmap_encode(JNIEnv* e,jclass,jbyteArray file,jobject bitmap,jint w,jint h) {
    try {
        binary::save(path(e,file),[&](int fd){ bmp::writeBitmap(e,fd,bitmap,w,h); });
    } catch (const std::exception& ex) { fail(e,ex.what()); }
}
