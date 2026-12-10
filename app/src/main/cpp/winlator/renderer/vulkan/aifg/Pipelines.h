#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace aifg {

enum class Shader {
#define AIFG_SHADER(name, ...) name,
#include "Shaders.inc"
#undef AIFG_SHADER
    Count
};

struct PushConstants {
    std::array<int32_t, 20> integers{};
    std::array<float, 8> floats{};
};
static_assert(sizeof(PushConstants) == 112);
static_assert(offsetof(PushConstants, floats) == 80);

struct Descriptor {
    static Descriptor image(VkDescriptorImageInfo value);
    static Descriptor buffer(VkDescriptorBufferInfo value);

    VkDescriptorImageInfo imageInfo{};
    VkDescriptorBufferInfo bufferInfo{};
};

class Pipelines {
public:
    // The device must enable shaderFloat16 and VK_KHR_push_descriptor.
    // The device must outlive this object, and the caller must retire GPU work before destruction.
    Pipelines(VkDevice device, PFN_vkGetDeviceProcAddr getDeviceProcAddr);
    ~Pipelines();
    Pipelines(const Pipelines&) = delete;
    Pipelines& operator=(const Pipelines&) = delete;

    VkResult create(Shader shader, VkPipelineCache cache = VK_NULL_HANDLE);
    bool ready(Shader shader) const;
    // Descriptors follow the order of declared bindings in Shaders.inc.
    void dispatch(VkCommandBuffer command, Shader shader, const Descriptor* descriptors,
                  const PushConstants& push, uint32_t groupsX, uint32_t groupsY,
                  uint32_t groupsZ = 1) const;
    void computeBarrier(VkCommandBuffer command) const;

private:
    struct Pipeline {
        VkDescriptorSetLayout descriptors = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };
    void destroy(Pipeline& pipeline) const;

    VkDevice device_;
    std::array<Pipeline, static_cast<size_t>(Shader::Count)> pipelines_{};
#define AIFG_VK(name) PFN_vk##name name##_ = nullptr;
#include "VulkanCommands.inc"
#undef AIFG_VK
};

} // namespace aifg
