#include "windows_text.h"

using namespace winlite::files;
#define WINDOWS(method) Java_com_winlator_cmod_core_NativeWindows_##method
#define ON_ERROR catch (const std::exception& ex) { fail(e,ex.what()); return nullptr; }

extern "C" JNIEXPORT jbyteArray JNICALL Java_com_winlator_cmod_core_MSLogFont_serialize(
        JNIEnv* e, jclass, jint height, jint width, jint escapement, jint orientation, jint weight,
        jint italic, jint underline, jint strike, jint charset, jint out, jint clip, jint quality,
        jint pitch, jstring face) {
    try {
        string record(92,0);
        size_t at = 0;
        for (auto value : {height,width,escapement,orientation,weight}) {
            binary::put(record,at,uint32_t(value));
            at += 4;
        }
        for (auto value : {italic,underline,strike,charset,out,clip,quality,pitch})
            record[at++] = char(value);
        auto name = text(e,face);
        // LF_FACESIZE includes the terminator. Never truncate inside a surrogate pair.
        size_t count = std::min({name.size(),name.find(u'\0'),size_t(31)});
        if (count && name[count-1]>=0xd800 && name[count-1]<=0xdbff) --count;
        for (size_t i=0; i<count; ++i) binary::put(record,at+2*i,name[i],2);
        return array(e,record);
    } ON_ERROR
}

extern "C" JNIEXPORT jbyteArray JNICALL WINDOWS(clipboardBytes)(JNIEnv* e,jclass,jstring value) {
    try {
        if (!value || e->GetStringLength(value)>524287) return nullptr;
        return array(e,littleEndian(text(e,value)));
    } ON_ERROR
}
extern "C" JNIEXPORT jstring JNICALL WINDOWS(clipboardText)(JNIEnv* e,jclass,jbyteArray data) {
    try {
        if (!data || e->GetArrayLength(data)%2) return nullptr;
        return java(e,wideText(bytes(e,data),true));
    } ON_ERROR
}

namespace {
Text separators(Text path, char16_t to) {
    std::replace(path.begin(),path.end(),to==u'/' ? u'\\' : u'/',to);
    return path;
}
}
extern "C" JNIEXPORT jstring JNICALL WINDOWS(pathPart)(JNIEnv* e,jclass,jstring value,jint part) {
    try {
        auto buffer = text(e,value);
        View path(buffer);
        while (!path.empty() && (path.back()==u'/' || path.back()==u'\\')) path.remove_suffix(1);
        auto slash = path.find_last_of(u"/\\");
        if (part==2) return java(e,parentPath(path));
        auto name = path.substr(slash+1);
        auto dot = name.rfind(u'.');
        if (part==1 && dot!=View::npos && dot+1<name.size()) name=name.substr(0,dot);
        return java(e,name);
    } ON_ERROR
}
extern "C" JNIEXPORT jstring JNICALL WINDOWS(unix)(JNIEnv* e,jclass,jstring value) {
    try { return java(e,separators(text(e,value),u'/')); } ON_ERROR
}
extern "C" JNIEXPORT jstring JNICALL WINDOWS(dos)(JNIEnv* e,jclass,jstring value) {
    try { return java(e,separators(text(e,value),u'\\')); } ON_ERROR
}
extern "C" JNIEXPORT jobjectArray JNICALL WINDOWS(splitDrive)(JNIEnv* e,jclass,jstring value) {
    try {
        auto path = separators(text(e,value),u'/');
        if (path.size()>=3 && path[1]==u':' && path[2]==u'/') {
            if (path[0]>=u'A' && path[0]<=u'Z') path[0]+=32;
            if (path[0]>=u'a' && path[0]<=u'z')
                return strings(e,{View(path).substr(0,1),View(path).substr(3)});
        }
        return strings(e,{u"",path});
    } ON_ERROR
}
extern "C" JNIEXPORT jobjectArray JNICALL WINDOWS(companion)(JNIEnv* e,jclass,jstring drive,jstring relative) {
    try {
        auto letter = text(e,drive), path = text(e,relative);
        check(letter.size()==1 && letter[0]>=u'C' && letter[0]<=u'Y',"Unsupported drive");
        check(path.size()>=4 && path.front()!=u'/' && path.find_first_of(u"\\:\"<>|?*")==Text::npos,
              "Invalid executable path");
        for (auto c : path) check(c>=32 && !(c>=127 && c<=159),"Invalid path character");
        auto ext = path.substr(path.size()-4);
        for (auto& c : ext) if (c>=u'A' && c<=u'Z') c+=32;
        check(ext==u".exe","Expected Windows executable");
        auto full = letter+u":\\"+separators(std::move(path),u'\\');
        return strings(e,{full,parentPath(View(full))});
    } ON_ERROR
}
