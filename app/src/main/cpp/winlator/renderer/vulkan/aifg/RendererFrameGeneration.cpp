#include "RendererFrameGeneration.h"

#include <algorithm>

namespace aifg {

RendererFrameGeneration::RendererFrameGeneration(VkDevice device, PFN_vkGetDeviceProcAddr dispatch,
                                                 VkPhysicalDeviceMemoryProperties memory, bool widePool)
    : generator_(device, dispatch, memory, widePool) {}

bool RendererFrameGeneration::prepare(VkExtent2D extent, float scale, const PacerConfig& config) {
    reset();
    pacer_.SetConfig(config);
    return generator_.prepare(extent, scale) == VK_SUCCESS;
}

void RendererFrameGeneration::reset() {
    generator_.resetHistory();
    pacer_.Reset();
    seenSource_ = newSource_ = false;
    capture_ = true;
}

uint32_t RendererFrameGeneration::plan(uint32_t capacity, uint64_t sourceFrames) {
    newSource_ = !seenSource_ || sourceFrames != sourceFrames_;
    if (!newSource_) return 0;
    pendingSource_ = sourceFrames;
    const auto plan = pacer_.Plan(capacity, sourceFrames);
    const auto stats = pacer_.Stats();
    const auto& config = pacer_.Config();
    const float target = config.target_rate > 0 && config.refresh_rate > 0.0f
        ? std::min(static_cast<float>(config.target_rate), config.refresh_rate)
        : std::max(static_cast<float>(config.target_rate), config.refresh_rate);
    const bool capture = !stats.rates_settled || target <= 0.0f || stats.source_rate < target * 0.99f;
    if (!capture && capture_) generator_.resetHistory();
    capture_ = capture;
    if (!capture_) {
        seenSource_ = true;
        sourceFrames_ = sourceFrames;
        return 0;
    }
    return generator_.historySize() && plan.warm ? static_cast<uint32_t>(plan.generations) : 0;
}

bool RendererFrameGeneration::needsHistory() const { return capture_ && newSource_; }

bool RendererFrameGeneration::record(VkCommandBuffer command, VkImage source,
                                     const Target* targets, size_t count) {
    return needsHistory() && generator_.record(command, source, targets, count);
}

void RendererFrameGeneration::submitted(bool success) {
    generator_.submitted(success);
    if (success) {
        seenSource_ = true;
        sourceFrames_ = pendingSource_;
    }
    newSource_ = false;
}

} // namespace aifg
