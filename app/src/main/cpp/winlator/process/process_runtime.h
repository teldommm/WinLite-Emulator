#pragma once
#include "../thread_controller.h"
#include <mutex>
#include <string>
#include <vector>

namespace winlite::guest {
int openPidDescriptor(pid_t pid);
class ProcessRuntime {
    std::mutex guard;
    std::string marker, cacheDirectory;
    uint64_t generation = 0;
    Identity launcher{};
    std::vector<Sample> known, pending, selected;
    bool tagged(int dir) const;
    void refresh(int proc, bool full);
public:
    void begin(std::string token, std::string cache = {});
    std::string pipelineDirectory(uint64_t expected);
    bool attach(int proc, pid_t pid);
    void snapshot(int proc, bool full, std::vector<Sample>& out);
    bool running(int proc);
    int control(int signal, pid_t onlyLauncher = 0, uint64_t expected = 0);
    uint64_t session();
    static bool daemon(int proc, pid_t pid, const std::string& path, bool stop);
    static bool current(int proc, Identity identity);
};
ProcessRuntime& processRuntime();
}
