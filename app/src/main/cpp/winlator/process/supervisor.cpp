#include "process_runtime.h"
#include "pipeline_cache.h"
#include "proc_reader.h"
#include "files/io.h"
#include <chrono>
#include <thread>
#include <sys/eventfd.h>
#include <csignal>
#include <list>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

namespace winlite::guest {
namespace {
using namespace winlite::files;

struct Pipe {
    Fd reader, writer;
    void create(bool nonblocking) {
        int fds[2];
        check(pipe2(fds, O_CLOEXEC) == 0, "Cannot create child pipe");
        reader.Reset(fds[0]);
        writer.Reset(fds[1]);
        check(fds[0] > STDERR_FILENO && (!nonblocking || !fcntl(fds[0], F_SETFL, O_NONBLOCK)),
              "Cannot prepare child pipe");
    }
};

struct Child {
    jint ticket;
    pid_t pid = -1;
    Fd pidfd, output[2];
    int status = -1;
    int remaining[2]{};
    unsigned stream = 0;
    explicit Child(jint id) : ticket(id) {}

    void reap() {
        if (status >= 0) return;
        int code;
        pid_t rc = waitpid(pid, &code, WNOHANG);
        if (!rc || (rc < 0 && errno == EINTR)) return;
        status = rc < 0 ? 255 : WIFEXITED(code) ? WEXITSTATUS(code) : 128 + WTERMSIG(code);
        // Descendants may keep a pipe open indefinitely. Drain exactly the
        // bytes queued at exit before reporting the launcher's status.
        for (int i = 0; i < 2; ++i) {
            if (!output[i]) continue;
            if (ioctl(output[i].Get(), FIONREAD, &remaining[i]) || !remaining[i]) output[i].Reset();
        }
    }
};

// Launchers only append. The single consumer owns all poll and waitpid calls.
std::mutex guard;
std::list<Child> incoming, active;
std::vector<pollfd> watches;
Fd wake;

std::vector<char*> unpack(string& packed) {
    std::vector<char*> args;
    for (size_t i = 0; i < packed.size();) {
        args.push_back(packed.data() + i);
        i += strlen(args.back()) + 1;
    }
    args.push_back(nullptr);
    return args;
}

std::vector<string> candidates(const char* program, const std::vector<char*>& env) {
    if (strchr(program, '/')) return {program};
    string_view paths = "/system/bin:/usr/bin:/bin";
    for (auto entry : env)
        if (entry && !strncmp(entry, "PATH=", 5)) paths = entry + 5;
    std::vector<string> result;
    for (;;) {
        auto sep = paths.find(':');
        auto dir = paths.substr(0, sep);
        result.emplace_back(dir.empty() ? string(program) : string(dir) + "/" + program);
        if (sep == paths.npos) return result;
        paths.remove_prefix(sep + 1);
    }
}

std::vector<int> inheritedDescriptors() {
    proc::Directory dir(opendir("/proc/self/fd"));
    check(bool(dir), "Cannot inspect child descriptors");
    std::vector<int> result;
    while (auto* entry = readdir(dir.get())) {
        int fd = proc::number(entry->d_name);
        if (fd > STDERR_FILENO && fcntl(fd, F_GETFD) == 0) result.push_back(fd);
    }
    return result;
}

pid_t launch(Child& child, string args, string vars, const string& cwd, bool debug) {
    auto argv = unpack(args), env = unpack(vars);
    check(argv.front() && *argv.front(), "Missing program");
    auto paths = candidates(argv.front(), env);
    Fd devnull(open("/dev/null", O_RDWR | O_CLOEXEC));
    check(devnull.Get() > STDERR_FILENO, "Cannot redirect child streams");
    Pipe errors, logs[2];
    errors.create(false);
    if (debug) for (auto& log : logs) log.create(true);
    int out = debug ? logs[0].writer.Get() : devnull.Get();
    int err = debug ? logs[1].writer.Get() : devnull.Get();
    auto inherited = inheritedDescriptors();
    sigset_t empty;
    sigemptyset(&empty);
    pid_t pid = fork();
    check(pid >= 0, "Cannot fork child");
    if (pid == 0) {
        // No allocation, locks, JNI or runtime cleanup after fork.
        for (int fd : inherited) fcntl(fd, F_SETFD, FD_CLOEXEC);
        sigprocmask(SIG_SETMASK, &empty, nullptr);
        signal(SIGPIPE, SIG_DFL);
        if (dup2(devnull.Get(), 0) >= 0 && dup2(out, 1) >= 0 && dup2(err, 2) >= 0 &&
            (cwd.empty() || chdir(cwd.c_str()) == 0)) {
            for (const auto& file : paths) {
                execve(file.c_str(), argv.data(), env.data());
                if (errno != ENOENT && errno != ENOTDIR && errno != EACCES) break;
            }
        }
        int error = errno;
        while (write(errors.writer.Get(), &error, sizeof(error)) < 0 && errno == EINTR) {}
        _exit(127);
    }
    errors.writer.Reset();
    int error = 0;
    ssize_t n;
    do { n = read(errors.reader.Get(), &error, sizeof(error)); } while (n < 0 && errno == EINTR);
    if (n != 0) {
        if (n < 0) kill(pid, SIGKILL);
        while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        throw std::runtime_error(error ? strerror(error) : "Child startup failed");
    }
    for (int i = 0; i < 2; ++i) child.output[i] = std::move(logs[i].reader);
    child.pidfd.Reset(openPidDescriptor(pid));
    child.pid = pid;
    return pid;
}

// High word is a unique launch ticket, low word is a signed chunk length
// (stdout positive, stderr negative) or 65536 + exit status.
jlong next(JNIEnv* e, jbyteArray buffer) {
    jbyte block[16384];
    for (;;) {
        {
            std::lock_guard lock(guard);
            if (!wake) wake.Reset(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
            if (wake) {
                uint64_t count;
                while (read(wake.Get(), &count, sizeof(count)) < 0 && errno == EINTR) {}
            }
            active.splice(active.end(), incoming);
            if (active.empty()) {
                wake.Reset();
                return 0;
            }
        }
        watches.clear();
        if (wake) watches.push_back({wake.Get(), POLLIN, 0});
        int timeout = wake ? -1 : 50;
        for (size_t left = active.size(); left; --left) {
            Child& child = active.front();
            child.reap();
            if (child.pidfd && child.status < 0) watches.push_back({child.pidfd.Get(), POLLIN, 0});
            else timeout = 50;
            const jlong tag = jlong(child.ticket) << 32;
            for (int attempt = 0; attempt < 2; ++attempt) {
                unsigned i = child.stream;
                child.stream ^= 1;
                auto& pipe = child.output[i];
                if (!pipe) continue;
                size_t count = child.status < 0 ? sizeof(block) :
                    std::min(sizeof(block), size_t(child.remaining[i]));
                ssize_t n = read(pipe.Get(), block, count);
                if (n > 0) {
                    if (child.status >= 0 && !(child.remaining[i] -= n)) pipe.Reset();
                    e->SetByteArrayRegion(buffer, 0, n, block);
                    active.splice(active.end(), active, active.begin());
                    return tag | uint32_t(i ? -n : n);
                }
                if (!n || (errno != EAGAIN && errno != EINTR)) pipe.Reset();
                else watches.push_back({pipe.Get(), POLLIN, 0});
            }
            if (child.status >= 0 && !child.output[0] && !child.output[1]) {
                int status = child.status;
                active.pop_front();
                return tag | (65536 + status);
            }
            active.splice(active.end(), active, active.begin());
        }
        poll(watches.data(), watches.size(), timeout);
    }
}
}

#define SUPERVISOR(name) Java_com_winlator_cmod_core_ProcessSupervisor_##name
extern "C" JNIEXPORT jint JNICALL SUPERVISOR(start)(
        JNIEnv* e, jclass, jint ticket, jbyteArray args, jbyteArray vars, jbyteArray cwd,
        jbyteArray session, jboolean debug) {
    try {
        std::list<Child> staged;
        auto& child = staged.emplace_back(ticket);
        string token = session ? path(e, session) : "";
        auto directory = cwd ? path(e, cwd) : string{};
        auto environment = bytes(e, vars);
        string cache;
        if (session) {
            // Cache housekeeping must not prevent a guest from launching.
            try { cache = pipeline::prepare(directory, environment); }
            catch (const std::exception&) { cache.clear(); }
        }
        pid_t pid = launch(child, bytes(e, args), std::move(environment), directory, debug);
        {
            std::lock_guard lock(guard);
            incoming.splice(incoming.end(), staged);
            if (wake) {
                const uint64_t one = 1;
                while (write(wake.Get(), &one, sizeof(one)) < 0 && errno == EINTR) {}
            }
            if (session) {
                processRuntime().begin(std::move(token), std::move(cache));
                proc::File root(AT_FDCWD, "/proc", O_DIRECTORY);
                if (root.fd >= 0) processRuntime().attach(root.fd, pid);
            }
        }
        return pid;
    } catch (const std::exception& ex) { fail(e, ex.what()); return -1; }
}

extern "C" JNIEXPORT jlong JNICALL SUPERVISOR(nextEvent)(JNIEnv* e, jclass, jbyteArray buffer) {
    try { return next(e, buffer); }
    catch (const std::exception& ex) { fail(e, ex.what()); return 0; }
}

extern "C" JNIEXPORT jint JNICALL SUPERVISOR(runTimed)(
        JNIEnv* e, jclass, jbyteArray args, jbyteArray env, jbyteArray cwd, jint timeout) {
    using namespace std::chrono;
    try {
        Child child(0);
        launch(child, files::bytes(e, args), files::bytes(e, env), files::path(e, cwd), false);
        auto deadline = steady_clock::now() + milliseconds(timeout);
        for (;;) {
            child.reap();
            if (child.status >= 0) return child.status;
            if (steady_clock::now() >= deadline) {
                kill(child.pid, SIGKILL);
                while (waitpid(child.pid, nullptr, 0) < 0 && errno == EINTR) {}
                return -1;
            }
            if (child.pidfd) {
                pollfd wait{child.pidfd.Get(), POLLIN, 0};
                auto left = ceil<milliseconds>(deadline - steady_clock::now()).count();
                if (left > 0) poll(&wait, 1, int(left));
            } else std::this_thread::sleep_for(milliseconds(10));
        }
    } catch (const std::exception& ex) { files::fail(e, ex.what()); return -1; }
}
}
