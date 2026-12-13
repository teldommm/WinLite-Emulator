#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <list>
#include <vector>
#include <sys/types.h>
#include <unordered_map>

namespace winlite::guest {

constexpr int MaxCpus = 62;
constexpr int MaxProcesses = 3;
constexpr int MaxHot = 4;
constexpr int MaxHints = 2;

int setAffinity(pid_t tid, uint64_t mask);
uint64_t getAffinity(pid_t tid);

struct Identity {
    pid_t id{};
    uint64_t start{};
    bool operator==(const Identity&) const = default;
};
using Selection = std::array<Identity, MaxHints>;

struct Sample : Identity {
    uint64_t ticks{};
    char name[64]{};
    pid_t parent{};
    char state{};
};
bool parseStat(const char* text, Sample& result);

struct Placement {
    uint64_t ticks{}, current{}, requested{}, effective{};
    double average{}, scale{1};
    unsigned warm{}, cold{}, foreignCount{};
    bool valid{}, hot{}, foreign{}, inherited{}, selected{};
    void clearOwner();
};

// Match the old newest-first task order within each process, including
// after a hash table resize. Processes themselves remain newest-first.
struct TieOrder {
    uint64_t processIndex{};
    uint64_t sequence{};
    bool before(const TieOrder& other) const {
        if (processIndex != other.processIndex) return processIndex < other.processIndex;
        return sequence > other.sequence;
    }
};

struct Task {
    Sample sample;
    Placement place;
    uint64_t sequence{};
    uint64_t hintEpoch{}, hintTicks{};
    double busy{};
    bool seen{};
};

struct Process {
    Sample sample;
    std::unordered_map<pid_t, Task> tasks;
    uint64_t base{}, nextSequence{};
    std::array<uint64_t, 8> history{};
    uint64_t hintEpoch{}, hintTicks{}, load{};
    bool seen{}, managed{}, top{}, sampled{};
    void remember(uint64_t mask);
};

// One instance per guest, used only by the worker. The two policies share raw
// samples but keep independent baselines, hysteresis and sampling epochs.
struct Controller {
    explicit Controller(int cpuCount);
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;
    void scan(bool placement, bool hints, int64_t now);
    void resetHints();
    Selection select(double fps, double refreshRate, bool limited, const Selection& active);

    std::list<Process> processes;
    std::array<int, MaxCpus> capacity{};
    int cpus{};
    uint64_t online{}, visible{}, hintEpoch{}, placeEpoch{};
    int64_t lastHint{}, lastPlace{};
    double hz{};
    std::array<double, 3> rates{};
    unsigned rateCount{}, cursor{}, steady{}, failures{};
    bool disabled{}, refresh{true};
    const std::atomic_bool* cancelPlacement{};
    int (*set)(pid_t, uint64_t) = setAffinity;
    uint64_t (*get)(pid_t) = getAffinity;
    const char* root = "/proc";
    std::vector<Sample> snapshot;

private:
    void discover(const Sample& sample, bool hint, bool rescan);
    void sampleTasks(int dir, Process& process, double dt);
    void placeThreads(double dt);
    void classify(Process& process) const;
    uint64_t visibleMask(uint64_t mask) const;
    uint64_t fastMask(uint64_t allowed, int count) const;
    double exitScale(uint64_t fast, uint64_t other) const;
    void apply(Process& process, Task& task, uint64_t mask);
};

} // namespace winlite::guest
