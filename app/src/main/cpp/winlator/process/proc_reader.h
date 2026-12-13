#pragma once
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <string_view>
#include <unistd.h>

namespace winlite::guest::proc {
class File {
public:
    File(int dir, const char* name, int extra = 0)
        : fd(openat(dir, name, O_RDONLY | O_CLOEXEC | extra)) {}
    ~File() { if (fd >= 0) close(fd); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    const int fd;
};
struct CloseDir {
    void operator()(DIR* dir) const { closedir(dir); }
};
using Directory = std::unique_ptr<DIR, CloseDir>;

template<size_t N>
ssize_t readFile(int dir, const char* name, char (&buf)[N]) {
    File file(dir, name);
    if (file.fd < 0) return -1;
    ssize_t n;
    do n = read(file.fd, buf, N - 1); while (n < 0 && errno == EINTR);
    if (n <= 0) return -1;
    buf[n] = 0;
    return n;
}

inline int number(std::string_view s) {
    if (s.empty() || s.front() < '1' || s.front() > '9') return 0;
    int value{};
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    return ec == std::errc{} && end == s.data() + s.size() ? value : 0;
}

inline bool owned(int dir, uid_t uid) {
    char buf[2048];
    if (readFile(dir, "status", buf) < 0) return false;
    const char* key = std::strstr(buf, "\nUid:");
    unsigned real{};
    return key && std::sscanf(key + 5, "%u", &real) == 1 && real == uid;
}

}
