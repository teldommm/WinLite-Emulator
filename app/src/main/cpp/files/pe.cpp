#include "io.h"
#include "pe_resources.h"
#include <algorithm>
#include <span>
#include <unordered_map>
#include <vector>

namespace winlite::files {
namespace {
using namespace pe;
struct IconImage : Image {
    using Image::Image;
    std::vector<Resource> candidates() {
        std::vector<Resource> groups, icons;
        resources([](uint32_t type){ return type==3 || type==14; },
                  [&](uint32_t type, Resource r){ (type==3 ? icons : groups).push_back(r); });
        std::unordered_map<uint64_t,Resource> localized;
        std::unordered_map<uint32_t,Resource> first;
        for (auto r:icons) {
            first.try_emplace(r.id,r);
            localized.try_emplace((uint64_t(r.language)<<32)|r.id,r);
        }
        std::vector<Resource> choices;
        for (auto group:groups) {
            if (group.size>65536) continue;
            try {
                auto g=load(group);
                size_t n=u16(g,4);
                require(u16(g,0)==0 && u16(g,2)==1 && 6+14*n<=g.size());
                std::vector<std::pair<unsigned,Resource>> ranked;
                for (size_t p=6;p<6+14*n;p+=14) {
                    auto id=u16(g,p+12);
                    auto fallback=first.find(id);
                    if (fallback==first.end()) continue;
                    auto match=localized.find((uint64_t(group.language)<<32)|id);
                    unsigned w=g[p]?g[p]:256, h=g[p+1]?g[p+1]:256;
                    ranked.emplace_back(w*h*64+std::min<unsigned>(32,u16(g,p+6)),
                                        match==localized.end()?fallback->second:match->second);
                }
                std::stable_sort(ranked.begin(),ranked.end(),[](auto& a,auto& b){ return a.first>b.first; });
                for (auto& pair:ranked) {
                    choices.push_back(pair.second);
                    if (choices.size()==128) return choices;
                }
            } catch (Invalid&) { continue; }
        }
        if (choices.empty()) return icons;
        return choices;
    }
};

// ICO bitmaps store bottom-up XOR rows followed by a one-bit AND mask.
jobject decode(JNIEnv* e,jobject decoder,jmethodID png,jmethodID argb,const Bytes& data) {
    if (data.size()>=33 && !memcmp(data.data(),"\x89PNG\r\n\x1a\n\0\0\0\rIHDR",16)) {
        auto w=__builtin_bswap32(u32(data,16)), h=__builtin_bswap32(u32(data,20));
        require(w && h && w<=1024 && h<=1024);
        auto bytes=array(e,{reinterpret_cast<const char*>(data.data()),data.size()});
        auto result=e->CallObjectMethod(decoder,png,bytes);
        e->DeleteLocalRef(bytes);
        return result;
    }
    size_t header=u32(data,0),w=u32(data,4), doubled=u32(data,8),h=doubled/2;
    auto bpp=u16(data,14);
    require(header>=40 && header<=data.size() && u16(data,12)==1 && !u32(data,16));
    require(w && h && w<=1024 && h<=1024 && !(doubled%2));
    require(bpp==1 || bpp==4 || bpp==8 || bpp==24 || bpp==32);
    size_t colors=u32(data,32);
    if (!colors && bpp<=8) colors=1u<<bpp;
    require(colors<=256);
    size_t offset=header+4*colors, stride=((w*bpp+31)/32)*4;
    size_t mask=offset+h*stride, step=((w+31)/32)*4;
    require(mask<=data.size());
    std::vector<jint> pixels(w*h);
    bool alpha=false;
    for (size_t y=0;y<h;++y) for (size_t x=0;x<w;++x) {
        size_t p=offset+(h-1-y)*stride+x*bpp/8;
        uint32_t color;
        if (bpp<=8) {
            size_t index=(data[p]>>(8-bpp-(x*bpp)%8))&((1u<<bpp)-1);
            require(index<colors);
            color=u32(data,header+4*index)&0xffffff;
        } else {
            color=data[p]|(data[p+1]<<8)|(data[p+2]<<16);
            if (bpp==32) color|=uint32_t(data[p+3])<<24;
        }
        alpha|=bool(color>>24);
        pixels[y*w+x]=jint(color);
    }
    if (!alpha) for (size_t y=0;y<h;++y) for (size_t x=0;x<w;++x) {
        bool clear=mask+h*step<=data.size() && (data[mask+(h-1-y)*step+x/8]&(128>>(x%8)));
        auto& pixel=pixels[y*w+x];
        pixel=clear?0:jint(uint32_t(pixel)|0xff000000u);
    }
    auto output=e->NewIntArray(pixels.size());
    if (!output) return nullptr;
    e->SetIntArrayRegion(output,0,pixels.size(),pixels.data());
    if (e->ExceptionCheck()) return nullptr;
    auto result=e->CallObjectMethod(decoder,argb,output,jint(w),jint(h));
    e->DeleteLocalRef(output);
    return result;
}
}
}

extern "C" JNIEXPORT jobject JNICALL Java_com_winlator_cmod_core_NativePe_read(
        JNIEnv* e,jclass,jbyteArray filename,jobject decoder) {
    using namespace winlite::files;
    try {
        IconImage image(path(e,filename));
        auto type=e->GetObjectClass(decoder);
        if (!type) return nullptr;
        auto png=e->GetMethodID(type,"png","([B)Ljava/lang/Object;");
        if (!png) return nullptr;
        auto argb=e->GetMethodID(type,"argb","([III)Ljava/lang/Object;");
        if (!argb) return nullptr;
        int attempts=0;
        for (auto r:image.candidates()) {
            if (++attempts>128) break;
            try {
                auto result=decode(e,decoder,png,argb,image.load(r));
                if (e->ExceptionCheck() || result) return result;
            } catch (Invalid&) { continue; }
        }
    } catch (Invalid&) {
        return nullptr;
    } catch (const std::exception& ex) {
        fail(e,ex.what());
    }
    return nullptr;
}
