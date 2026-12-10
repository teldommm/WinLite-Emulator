#include "FrameGenerator.h"
#include "Limits.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>
#include <vector>

namespace aifg {
namespace {

constexpr VkImageSubresourceRange ColorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr auto Rgba8 = VK_FORMAT_R8G8B8A8_UNORM;
constexpr auto Rgba16 = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr auto Rgba32 = VK_FORMAT_R32G32B32A32_SFLOAT;

VkDeviceSize bytes(VkExtent2D extent, uint32_t channels) {
    return VkDeviceSize(extent.width) * extent.height * channels * sizeof(float);
}

#define AIFG_RESOURCE_COMMANDS(X) \
    X(CreateImage) X(DestroyImage) X(CreateImageView) X(DestroyImageView) \
    X(CreateBuffer) X(DestroyBuffer) X(AllocateMemory) X(FreeMemory) \
    X(GetImageMemoryRequirements) X(GetBufferMemoryRequirements) \
    X(BindImageMemory) X(BindBufferMemory) X(CreateSampler) X(DestroySampler) \
    X(CmdPipelineBarrier) X(CmdCopyImage) X(CmdClearColorImage) X(CmdFillBuffer)

} // namespace

struct FrameGenerator::State {
    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        uint32_t layers = 1;
    };
    struct Buffer {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
    };

    State(VkDevice device, PFN_vkGetDeviceProcAddr proc, VkPhysicalDeviceMemoryProperties memory,
          bool wide) : device(device), memory(memory), pipelines(device, proc), supportsWide(wide) {
        if (!device || !proc) return;
#define LOAD(name) name = reinterpret_cast<PFN_vk##name>(proc(device, "vk" #name));
        AIFG_RESOURCE_COMMANDS(LOAD)
#undef LOAD
    }

    ~State() { release(); }

    void release() {
        for (const auto& image : images) {
            if (image.view) DestroyImageView(device, image.view, nullptr);
            if (image.image) DestroyImage(device, image.image, nullptr);
            if (image.memory) FreeMemory(device, image.memory, nullptr);
        }
        for (const auto& buffer : buffers) {
            if (buffer.buffer) DestroyBuffer(device, buffer.buffer, nullptr);
            if (buffer.memory) FreeMemory(device, buffer.memory, nullptr);
        }
        images.clear();
        buffers.clear();
        if (sampler) DestroySampler(device, sampler, nullptr);
        sampler = VK_NULL_HANDLE;
        ready = initialized = pending = hasPrior = false;
        history = next = 0;
    }

    VkDeviceMemory allocate(VkMemoryRequirements requirements) const {
        for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            if (!(requirements.memoryTypeBits & (1u << i)) ||
                !(memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
            VkMemoryAllocateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            info.allocationSize = requirements.size;
            info.memoryTypeIndex = i;
            VkDeviceMemory result = VK_NULL_HANDLE;
            const auto status = AllocateMemory(device, &info, nullptr, &result);
            if (status != VK_SUCCESS) throw status;
            return result;
        }
        throw VK_ERROR_FEATURE_NOT_PRESENT;
    }

    VkDescriptorImageInfo image(VkExtent2D extent, uint32_t layers, VkFormat format,
                                VkImage* handle = nullptr) {
        images.emplace_back();
        auto& object = images.back();
        object.layers = layers;
        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {extent.width, extent.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = layers;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (!handle) info.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        auto result = CreateImage(device, &info, nullptr, &object.image);
        if (result != VK_SUCCESS) throw result;
        VkMemoryRequirements requirements{};
        GetImageMemoryRequirements(device, object.image, &requirements);
        object.memory = allocate(requirements);
        result = BindImageMemory(device, object.image, object.memory, 0);
        if (result != VK_SUCCESS) throw result;
        VkImageViewCreateInfo view{};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = object.image;
        view.format = format;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
        result = CreateImageView(device, &view, nullptr, &object.view);
        if (result != VK_SUCCESS) throw result;
        if (handle) *handle = object.image;
        return {sampler, object.view, VK_IMAGE_LAYOUT_GENERAL};
    }

    VkDescriptorBufferInfo buffer(VkDeviceSize size) {
        buffers.emplace_back();
        auto& object = buffers.back();
        VkBufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = size;
        info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        auto result = CreateBuffer(device, &info, nullptr, &object.buffer);
        if (result != VK_SUCCESS) throw result;
        VkMemoryRequirements requirements{};
        GetBufferMemoryRequirements(device, object.buffer, &requirements);
        object.memory = allocate(requirements);
        result = BindBufferMemory(device, object.buffer, object.memory, 0);
        if (result != VK_SUCCESS) throw result;
        return {object.buffer, 0, size};
    }

    MotionLevel motionLevel(VkExtent2D extent, bool fp16) {
        return {image(extent, 1, Rgba32), image(extent, 4, Rgba8),
                image(extent, 3, fp16 ? Rgba16 : Rgba8), image(extent, 4, Rgba8),
                image(extent, 4, Rgba8), buffer(bytes(extent, 2))};
    }

    void initResources() {
        VkSamplerCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        info.magFilter = info.minFilter = VK_FILTER_LINEAR;
        info.addressModeU = info.addressModeV = info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        const auto result = CreateSampler(device, &info, nullptr, &sampler);
        if (result != VK_SUCCESS) throw result;

        for (size_t frame = 0; frame < frames.size(); ++frame) {
            auto& views = frames[frame];
            views.source = image(geometry.source, 1, Rgba8, &sourceImages[frame]);
            for (size_t i = 0; i < PyramidLevels; ++i) {
                views.features[i] = image(geometry.features[i], 3, Rgba8);
                if (i == 0 && geometry.color[0].width == geometry.source.width &&
                    geometry.color[0].height == geometry.source.height) {
                    views.color[0] = views.source;
                } else {
                    views.color[i] = image(geometry.color[i], 1, i == 0 ? Rgba8 : Rgba16);
                }
            }
        }
        const auto motion = geometry.features[0];
        const auto coarse = geometry.features.back();
        const auto blend = geometry.features[2];
        const VkExtent2D evidence{geometry.source.width / 4, geometry.source.height / 4};
        for (auto& work : stability.work) work = image(motion, 4, Rgba8);
        stability.stability = buffer(bytes(motion, 1));
        stability.mask = buffer(geometry.maskBytes);
        graph.mask = stability.mask;
        graph.emptyPrior = buffer(bytes(motion, 4));
        graph.prior = buffer(bytes(motion, 4));
        graph.pooledPrior = buffer(bytes(coarse, 4));
        graph.seedFlow = image(coarse, 1, Rgba32);
        for (size_t i = 0; i < PyramidLevels; ++i) graph.primary[i] = motionLevel(geometry.features[i], i >= 3);
        graph.local[0] = motionLevel(geometry.features[1], false);
        graph.local[1] = motionLevel(blend, false);
        graph.zeroFlow = image({1, 1}, 1, Rgba32, &zeroImages[0]);
        graph.zeroState = image({1, 1}, 4, Rgba16, &zeroImages[1]);
        graph.zeroBlend = image({1, 1}, 3, Rgba16, &zeroImages[2]);
        graph.unusedOutput = buffer(bytes({1, 1}, 4));
        graph.resizedLocalFlow = image(motion, 1, Rgba32);
        graph.blendUnit = image(blend, 12, Rgba8);
        graph.blendPre = image(blend, 3, Rgba8);
        graph.blendMix = image(blend, 3, Rgba8);
        graph.blendTail = image(blend, 3, Rgba8);
        graph.blendFlow = image(blend, 1, Rgba32);
        graph.packedFlow = image(motion, 3, Rgba16);
        graph.guide = image(motion, 1, Rgba16);
        graph.evidence = {image(evidence, 1, Rgba16), image(evidence, 1, Rgba16), image(evidence, 2, Rgba16)};
    }

    void barrier(VkCommandBuffer command, VkPipelineStageFlags src, VkAccessFlags srcAccess,
                 VkPipelineStageFlags dst, VkAccessFlags dstAccess) const {
        VkMemoryBarrier memoryBarrier{};
        memoryBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        memoryBarrier.srcAccessMask = srcAccess;
        memoryBarrier.dstAccessMask = dstAccess;
        CmdPipelineBarrier(command, src, dst, 0, 1, &memoryBarrier, 0, nullptr, 0, nullptr);
    }

    void toGeneral(VkCommandBuffer command, VkImage image, uint32_t layers) const {
        VkImageMemoryBarrier transition{};
        transition.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        transition.srcQueueFamilyIndex = transition.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        transition.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        transition.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        transition.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        transition.image = image;
        transition.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
        CmdPipelineBarrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           0, 0, nullptr, 0, nullptr, 1, &transition);
    }

    void initialize(VkCommandBuffer command) const {
        for (const auto& object : images) toGeneral(command, object.image, object.layers);
        const VkClearColorValue zero{};
        for (size_t i = 0; i < zeroImages.size(); ++i) {
            const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, i == 1 ? 4u : i == 2 ? 3u : 1u};
            CmdClearColorImage(command, zeroImages[i], VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
        }
        CmdFillBuffer(command, graph.emptyPrior.buffer, 0, graph.emptyPrior.range, 0);
        CmdFillBuffer(command, graph.unusedOutput.buffer, 0, graph.unusedOutput.range, 0);
    }

    VkDevice device;
    VkPhysicalDeviceMemoryProperties memory;
    Pipelines pipelines;
    bool supportsWide;
    bool wide = false;
    bool ready = false;
    bool initialized = false;
    bool pending = false;
    bool pendingPrior = false;
    bool hasPrior = false;
    size_t history = 0;
    size_t next = 0;
    float scale = 0.0f;
    PyramidGeometry geometry{{}};
    VkSampler sampler = VK_NULL_HANDLE;
    std::array<VkImage, 3> sourceImages{};
    std::array<VkImage, 3> zeroImages{};
    std::array<FeatureFrame, 3> frames{};
    StabilityResources stability{};
    InterpolationResources graph{};
    std::vector<Image> images;
    std::vector<Buffer> buffers;
#define DECLARE(name) PFN_vk##name name = nullptr;
    AIFG_RESOURCE_COMMANDS(DECLARE)
#undef DECLARE
};

FrameGenerator::FrameGenerator(VkDevice device, PFN_vkGetDeviceProcAddr dispatch,
                               VkPhysicalDeviceMemoryProperties memory, bool widePool)
    : state_(std::make_unique<State>(device, dispatch, memory, widePool)) {}
FrameGenerator::~FrameGenerator() = default;

VkResult FrameGenerator::prepare(VkExtent2D extent, float motionScale) {
    auto& s = *state_;
#define CHECK(name) if (!s.name) return VK_ERROR_INITIALIZATION_FAILED;
    AIFG_RESOURCE_COMMANDS(CHECK)
#undef CHECK
    const float scale = std::isfinite(motionScale) ? std::clamp(motionScale, 0.2f, 1.0f) : DefaultMotionScale;
    if (s.ready && extent.width == s.geometry.source.width && extent.height == s.geometry.source.height &&
        scale == s.scale) return VK_SUCCESS;
    s.release();
    s.geometry = PyramidGeometry(extent, scale);
    s.scale = scale;
    s.wide = s.supportsWide && scale >= 0.5f;
    if (!s.geometry.features.back().width || !s.geometry.features.back().height) return VK_ERROR_INITIALIZATION_FAILED;
    auto result = prepareFeaturePipelines(s.pipelines);
    if (result != VK_SUCCESS) return result;
    result = prepareInterpolationPipelines(s.pipelines, s.wide);
    if (result != VK_SUCCESS) return result;
    try {
        s.initResources();
    } catch (VkResult status) {
        s.release();
        return status;
    } catch (const std::bad_alloc&) {
        s.release();
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    s.ready = true;
    return VK_SUCCESS;
}

void FrameGenerator::resetHistory() {
    state_->history = state_->next = 0;
    state_->hasPrior = state_->pending = false;
}

size_t FrameGenerator::historySize() const { return state_->history; }

bool FrameGenerator::record(VkCommandBuffer command, VkImage source, const Target* targets, size_t count) {
    auto& s = *state_;
    if (!s.ready || s.pending || !source || count > MaxGeneratedFrames || (count && (!s.history || !targets))) return false;
    for (size_t i = 0; i < count; ++i) if (!targets[i].image || !targets[i].view) return false;
    s.barrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
              VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
              VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT |
              VK_ACCESS_SHADER_WRITE_BIT);
    if (!s.initialized) s.initialize(command);
    VkImageCopy copy{};
    copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.extent = {s.geometry.source.width, s.geometry.source.height, 1};
    s.CmdCopyImage(command, source, VK_IMAGE_LAYOUT_GENERAL, s.sourceImages[s.next],
                   VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    s.barrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    const auto& current = s.frames[s.next];
    if (!recordFeaturePyramid(s.pipelines, command, s.geometry, current)) return false;
    if (count) {
        const auto& previous = s.frames[(s.next + 2) % 3];
        const auto* older = s.history > 1 ? &s.frames[(s.next + 1) % 3] : nullptr;
        if (!recordStabilityMask(s.pipelines, command, s.geometry, current, previous, older, s.stability)) return false;
        std::array<OutputFrame, MaxGeneratedFrames> output{};
        for (size_t i = 0; i < count; ++i) {
            s.toGeneral(command, targets[i].image, 1);
            output[i].image = {VK_NULL_HANDLE, targets[i].view, VK_IMAGE_LAYOUT_GENERAL};
            output[i].fraction = static_cast<float>(i + 1) / (count + 1);
        }
        if (!recordInterpolation(s.pipelines, command, s.geometry, previous, current, s.graph,
                                 {s.wide, false, s.hasPrior}, output.data(), count)) return false;
    }
    s.pendingPrior = count != 0;
    s.pending = true;
    return true;
}

void FrameGenerator::submitted(bool success) {
    auto& s = *state_;
    if (!s.pending) return;
    s.pending = false;
    if (!success) return;
    s.initialized = true;
    s.next = (s.next + 1) % 3;
    s.history = std::min(s.history + 1, s.frames.size());
    s.hasPrior = s.pendingPrior;
}

} // namespace aifg
