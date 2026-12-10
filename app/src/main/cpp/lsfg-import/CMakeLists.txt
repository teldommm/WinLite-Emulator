cmake_minimum_required(VERSION 3.22.1)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(LsfgImport LANGUAGES C CXX)
endif()

# Vendored build inputs:
# https://github.com/Username404-59/dxbc/tree/8e25f2614b0f089e0a0d952fcbfe73f7f25f4a3d
# https://github.com/KhronosGroup/SPIRV-Headers/tree/aa6cef192b8e693916eb713e7a9ccadf06062ceb
set(dxbc_dir "${CMAKE_CURRENT_SOURCE_DIR}/dxbc")
set(spirv_headers_dir "${CMAKE_CURRENT_SOURCE_DIR}/spirv-headers")
file(GLOB compiler_sources CONFIGURE_DEPENDS
    "${dxbc_dir}/src/dxbc/*.cpp"
    "${dxbc_dir}/src/spirv/*.cpp"
    "${dxbc_dir}/src/util/*.cpp")
set(lsfg_dir ${CMAKE_CURRENT_SOURCE_DIR}/../winlator/renderer/vulkan/lsfg)
add_library(lsfg_dxbc SHARED ${compiler_sources} ${lsfg_dir}/lsfg_dxbc.cpp)
target_compile_features(lsfg_dxbc PRIVATE cxx_std_20)
target_compile_options(lsfg_dxbc PRIVATE -fvisibility=hidden)
target_include_directories(lsfg_dxbc PRIVATE
    ${dxbc_dir}/include/dxbc
    ${dxbc_dir}/include/dxvk
    ${dxbc_dir}/include/spirv
    ${dxbc_dir}/include/util
    ${spirv_headers_dir}/include)
if(NOT ANDROID)
    find_path(lsfg_vulkan_include vulkan/vulkan.h HINTS "$ENV{VULKAN_HEADERS}" REQUIRED)
    target_include_directories(lsfg_dxbc PRIVATE ${lsfg_vulkan_include})
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/android)
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/android/log.h
        "#define ANDROID_LOG_INFO 4\n#define ANDROID_LOG_WARN 5\n#define ANDROID_LOG_ERROR 6\nstatic inline int __android_log_print(int p, const char* t, const char* f, ...) { return 0; }\n")
    add_library(lsfg_import_test SHARED ${lsfg_dir}/lsfg_dll.c)
    target_compile_definitions(lsfg_import_test PRIVATE LSFG_DXBC_TRANSLATION=1)
    target_include_directories(lsfg_import_test PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
    target_link_libraries(lsfg_import_test PRIVATE lsfg_dxbc)
endif()
