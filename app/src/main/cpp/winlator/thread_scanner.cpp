#include "process/process_runtime.h"
#include "process/proc_reader.h"
#include "thread_controller.h"
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <strings.h>
#include <string_view>
#include <unistd.h>

namespace winlite::guest {
using namespace proc;
namespace {
bool background(const char* name) {
    static constexpr const char* names[] = {"steam", "steam.exe", "steamwebhelper",
        "steamwebhelper.", "steamservice.ex", "wineserver", "wineserver64",
        "services.exe", "explorer.exe"};
    for (auto candidate : names) if (!strcasecmp(name, candidate)) return true;
    return false;
}

int readCapacity(int cpu, const char* file) {
    char path[128], value[32];
    std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/%s", cpu, file);
    if (readFile(AT_FDCWD, path, value) < 0) return 0;
    value[std::strcspn(value, "\n")] = 0;
    return number(value);
}
} // namespace

Controller::Controller(int cpuCount) {
    hz = sysconf(_SC_CLK_TCK);
    if (hz <= 0) hz = 100;
    disabled = cpuCount < 4 || cpuCount > MaxCpus;
    if (disabled) return;
    cpus = cpuCount;
    online = (uint64_t{1} << cpus) - 1;
    for (auto path : {"cpu_capacity", "cpufreq/cpuinfo_max_freq"}) {
        int i = 0;
        for (; i < cpus; ++i) {
            capacity[i] = readCapacity(i, path);
            if (!capacity[i]) break;
        }
        if (i == cpus) return;
    }
    capacity.fill(0);
}

void Controller::discover(const Sample& s, bool hint, bool rescan) {
    auto pid = s.id;
    auto it = std::find_if(processes.begin(), processes.end(),
                           [pid](const Process& p) { return p.sample.id == pid; });
    auto& p = it == processes.end() ? processes.emplace_front() : *it;
    if (p.sample.start != s.start) p = Process{};
    p.sample = s;
    p.seen = true;
    if (rescan) p.managed = true;
    if (hint && !background(s.name)) {
        if (p.hintEpoch && p.hintEpoch + 1 == hintEpoch && s.ticks > p.hintTicks)
            p.load = s.ticks - p.hintTicks;
        p.hintTicks = s.ticks;
        p.hintEpoch = hintEpoch;
    }
}

void Controller::sampleTasks(int dir, Process& p, double dt) {
    char path[32], buf[2048];
    std::snprintf(path, sizeof(path), "%d/task", p.sample.id);
    int fd = openat(dir, path, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
    Directory tasks(fd < 0 ? nullptr : fdopendir(fd));
    if (!tasks) {
        if (fd >= 0) close(fd);
        p.sampled = false;
        return;
    }
    for (auto& [id, task] : p.tasks) task.seen = false;
    while (auto* entry = readdir(tasks.get())) {
        pid_t tid = number(entry->d_name);
        if (!tid) continue;
        char file[32];
        std::snprintf(file, sizeof(file), "%d/stat", tid);
        Sample s;
        if (readFile(fd, file, buf) < 0 || !parseStat(buf, s) || s.id != tid) continue;
        auto [it, inserted] = p.tasks.try_emplace(tid);
        auto& t = it->second;
        if (inserted) t.sequence = ++p.nextSequence;
        else if (t.sample.start != s.start) {
            const auto sequence = t.sequence;
            t = Task{};
            t.sequence = sequence;
        }
        t.sample = s;
        t.seen = true;
        if (p.sampled) {
            t.place.current = get(tid) & online;
            visible |= t.place.current;
        }
        if (p.top) {
            if (t.hintEpoch && t.hintEpoch + 1 == hintEpoch && dt > 0 && s.ticks >= t.hintTicks)
                t.busy = (t.busy + (s.ticks - t.hintTicks) / (hz * dt)) * 0.5;
            else t.busy = 0;
            t.hintTicks = s.ticks;
            t.hintEpoch = hintEpoch;
        }
    }
    std::erase_if(p.tasks, [](const auto& pair) { return !pair.second.seen; });
}

void Controller::scan(bool placement, bool hints, int64_t now) {
    bool place = placement && !disabled;
    if (!place && !hints) return;
    bool rescan = place && (placeEpoch % 3 == 0 || refresh);
    if (place) ++placeEpoch;
    Directory dir(opendir(root));
    if (!dir) {
        for (auto& p : processes) p.top = false;
        return;
    }
    int fd = dirfd(dir.get());
    if (hints) ++hintEpoch;
    for (auto& p : processes) {
        p.top = p.seen = false;
        p.load = 0;
    }
    processRuntime().snapshot(fd, hints || rescan, snapshot);
    for (const auto& entry : snapshot) discover(entry, hints, rescan);
    processes.remove_if([](const Process& p) { return !p.seen; });
    refresh = std::none_of(processes.begin(), processes.end(), [](const Process& p) { return p.managed; });
    for (int i = 0; hints && i < MaxProcesses; ++i) {
        Process* best = nullptr;
        for (auto& p : processes)
            if (!p.top && p.load && (!best || p.load > best->load)) best = &p;
        if (!best) break;
        best->top = true;
    }
    double dt = (now - lastHint) / 1e9;
    if (hints) lastHint = now;
    visible = 0;
    for (auto& p : processes) {
        p.sampled = place && p.managed;
        if (p.sampled || p.top) sampleTasks(fd, p, dt);
    }
    if (place) {
        double elapsed = lastPlace ? (now - lastPlace) / 1e9 : 0;
        lastPlace = now;
        placeThreads(elapsed);
    }
}
} // namespace winlite::guest
