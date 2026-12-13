#include "file_access.h"
#include <chrono>
#include <deque>
#include <strings.h>

namespace winlite::files {
namespace {
using Clock = std::chrono::steady_clock;

// Flat directory snapshots follow links for navigation. Recursive queries
// always open each component relative to its parent without following links.
string listing(const string& root, bool hideDots, bool foldersOnly) {
    Fd dir(open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    check(bool(dir), "Cannot open folder");
    string data;
    children(dir.Get(), ".", [&](int parent, const char* name) {
        if (hideDots && *name == '.') return true;
        struct stat st{};
        if (fstatat(parent, name, &st, 0) &&
            (fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISLNK(st.st_mode))) return true;
        const bool folder = S_ISDIR(st.st_mode);
        if (!folder && foldersOnly) return true;
        const auto length = strlen(name);
        check(length <= UINT16_MAX, "Name too long");
        const int64_t metadata[] = {st.st_size, st.st_mtim.tv_sec * 1000LL + st.st_mtim.tv_nsec / 1000000};
        const uint16_t count = length;
        data.append(reinterpret_cast<const char*>(metadata), sizeof(metadata));
        data.append(reinterpret_cast<const char*>(&count), sizeof(count));
        data.push_back(folder);
        data.append(name, length);
        return true;
    });
    return data;
}

struct Tree {
    JNIEnv* env;
    jobject cancelled;
    jmethodID query{};
    int limit;
    Clock::time_point deadline;
    bool collectPaths, allFiles = false;
    bool partial = false;
    int64_t size = 0, visited = 0;
    string prefix, matches;

    bool stopScan() {
        partial = true;
        return false;
    }

    bool visit(int parent, const char* name, unsigned depth) {
        if ((limit && visited >= limit) || depth > 256 ||
            (deadline != Clock::time_point::max() && Clock::now() >= deadline))
            return stopScan();
        if (cancelled && (visited & 255) == 0) {
            bool stop = env->CallBooleanMethod(cancelled, query);
            check(!env->ExceptionCheck(), "Cancellation check failed");
            if (stop) return stopScan();
        }
        ++visited;
        struct stat st{};
        if (fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW)) {
            partial = true;
        } else if (S_ISDIR(st.st_mode)) {
            const auto saved = prefix.size();
            if (collectPaths && depth) prefix.append(name).push_back('/');
            bool more = true;
            try {
                children(parent, name, [&](int dir, const char* child) {
                    return more = visit(dir, child, depth + 1);
                });
            } catch (const std::runtime_error&) {
                if (env->ExceptionCheck()) throw;
                partial = true;
            }
            prefix.resize(saved);
            return more;
        } else if (S_ISREG(st.st_mode)) {
            if (st.st_size < 0 || st.st_size > INT64_MAX - size) partial = true;
            else size += st.st_size;
            if (collectPaths && depth) {
                auto dot = strrchr(name, '.');
                if (allFiles || (dot && !strcasecmp(dot, ".exe"))) matches.append(prefix).append(name).push_back(0);
            }
        } else if (!limit && !collectPaths) {
            // A transfer must not treat a skipped link or device as verified.
            partial = true;
        }
        return true;
    }
};
}
#define INDEX_JNI(name) Java_com_winlator_cmod_core_NativeFileIndex_##name
extern "C" JNIEXPORT jbyteArray JNICALL INDEX_JNI(snapshot)(
        JNIEnv* e, jclass, jbyteArray root, jboolean hidden, jboolean folders) {
    try { return array(e, listing(path(e, root), hidden, folders)); }
    catch (const std::exception& ex) { fail(e, ex.what()); return nullptr; }
}

extern "C" JNIEXPORT jbyteArray JNICALL INDEX_JNI(scan)(
        JNIEnv* e, jclass, jbyteArray root, jint limit, jlong ms, jobject cancel, jlongArray totals, jboolean allFiles) {
    try {
        auto deadline = ms > 0 ? Clock::now() + std::chrono::milliseconds(std::min<jlong>(ms, INT32_MAX))
                               : Clock::time_point::max();
        Tree tree{e, cancel, nullptr, limit, deadline, !totals, bool(allFiles), false, 0, 0, {}, {}};
        if (cancel) {
            tree.query = callbackMethod(e,cancel, "getAsBoolean", "()Z");
        }
        tree.visit(AT_FDCWD, path(e, root).c_str(), 0);
        if (!totals) return array(e, tree.matches);
        const jlong values[] = {tree.size, tree.partial};
        e->SetLongArrayRegion(totals, 0, 2, values);
    } catch (const std::exception& ex) { fail(e, ex.what()); }
    return nullptr;
}

namespace {
enum Selection { Names, Folders, Regular, Profiles, Runtimes, AnyEntry };

bool populated(int parent, const char* name) {
    bool found = false;
    children(parent, name, [&](int, const char*) {
        found = true;
        return false;
    });
    return found;
}

string selectNames(const string& root, jint mode, const string& filter) {
    string result;
    Fd fd(open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    check(bool(fd), "Cannot open folder");
    children(fd.Get(), ".", [&](int parent, const char* name) {
        string_view n(name);
        struct stat st{};
        if (mode == Runtimes) {
            if (!n.starts_with(filter)) return true;
            try {
                if (!populated(parent, name)) return true;
            } catch (const std::runtime_error&) { return true; }
        } else if (mode == Profiles) {
            Fd folder(openat(parent, name, directory));
            if (!folder || fstatat(folder.Get(), filter.c_str(), &st, AT_SYMLINK_NOFOLLOW)
                    || !S_ISREG(st.st_mode)) return true;
        } else {
            if (n.size() < filter.size() ||
                    strcasecmp(name + n.size() - filter.size(), filter.c_str())) return true;
            if (mode == Folders || mode == Regular) {
                if (fstatat(parent, name, &st, 0)) return true;
                if (mode == Folders ? !S_ISDIR(st.st_mode) : !S_ISREG(st.st_mode)) return true;
            }
        }
        result.append(name).push_back(0);
        return mode != AnyEntry;
    });
    return result;
}

// Reopen queued directories one component at a time so a swapped symlink cannot
// escape the provider root. Breadth-first order keeps nearby results first.
string documents(JNIEnv* e, jclass type, const string& root, const string& query, jstring needle) {
    Fd base(open(root.c_str(), directory));
    check(bool(base), "Cannot open document root");
    auto unicode = e->GetStaticMethodID(type, "matchesUnicode", "([BLjava/lang/String;)Z");
    check(unicode, "Missing Unicode matcher");
    std::deque<string> pending{""};
    string out;
    int remaining = 50;
    while (!pending.empty() && remaining) {
        string prefix = std::move(pending.front());
        pending.pop_front();
        Fd dir;
        int parent = base.Get();
        for (size_t i = 0; i < prefix.size();) {
            auto end = prefix.find('/', i);
            dir.Reset(openat(parent, prefix.substr(i, end-i).c_str(), directory));
            parent = dir.Get();
            if (!dir) break;
            i = end+1;
        }
        if (parent < 0) continue;
        try {
            children(parent, ".", [&](int fd, const char* name) {
                struct stat st{};
                if (fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW)) return true;
                if (S_ISDIR(st.st_mode)) pending.push_back(prefix + name + "/");
                else if (S_ISREG(st.st_mode)) {
                    bool match = strcasestr(name, query.c_str()) != nullptr;
                    if (!match && std::any_of(name, name+strlen(name), [](unsigned char c){ return c>=128; })) {
                        auto data = array(e, name);
                        match = e->CallStaticBooleanMethod(type, unicode, data, needle);
                        e->DeleteLocalRef(data);
                        check(!e->ExceptionCheck(), "Document matcher failed");
                    }
                    if (match) {
                        out.append(prefix).append(name).push_back(0);
                        --remaining;
                    }
                }
                return remaining > 0;
            });
        } catch (const std::runtime_error&) {
            if (e->ExceptionCheck()) throw;
        }
    }
    return out;
}
}

extern "C" JNIEXPORT jbyteArray JNICALL INDEX_JNI(select)(
        JNIEnv* e, jclass, jbyteArray root, jint mode, jbyteArray filter) {
    try { return array(e, selectNames(path(e,root), mode, bytes(e,filter))); }
    catch (const std::exception& ex) { fail(e, ex.what()); return nullptr; }
}

extern "C" JNIEXPORT jbyteArray JNICALL INDEX_JNI(search)(
        JNIEnv* e, jclass type, jbyteArray root, jbyteArray query, jstring needle) {
    try { return array(e, documents(e, type, path(e,root), bytes(e,query), needle)); }
    catch (const std::exception& ex) { fail(e, ex.what()); return nullptr; }
}

// Runtime identifiers have an optional subversion between version and architecture.
extern "C" JNIEXPORT jbyteArray JNICALL INDEX_JNI(runtimeParts)(JNIEnv* e, jclass, jbyteArray identifier) {
    try {
        string id = bytes(e, identifier);
        if (!id.starts_with("wine-") && !id.starts_with("proton-")) return nullptr;
        auto first = id.find('-'), last = id.rfind('-');
        if (first == last) return nullptr;
        string arch = id.substr(last+1);
        if (arch != "arm64ec" && arch != "x86" && arch != "x86_64") return nullptr;
        string version = id.substr(first+1, last-first-1);
        auto separator = version.find('-');
        string sub;
        if (separator != string::npos) {
            sub = version.substr(separator+1);
            version.resize(separator);
        }
        if (version.empty() || version.find_first_not_of("0123456789.") != string::npos ||
                sub.find_first_not_of("0123456789.") != string::npos) return nullptr;
        return array(e, id.substr(0, first) + '\0' + version + '\0' + sub + '\0' + arch + '\0');
    } catch (const std::exception& ex) { fail(e, ex.what()); return nullptr; }
}
}
