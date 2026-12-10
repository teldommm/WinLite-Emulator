#include "VulkanRendererContext.h"
#include "lsfg/vkr_lsfg.h"

void VulkanRendererContext::processFrameGeneration(VkCommandBuffer cb, VkImage source,
                                                    uint32_t generatedCount) {
    vkr_lsfg_process(frameGen, cb, source, swapchainExt.width, swapchainExt.height, generatedCount);
}

void VulkanRendererContext::generateFrameGeneration(VkCommandBuffer cb, uint32_t generation,
                                                     uint32_t targetIndex, VkImage image, VkImageView view) {
    vkr_lsfg_generate_into(frameGen, cb, generation, targetIndex, image, view, swapchainExt.width, swapchainExt.height);
}
