#include "process_runtime.h"
#include "proc_reader.h"
#include <algorithm>
#include <csignal>
#include <dlfcn.h>

namespace winlite::guest {
using namespace proc;
// Field 2 (comm) may contain spaces and parentheses. The start tick in field
// 22 prevents a recycled PID/TID inheriting another task's affinity or hint.
bool parseStat(const char* text, Sample& s) {
    std::string_view line(text);
    auto open = line.find(" (");
    auto close = line.rfind(") ");
    if (open == line.npos || close == line.npos || close < open + 2) return false;
    s.id = number(line.substr(0, open));
    if (!s.id) return false;
    auto length = std::min(sizeof(s.name) - 1, close - open - 2);
    std::memcpy(s.name, text + open + 2, length);
    s.name[length] = 0;
    s.ticks = 0;
    line.remove_prefix(close + 2);
    s.state = line.empty() ? 0 : line.front();
    for (int field = 3; field <= 22; ++field) {
        auto pos = line.find_first_not_of(' ');
        if (pos == line.npos || line[pos] == '\n') return false;
        line.remove_prefix(pos);
        auto end = line.find_first_of(" \n");
        if (field == 4) s.parent = number(line.substr(0,end));
        if (field == 14 || field == 15 || field == 22) {
            auto token = line.substr(0, end);
            uint64_t value{};
            auto limit = token.data() + token.size();
            auto result = std::from_chars(token.data(), limit, value);
            if (result.ec != std::errc{} || result.ptr != limit) return false;
            if (field == 22) {
                s.start = value;
                return true;
            }
            s.ticks += value;
        }
        if (end == line.npos || line[end] == '\n') return false;
        line.remove_prefix(end + 1);
    }
    return false;
}

int openPidDescriptor(pid_t pid) {
    using Open = int(*)(pid_t, unsigned);
    static auto openPid = reinterpret_cast<Open>(dlsym(RTLD_DEFAULT, "pidfd_open"));
    if (openPid) return openPid(pid, 0);
    errno = ENOSYS;
    return -1;
}

namespace {
bool inspect(int fd, pid_t pid, Sample& s) {
    char buf[2048];
    return pid > 1 && pid != getpid() && fd >= 0 && readFile(fd,"stat",buf) > 0
        && parseStat(buf,s) && s.id == pid && s.start && s.state != 'Z' && s.state != 'X'
        && owned(fd,getuid());
}
bool knownIdentity(const std::vector<Sample>& list, Identity id) {
    return std::any_of(list.begin(),list.end(),[&](const Sample& s){ return id == s; });
}

// Prefer libc's pidfd wrappers when present. Avoid unconditionally issuing new
// raw syscalls on devices with older Android syscall filters.
bool deliver(int proc, Identity id, int sig) {
    using Send = int(*)(int,int,siginfo_t*,unsigned);
    static auto sendPid = reinterpret_cast<Send>(dlsym(RTLD_DEFAULT,"pidfd_send_signal"));
    if (sendPid) {
        int fd = openPidDescriptor(id.id);
        if (fd >= 0) {
            bool ok = ProcessRuntime::current(proc,id) && sendPid(fd,sig,nullptr,0) == 0;
            close(fd);
            return ok;
        }
        if (errno == ESRCH) return false;
    }
    return ProcessRuntime::current(proc,id) && kill(id.id,sig) == 0;
}
}

ProcessRuntime& processRuntime() {
    static ProcessRuntime instance;
    return instance;
}

void ProcessRuntime::begin(std::string token, std::string cache) {
    std::lock_guard lock(guard);
    ++generation;
    cacheDirectory = std::move(cache);
    marker = token.empty() ? "" : "WINLITE_GUEST_SESSION="+token;
    launcher = {};
    known.clear();
}

// Read only same-UID candidates, compare exact NUL-delimited entries, never
// store or log other environment entries. Match even across a read boundary.
bool ProcessRuntime::tagged(int dir) const {
    File env(dir,"environ");
    if (env.fd < 0 || marker.empty()) return false;
    char buf[4096];
    size_t pos = 0;
    for (;;) {
        ssize_t n = read(env.fd,buf,sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        for (ssize_t i=0; i<n; ++i) {
            if (!buf[i]) {
                if (pos == marker.size()) return true;
                pos = 0;
            } else if (pos < marker.size() && marker[pos] == buf[i]) ++pos;
            else pos = marker.size()+1;
        }
    }
}

bool ProcessRuntime::current(int proc, Identity id) {
    char name[24];
    snprintf(name,sizeof name,"%d",id.id);
    File dir(proc,name,O_DIRECTORY);
    Sample now;
    return inspect(dir.fd,id.id,now) && id == now;
}

bool ProcessRuntime::attach(int proc, pid_t pid) {
    std::lock_guard lock(guard);
    char name[24];
    snprintf(name,sizeof name,"%d",pid);
    File dir(proc,name,O_DIRECTORY);
    Sample s;
    if (marker.empty() || !inspect(dir.fd,pid,s) || s.parent != getpid()) return false;
    launcher = s;
    return true;
}

void ProcessRuntime::refresh(int proc, bool full) {
    selected.clear();
    pending.clear();
    if (marker.empty()) { known.clear(); return; }
    auto visit = [&](const char* name, pid_t pid) {
        if (pid <= 1 || pid == getpid()) return;
        File dir(proc,name,O_DIRECTORY);
        Sample s;
        if (!inspect(dir.fd,pid,s)) return;
        if (launcher == s || knownIdentity(known,s) || tagged(dir.fd)) selected.push_back(s);
        else if (s.parent > 1 && s.parent != getpid()) pending.push_back(s);
    };
    if (full) {
        // A separate directory description keeps the caller's offset intact.
        int fd = openat(proc,".",O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        Directory it(fd < 0 ? nullptr : fdopendir(fd));
        if (!it) { if (fd >= 0) close(fd); return; }
        while (auto* e = readdir(it.get())) visit(e->d_name,number(e->d_name));
    } else {
        for (const auto& s : known) {
            char name[24];
            snprintf(name,sizeof name,"%d",s.id);
            visit(name,s.id);
        }
    }
    // Wine may rebuild the environment. Admit only descendants of live,
    // verified parents. Retain their identity if the parent subsequently exits.
    for (size_t i=0; i<selected.size(); ++i) {
        for (auto& s : pending) {
            if (s.parent == selected[i].id && s.start >= selected[i].start) {
                selected.push_back(s);
                s.parent = 0;
            }
        }
    }
    known.swap(selected);
}

void ProcessRuntime::snapshot(int proc, bool full, std::vector<Sample>& out) {
    std::lock_guard lock(guard);
    refresh(proc,full);
    out = known;
}

bool ProcessRuntime::running(int proc) {
    std::lock_guard lock(guard);
    // During shutdown poll only previously seen identities. Confirm an empty
    // result with one full scan to catch late guest children.
    if (!known.empty()) refresh(proc,false);
    if (known.empty()) refresh(proc,true);
    return !known.empty();
}

std::string ProcessRuntime::pipelineDirectory(uint64_t expected) {
    std::lock_guard lock(guard);
    return generation == expected ? cacheDirectory : std::string{};
}

uint64_t ProcessRuntime::session() {
    std::lock_guard lock(guard);
    return generation;
}

bool ProcessRuntime::daemon(int proc, pid_t pid, const std::string& path, bool stop) {
    char name[24], command[4096];
    snprintf(name, sizeof(name), "%d", pid);
    File dir(proc, name, O_DIRECTORY);
    Sample id;
    if (!inspect(dir.fd, pid, id)) return false;
    auto length = readFile(dir.fd, "cmdline", command);
    if (length <= 0 || size_t(length) <= path.size() || path != command) return false;
    return !stop || deliver(proc, id, SIGKILL);
}

int ProcessRuntime::control(int signal, pid_t onlyLauncher, uint64_t expected) {
    if (signal != SIGSTOP && signal != SIGCONT && signal != SIGTERM && signal != SIGKILL) return -1;
    std::lock_guard lock(guard);
    if (expected && generation != expected) return 0;
    File proc(AT_FDCWD,"/proc",O_DIRECTORY);
    if (proc.fd < 0) return -1;
    if (onlyLauncher) {
        if (signal == SIGKILL) refresh(proc.fd,true);
        return launcher.id == onlyLauncher && deliver(proc.fd,launcher,signal) ? 1 : 0;
    }
    refresh(proc.fd,true);
    int count = 0;
    for (const auto& s : known) if (deliver(proc.fd,s,signal)) ++count;
    return count;
}
}
