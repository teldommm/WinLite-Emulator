#include "file_access.h"
#include <chrono>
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
    bool findExe;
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
            if (findExe && depth) prefix.append(name).push_back('/');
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
            if (findExe && depth) {
                auto dot = strrchr(name, '.');
                if (dot && !strcasecmp(dot, ".exe")) matches.append(prefix).append(name).push_back(0);
            }
        } else if (!limit && !findExe) {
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
        JNIEnv* e, jclass, jbyteArray root, jint limit, jlong ms, jobject cancel, jlongArray totals) {
    try {
        auto deadline = ms > 0 ? Clock::now() + std::chrono::milliseconds(std::min<jlong>(ms, INT32_MAX))
                               : Clock::time_point::max();
        Tree tree{e, cancel, nullptr, limit, deadline, !totals, false, 0, 0, {}, {}};
        if (cancel) {
            tree.query = e->GetMethodID(e->GetObjectClass(cancel), "getAsBoolean", "()Z");
            check(tree.query, "Invalid cancellation callback");
        }
        tree.visit(AT_FDCWD, path(e, root).c_str(), 0);
        if (!totals) return array(e, tree.matches);
        const jlong values[] = {tree.size, tree.partial};
        e->SetLongArrayRegion(totals, 0, 2, values);
    } catch (const std::exception& ex) { fail(e, ex.what()); }
    return nullptr;
}
}
