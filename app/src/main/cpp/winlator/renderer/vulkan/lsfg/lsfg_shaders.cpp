// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lsfg_shaders.hpp"
#include "lsfg_common.hpp"
#include <algorithm>

#include <android/log.h>

#define LOG_TAG "LsfgShaders"
#define SHADER_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace lsfg {

LsfgShaders::LsfgShaders(const Device& device_, const std::string& cache_path, bool allow_fp16)
    : device{device_.Handle()} {
    LsfgModuleSet set{};
    const LsfgStatus status = lsfg_load_modules(cache_path.c_str(), set);
    if (status != LSFG_OK) {
        SHADER_LOGE("Shader cache unusable (status %d)", static_cast<int>(status));
        return;
    }

    if (set.variant == LSFG_VARIANT_FP16 && !allow_fp16) {
        SHADER_LOGE("FP16 shaders require shaderFloat16 on the selected driver");
        return;
    }

    for (size_t i = 0; i < modules.size(); ++i) {
        const auto& module = set.modules[i];
        VkShaderModuleCreateInfo module_ci{};
        module_ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_ci.codeSize = static_cast<size_t>(module.word_count) * sizeof(uint32_t);
        module_ci.pCode = module.words;

        VkShaderModule handle = VK_NULL_HANDLE;
        if (vkd.CreateShaderModule(device, &module_ci, nullptr, &handle) != VK_SUCCESS) {
            SHADER_LOGE("vkCreateShaderModule failed for shader %u", module.id);
            Release();
            return;
        }
        modules[i] = handle;
    }

    valid = true;
}

LsfgShaders::~LsfgShaders() {
    Release();
}

void LsfgShaders::Release() {
    if (device != VK_NULL_HANDLE) {
        for (auto& module : modules) {
            if (module) vkd.DestroyShaderModule(device, module, nullptr);
            module = VK_NULL_HANDLE;
        }
    }
    valid = false;
    valid = false;
}

VkShaderModule LsfgShaders::Get(uint32_t shader_id) const {
    auto it = std::lower_bound(LsfgIds.begin(), LsfgIds.end(), shader_id);
    if (it == LsfgIds.end() || *it != shader_id) return VK_NULL_HANDLE;
    return modules[it - LsfgIds.begin()];
}

}
