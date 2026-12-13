// Guest ADPF selection ported from WinLite GameThreadHints, adapted from
// Bannerlator (GPL-3.0) and DroidDeck by kmnkv1, Tapuuk and xlulx.
#include "thread_controller.h"
#include <algorithm>
#include <cmath>

namespace winlite::guest {
void Controller::resetHints() {
    rateCount = cursor = steady = 0;
    lastHint = 0;
    rates.fill(0);
    ++hintEpoch; // Invalidate both previous process and task samples.
}

static bool holdsPace(double fps, double refresh) {
    if (fps < 10 || refresh <= 0) return false;
    for (int d = 1; d <= 4; ++d) {
        double target = refresh / d;
        if (std::abs(fps - target) < target * 0.08) return true;
    }
    return false;
}

Selection Controller::select(double fps, double refreshRate, bool limited, const Selection& active) {
    rates[cursor] = fps;
    cursor = (cursor + 1) % rates.size();
    if (rateCount < rates.size()) ++rateCount;
    bool paced = rateCount == rates.size() &&
        holdsPace((rates[0] + rates[1] + rates[2]) / 3, refreshRate);
    steady = paced ? steady + 1 : 0;
    if (limited || steady >= 10) return {};
    struct Candidate {
        Identity identity;
        double busy{};
        bool keep{};
        TieOrder order;
        bool before(const Candidate& other) const {
            if (keep != other.keep) return keep;
            if (busy != other.busy) return busy > other.busy;
            return order.before(other.order);
        }
    };
    std::array<Candidate, MaxHints> best{};
    uint64_t processIndex = 0;
    for (auto& p : processes) {
        ++processIndex;
        if (!p.top) continue;
        for (auto& [tid, t] : p.tasks) {
            if (t.hintEpoch != hintEpoch) continue;
            const Identity& identity = t.sample;
            bool keep = std::find(active.begin(), active.end(), identity) != active.end();
            if ((paced && !keep) || t.busy < (keep ? 0.15 : 0.60)) continue;
            Candidate item{identity, t.busy, keep, {processIndex, t.sequence}};
            for (auto& slot : best) {
                if (!slot.identity.id || item.before(slot))
                    std::swap(item, slot);
                if (!item.identity.id) break;
            }
        }
    }
    // A ranking swap does not require reopening the session. A new task
    // with an old numerical TID does, even when both TIDs are unchanged.
    if (best[1].identity.id && best[0].identity.id > best[1].identity.id)
        std::swap(best[0], best[1]);
    return {best[0].identity, best[1].identity};
}
} // namespace winlite::guest
