#include "Interpolation.h"
#include "Limits.h"

#include <cmath>

namespace aifg {
namespace {

using I = VkDescriptorImageInfo;
using B = VkDescriptorBufferInfo;

void putWH(PushConstants& push, size_t i, VkExtent2D extent) {
    push.integers[i] = static_cast<int32_t>(extent.width);
    push.integers[i + 1] = static_cast<int32_t>(extent.height);
}

void putHW(PushConstants& push, size_t i, VkExtent2D extent) {
    putWH(push, i, {extent.height, extent.width});
}

Descriptor descriptor(I image) { return Descriptor::image(image); }
Descriptor descriptor(B buffer) { return Descriptor::buffer(buffer); }

struct Recorder {
    const Pipelines& pipelines;
    VkCommandBuffer command;

    template<typename... Resources>
    void run(Shader shader, VkExtent2D extent, const PushConstants& push, Resources... resources) const {
        runGroups(shader, (extent.width + 7) / 8, (extent.height + 7) / 8, push, resources...);
    }

    template<typename... Resources>
    void runGroups(Shader shader, uint32_t x, uint32_t y, const PushConstants& push,
                   Resources... resources) const {
        const Descriptor descriptors[] = {descriptor(resources)...};
        pipelines.dispatch(command, shader, descriptors, push, x, y);
        pipelines.computeBarrier(command);
    }
};

struct MotionShaders {
    Shader unit;
    Shader pre;
    Shader mix;
    Shader tail;
};

MotionShaders motionShaders(size_t level, bool local, bool decoded) {
    if (!local && level >= 3) {
        return {Shader::hc16_update_unit, Shader::hc16_update_pre_coarse,
                Shader::hb_dwmix_coarse, Shader::hb_tail_coarse};
    }
    const Shader unit = decoded ? Shader::hc8_update_unit_decoded : Shader::hc8_update_unit;
    if (local) {
        return {unit, decoded ? Shader::hc16_update_pre_local : Shader::hc8_update_pre_local,
                Shader::hb_dwmix_local, Shader::hb_tail_local};
    }
    return {unit, decoded ? Shader::hc16_update_pre_primary : Shader::hc8_update_pre_primary,
            Shader::hb_dwmix_primary, Shader::hb_tail_primary};
}

struct MotionSeed {
    I flow;
    I state;
    VkExtent2D extent;
    // 0 starts from zero motion, 1 refines an earlier level, 2 starts from the pooled prior.
    int32_t mode;
};

void recordMotionLevel(const Recorder& recorder, const PyramidGeometry& geometry,
                       const FeatureFrame& previous, const FeatureFrame& current,
                       size_t level, bool local, bool decoded, float time, MotionSeed seed,
                       B mask, const MotionLevel& output) {
    const auto shaders = motionShaders(level, local, decoded);
    const auto extent = geometry.features[level];
    PushConstants update{};
    putHW(update, 0, extent);
    putHW(update, 2, seed.mode == 1 ? seed.extent : extent);
    update.integers[4] = seed.mode;
    update.floats[0] = time;
    recorder.run(shaders.unit, extent, update, current.features[level], seed.flow, output.update);

    update.floats[1] = static_cast<float>(level) / 6.0f;
    recorder.run(shaders.pre, extent, update, previous.features[level], seed.flow, seed.state,
                 output.update, output.pre, output.offsets);

    PushConstants mix{};
    putHW(mix, 0, extent);
    recorder.run(shaders.mix, extent, mix, output.pre, output.mix);

    update.integers[5] = geometry.maskOffsets[level];
    recorder.run(shaders.tail, extent, update, output.mix, output.state, output.flow, seed.flow,
                 output.offsets, mask);
}

void recordCoarse(const Recorder& recorder, const PyramidGeometry& geometry,
                  const FeatureFrame& previous, const FeatureFrame& current,
                  const InterpolationResources& resources, InterpolationOptions options, float time) {
    const auto coarse = geometry.features.back();
    PushConstants pool{};
    pool.integers[0] = 4;
    putHW(pool, 1, geometry.features.front());
    putHW(pool, 3, coarse);
    pool.integers[5] = 1;
    recorder.runGroups(options.widePool ? Shader::pool_small_256 : Shader::pool_small,
                       coarse.width * coarse.height, 4, pool,
                       options.hasPrior ? resources.prior : resources.emptyPrior, resources.pooledPrior);
    PushConstants pack{};
    pack.integers[0] = 4;
    putHW(pack, 1, coarse);
    recorder.run(Shader::fast_pack, coarse, pack, resources.pooledPrior, resources.seedFlow);

    MotionSeed seed{resources.seedFlow, resources.zeroState, coarse, 2};
    for (size_t level = PyramidLevels - 1; level > 0; --level) {
        const auto& output = resources.primary[level];
        recordMotionLevel(recorder, geometry, previous, current, level, false, options.decodedMotion,
                          time, seed, resources.mask, output);
        seed = {output.flow, output.state, geometry.features[level], 1};
    }
}

void recordOutput(const Recorder& recorder, const PyramidGeometry& geometry,
                  const FeatureFrame& previous, const FeatureFrame& current,
                  const InterpolationResources& resources, InterpolationOptions options,
                  const OutputFrame& output) {
    const auto motion = geometry.features[0];
    const auto localExtent = geometry.features[1];
    const auto blend = geometry.features[2];
    const VkExtent2D evidenceExtent{geometry.source.width / 4, geometry.source.height / 4};
    const auto& start = resources.primary[1];
    const auto& primary = resources.primary[0];
    const auto& local2 = resources.local[1];
    const auto& local1 = resources.local[0];
    const float time = output.fraction;
    recordMotionLevel(recorder, geometry, previous, current, 0, false, options.decodedMotion, time,
                      {start.flow, start.state, localExtent, 1}, resources.mask, primary);
    recordMotionLevel(recorder, geometry, previous, current, 2, true, options.decodedMotion, time,
                      {resources.zeroFlow, resources.zeroState, blend, 0}, resources.mask, local2);
    recordMotionLevel(recorder, geometry, previous, current, 1, true, options.decodedMotion, time,
                      {local2.flow, local2.state, blend, 1}, resources.mask, local1);

    PushConstants resize{};
    putHW(resize, 0, localExtent);
    putHW(resize, 2, motion);
    recorder.run(Shader::fast3_resize_flow, motion, resize, local1.flow, resources.resizedLocalFlow);

    PushConstants blendPush{};
    putHW(blendPush, 0, blend);
    blendPush.floats[0] = time;
    const auto& blendMotion = resources.primary[2];
    recorder.run(Shader::hc8_blend_unit, blend, blendPush, previous.features[2], current.features[2],
                 blendMotion.flow, local2.flow, resources.blendUnit);
    putHW(blendPush, 2, blend);
    blendPush.integers[5] = geometry.maskOffsets[2];
    recorder.run(Shader::hc8_blend_pre, blend, blendPush, previous.features[2], current.features[2],
                 blendMotion.flow, local2.flow, resources.mask, blendMotion.state, resources.zeroBlend,
                 resources.blendUnit, resources.blendPre);
    PushConstants mix{};
    putHW(mix, 0, blend);
    recorder.run(Shader::hb_dwmix_blend, blend, mix, resources.blendPre, resources.blendMix);
    recorder.run(Shader::hb_tail_blend, blend, blendPush, resources.blendMix, resources.blendTail,
                 resources.blendFlow, resources.zeroFlow);

    PushConstants pack{};
    putWH(pack, 0, motion);
    putWH(pack, 2, blend);
    recorder.run(Shader::fast_pack3_resized, motion, pack, primary.flow, resources.resizedLocalFlow,
                 resources.blendFlow, resources.packedFlow);

    constexpr float flowEpsilon = 0.0128f;
    PushConstants guide{};
    putHW(guide, 0, motion);
    putHW(guide, 2, motion);
    guide.integers[4] = 1;
    guide.floats = {time, 60.0f, 0.03f, flowEpsilon};
    recorder.run(Shader::hy_synth_guide, motion, guide, previous.source, current.source,
                 resources.packedFlow, resources.guide);

    PushConstants evidence{};
    putHW(evidence, 0, geometry.source);
    putHW(evidence, 2, motion);
    evidence.integers[4] = 2;
    evidence.integers[5] = 1;
    evidence.floats = {time, 0.0f, 0.0f, flowEpsilon};
    recorder.run(Shader::hy_synth_evidence, evidenceExtent, evidence, previous.source, current.source,
                 resources.packedFlow, resources.guide, resources.guide, resources.evidence[0],
                 resources.evidence[1], resources.evidence[2]);

    PushConstants final{};
    putHW(final, 0, geometry.source);
    putHW(final, 2, motion);
    final.integers[4] = 3;
    final.integers[6] = 1;
    final.integers[7] = !output.rgba8 && output.bgra;
    final.floats = {time, 60.0f, 0.03f, flowEpsilon};
    recorder.run(output.rgba8 ? Shader::hy_synth_final_u8 : Shader::hy_synth_final, geometry.source,
                 final, previous.source, current.source, resources.packedFlow, resources.evidence[0],
                 resources.evidence[1], output.image, resources.unusedOutput, resources.evidence[2]);
}

} // namespace

VkResult prepareInterpolationPipelines(Pipelines& pipelines, bool widePool, VkPipelineCache cache) {
    for (size_t i = static_cast<size_t>(Shader::pool_small); i < static_cast<size_t>(Shader::Count); ++i) {
        if (!widePool && i == static_cast<size_t>(Shader::pool_small_256)) continue;
        const VkResult result = pipelines.create(static_cast<Shader>(i), cache);
        if (result != VK_SUCCESS) return result;
    }
    return VK_SUCCESS;
}

bool recordInterpolation(const Pipelines& pipelines, VkCommandBuffer command,
                         const PyramidGeometry& geometry, const FeatureFrame& previous,
                         const FeatureFrame& current, const InterpolationResources& resources,
                         InterpolationOptions options, const OutputFrame* outputs, size_t count) {
    if (!outputs || !count || count > MaxGeneratedFrames || !geometry.features.back().width ||
        !geometry.features.back().height) return false;
    for (size_t i = static_cast<size_t>(Shader::pool_small); i < static_cast<size_t>(Shader::Count); ++i) {
        if (!options.widePool && i == static_cast<size_t>(Shader::pool_small_256)) continue;
        if (!pipelines.ready(static_cast<Shader>(i))) return false;
    }
    bool evenlySpaced = true;
    for (size_t i = 0; i < count; ++i) {
        const auto& output = outputs[i];
        if (!output.image.imageView || output.image.imageView == previous.source.imageView ||
            output.image.imageView == current.source.imageView || !std::isfinite(output.fraction) ||
            output.fraction < 0.0f || output.fraction > 1.0f ||
            (i > 0 && output.fraction <= outputs[i - 1].fraction)) return false;
        for (size_t j = 0; j < i; ++j) {
            if (output.image.imageView == outputs[j].image.imageView) return false;
        }
        evenlySpaced &= std::abs(output.fraction - static_cast<float>(i + 1) / (count + 1)) <= 1.0e-6f;
    }

    const Recorder recorder{pipelines, command};
    const bool shared = count > 1 && evenlySpaced;
    if (shared) recordCoarse(recorder, geometry, previous, current, resources, options, 0.5f);
    for (size_t i = 0; i < count; ++i) {
        if (!shared) recordCoarse(recorder, geometry, previous, current, resources, options, outputs[i].fraction);
        recordOutput(recorder, geometry, previous, current, resources, options, outputs[i]);
    }
    PushConstants prior{};
    putHW(prior, 0, geometry.features.front());
    recorder.run(Shader::fast_prior_img, geometry.features.front(), prior, resources.primary[0].flow,
                 resources.prior);
    return true;
}

} // namespace aifg
