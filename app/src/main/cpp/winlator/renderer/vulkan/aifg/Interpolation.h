#pragma once

#include "FeaturePyramid.h"

namespace aifg {

struct MotionLevel {
    VkDescriptorImageInfo flow{};
    VkDescriptorImageInfo state{};
    VkDescriptorImageInfo update{};
    VkDescriptorImageInfo pre{};
    VkDescriptorImageInfo mix{};
    VkDescriptorBufferInfo offsets{};
};

struct InterpolationResources {
    std::array<MotionLevel, PyramidLevels> primary{};
    // The local path starts at level 2, then refines at level 1.
    std::array<MotionLevel, 2> local{};
    VkDescriptorBufferInfo mask{};
    VkDescriptorBufferInfo emptyPrior{};
    VkDescriptorBufferInfo prior{};
    VkDescriptorBufferInfo pooledPrior{};
    VkDescriptorImageInfo seedFlow{};
    VkDescriptorImageInfo zeroFlow{};
    VkDescriptorImageInfo zeroState{};
    VkDescriptorImageInfo zeroBlend{};
    VkDescriptorBufferInfo unusedOutput{};
    VkDescriptorImageInfo resizedLocalFlow{};
    VkDescriptorImageInfo blendUnit{};
    VkDescriptorImageInfo blendPre{};
    VkDescriptorImageInfo blendMix{};
    VkDescriptorImageInfo blendTail{};
    VkDescriptorImageInfo blendFlow{};
    VkDescriptorImageInfo packedFlow{};
    VkDescriptorImageInfo guide{};
    std::array<VkDescriptorImageInfo, 3> evidence{};
};

struct InterpolationOptions {
    // The 256-wide pool is selected only when supported and motion scale is at least 50%.
    bool widePool = false;
    bool decodedMotion = false;
    bool hasPrior = false;
};

struct OutputFrame {
    VkDescriptorImageInfo image{};
    float fraction = 0.5f;
    bool rgba8 = true;
    bool bgra = false;
};

VkResult prepareInterpolationPipelines(Pipelines& pipelines, bool widePool,
                                       VkPipelineCache cache = VK_NULL_HANDLE);

// Inputs and scratch views must already be in their descriptor layouts. Writable views are GENERAL.
// Output views must be distinct. The prior buffer is written once after the last output.
bool recordInterpolation(const Pipelines& pipelines, VkCommandBuffer command,
                         const PyramidGeometry& geometry, const FeatureFrame& previous,
                         const FeatureFrame& current, const InterpolationResources& resources,
                         InterpolationOptions options, const OutputFrame* outputs, size_t count);

} // namespace aifg
