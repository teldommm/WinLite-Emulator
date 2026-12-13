#include "base/owned_descriptor.h"
#include <memory>
#include "sampler.h"
#include "nodes.h"
#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <string_view>

namespace winlite::metrics {
namespace {
template<size_t N> bool readText(const std::string& path, char (&buf)[N]) {
    ludashi::x11::OwnedDescriptor fd(open(path.c_str(), O_RDONLY | O_CLOEXEC));
    if (!fd) return false;
    ssize_t n;
    do n = read(fd.Get(), buf, N-1); while (n < 0 && errno == EINTR);
    if (n <= 0) return false;
    buf[n] = 0;
    return true;
}
int64_t number(const char* text, int64_t fallback) {
    char* end;
    errno = 0;
    auto value = strtoll(text, &end, 10);
    return end == text || errno == ERANGE ? fallback : value;
}
template<class F> void children(const std::string& path, F callback) {
    struct Close { void operator()(DIR* d) const { closedir(d); } };
    std::unique_ptr<DIR,Close> dir(opendir(path.c_str()));
    if (!dir) return;
    while (auto* e = readdir(dir.get()))
        if (e->d_name[0] != '.') callback(std::string(e->d_name));
}
std::string lower(std::string value) {
    for (char& c : value) c = char(std::tolower(static_cast<unsigned char>(c)));
    return value;
}
}

bool cpuTime(const char* text, CpuTime& out) {
    unsigned long long v[8]{};
    // guest and guest_nice are already included in user and nice.
    if (sscanf(text,"cpu %llu %llu %llu %llu %llu %llu %llu %llu",
        v,v+1,v+2,v+3,v+4,v+5,v+6,v+7) < 4) return false;
    out = {};
    for (auto n : v) out.total += n;
    out.idle = v[3] + v[4];
    return out.total && out.idle <= out.total;
}
int load(CpuTime old, CpuTime now) {
    if (!old.total || now.total <= old.total || now.idle < old.idle) return -1;
    auto elapsed = now.total - old.total, idle = now.idle - old.idle;
    return idle > elapsed ? -1 : int((elapsed-idle)*100.0/elapsed);
}
void Sampler::cpu(int64_t now) {
    char buf[1024];
    CpuTime current{};
    data[Usage] = -1;
    if (readText(root+"/proc/stat", buf) && cpuTime(buf,current) && now-due[0] < 5000)
        data[Usage] = load(previous,current);
    previous = current;
}
void Sampler::memory() {
    char buf[4096];
    data[TotalKiB] = data[AvailableKiB] = -1;
    if (!readText(root+"/proc/meminfo",buf)) return;
    auto total = strstr(buf,"MemTotal:"), avail = strstr(buf,"MemAvailable:");
    if (!total || !avail) return;
    auto t = number(total+9,-1), a = number(avail+13,-1);
    if (t > 0 && t <= INT64_MAX/1024 && a >= 0 && a <= t) {
        data[TotalKiB] = t;
        data[AvailableKiB] = a;
    }
}
void Sampler::discoverThermal() {
    std::vector<std::pair<int,std::string>> ranked;
    for (auto base : {"/sys/class/thermal/", "/sys/devices/virtual/thermal/"}) {
        auto dir = root+base;
        children(dir,[&](const std::string& name) {
            char type[128];
            if (!name.starts_with("thermal_zone") || !readText(dir+name+"/type",type)) return;
            auto id = lower(type);
            if (id.find("gpu") != std::string::npos) return;
            int rank = 0;
            for (auto token : {"cpu-silicon","cpu-0","cpuss","cpu","s5p-tmu","soc","tsens","cluster","big","little"}) {
                if (id.find(token) != std::string::npos) {
                    ranked.emplace_back(rank,dir+name+"/temp");
                    break;
                }
                ++rank;
            }
        });
    }
    std::sort(ranked.begin(),ranked.end());
    thermal.clear();
    for (auto& item : ranked) thermal.push_back(std::move(item.second));
}
void Sampler::temperature(int64_t now) {
    if (thermal.empty() && now >= nextThermalScan) {
        discoverThermal();
        nextThermalScan = now+60000;
    }
    data[Celsius] = -1;
    char buf[64];
    for (auto& path : thermal) {
        if (!readText(path,buf)) continue;
        auto raw = number(buf,-1);
        if (raw <= 0 || raw > 150000) continue;
        auto c = raw > 1000 ? (raw+500)/1000 : raw;
        if (c >= 1 && c <= 150) { data[Celsius] = c; return; }
    }
    thermal.clear();
}
int gpuValue(const char* path, const char* text) {
    std::string_view name(path);
    if (name.ends_with("/gpubusy")) {
        long long busy, total;
        if (sscanf(text,"%lld %lld",&busy,&total) != 2 || busy < 0 || total < 0) return -1;
        return total ? int(std::min(100.0,100.0*busy/total)) : 0;
    }
    if (name.ends_with("/proc/mtk_mali/utilization")) {
        text = strstr(text,"ACTIVE=");
        if (!text) return -1;
        text += 7;
    }
    text += strcspn(text,"-0123456789@\n");
    auto value = number(text,-1);
    return value < 0 ? -1 : int(std::min<int64_t>(100,value));
}
void Sampler::discoverGpu() {
    gpu.clear();
    auto add = [&](std::string path) {
        if (!access(path.c_str(),R_OK) && std::find(gpu.begin(),gpu.end(),path)==gpu.end())
            gpu.push_back(std::move(path));
    };
    for (auto path : GPU_STATIC_PATHS) add(root+path);
    for (auto base : {"/sys/class/devfreq/", "/sys/devices/virtual/devfreq/", "/sys/devices/platform/"}) {
        auto dir = root+base;
        children(dir,[&](const std::string& name) {
            auto id = lower(name);
            for (auto token : GPU_NODE_TOKENS) if (id.find(token) != std::string::npos) {
                for (auto node : GPU_USAGE_FILES) add(dir+name+"/"+node);
                break;
            }
        });
    }
}
void Sampler::graphics(int64_t now) {
    auto readUsage = [&]() {
        char buf[4096];
        for (const auto& path : gpu) {
            if (!readText(path, buf)) continue;
            int value = gpuValue(path.c_str(), buf);
            if (value >= 0) return value;
        }
        return -1;
    };
    int value = readUsage();
    if (value < 0 && now >= nextGpuScan) {
        discoverGpu();
        nextGpuScan = now + 60000;
        value = readUsage();
    }
    if (value >= 0) kgsl.stop();
    else value = kgsl.read(root, now);
    data[Busy] = value;
}
void Sampler::power() {
    auto first = [&](const auto& paths) -> int64_t {
        char buf[64];
        for (auto path : paths) if (readText(root+path,buf)) {
            auto value = number(buf,0);
            if (value && value != INT64_MIN) return value;
        }
        return 0;
    };
    data[Current] = first(CURRENT_CHANNELS);
    data[Voltage] = first(VOLTAGE_CHANNELS);
    data[Watts] = first(POWER_CHANNELS);
}
void Sampler::frequency() {
    // Only the task panel asks for a separately labelled frequency when
    // Android hides aggregate CPU time. Ignore offline/unreadable cores.
    int64_t total = 0, count = 0;
    const auto dir = root+"/sys/devices/system/cpu/";
    children(dir,[&](const std::string& name) {
        if (!name.starts_with("cpu") || name.size() < 4 ||
                name.find_first_not_of("0123456789",3) != std::string::npos) return;
        char buf[64];
        if (!readText(dir+name+"/cpufreq/scaling_cur_freq",buf)) return;
        auto khz = number(buf,-1);
        if (khz > 0 && khz < 100000000) { total += khz; ++count; }
    });
    data[MHz] = count ? total / (count*1000) : -1;
}

const Snapshot& Sampler::sample(int mask, int64_t now) {
    if ((mask & Cpu) && now >= due[0]) { cpu(now); due[0] = now+400; }
    if ((mask & Memory) && now >= due[1]) { memory(); due[1] = now+400; }
    if ((mask & Temperature) && now >= due[2]) { temperature(now); due[2] = now+1200; }
    if ((mask & Gpu) && now >= due[3]) { graphics(now); due[3] = now+1200; }
    if ((mask & Power) && now >= due[4]) { power(); due[4] = now+1200; }
    if ((mask & Frequency) && data[Usage] < 0 && now >= due[5]) {
        frequency();
        due[5] = now+900;
    }
    return data;
}
}
