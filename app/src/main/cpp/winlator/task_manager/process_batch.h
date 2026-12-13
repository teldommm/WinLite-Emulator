#pragma once
#include <chrono>
#include <cstdint>
#include <cstring>
#include <vector>
#include <optional>
#include <utility>

namespace winlite::tasks {
constexpr size_t RecordBytes = 58;
constexpr size_t NameOffset = 26;
constexpr size_t MaxProcesses = 4096;

// The guest sends one packed record per UDP datagram. The protocol has no
// request ID. Serialize requests, expire incomplete sets and require index zero
// to establish a new baseline. A missed cycle never publishes a partial list.
class Batch {
    using Clock = std::chrono::steady_clock;
    enum class Phase { Idle, Queued, Receiving, Ready };
    Phase phase = Phase::Idle;
    Clock::time_point deadline{};
    std::vector<uint8_t> records, seen;
    size_t received = 0;
public:
    bool queue(Clock::time_point now = Clock::now()) {
        if (phase == Phase::Queued || phase == Phase::Ready ||
            (phase == Phase::Receiving && now < deadline)) return false;
        phase = Phase::Queued;
        return true;
    }
    void sent(bool ok, Clock::time_point now = Clock::now()) {
        if (phase != Phase::Queued) return;
        phase = ok ? Phase::Receiving : Phase::Idle;
        deadline = now + std::chrono::milliseconds(900);
        received = 0;
        seen.clear();
    }
    void cancel() {
        phase = Phase::Idle;
        records.clear();
        seen.clear();
    }
    bool push(const uint8_t* p, size_t n, Clock::time_point now = Clock::now()) {
        if (phase != Phase::Receiving || n < RecordBytes || p[0] != 5 || now >= deadline) return false;
        const size_t count = p[5] | (p[6] << 8), index = p[7] | (p[8] << 8);
        if (!count && !index && seen.empty()) {
            records.clear();
            phase = Phase::Ready;
            return true;
        }
        if (count > MaxProcesses || index >= count) return false;
        if (seen.empty()) {
            if (index) return false;
            records.resize(count*RecordBytes);
            seen.assign(count,0);
        }
        if (count != seen.size()) return false;
        auto* dest = records.data() + index*RecordBytes;
        if (seen[index]) {
            if (memcmp(dest,p,RecordBytes)) cancel();
            return false;
        }
        memcpy(dest,p,RecordBytes);
        seen[index] = 1;
        if (++received != count) return false;
        phase = Phase::Ready;
        return true;
    }
    std::optional<std::vector<uint8_t>> take() {
        if (phase != Phase::Ready) return {};
        phase = Phase::Idle;
        return std::move(records);
    }
};
}
