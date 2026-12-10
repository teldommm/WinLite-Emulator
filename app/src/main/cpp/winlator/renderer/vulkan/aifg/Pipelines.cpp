#include "Pipelines.h"

#include <cassert>
#include <iterator>

namespace aifg {
namespace {

#include "ShaderData.inc"

constexpr auto Sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
constexpr auto Image = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
constexpr auto Buffer = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;

struct Binding {
    uint32_t index;
    VkDescriptorType type;
};

#define AIFG_SHADER(name, ...) constexpr Binding name##_bindings[] = {__VA_ARGS__};
#include "Shaders.inc"
#undef AIFG_SHADER

struct Module {
    const uint32_t* code;
    size_t bytes;
    const Binding* bindings;
    uint32_t bindingCount;
};

constexpr Module modules[] = {
#define AIFG_SHADER(name, ...) {name, sizeof(name), name##_bindings, std::size(name##_bindings)},
#include "Shaders.inc"
#undef AIFG_SHADER
};
static_assert(std::size(modules) == static_cast<size_t>(Shader::Count));
constexpr size_t MaxBindings = 16;
static_assert([] {
    for (const auto& module : modules) {
        if (module.bindingCount > MaxBindings) return false;
    }
    return true;
}());

} // namespace

Descriptor Descriptor::image(VkDescriptorImageInfo value) {
    Descriptor descriptor{};
    descriptor.imageInfo = value;
    return descriptor;
}

Descriptor Descriptor::buffer(VkDescriptorBufferInfo value) {
    Descriptor descriptor{};
    descriptor.bufferInfo = value;
    return descriptor;
}

Pipelines::Pipelines(VkDevice device, PFN_vkGetDeviceProcAddr getDeviceProcAddr) : device_(device) {
    if (!device || !getDeviceProcAddr) return;
#define AIFG_VK(name) name##_ = reinterpret_cast<PFN_vk##name>(getDeviceProcAddr(device_, "vk" #name));
#include "VulkanCommands.inc"
#undef AIFG_VK
}

Pipelines::~Pipelines() {
    for (auto& pipeline : pipelines_) destroy(pipeline);
}

void Pipelines::destroy(Pipeline& pipeline) const {
    if (pipeline.pipeline) DestroyPipeline_(device_, pipeline.pipeline, nullptr);
    if (pipeline.layout) DestroyPipelineLayout_(device_, pipeline.layout, nullptr);
    if (pipeline.descriptors) DestroyDescriptorSetLayout_(device_, pipeline.descriptors, nullptr);
    pipeline = {};
}

VkResult Pipelines::create(Shader shader, VkPipelineCache cache) {
#define AIFG_VK(name) if (!name##_) return VK_ERROR_EXTENSION_NOT_PRESENT;
#include "VulkanCommands.inc"
#undef AIFG_VK
    const auto index = static_cast<size_t>(shader);
    if (index >= std::size(modules)) return VK_ERROR_INITIALIZATION_FAILED;
    if (ready(shader)) return VK_SUCCESS;

    const Module& module = modules[index];
    Pipeline pipeline{};
    std::array<VkDescriptorSetLayoutBinding, MaxBindings> bindings{};
    for (uint32_t i = 0; i < module.bindingCount; ++i) {
        bindings[i] = {module.bindings[i].index, module.bindings[i].type, 1,
                       VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo descriptors{};
    descriptors.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    descriptors.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    descriptors.bindingCount = module.bindingCount;
    descriptors.pBindings = bindings.data();
    VkResult result = CreateDescriptorSetLayout_(device_, &descriptors, nullptr, &pipeline.descriptors);
    if (result != VK_SUCCESS) return result;

    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants)};
    VkPipelineLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &pipeline.descriptors;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &range;
    result = CreatePipelineLayout_(device_, &layout, nullptr, &pipeline.layout);
    if (result != VK_SUCCESS) {
        destroy(pipeline);
        return result;
    }

    VkShaderModuleCreateInfo shaderInfo{};
    shaderInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    shaderInfo.pCode = module.code;
    shaderInfo.codeSize = module.bytes;
    VkShaderModule shaderModule = VK_NULL_HANDLE;
    result = CreateShaderModule_(device_, &shaderInfo, nullptr, &shaderModule);
    if (result != VK_SUCCESS) {
        destroy(pipeline);
        return result;
    }

    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = shaderModule;
    info.stage.pName = "main";
    info.layout = pipeline.layout;
    result = CreateComputePipelines_(device_, cache, 1, &info, nullptr, &pipeline.pipeline);
    DestroyShaderModule_(device_, shaderModule, nullptr);
    if (result != VK_SUCCESS) {
        destroy(pipeline);
        return result;
    }
    pipelines_[index] = pipeline;
    return VK_SUCCESS;
}

bool Pipelines::ready(Shader shader) const {
    const auto index = static_cast<size_t>(shader);
    return index < pipelines_.size() && pipelines_[index].pipeline != VK_NULL_HANDLE;
}

void Pipelines::dispatch(VkCommandBuffer command, Shader shader, const Descriptor* descriptors,
                         const PushConstants& push, uint32_t groupsX, uint32_t groupsY,
                         uint32_t groupsZ) const {
    assert(ready(shader));
    const auto index = static_cast<size_t>(shader);
    const Module& module = modules[index];
    const Pipeline& pipeline = pipelines_[index];
    std::array<VkWriteDescriptorSet, MaxBindings> writes{};
    for (uint32_t i = 0; i < module.bindingCount; ++i) {
        auto& write = writes[i];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstBinding = module.bindings[i].index;
        write.descriptorCount = 1;
        write.descriptorType = module.bindings[i].type;
        if (write.descriptorType == Buffer) {
            write.pBufferInfo = &descriptors[i].bufferInfo;
        } else {
            write.pImageInfo = &descriptors[i].imageInfo;
        }
    }
    CmdBindPipeline_(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.pipeline);
    CmdPushDescriptorSetKHR_(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.layout, 0,
                             module.bindingCount, writes.data());
    CmdPushConstants_(command, pipeline.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    CmdDispatch_(command, groupsX, groupsY, groupsZ);
}

void Pipelines::computeBarrier(VkCommandBuffer command) const {
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    CmdPipelineBarrier_(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

} // namespace aifg
