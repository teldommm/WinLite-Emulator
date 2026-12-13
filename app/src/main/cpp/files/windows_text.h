#pragma once
#include "windows_binary.h"

namespace winlite::files {
using Text = std::u16string;
using View = std::u16string_view;

// Both the desktop command and the Windows path API preserve the root separator.
template<class Char>
std::basic_string_view<Char> parentPath(std::basic_string_view<Char> path) {
    auto slash = path.size();
    while (slash && path[slash-1]!='/' && path[slash-1]!='\\') --slash;
    if (!slash) return path.substr(0,0);
    bool root = slash==1 || (slash==3 && path[1]==':');
    return path.substr(0,root ? slash : slash-1);
}

inline Text text(JNIEnv* e, jstring s) {
    if (!s) return {};
    Text result(e->GetStringLength(s), 0);
    if (!result.empty()) e->GetStringRegion(s, 0, result.size(), reinterpret_cast<jchar*>(result.data()));
    check(!e->ExceptionCheck(), "Cannot read Unicode text");
    return result;
}

inline jstring java(JNIEnv* e, View s) {
    check(s.size() <= INT32_MAX, "Unicode string too large");
    auto result = e->NewString(reinterpret_cast<const jchar*>(s.data()), s.size());
    check(result, "Cannot allocate Unicode string");
    return result;
}

inline jobjectArray strings(JNIEnv* e, std::initializer_list<View> values) {
    auto type = e->FindClass("java/lang/String");
    check(type, "String class unavailable");
    auto result = e->NewObjectArray(values.size(), type, nullptr);
    check(result, "Cannot allocate strings");
    jsize i = 0;
    for (auto value : values) {
        auto item = java(e, value);
        e->SetObjectArrayElement(result, i++, item);
        e->DeleteLocalRef(item);
        check(!e->ExceptionCheck(), "Cannot store string");
    }
    return result;
}

inline string littleEndian(View value) {
    string data;
    data.reserve(value.size()*2);
    for (auto ch : value) binary::append16(data, ch);
    return data;
}

inline Text wideText(string_view data, bool skipNull = false) {
    check(data.size()%2 == 0, "Odd UTF-16 byte count");
    Text result;
    result.reserve(data.size()/2);
    for (size_t i = 0; i < data.size(); i += 2) {
        auto ch = binary::word(data,i);
        if (ch || !skipNull) result += char16_t(ch);
    }
    return result;
}
}
