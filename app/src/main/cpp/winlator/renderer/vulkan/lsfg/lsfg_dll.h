#pragma once

#include <cstdint>
#include <cstddef>

typedef enum LsfgStatus {
    LSFG_OK = 0,
    LSFG_NOT_INSTALLED = 1,
    LSFG_UNREADABLE_FILE = 2,
    LSFG_NOT_PORTABLE_EXECUTABLE = 3,
    LSFG_MISSING_SHADERS = 4,
    LSFG_INVALID_SHADERS = 5,
    LSFG_CACHE_UNUSABLE = 6,
    LSFG_TRANSLATION_FAILED = 7
} LsfgStatus;

typedef enum LsfgVariant {
    LSFG_VARIANT_NONE = 0,
    LSFG_VARIANT_FP16 = 1,
    LSFG_VARIANT_FP32 = 2,
    LSFG_VARIANT_DXBC = 3
} LsfgVariant;

#define LSFG_SHADER_MIPMAPS     255u
#define LSFG_SHADER_GENERATE    256u
#define LSFG_SHADER_PERF_FIRST  280u
#define LSFG_SHADER_PERF_LAST   302u
#define LSFG_SHADER_COUNT       25u

#include <array>
#include <vector>
#include <string>

inline constexpr auto LsfgIds=[] {
    std::array<uint32_t,LSFG_SHADER_COUNT> list{LSFG_SHADER_MIPMAPS,LSFG_SHADER_GENERATE};
    for (std::size_t i=2;i<list.size();++i) list[i]=LSFG_SHADER_PERF_FIRST+i-2;
    return list;
}();
static_assert(LsfgIds.back()==LSFG_SHADER_PERF_LAST);

struct LsfgModule {
    uint32_t id;
    const uint32_t* words;
    uint32_t word_count;
};

struct LsfgModuleSet {
    std::vector<uint32_t> storage;
    std::array<LsfgModule, LSFG_SHADER_COUNT> modules{};
    LsfgVariant variant{LSFG_VARIANT_NONE};
    LsfgModuleSet()=default;
    LsfgModuleSet(const LsfgModuleSet&)=delete;
    LsfgModuleSet& operator=(const LsfgModuleSet&)=delete;
    LsfgModuleSet(LsfgModuleSet&&)=default;
    LsfgModuleSet& operator=(LsfgModuleSet&&)=default;
};

LsfgStatus lsfg_install(const std::string& dll, const std::string& directory) noexcept;
LsfgStatus lsfg_load_modules(const char* path, LsfgModuleSet& set) noexcept;
