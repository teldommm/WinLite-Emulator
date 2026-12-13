#pragma once
#include "proc_reader.h"
#include "files/native_io.h"
#include <chrono>
#include <mutex>
#include <poll.h>
#include <sys/inotify.h>

namespace winlite::guest::pipeline {
using files::Fd;
using std::string;
using std::string_view;
using Clock = std::chrono::steady_clock;
constexpr char Request[] = "pipeline_cache.request";
constexpr char Done[] = "pipeline_cache.request.done";
constexpr string_view Alive = "pipeline_cache.request.alive.";
enum Status { Skipped, Saved, Timeout, Failed, Cancelled };

// Markers belong to the wrapper, not to the cache data itself. Restrict cleanup
// to the protocol's three names and never follow a marker symlink.
inline bool listeners(int dir, bool clear) {
    Fd listing(openat(dir, ".", O_DIRECTORY|O_RDONLY|O_CLOEXEC));
    files::check(bool(listing), "Cannot open pipeline cache directory");
    proc::Directory entries(fdopendir(listing.Get()));
    files::check(bool(entries), "Cannot list pipeline cache markers");
    listing.Take();
    for (;;) {
        errno = 0;
        auto* entry = readdir(entries.get());
        if (!entry) {
            files::check(!errno, "Cannot read pipeline cache directory");
            return false;
        }
        string_view name(entry->d_name);
        int pid = name.starts_with(Alive) ? proc::number(name.substr(Alive.size())) : 0;
        if (clear) {
            if (pid || name == Request || name == Done)
                unlinkat(dir, entry->d_name, 0);
        } else if (pid > 1) {
            struct stat marker{}, process{};
            if (!fstatat(dir, entry->d_name, &marker, AT_SYMLINK_NOFOLLOW) && S_ISREG(marker.st_mode) &&
                !stat(("/proc/" + std::to_string(pid)).c_str(), &process) && process.st_uid == getuid())
                return true;
        }
    }
}

// The guest launch directory is ImageFs.rootDir. A custom environment entry
// must never redirect cleanup into an arbitrary directory.
inline string prepare(const string& root, string_view environment) {
    if (root.empty() || root.front() != '/') return {};
    string dir = root + "/usr/var/cache";
    const string setting = "WRAPPER_PIPELINE_CACHE_REQUEST=" + dir + "/" + Request;
    while (!environment.empty()) {
        auto end = environment.find('\0');
        if (environment.substr(0,end) == setting) {
            Fd fd(open(dir.c_str(), O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW));
            if (fd) listeners(fd.Get(), true);
            return dir;
        }
        if (end == string_view::npos) break;
        environment.remove_prefix(end+1);
    }
    return {};
}

inline bool acknowledged(int dir, const string& token) {
    Fd fd(openat(dir, Done, O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC));
    struct stat st{};
    if (!fd || fstat(fd.Get(), &st) || !S_ISREG(st.st_mode) || st.st_size != off_t(token.size()))
        return false;
    char data[32];
    return token.size() < sizeof(data) && files::readBlock(fd.Get(), data, sizeof(data)) == token.size()
            && !memcmp(data, token.data(), token.size());
}

inline std::mutex requests;
template<class CancelledFn>
Status save(const string& directory, CancelledFn cancelled,
            std::chrono::milliseconds limit = std::chrono::seconds(30)) {
    using namespace std::chrono;
    if (directory.empty()) return Skipped;
    std::lock_guard serial(requests);
    if (cancelled()) return Cancelled;
    Fd dir(open(directory.c_str(), O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW));
    if (!dir || !listeners(dir.Get(), false)) return Skipped;
    Fd watch(inotify_init1(IN_CLOEXEC|IN_NONBLOCK));
    if (watch && inotify_add_watch(watch.Get(), directory.c_str(),
            IN_CLOSE_WRITE|IN_MOVED_TO|IN_DELETE|IN_DELETE_SELF|IN_MOVE_SELF) < 0) watch.Reset();
    // Publish a complete decimal token, even if the wrapper reads immediately.
    auto token = std::to_string(duration_cast<nanoseconds>(Clock::now().time_since_epoch()).count());
    files::Output request(dir.Get());
    files::writeAll(request.get(), token.data(), token.size());
    if (cancelled()) return Cancelled;
    request.commit(Request, 0600, false);
    auto deadline = Clock::now() + limit;
    auto nextCheck = Clock::now() + milliseconds(250);
    for (;;) {
        if (acknowledged(dir.Get(), token)) return Saved;
        auto now = Clock::now();
        if (now >= deadline) return Timeout;
        if (now >= nextCheck) {
            if (cancelled()) return Cancelled;
            if (!listeners(dir.Get(), false)) return Skipped;
            nextCheck = now + milliseconds(250);
        }
        // Also check periodically for dead PIDs and filesystems without notifications.
        int wait = int(ceil<milliseconds>(std::min(deadline, nextCheck) - now).count());
        pollfd event{watch.Get(), POLLIN, 0};
        int rc = poll(&event, 1, watch ? wait : std::min(wait, 100));
        if (rc < 0 && errno != EINTR) return Failed;
        if (rc > 0) {
            alignas(inotify_event) char buffer[4096];
            if (event.revents & (POLLERR|POLLNVAL|POLLHUP) ||
                read(watch.Get(), buffer, sizeof(buffer)) <= 0) watch.Reset();
        }
    }
}
}
