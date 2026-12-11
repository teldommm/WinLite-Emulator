#include "VulkanRendererContext.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

bool VulkanRendererContext::needsPostFXPass() const {
    if (effectStrength <= 0.f) return false;
    switch (postFXMode) {
        case 2: case 4: case 7: case 9: case 10: case 15:
            return true;
        default:
            return false;
    }
}

void VulkanRendererContext::preparePostFXTarget() {
    auto& target = postFXTargets[currentFrame];
    if (target.descriptor != VK_NULL_HANDLE) return;
    try {
        createPostFXPipeline();
        if (postFXRenderPass == VK_NULL_HANDLE)
            postFXRenderPass = createColorRenderPass(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                                     VK_ATTACHMENT_LOAD_OP_CLEAR);
        if (postFXSampler == VK_NULL_HANDLE) postFXSampler = createSampler(VK_FILTER_LINEAR);
        if (postFXPool == VK_NULL_HANDLE) {
            VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, MAX_FRAMES_IN_FLIGHT};
            VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            info.maxSets = MAX_FRAMES_IN_FLIGHT;
            info.poolSizeCount = 1;
            info.pPoolSizes = &size;
            if (vk_.CreateDescriptorPool(device, &info, nullptr, &postFXPool) != VK_SUCCESS)
                throw std::runtime_error("post-effect descriptor pool");
        }

        createColorTarget(target.color, postFXRenderPass,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool = postFXPool;
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &dsLayout;
        VkDescriptorSet descriptor = VK_NULL_HANDLE;
        if (vk_.AllocateDescriptorSets(device, &alloc, &descriptor) != VK_SUCCESS)
            throw std::runtime_error("post-effect descriptor");
        VkDescriptorImageInfo image{postFXSampler, target.color.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = descriptor;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image;
        vk_.UpdateDescriptorSets(device, 1, &write, 0, nullptr);
        target.descriptor = descriptor;
    } catch (const std::exception& error) {
        destroyColorTarget(target.color);
        postFXTargetError = true;
        RLOG_E("Vulkan post-effect pass unavailable: %s", error.what());
    }
}

void VulkanRendererContext::destroyPostFXTargets() {
    if (postFXPool != VK_NULL_HANDLE) vk_.DestroyDescriptorPool(device, postFXPool, nullptr);
    postFXPool = VK_NULL_HANDLE;
    for (auto& target : postFXTargets) {
        destroyColorTarget(target.color);
        target.descriptor = VK_NULL_HANDLE;
    }
    if (postFXSampler != VK_NULL_HANDLE) vk_.DestroySampler(device, postFXSampler, nullptr);
    postFXSampler = VK_NULL_HANDLE;
    if (postFXRenderPass != VK_NULL_HANDLE) vk_.DestroyRenderPass(device, postFXRenderPass, nullptr);
    postFXRenderPass = VK_NULL_HANDLE;
    postFXTargetError = false;
}

void VulkanRendererContext::recordCmdBuf(VkCommandBuffer cb, uint32_t imgIdx,
    const std::vector<DrawEntry>& draws,
    std::vector<VkImageMemoryBarrier>& ahbTransitions,
    std::vector<VkImageMemoryBarrier>& preUpload,
    std::vector<VkImageMemoryBarrier>& postUpload,
    VkBuffer cursorUpload, bool hasCursorUpload,
    float ox, float oy, float sx, float sy, float cw, float ch,
    short ptrX, short ptrY, short curHotX, short curHotY,
    short curW, short curH, bool curVis,
    VkRect2D scissorRect, uint32_t generatedCount, bool useFrameGeneration)
{
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (vk_.BeginCommandBuffer(cb, &bi) != VK_SUCCESS)
        throw std::runtime_error("begin cb");

#ifdef LUDASHI_NATIVE_X11
    beginNativeGpuTiming(cb);
#endif
    ahbTransitions.clear();
    preUpload.clear();
    postUpload.clear();

    for (auto& d : draws) {
        if (d.img == VK_NULL_HANDLE) continue;
        if (d.isAHB && d.needsTransition) {
            VkImageMemoryBarrier b{};
            b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = d.img;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            b.srcAccessMask = 0;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            ahbTransitions.push_back(b);
        } else if (!d.isAHB && (d.needsTransition || d.upload != VK_NULL_HANDLE)) {
            VkImageMemoryBarrier b{};
            b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = d.img;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            b.srcAccessMask = 0;
            b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            preUpload.push_back(b);

            b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            postUpload.push_back(b);
        }
    }

    if (!ahbTransitions.empty()) {
        vk_.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
            (uint32_t)ahbTransitions.size(), ahbTransitions.data());
    }
    if (!preUpload.empty()) {
        vk_.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
            (uint32_t)preUpload.size(), preUpload.data());
    }

    for (auto& d : draws) {
        if (d.isAHB || d.upload == VK_NULL_HANDLE || d.img == VK_NULL_HANDLE) continue;
        VkBufferImageCopy r{};
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.imageExtent = {(uint32_t)d.w, (uint32_t)d.h, 1};
        vk_.CmdCopyBufferToImage(cb, d.upload, d.img,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    }

    const bool cursorDrawn = curVis && cursorImg != VK_NULL_HANDLE && cursorDS != VK_NULL_HANDLE;
    const bool hasCursorCopy = hasCursorUpload && cursorImg != VK_NULL_HANDLE &&
                               cursorUpload != VK_NULL_HANDLE;
    if (hasCursorCopy) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        // A complete cursor upload discards the previous contents, including
        // the undefined contents of a newly created image.
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = cursorImg;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vk_.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);

        VkBufferImageCopy r{};
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.imageExtent = {(uint32_t)curW, (uint32_t)curH, 1};
        vk_.CmdCopyBufferToImage(cb, cursorUpload, cursorImg,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);

        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        postUpload.push_back(b);
    }

    if (!postUpload.empty()) {
        vk_.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
            (uint32_t)postUpload.size(), postUpload.data());
    }

    const bool useSgsr = filterMode == 2 && sgsrPipeline != VK_NULL_HANDLE;
    const bool useSgsrPlus = filterMode == 3 && sgsrPlusPipeline != VK_NULL_HANDLE;
    const bool useSgsrHq = filterMode == 4 && sgsrHqPipeline != VK_NULL_HANDLE;
    const auto& postTarget = postFXTargets[currentFrame];
    const bool usePostPass = !postFXTargetError && needsPostFXPass() &&
        postTarget.descriptor != VK_NULL_HANDLE;
    const int inlineEffect = usePostPass || effectStrength <= 0.f ? 0 : postFXMode;
    const bool useStretch = stretchMode == 1 && stretchPipeline != VK_NULL_HANDLE &&
        !usePostPass && inlineEffect == 0;

    VkPipeline activePipeline = useSgsr ? sgsrPipeline
                              : useSgsrPlus ? sgsrPlusPipeline
                              : useSgsrHq ? sgsrHqPipeline
                              : useStretch ? stretchPipeline
                              : (opaquePipeline != VK_NULL_HANDLE ? opaquePipeline : pipeline);
    const VkRenderPass outputPass = useFrameGeneration ? frameGenRenderPass : renderPass;
    const VkFramebuffer outputFramebuffer = useFrameGeneration
        ? frameGenTargets[currentFrame].framebuffer : swapchainFBs[imgIdx];
    VkRenderPassBeginInfo rpi{};
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = usePostPass ? postFXRenderPass : outputPass;
    rpi.framebuffer = usePostPass ? postTarget.color.framebuffer : outputFramebuffer;
    rpi.renderArea = {{0, 0}, swapchainExt};
    VkClearValue clear = {{{0.0f, 0.0f, 0.0f, 1.0f}}};
    rpi.clearValueCount = 1;
    rpi.pClearValues = &clear;
#ifdef LUDASHI_NATIVE_X11
    const bool useOpaque = !usePostPass && inlineEffect == 0 &&
        opaquePipeline != VK_NULL_HANDLE && activePipeline == opaquePipeline;
    if (!useFrameGeneration && useOpaque && nativeNoClearPass != VK_NULL_HANDLE && draws.size() == 1 &&
        draws[0].img != VK_NULL_HANDLE && draws[0].ds != VK_NULL_HANDLE &&
        cw > 0.f && ch > 0.f && sx > 0.f && sy > 0.f &&
        scissorRect.offset.x == 0 && scissorRect.offset.y == 0 &&
        scissorRect.extent.width >= swapchainExt.width && scissorRect.extent.height >= swapchainExt.height) {
        const auto& d = draws[0];
        if (NativeCoversOutput((ox + float(d.x) * sx) / cw * 2.f - 1.f,
                              (oy + float(d.y) * sy) / ch * 2.f - 1.f,
                              (ox + (float(d.x) + d.w) * sx) / cw * 2.f - 1.f,
                              (oy + (float(d.y) + d.h) * sy) / ch * 2.f - 1.f))
            rpi.renderPass = nativeNoClearPass;
    }
    if (nativeDiagnosticsEnabled) {
        nativeMetrics.opaque += useOpaque;
        nativeMetrics.noClear += rpi.renderPass == nativeNoClearPass;
    }
#endif
#ifdef LUDASHI_NATIVE_X11
    const VkCommandBuffer primary = cb;
    const bool splitCursor = nativeSceneCommand != VK_NULL_HANDLE;
    auto beginSecondary = [&](VkCommandBuffer secondary) {
        vk_.ResetCommandBuffer(secondary, 0);
        VkCommandBufferInheritanceInfo inheritance{};
        inheritance.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
        inheritance.renderPass = rpi.renderPass;
        inheritance.framebuffer = rpi.framebuffer;
        VkCommandBufferBeginInfo info{};
        info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        info.flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
        info.pInheritanceInfo = &inheritance;
        if (vk_.BeginCommandBuffer(secondary, &info) != VK_SUCCESS)
            throw std::runtime_error("begin native secondary");
    };
    vk_.CmdBeginRenderPass(cb, &rpi, splitCursor ? VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS : VK_SUBPASS_CONTENTS_INLINE);
#else
    vk_.CmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
#endif

    VkViewport viewport{0, 0, (float)swapchainExt.width, (float)swapchainExt.height, 0, 1};

    int32_t scX = std::max(0, scissorRect.offset.x);
    int32_t scY = std::max(0, scissorRect.offset.y);
    uint32_t maxW = swapchainExt.width > (uint32_t)scX ? swapchainExt.width - (uint32_t)scX : 0u;
    uint32_t maxH = swapchainExt.height > (uint32_t)scY ? swapchainExt.height - (uint32_t)scY : 0u;
    VkRect2D scissor{{scX, scY},
        {std::min(scissorRect.extent.width, maxW), std::min(scissorRect.extent.height, maxH)}};

    float rotCosR, rotSinR;
    getPreRotationCosSin(rotCosR, rotSinR);

#ifdef LUDASHI_NATIVE_X11
    if (!splitCursor || !nativeSceneReplay) {
        if (splitCursor) { cb = nativeSceneCommand; beginSecondary(cb); }
#endif
    vk_.CmdSetViewport(cb, 0, 1, &viewport);
    vk_.CmdSetScissor(cb, 0, 1, &scissor);
    vk_.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, activePipeline);

    for (auto& d : draws) {
        if (d.ds == VK_NULL_HANDLE) continue;
        vk_.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout,
                                  0, 1, &d.ds, 0, nullptr);

        if (useSgsr || useSgsrHq) {
            WindowPushConstantsSGSR pc{};
            pc.ndcX0 = (ox + (float)d.x * sx) / cw * 2.0f - 1.0f;
            pc.ndcX1 = (ox + (float)(d.x + d.w) * sx) / cw * 2.0f - 1.0f;
            pc.ndcY0 = (oy + (float)d.y * sy) / ch * 2.0f - 1.0f;
            pc.ndcY1 = (oy + (float)(d.y + d.h) * sy) / ch * 2.0f - 1.0f;
            pc.useTexAlpha = 0;
            float srcW = (float)std::max(d.w, 1);
            float srcH = (float)std::max(d.h, 1);
            pc.invSrcW = 1.0f / srcW;
            pc.invSrcH = 1.0f / srcH;
            pc.srcW = srcW;
            pc.srcH = srcH;
            pc.effectId = inlineEffect;
            pc.effectStrength = effectStrength;
            pc.sharpness = sharpness;
            pc.cosR = rotCosR;
            pc.sinR = rotSinR;
            vk_.CmdPushConstants(cb, pipeLayout,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0, sizeof(pc), &pc);
        } else if (useSgsrPlus) {
            WindowPushConstantsSgsrPlus pc{};
            pc.ndcX0 = (ox + (float)d.x * sx) / cw * 2.0f - 1.0f;
            pc.ndcX1 = (ox + (float)(d.x + d.w) * sx) / cw * 2.0f - 1.0f;
            pc.ndcY0 = (oy + (float)d.y * sy) / ch * 2.0f - 1.0f;
            pc.ndcY1 = (oy + (float)(d.y + d.h) * sy) / ch * 2.0f - 1.0f;
            pc.useTexAlpha = 0;
            pc.srcW = (float)std::max(d.w, 1);
            pc.srcH = (float)std::max(d.h, 1);
            pc.outW = std::max(1.0f, std::abs(pc.ndcX1 - pc.ndcX0) * 0.5f *
                                       (float)swapchainExt.width);
            pc.outH = std::max(1.0f, std::abs(pc.ndcY1 - pc.ndcY0) * 0.5f *
                                       (float)swapchainExt.height);
            pc.effectId = inlineEffect;
            pc.effectStrength = effectStrength;
            pc.sharpness = sharpness;
            pc.cosR = rotCosR;
            pc.sinR = rotSinR;
            vk_.CmdPushConstants(cb, pipeLayout,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0, sizeof(pc), &pc);
        } else if (useStretch) {
            WindowPushConstantsStretch pc{};
            pc.ndcX0 = -1.f;
            pc.ndcX1 = 1.f;
            pc.ndcY0 = (oy + float(d.y) * sy) / ch * 2.f - 1.f;
            pc.ndcY1 = (oy + float(d.y + d.h) * sy) / ch * 2.f - 1.f;
            pc.strength = stretchStrength;
            pc.profile = stretchProfile;
            pc.cosR = rotCosR;
            pc.sinR = rotSinR;
            vk_.CmdPushConstants(cb, pipeLayout,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0, sizeof(pc), &pc);
        } else {
            WindowPushConstants pc{};
            pc.effectId = inlineEffect;
            pc.effectStrength = effectStrength;
            pc.ndcX0 = (ox + (float)d.x * sx) / cw * 2.0f - 1.0f;
            pc.ndcY0 = (oy + (float)d.y * sy) / ch * 2.0f - 1.0f;
            pc.ndcX1 = (ox + (float)(d.x + d.w) * sx) / cw * 2.0f - 1.0f;
            pc.ndcY1 = (oy + (float)(d.y + d.h) * sy) / ch * 2.0f - 1.0f;
            pc.useTexAlpha = 0;
            pc.cosR = rotCosR;
            pc.sinR = rotSinR;
            vk_.CmdPushConstants(cb, pipeLayout,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0, sizeof(pc), &pc);
        }
        vk_.CmdDraw(cb, 4, 1, 0, 0);
    }

#ifdef LUDASHI_NATIVE_X11
        if (splitCursor && vk_.EndCommandBuffer(cb) != VK_SUCCESS)
            throw std::runtime_error("end native scene secondary");
    }
    if (splitCursor) {
        cb = primary;
        vk_.CmdExecuteCommands(cb, 1, &nativeSceneCommand);
    }
#endif
    if (usePostPass) {
        vk_.CmdEndRenderPass(cb);
        transition(cb, postTarget.color.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

        rpi.renderPass = outputPass;
        rpi.framebuffer = outputFramebuffer;
        vk_.CmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        vk_.CmdSetViewport(cb, 0, 1, &viewport);
        vk_.CmdSetScissor(cb, 0, 1, &scissor);
        if (scissor.extent.width && scissor.extent.height) {
            WindowPushConstantsPostFX pc{};
            pc.ndcX0 = pc.ndcY0 = -1.f;
            pc.ndcX1 = pc.ndcY1 = 1.f;
            pc.effectId = postFXMode;
            pc.strength = effectStrength;
            pc.resW = rotSinR == 0.f ? viewport.width : viewport.height;
            pc.resH = rotSinR == 0.f ? viewport.height : viewport.width;
            pc.sampleMinX = (scissor.offset.x + .5f) / viewport.width;
            pc.sampleMinY = (scissor.offset.y + .5f) / viewport.height;
            pc.sampleMaxX = (scissor.offset.x + scissor.extent.width - .5f) / viewport.width;
            pc.sampleMaxY = (scissor.offset.y + scissor.extent.height - .5f) / viewport.height;
            pc.cosR = rotCosR;
            pc.sinR = rotSinR;
            vk_.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, postfxPipeline);
            vk_.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout,
                                     0, 1, &postTarget.descriptor, 0, nullptr);
            vk_.CmdPushConstants(cb, pipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                 0, sizeof(pc), &pc);
            vk_.CmdDraw(cb, 4, 1, 0, 0);
        }
    }

    if (cursorDrawn) {
#ifdef LUDASHI_NATIVE_X11
        if (splitCursor) {
            cb = nativeCursorCommands[currentFrame]; beginSecondary(cb);
            vk_.CmdSetViewport(cb, 0, 1, &viewport);
            vk_.CmdSetScissor(cb, 0, 1, &scissor);
        }
#endif
        vk_.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vk_.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout,
                                  0, 1, &cursorDS, 0, nullptr);
        const float cx = std::max(0.f, float(ptrX - curHotX));
        const float cy = std::max(0.f, float(ptrY - curHotY));
        WindowPushConstants pc{};
        pc.ndcX0 = (ox + cx * sx) / cw * 2.0f - 1.0f;
        pc.ndcY0 = (oy + cy * sy) / ch * 2.0f - 1.0f;
        pc.ndcX1 = (ox + (cx + curW) * sx) / cw * 2.0f - 1.0f;
        pc.ndcY1 = (oy + (cy + curH) * sy) / ch * 2.0f - 1.0f;
        pc.useTexAlpha = 1;
        pc.cosR = rotCosR;
        pc.sinR = rotSinR;
        vk_.CmdPushConstants(cb, pipeLayout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0, sizeof(pc), &pc);
        vk_.CmdDraw(cb, 4, 1, 0, 0);
    }

#ifdef LUDASHI_NATIVE_X11
    if (splitCursor && cursorDrawn) {
        if (vk_.EndCommandBuffer(cb) != VK_SUCCESS)
            throw std::runtime_error("end native cursor secondary");
        cb = primary;
        vk_.CmdExecuteCommands(cb, 1, &nativeCursorCommands[currentFrame]);
    }
#endif
    vk_.CmdEndRenderPass(cb);

    if (useFrameGeneration) {
        ColorTarget& realTarget = frameGenTargets[currentFrame];
        transition(cb, realTarget.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        processFrameGeneration(cb, realTarget.image, generatedCount);
        if (frameGenSwapchainStorage && generatedCount > 0) {
            generateFrameGeneration(cb, 0, imgIdx, swapchainImages[imgIdx], swapchainViews[imgIdx]);
            transitionGeneratedSwapchainImage(cb, swapchainImages[imgIdx]);
        } else {
            for (uint32_t generation = 0; generation < generatedCount; generation++) {
                const uint32_t targetIndex = MAX_FRAMES_IN_FLIGHT + generation;
                ColorTarget& generatedTarget = frameGenTargets[targetIndex];
                generateFrameGeneration(cb, generation, targetIndex,
                                        generatedTarget.image, generatedTarget.view);
            }
            const ColorTarget& firstOutput = generatedCount > 0
                ? frameGenTargets[MAX_FRAMES_IN_FLIGHT]
                : realTarget;
            if (generatedCount > 0)
                transition(cb, firstOutput.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                    VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            copyFrameGenTarget(cb, firstOutput, swapchainImages[imgIdx]);
        }
    }

#ifdef LUDASHI_NATIVE_X11
    endNativeGpuTiming(cb);
#endif
    VkResult endStatus = vk_.EndCommandBuffer(cb);
    if (endStatus != VK_SUCCESS) {
        RLOG_E("recordCmdBuf: EndCommandBuffer failed status=%d draws=%zu mode=%d",
               (int)endStatus, draws.size(), filterMode);
        throw std::runtime_error("end cb");
    }
}
