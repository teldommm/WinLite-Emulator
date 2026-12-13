#include "windows_text.h"
#include <strings.h>

namespace winlite::files {
namespace {
// Keep JNI modified UTF-8 end to end. All delimiters are ASCII.
string readText(JNIEnv* e, jstring value) {
    check(value, "Missing shortcut field");
    string s(e->GetStringUTFLength(value), '\0');
    e->GetStringUTFRegion(value, 0, e->GetStringLength(value), s.data());
    check(!e->ExceptionCheck(), "Cannot read shortcut");
    return s;
}

string trim(const string& s) {
    auto first = s.find_first_not_of(" \t\f\v");
    return first == string::npos ? "" : s.substr(first, s.find_last_not_of(" \t\f\v") - first + 1);
}

string field(string s) {
    check(s.find_first_of("\r\n") == string::npos, "Multiline shortcut field");
    return s;
}

string encode(const string& s) {
    string out;
    for (char c : field(s)) {
        if (c == '\\') out += "\\\\\\\\";
        else out += c;
    }
    return out;
}

string quotedTarget(const string& path) {
    check(path.find('"') == string::npos, "Invalid quote in shortcut path");
    return "\"" + encode(path) + "\"";
}

string decode(const string& s) {
    string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] != '\\') {
            out += s[i++];
            continue;
        }
        size_t start = i;
        while (i < s.size() && s[i] == '\\') ++i;
        size_t count = i - start;
        if (count % 4 == 0) {
            out.append(count/4, '\\');
            continue;
        }
        // A shell-escaped space or quote is not a Windows path separator.
        if (i < s.size() && count<=2 && (s[i]==' ' || s[i]=='"' || s[i]=='\t')) continue;
        out.append((count+3)/4, '\\');
    }
    return trim(out);
}

size_t wineEnd(const string& command) {
    bool inQuote = false;
    for (size_t i = 0; i < command.size(); ++i) {
        if (command[i] == '"') inQuote = !inQuote;
        if (!inQuote && (!i || command[i-1] == '/' || command[i-1] == ' ' || command[i-1] == '\t')
                && command.compare(i, 4, "wine") == 0 && i+4 < command.size()
                && (command[i+4] == ' ' || command[i+4] == '\t')) {
            auto pos = command.find_first_not_of(" \t", i+4);
            return pos == string::npos ? command.size() : pos;
        }
    }
    return 0;
}

struct Command {
    string path, args;
    explicit Command(const string& text) : path(text) {
        if (text.starts_with('"')) {
            auto end = text.find('"', 1);
            if (end != string::npos) {
                path = text.substr(1, end-1);
                args = text.substr(end+1);
            }
            return;
        }
        for (size_t i = 4; i < text.size(); ++i) {
            if (text[i] != ' ' && text[i] != '\t') continue;
            for (auto ext : {".exe", ".lnk", ".bat", ".cmd", ".msi"}) {
                if (!strncasecmp(text.data()+i-4, ext, 4)) {
                    path.resize(i);
                    args = text.substr(i);
                    return;
                }
            }
        }
    }
    string filename() const { return path.substr(path.find_last_of("/\\") + 1); }
    string launch(const string& extra) const {
        string result;
        auto at = path.find_last_of("/\\");
        if (at == string::npos || path.ends_with(".lnk")) result = "\"" + path + "\"";
        else {
            result = "/dir ";
            for (char c : parentPath(string_view(path))) {
                if (c == '\\' || c == ' ') result += '\\';
                result += c;
            }
            result += " \"" + filename() + "\"";
        }
        return result + args + (extra.empty() ? "" : " " + extra);
    }
};

struct Desktop {
    std::vector<string> lines, fields{"", "", "", "", ""};
    size_t entry = string::npos, exec = string::npos;
    string id;
    explicit Desktop(const string& text) {
        string section;
        for (size_t pos = 0; pos < text.size();) {
            auto end = text.find_first_of("\r\n", pos);
            auto raw = text.substr(pos, end-pos);
            pos = end == string::npos ? text.size() : end+1;
            if (pos < text.size() && text[end] == '\r' && text[pos] == '\n') ++pos;
            auto line = trim(raw);
            if (line.starts_with('[')) {
                section = line.substr(1, line.find(']')-1);
                if (section == "Desktop Entry") entry = lines.size();
            }
            if (line.starts_with("container_id:")) {
                if (id.empty()) {
                    id = line;
                    fields[4] = trim(line.substr(sizeof("container_id:")-1));
                }
            }
            auto eq = line.find('=');
            if (!line.starts_with('#') && eq != string::npos) {
                auto key = line.substr(0, eq), value = line.substr(eq+1);
                if (section == "Desktop Entry") {
                    if (key == "Exec") {
                        exec = lines.size();
                        auto offset = wineEnd(value);
                        fields[0] = offset ? decode(value.substr(offset)) : value;
                    } else if (key == "Icon") fields[1] = value;
                    else if (key == "Name") fields[3] = value;
                    else if (key == "StartupWMClass") fields[2] = value;
                } else if (section == "Extra Data") {
                    fields.push_back(key);
                    fields.push_back(value);
                }
            }
            lines.push_back(raw);
        }
    }
    string render(bool removeExtras = false, bool removeId = false) const {
        string out;
        bool extra = false;
        for (const auto& raw : lines) {
            auto line = trim(raw);
            if (line.starts_with('[')) extra = line.starts_with("[Extra Data]");
            if ((removeExtras && extra) || (removeId && line.starts_with("container_id:"))) continue;
            out += raw + "\n";
        }
        return out;
    }
};
}
#define SHORTCUT(name) Java_com_winlator_cmod_container_NativeShortcut_##name
#define ON_ERROR catch (const std::exception& ex) { fail(e, ex.what()); return nullptr; }
extern "C" JNIEXPORT jobjectArray JNICALL SHORTCUT(parse)(JNIEnv* e, jclass, jstring text) {
    try {
        Desktop d(readText(e, text));
        auto type = e->FindClass("java/lang/String");
        if (!type) return nullptr;
        auto result = e->NewObjectArray(d.fields.size(), type, nullptr);
        if (!result) return nullptr;
        jsize i = 0;
        for (auto& field : d.fields) {
            auto item = e->NewStringUTF(field.c_str());
            if (!item) return nullptr;
            e->SetObjectArrayElement(result, i++, item);
            e->DeleteLocalRef(item);
            if (e->ExceptionCheck()) return nullptr;
        }
        return result;
    } ON_ERROR
}

extern "C" JNIEXPORT jstring JNICALL SHORTCUT(save)(JNIEnv* e, jclass, jstring text, jobjectArray pairs) {
    try {
        Desktop d(readText(e, text));
        auto result = d.render(true, true);
        if (d.entry == string::npos) result = "[Desktop Entry]\n" + result;
        while (result.ends_with("\n\n")) result.pop_back();
        auto n = e->GetArrayLength(pairs);
        if (n) result += "\n[Extra Data]\n";
        for (jsize i = 0; i < n; ++i) {
            auto item = static_cast<jstring>(e->GetObjectArrayElement(pairs, i));
            result += field(readText(e, item));
            e->DeleteLocalRef(item);
            result += i%2 ? '\n' : '=';
        }
        if (!d.id.empty()) result += d.id + "\n";
        return e->NewStringUTF(result.c_str());
    } ON_ERROR
}

extern "C" JNIEXPORT jstring JNICALL SHORTCUT(relocate)(JNIEnv* e, jclass, jstring text, jint id) {
    try {
        auto result = Desktop(readText(e, text)).render(false, true);
        return e->NewStringUTF((result + "container_id:" + std::to_string(id) + "\n").c_str());
    } ON_ERROR
}

extern "C" JNIEXPORT jstring JNICALL SHORTCUT(replaceTarget)(JNIEnv* e, jclass, jstring text, jstring target) {
    try {
        Desktop d(readText(e, text));
        if (d.entry == string::npos) return nullptr;
        string encoded = quotedTarget(readText(e, target));
        if (d.exec == string::npos) d.lines.insert(d.lines.begin()+d.entry+1, "Exec=wine " + encoded);
        else {
            auto old = trim(d.lines[d.exec]).substr(5);
            auto end = wineEnd(old);
            d.lines[d.exec] = "Exec=" + (end ? old.substr(0,end) : "wine ") +
                encoded + Command(old.substr(end)).args;
        }
        return e->NewStringUTF(d.render().c_str());
    } ON_ERROR
}

extern "C" JNIEXPORT jstring JNICALL SHORTCUT(create)(JNIEnv* e, jclass, jstring name, jstring prefix,
        jstring target, jstring args, jstring icon, jint id, jboolean notify) {
    try {
        string out = "[Desktop Entry]\nName=" + field(readText(e,name)) + "\nExec=";
        if (prefix) out += "env WINEPREFIX=\"" + field(readText(e,prefix)) + "\" ";
        out += "wine " + quotedTarget(readText(e,target));
        if (args && e->GetStringLength(args)) out += " " + encode(readText(e,args));
        out += "\nType=Application\n";
        if (notify) out += "StartupNotify=True\n";
        if (icon) out += "Icon=" + field(readText(e,icon)) + "\n";
        if (id >= 0) out += "container_id:" + std::to_string(id) + "\n";
        return e->NewStringUTF(out.c_str());
    } ON_ERROR
}

extern "C" JNIEXPORT jstring JNICALL SHORTCUT(target)(JNIEnv* e, jclass, jstring text) {
    try { return e->NewStringUTF(Command(readText(e,text)).path.c_str()); } ON_ERROR
}
extern "C" JNIEXPORT jstring JNICALL SHORTCUT(filename)(JNIEnv* e, jclass, jstring text) {
    try { return e->NewStringUTF(Command(readText(e,text)).filename().c_str()); } ON_ERROR
}
extern "C" JNIEXPORT jstring JNICALL SHORTCUT(launch)(JNIEnv* e, jclass, jstring text, jstring extra) {
    try { return e->NewStringUTF(Command(readText(e,text)).launch(readText(e,extra)).c_str()); } ON_ERROR
}
}
