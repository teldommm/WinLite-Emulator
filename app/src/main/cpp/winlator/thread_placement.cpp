#include "thread_controller.h"
#include <algorithm>
#include <bit>
#include <cerrno>
#include <climits>
#include <utility>

namespace winlite::guest {
uint64_t Controller::visibleMask(uint64_t mask) const {
    auto v = mask & visible;
    return v ? v : mask;
}

void Process::remember(uint64_t mask) {
    for (auto& previous : history) {
        auto old = std::exchange(previous, mask);
        if (old == mask || !old) break;
        mask = old;
    }
}

void Placement::clearOwner() {
    requested = effective = 0;
    foreign = inherited = false;
    foreignCount = 0;
    scale = 1;
}

// A Wine process-wide reset must have a strict majority. Find its only possible
// candidate without allocating a map, then verify both support and ownership.
void Controller::classify(Process& p) const {
    if (!p.base) {
        for (auto& [tid, t] : p.tasks) p.base |= t.place.current;
        return;
    }
    const auto ours = [&](uint64_t mask) {
        for (auto entry : p.history) if (visibleMask(entry) == mask) return true;
        return false;
    };
    uint64_t base = visibleMask(p.base), candidate = 0;
    unsigned votes = 0, known = 0, count = 0, unmoved = 0;
    for (auto& [tid, t] : p.tasks) {
        auto mask = t.place.current;
        if (!mask) continue;
        ++known;
        if (!votes) candidate = mask;
        if (candidate == mask) ++votes;
        else --votes;
    }
    bool strong = false, inherited = false;
    for (auto& [tid, t] : p.tasks) {
        const auto& m = t.place;
        if (!candidate || m.current != candidate) continue;
        ++count;
        if (m.requested) strong |= candidate != visibleMask(m.effective);
        else {
            ++unmoved;
            if (candidate != base) {
                if (ours(candidate)) inherited = true;
                else strong = true;
            }
        }
    }
    if (count * 2 > known && (strong || (inherited && unmoved * 2 > known))) {
        p.base = candidate;
        for (auto& [tid, t] : p.tasks) t.place.clearOwner();
        return;
    }
    for (auto& [tid, t] : p.tasks) {
        auto& m = t.place;
        m.inherited = false;
        if (!m.current) continue;
        if (m.foreign) {
            if (m.current == base) m.foreign = false;
            continue;
        }
        auto expected = m.requested ? visibleMask(m.effective) : base;
        if (m.current == expected) m.foreignCount = 0;
        else if (!m.requested && ours(m.current)) {
            m.inherited = true;
            m.foreignCount = 0;
        } else if (++m.foreignCount >= 2) {
            m.clearOwner();
            m.foreign = true;
        }
    }
}

uint64_t Controller::fastMask(uint64_t allowed, int n) const {
    int limit = std::max(1, std::popcount(allowed) / 2);
    uint64_t fast = 0;
    for (int i = 0; i < std::min(n, limit); ++i) {
        int best = -1;
        for (int cpu = 0; cpu < cpus; ++cpu)
            if ((allowed & (uint64_t{1} << cpu)) &&
                (best < 0 || capacity[cpu] >= capacity[best])) best = cpu;
        if (best < 0) break;
        fast |= uint64_t{1} << best;
        allowed &= ~fast;
    }
    return fast;
}

double Controller::exitScale(uint64_t fast, uint64_t other) const {
    int hi = 0, lo = INT_MAX;
    for (int i = 0; i < cpus; ++i) {
        auto bit = uint64_t{1} << i;
        if (fast & bit) hi = std::max(hi, capacity[i]);
        if (other & bit) lo = std::min(lo, capacity[i]);
    }
    return lo > 0 && hi > lo ? static_cast<double>(hi) / lo : 1;
}

void Controller::apply(Process& p, Task& t, uint64_t want) {
    auto& m = t.place;
    if (cancelPlacement && cancelPlacement->load()) return;
    int err = set(t.sample.id, want);
    if (err) {
        if (err != -ESRCH && ++failures >= 24) disabled = true;
        return;
    }
    failures = 0;
    m.inherited = false;
    if (want == p.base) m.requested = m.effective = 0;
    else {
        p.remember(want);
        m.requested = want;
        m.effective = get(t.sample.id) & online;
        if (!m.effective) m.effective = want;
    }
}

void Controller::placeThreads(double dt) {
    bool ran = false;
    struct Candidate {
        Task* task{};
        TieOrder order;
    };
    std::array<Candidate, MaxHot> hot{};
    uint64_t processIndex = 0;
    for (auto& p : processes) {
        ++processIndex;
        if (!p.sampled) continue;
        for (auto& [tid, t] : p.tasks) {
            auto& m = t.place;
            m.selected = false;
            if (!m.valid) m.scale = 1;
            else if (dt >= 0.2) {
                auto delta = t.sample.ticks > m.ticks ? t.sample.ticks - m.ticks : 0;
                ran |= delta != 0;
                double inst = delta / hz / dt * m.scale;
                m.average = (m.average + inst) * 0.5;
                m.warm = inst >= 0.45 ? m.warm + 1 : 0;
                m.cold = inst < 0.25 ? m.cold + 1 : 0;
                if (m.warm >= 2) m.hot = true;
                if (m.cold >= 3) m.hot = false;
            }
            m.ticks = t.sample.ticks;
            m.valid = true;
        }
        classify(p);
        for (auto& [tid, t] : p.tasks) {
            const auto& m = t.place;
            if (!m.hot || m.foreign || m.foreignCount || !m.current) continue;
            Candidate item{&t, {processIndex, t.sequence}};
            for (auto& slot : hot) {
                if (!slot.task || item.task->place.average > slot.task->place.average ||
                    (item.task->place.average == slot.task->place.average && item.order.before(slot.order)))
                    std::swap(slot, item);
                if (!item.task) break;
            }
        }
    }
    if (!ran) return;
    int n = 0;
    for (auto& slot : hot) {
        if (!slot.task) break;
        slot.task->place.selected = true;
        ++n;
    }
    for (auto& p : processes) {
        if (!p.sampled || !p.base) continue;
        auto fast = fastMask(visibleMask(p.base), n);
        auto others = p.base & ~fast;
        if (!others) others = p.base;
        double factor = exitScale(visibleMask(fast), visibleMask(others));
        for (auto& [tid, t] : p.tasks) {
            if (disabled) return;
            auto& m = t.place;
            if (!m.current || m.foreign || m.foreignCount) continue;
            auto want = !n ? p.base : m.selected ? fast : others;
            if (m.requested ? m.requested != want : want != p.base || m.inherited)
                apply(p, t, want);
            m.scale = m.requested && m.requested == fast && fast != others ? factor : 1;
        }
    }
}
} // namespace winlite::guest
