#pragma once
#include "kgsl.h"
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace winlite::metrics {
enum Mask { Cpu=1, Memory=2, Temperature=4, Gpu=8, Power=16, Frequency=32 };
enum Field { Usage, TotalKiB, AvailableKiB, Celsius, Busy, Current, Voltage, Watts, MHz, Count };
using Snapshot = std::array<int64_t, Count>;
struct CpuTime { uint64_t total{}, idle{}; };
bool cpuTime(const char*, CpuTime&);
int load(CpuTime old, CpuTime now);
int gpuValue(const char* path, const char* text);

// Confined to the metrics executor. Independent deadlines let the classic HUD
// request RAM without waking any GPU, thermal or power probes.
class Sampler {
    std::string root;
    Snapshot data{};
    std::array<int64_t,6> due{};
    CpuTime previous{};
    KgslMonitor kgsl;
    std::vector<std::string> gpu, thermal;
    int64_t nextGpuScan{}, nextThermalScan{};
    void discoverGpu();
    void discoverThermal();
    void memory();
    void cpu(int64_t now);
    void temperature(int64_t now);
    void graphics(int64_t now);
    void power();
    void frequency();
public:
    explicit Sampler(std::string prefix = "") : root(std::move(prefix)) { data.fill(-1); }
    void stopGpu() { kgsl.stop(); due[3] = 0; data[Busy] = -1; }
    const Snapshot& sample(int mask, int64_t nowMs);
};
}
