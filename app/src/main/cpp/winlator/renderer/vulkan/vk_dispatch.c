#include "vk_dispatch.h"
bool lsfg_load_dispatch(VkDispatch* dispatch, PFN_vkGetInstanceProcAddr gipa, VkInstance instance) {
    if (!gipa || instance == VK_NULL_HANDLE) return false;
    dispatch->GetInstanceProcAddr = gipa;
    #define LOAD(name) dispatch->name = (PFN_vk##name)gipa(instance, "vk" #name)
    LOAD(AllocateDescriptorSets);
    LOAD(AllocateMemory);
    LOAD(BindBufferMemory);
    LOAD(BindImageMemory);
    LOAD(CmdBindDescriptorSets);
    LOAD(CmdBindPipeline);
    LOAD(CmdCopyImage);
    LOAD(CmdDispatch);
    LOAD(CmdPipelineBarrier);
    LOAD(CreateBuffer);
    LOAD(CreateComputePipelines);
    LOAD(CreateDescriptorPool);
    LOAD(CreateDescriptorSetLayout);
    LOAD(CreateImage);
    LOAD(CreateImageView);
    LOAD(CreatePipelineLayout);
    LOAD(CreateSampler);
    LOAD(CreateShaderModule);
    LOAD(DestroyBuffer);
    LOAD(DestroyDescriptorPool);
    LOAD(DestroyDescriptorSetLayout);
    LOAD(DestroyImage);
    LOAD(DestroyImageView);
    LOAD(DestroyPipeline);
    LOAD(DestroyPipelineLayout);
    LOAD(DestroySampler);
    LOAD(DestroyShaderModule);
    LOAD(FreeMemory);
    LOAD(GetBufferMemoryRequirements);
    LOAD(GetImageMemoryRequirements);
    LOAD(GetPhysicalDeviceMemoryProperties);
    LOAD(MapMemory);
    LOAD(UnmapMemory);
    LOAD(UpdateDescriptorSets);
    #undef LOAD
    return dispatch->AllocateDescriptorSets && dispatch->AllocateMemory && dispatch->BindBufferMemory &&
           dispatch->BindImageMemory && dispatch->CmdBindDescriptorSets && dispatch->CmdBindPipeline &&
           dispatch->CmdCopyImage && dispatch->CmdDispatch && dispatch->CmdPipelineBarrier &&
           dispatch->CreateBuffer && dispatch->CreateComputePipelines &&
           dispatch->CreateDescriptorPool && dispatch->CreateDescriptorSetLayout &&
           dispatch->CreateImage && dispatch->CreateImageView && dispatch->CreatePipelineLayout &&
           dispatch->CreateSampler && dispatch->CreateShaderModule && dispatch->DestroyBuffer &&
           dispatch->DestroyDescriptorPool && dispatch->DestroyDescriptorSetLayout &&
           dispatch->DestroyImage && dispatch->DestroyImageView && dispatch->DestroyPipeline &&
           dispatch->DestroyPipelineLayout && dispatch->DestroySampler &&
           dispatch->DestroyShaderModule && dispatch->FreeMemory &&
           dispatch->GetBufferMemoryRequirements && dispatch->GetImageMemoryRequirements &&
           dispatch->GetPhysicalDeviceMemoryProperties && dispatch->MapMemory &&
           dispatch->UnmapMemory && dispatch->UpdateDescriptorSets;
}
