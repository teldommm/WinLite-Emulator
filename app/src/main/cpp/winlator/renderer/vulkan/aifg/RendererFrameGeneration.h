#pragma once

#include "FrameGenerator.h"
#include "Pacer.h"

namespace aifg {

class RendererFrameGeneration {
public:
    RendererFrameGeneration(VkDevice device, PFN_vkGetDeviceProcAddr dispatch,
                            VkPhysicalDeviceMemoryProperties memory, bool widePool);
    bool prepare(VkExtent2D extent, float scale, const PacerConfig& config);
    void reset();
    uint32_t plan(uint32_t capacity, uint64_t sourceFrames);
    bool needsHistory() const;
    bool record(VkCommandBuffer command, VkImage source, const Target* targets, size_t count);
    void submitted(bool success);

private:
    FrameGenerator generator_;
    Pacer pacer_;
    uint64_t sourceFrames_ = 0;
    uint64_t pendingSource_ = 0;
    bool seenSource_ = false;
    bool newSource_ = false;
    bool capture_ = true;
};

} // namespace aifg
