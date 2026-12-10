#pragma once

#include "Interpolation.h"

#include <memory>

namespace aifg {

struct Target {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

class FrameGenerator {
public:
    FrameGenerator(VkDevice device, PFN_vkGetDeviceProcAddr dispatch,
                   VkPhysicalDeviceMemoryProperties memory, bool widePool);
    ~FrameGenerator();
    FrameGenerator(const FrameGenerator&) = delete;
    FrameGenerator& operator=(const FrameGenerator&) = delete;

    // Preparation and destruction require that prior work on this generator has completed.
    VkResult prepare(VkExtent2D extent, float motionScale);
    void resetHistory();
    size_t historySize() const;
    bool record(VkCommandBuffer command, VkImage source, const Target* targets, size_t count);
    void submitted(bool success);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace aifg
