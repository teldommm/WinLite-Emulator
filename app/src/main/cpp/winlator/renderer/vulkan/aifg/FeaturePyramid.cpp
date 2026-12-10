#include "FeaturePyramid.h"

#include <algorithm>
#include <cmath>

namespace aifg {
namespace {

uint32_t motionDimension(uint32_t size, float scale) {
    if (scale == 1.0f) return size;
    const auto scaled = static_cast<uint32_t>(static_cast<float>(size) * scale);
    return std::min(size, std::max(64u, scaled));
}

uint32_t groups(uint32_t extent, uint32_t localSize) {
    return extent / localSize + (extent % localSize != 0);
}

void putExtent(PushConstants& constants, size_t index, VkExtent2D extent) {
    constants.integers[index] = static_cast<int32_t>(extent.width);
    constants.integers[index + 1] = static_cast<int32_t>(extent.height);
}

void runPass(const Pipelines& pipelines, VkCommandBuffer command, Shader shader,
             const Descriptor* descriptors, const PushConstants& push, VkExtent2D extent,
             uint32_t localSize = 8, uint32_t depth = 1) {
    pipelines.dispatch(command, shader, descriptors, push, groups(extent.width, localSize),
                       groups(extent.height, localSize), depth);
    pipelines.computeBarrier(command);
}

} // namespace

PyramidGeometry::PyramidGeometry(VkExtent2D sourceExtent, float motionScale) : source(sourceExtent) {
    const float scale = std::isfinite(motionScale) ? std::clamp(motionScale, 0.20f, 1.0f)
                                                   : DefaultMotionScale;
    VkExtent2D level{motionDimension(source.width, scale), motionDimension(source.height, scale)};
    int32_t reduction = 0;
    for (size_t i = 0; i < PyramidLevels; ++i) {
        color[i] = level;
        features[i] = {level.width / 4, level.height / 4};
        reductions[i] = reduction;
        if (std::min(level.width, level.height) > 7) {
            level.width /= 2;
            level.height /= 2;
            ++reduction;
        }
    }
    VkDeviceSize pixels = 0;
    for (size_t i = 0; i < PyramidLevels; ++i) {
        maskOffsets[i] = static_cast<int32_t>(pixels);
        pixels += static_cast<VkDeviceSize>(features[i].width) * features[i].height;
    }
    maskBytes = pixels * sizeof(float);
}

VkResult prepareFeaturePipelines(Pipelines& pipelines, VkPipelineCache cache) {
    constexpr Shader shaders[] = {
        Shader::fast_downscale, Shader::fast_pyramid3, Shader::hb_features,
        Shader::hb_stable_pre, Shader::hb_dwmix_stable, Shader::hb_tail_stable,
        Shader::fast_ui_mask, Shader::fast_mask_pyramid,
    };
    for (const Shader shader : shaders) {
        const VkResult result = pipelines.create(shader, cache);
        if (result != VK_SUCCESS) return result;
    }
    return VK_SUCCESS;
}

bool recordFeaturePyramid(const Pipelines& pipelines, VkCommandBuffer command,
                          const PyramidGeometry& geometry, const FeatureFrame& frame) {
    if (!pipelines.ready(Shader::fast_downscale) || !pipelines.ready(Shader::fast_pyramid3) ||
        !pipelines.ready(Shader::hb_features) || !geometry.features.back().width ||
        !geometry.features.back().height) {
        return false;
    }
    if (geometry.source.width != geometry.color[0].width ||
        geometry.source.height != geometry.color[0].height) {
        PushConstants push{};
        putExtent(push, 0, geometry.color[0]);
        const Descriptor descriptors[] = {Descriptor::image(frame.source), Descriptor::image(frame.color[0])};
        runPass(pipelines, command, Shader::fast_downscale, descriptors, push, geometry.color[0]);
    }

    for (size_t first : {size_t{1}, size_t{4}}) {
        PushConstants push{};
        for (size_t i = 0; i < 3; ++i) putExtent(push, 2 * i, geometry.color[first + i]);
        push.integers[6] = geometry.reductions[first + 1] - geometry.reductions[first];
        push.integers[7] = geometry.reductions[first + 2] - geometry.reductions[first];
        const Descriptor descriptors[] = {
            Descriptor::image(frame.color[first - 1]), Descriptor::image(frame.color[first]),
            Descriptor::image(frame.color[first + 1]), Descriptor::image(frame.color[first + 2]),
        };
        runPass(pipelines, command, Shader::fast_pyramid3, descriptors, push, geometry.color[first]);
    }

    for (size_t i = 0; i < PyramidLevels; ++i) {
        PushConstants push{};
        putExtent(push, 0, geometry.color[i]);
        putExtent(push, 2, geometry.features[i]);
        const Descriptor descriptors[] = {Descriptor::image(frame.color[i]), Descriptor::image(frame.features[i])};
        runPass(pipelines, command, Shader::hb_features, descriptors, push, geometry.features[i], 16);
    }
    return true;
}

bool recordStabilityMask(const Pipelines& pipelines, VkCommandBuffer command,
                         const PyramidGeometry& geometry, const FeatureFrame& current,
                         const FeatureFrame& previous, const FeatureFrame* older,
                         const StabilityResources& resources) {
    if (!pipelines.ready(Shader::hb_stable_pre) || !pipelines.ready(Shader::hb_dwmix_stable) ||
        !pipelines.ready(Shader::hb_tail_stable) || !pipelines.ready(Shader::fast_ui_mask) ||
        !pipelines.ready(Shader::fast_mask_pyramid) || !geometry.features.back().width ||
        !geometry.features.back().height) {
        return false;
    }
    const VkExtent2D extent = geometry.features[0];
    const auto work0 = Descriptor::image(resources.work[0]);
    const auto work1 = Descriptor::image(resources.work[1]);
    const auto work2 = Descriptor::image(resources.work[2]);
    const auto stability = Descriptor::buffer(resources.stability);
    const auto mask = Descriptor::buffer(resources.mask);
    if (older) {
        PushConstants pre{};
        putExtent(pre, 0, extent);
        const Descriptor inputs[] = {Descriptor::image(older->features[0]), Descriptor::image(previous.features[0]),
                                     Descriptor::image(current.features[0]), work0};
        runPass(pipelines, command, Shader::hb_stable_pre, inputs, pre, extent);

        PushConstants mix{};
        mix.integers[0] = static_cast<int32_t>(extent.height);
        putExtent(mix, 1, extent);
        const Descriptor mixImages[] = {work0, work1};
        runPass(pipelines, command, Shader::hb_dwmix_stable, mixImages, mix, extent);

        PushConstants tail{};
        const VkExtent2D heightFirst{extent.height, extent.width};
        putExtent(tail, 0, heightFirst);
        putExtent(tail, 2, heightFirst);
        const Descriptor tailResources[] = {work1, work2, stability};
        runPass(pipelines, command, Shader::hb_tail_stable, tailResources, tail, extent);
    }

    PushConstants ui{};
    putExtent(ui, 0, {extent.height, extent.width});
    ui.integers[2] = 2;
    ui.integers[3] = older != nullptr;
    ui.floats[0] = 0.5f;
    const Descriptor uiResources[] = {stability, mask};
    runPass(pipelines, command, Shader::fast_ui_mask, uiResources, ui, extent);

    PushConstants pyramid{};
    for (size_t i = 0; i < PyramidLevels; ++i) {
        pyramid.integers[i] = geometry.maskOffsets[i];
        pyramid.integers[7 + i] = static_cast<int32_t>(geometry.features[i].width);
        if (i < PyramidLevels - 1) {
            pyramid.floats[1 + i] = static_cast<float>(geometry.reductions[i]);
        }
        if (i > 0) pyramid.integers[13 + i] = static_cast<int32_t>(geometry.features[i].height);
    }
    pyramid.floats[7] = static_cast<float>(geometry.reductions.back());
    runPass(pipelines, command, Shader::fast_mask_pyramid, &mask, pyramid, geometry.features[1], 8, 3);
    pyramid.floats[0] = 3.0f;
    runPass(pipelines, command, Shader::fast_mask_pyramid, &mask, pyramid, geometry.features[4], 8, 3);
    return true;
}

} // namespace aifg
