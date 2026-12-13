cmake_minimum_required(VERSION 3.22.1)

project(Winlator)

# Guest Vulkan layer, loaded by the Wine runtime's Vulkan loader.
add_library(VkLayer_vulkan_pacer SHARED vulkan_pacer/pacer_layer.cpp)
target_compile_features(VkLayer_vulkan_pacer PRIVATE cxx_std_17)
target_compile_options(VkLayer_vulkan_pacer PRIVATE -Wall -Wextra -fvisibility=hidden)
# Keep the loader entry points bound to this layer when libvulkan is already loaded.
target_link_options(VkLayer_vulkan_pacer PRIVATE -Wl,-Bsymbolic-functions -Wl,--exclude-libs,ALL)

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -Wno-unused-function -Wimplicit-function-declaration")

# Vendored Android driver loader sources:
# https://github.com/Pipetto-crypto/libadrenotools/tree/8483dfdaa2abf97ee89ad0e5f337e7b508550c6b
# https://github.com/Pipetto-crypto/liblinkernsbypass/tree/b10d48548d608dfca38ffc449d0350335b2f3737
set_property(DIRECTORY APPEND PROPERTY COMPILE_OPTIONS
        -Wno-missing-designated-field-initializers -Wno-format-truncation)
add_subdirectory(adrenotools)
set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "")

add_library(winlator SHARED
        winlator/vulkan_info.cpp
        winlator/direct_xinput.cpp
        winlator/xinput_install.cpp
        winlator/gamepad_writer.cpp
        ludashix11/base/owned_descriptor.cpp
        winlator/gpu_turbo.c
)

target_compile_features(winlator PRIVATE cxx_std_20)
target_include_directories(winlator PRIVATE winlator/include ludashix11)

# JNI entry points have a fixed (env, obj) signature, so unused parameters are expected.
target_compile_options(winlator PRIVATE -Wall -Wextra -Wno-unused-parameter)

target_link_libraries(winlator
        log
        android
        jnigraphics
        adrenotools
        vulkan
        dl
        m
)

target_link_options(winlator PRIVATE -Wl,--gc-sections)

# Add Fake Input library for controller emulation (loaded via LD_PRELOAD)
add_library(fakeinput SHARED
        winlator/fakeinput.cpp
)

target_compile_options(fakeinput PRIVATE -Wall -Wextra -fvisibility=hidden)

target_link_libraries(fakeinput
        log
        dl
)

# Force SSBS: keeps PSTATE.SSBS set across Wine's signal returns on arm64ec layers that were not
# rebuilt with the SSBS fix (loaded via LD_PRELOAD when the container/game toggle is on).
# sigaction/signal/bsd_signal must stay default-visible, so no -fvisibility=hidden here.
add_library(ssbs SHARED
        winlator/ssbs_adapter.c
)

target_compile_options(ssbs PRIVATE -Wall -Wextra)

target_link_libraries(ssbs
        dl
)

# Vulkan shader and renderer sources for the Ludashi X11 JNI library.
set(VULKAN_RENDERER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/winlator/renderer/vulkan)

# Shaders live in their own folder and are compiled to SPIR-V headers at build time
# (glslangValidator); the renderer includes the generated <base>.h from the build directory.
set(VULKAN_SHADER_DIR ${VULKAN_RENDERER_DIR}/shaders)
set(VULKAN_SHADER_HEADERS "")

# vulkan_shader(<source in shaders/> <base name> [USES_POSTFX] [EXTRA_ARGS <flags...>])
#   -> ${CMAKE_CURRENT_BINARY_DIR}/<base>.h defining the array <base>_code.
# USES_POSTFX: the shader #includes postfx_common.glsl, so it is rebuilt when that changes.
# EXTRA_ARGS: extra glslangValidator flags, e.g. -DBL_HALF to build the mediump
#   (fp16 RelaxedPrecision) variant of the same source next to the fp32 one.
function(vulkan_shader SOURCE BASE)
    cmake_parse_arguments(ARG "USES_POSTFX" "" "EXTRA_ARGS" ${ARGN})
    set(_src ${VULKAN_SHADER_DIR}/${SOURCE})
    set(_out ${CMAKE_CURRENT_BINARY_DIR}/${BASE}.h)
    set(_deps ${_src})
    if(ARG_USES_POSTFX)
        list(APPEND _deps ${VULKAN_SHADER_DIR}/postfx_common.glsl)
    endif()
    add_custom_command(
        OUTPUT ${_out}
        COMMAND glslangValidator -V ${ARG_EXTRA_ARGS} --vn ${BASE}_code -x -o ${_out} ${_src}
        DEPENDS ${_deps}
        COMMENT "Compiling ${SOURCE} -> ${BASE}.h"
        VERBATIM
    )
    set(VULKAN_SHADER_HEADERS ${VULKAN_SHADER_HEADERS} ${_out} PARENT_SCOPE)
endfunction()

vulkan_shader(window.vert         window_vert)
vulkan_shader(window.frag         window_frag USES_POSTFX)
vulkan_shader(window_stretch.frag window_stretch_frag)
vulkan_shader(window_sgsr.frag    window_sgsr_frag    USES_POSTFX)
vulkan_shader(window_sgsr_hq.frag window_sgsr_hq_frag USES_POSTFX)
vulkan_shader(window_sgsr_plus.frag window_sgsr_plus_frag USES_POSTFX)
# Relaxed-precision variants preferred by the renderer on Qualcomm Adreno.
vulkan_shader(window_sgsr.frag window_sgsr_half_frag USES_POSTFX EXTRA_ARGS -DBL_HALF)
vulkan_shader(window_sgsr_plus.frag window_sgsr_plus_half_frag USES_POSTFX EXTRA_ARGS -DBL_HALF)
vulkan_shader(window_sgsr_hq.frag window_sgsr_hq_half_frag USES_POSTFX EXTRA_ARGS -DBL_HALF)
vulkan_shader(window_postfx.frag window_postfx_frag USES_POSTFX)

include_directories(
        ${CMAKE_CURRENT_BINARY_DIR}
        ${VULKAN_RENDERER_DIR}
)

# LSFG Native ported from Winlator-Ludashi (3c19563f7c2ed1674d1008f41f9ce7f754fc75be).
add_subdirectory(lsfg-import)
set(LUDASHI_VULKAN_SOURCES
        winlator/renderer/vulkan/VulkanRendererContext.cpp
        winlator/renderer/vulkan/VulkanRendererFilters.cpp
        winlator/renderer/vulkan/VulkanRendererLsfg.cpp
        winlator/renderer/vulkan/vk_dispatch.c
        winlator/renderer/vulkan/lsfg/lsfg_dll.cpp
        winlator/renderer/vulkan/lsfg/lsfg_jni.cpp
        winlator/renderer/vulkan/lsfg/lsfg_common.cpp
        winlator/renderer/vulkan/lsfg/lsfg_shaders.cpp
        winlator/renderer/vulkan/lsfg/lsfg_mipmaps.cpp
        winlator/renderer/vulkan/lsfg/lsfg_generate.cpp
        winlator/renderer/vulkan/lsfg/lsfg_alpha.cpp
        winlator/renderer/vulkan/lsfg/lsfg_beta.cpp
        winlator/renderer/vulkan/lsfg/lsfg_gamma.cpp
        winlator/renderer/vulkan/lsfg/lsfg_delta.cpp
        winlator/renderer/vulkan/lsfg/lsfg_chain.cpp
        winlator/renderer/vulkan/lsfg/lsfg_pacer.cpp
        winlator/renderer/vulkan/lsfg/vkr_lsfg.cpp
        winlator/renderer/perf_hint.cpp
)
list(TRANSFORM LUDASHI_VULKAN_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
add_custom_target(ludashi_vulkan_shaders DEPENDS ${VULKAN_SHADER_HEADERS})
add_subdirectory(ludashix11)
# Keep the worker and the X11 source frame reader in one shared object.
target_sources(ludashix11 PRIVATE
        winlator/thread_affinity.cpp
        winlator/thread_scanner.cpp
        winlator/process/process_runtime.cpp
        winlator/process/supervisor.cpp
        winlator/process/process_jni.cpp
        winlator/thread_placement.cpp
        winlator/thread_hints.cpp
        winlator/thread_controller_jni.cpp
        winlator/thread_worker.cpp
        winlator/input_runtime.cpp
        winlator/ipc/wine_jni.cpp
        winlator/input/input_jni.cpp
        winlator/metrics/sampler.cpp
        winlator/metrics/kgsl.cpp
        winlator/metrics/metrics_jni.cpp
)

# Optional Steam backend (Rust protocol client, libwinlitesteam.so). Packaged through a separate
# native target so the emulator core never loads Steam as a DT_NEEDED dependency when the
# feature is disabled.
add_subdirectory(winlite-steam-client)
add_dependencies(winlator winlitesteam_rust_build)
add_library(steam_optional SHARED steam_optional.c)
target_link_options(steam_optional PRIVATE "-Wl,--no-as-needed")
target_link_libraries(steam_optional winlitesteam)
add_dependencies(steam_optional winlitesteam_rust_build)

add_subdirectory(files)
add_subdirectory(midi)
