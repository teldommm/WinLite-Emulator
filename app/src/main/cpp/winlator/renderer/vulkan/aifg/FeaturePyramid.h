#pragma once

#include "Pipelines.h"

namespace aifg {

constexpr size_t PyramidLevels = 7;
constexpr float DefaultMotionScale = 0.60f;

struct PyramidGeometry {
    explicit PyramidGeometry(VkExtent2D sourceExtent, float motionScale = DefaultMotionScale);

    VkExtent2D source{};
    std::array<VkExtent2D, PyramidLevels> color{};
    std::array<VkExtent2D, PyramidLevels> features{};
    std::array<int32_t, PyramidLevels> reductions{};
    std::array<int32_t, PyramidLevels> maskOffsets{};
    VkDeviceSize maskBytes = 0;
};

// One 2D-array view per image. All writes require GENERAL layout.
// The scaled color[0] is RGBA8 UNORM, the lower color levels are RGBA16F.
// Each RGBA8 UNORM feature image has three layers.
// color[0] may be the source view if the motion and source extents are equal.
struct FeatureFrame {
    VkDescriptorImageInfo source{};
    std::array<VkDescriptorImageInfo, PyramidLevels> color{};
    std::array<VkDescriptorImageInfo, PyramidLevels> features{};
};

struct StabilityResources {
    // Three RGBA8 UNORM work images with four array layers each.
    std::array<VkDescriptorImageInfo, 3> work{};
    VkDescriptorBufferInfo stability{};
    VkDescriptorBufferInfo mask{};
};

VkResult prepareFeaturePipelines(Pipelines& pipelines, VkPipelineCache cache = VK_NULL_HANDLE);

// The caller transitions input and output images and keeps resources alive through completion.
// A zero-sized feature level is unsupported by the original image-based passes.
bool recordFeaturePyramid(const Pipelines& pipelines, VkCommandBuffer command,
                          const PyramidGeometry& geometry, const FeatureFrame& frame);
bool recordStabilityMask(const Pipelines& pipelines, VkCommandBuffer command,
                         const PyramidGeometry& geometry, const FeatureFrame& current,
                         const FeatureFrame& previous, const FeatureFrame* older,
                         const StabilityResources& resources);

} // namespace aifg
