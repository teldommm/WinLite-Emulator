#include <vulkan/vulkan.h>
#include "../adrenotools/include/adrenotools/driver.h"
#include <jni.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {
struct Close {
    void operator()(void* handle) const noexcept { dlclose(handle); }
};
using Library = std::unique_ptr<void, Close>;

Library preload(std::initializer_list<const char*> names) {
    for (auto name : names)
        if (auto h = dlopen(name, RTLD_GLOBAL | RTLD_NOW)) return Library(h);
    return {};
}

Library openLoader(JNIEnv* env, jbyteArray config) {
    constexpr int flags = RTLD_LOCAL | RTLD_NOW;
    if (!config) return Library(dlopen("libvulkan.so", flags));
    // UTF-8 fields: hook directory, driver directory, validated library name.
    auto length = env->GetArrayLength(config);
    if (length <= 0) return {};
    std::string paths(length, '\0');
    env->GetByteArrayRegion(config, 0, length, reinterpret_cast<jbyte*>(paths.data()));
    if (env->ExceptionCheck()) return {};
    auto first = paths.find('\0');
    if (!first || first == paths.npos) return {};
    auto second = paths.find('\0', first + 1);
    if (second == paths.npos || second == first + 1 || second + 1 == paths.size() ||
        paths.find('\0', second + 1) != paths.npos) return {};
    // Vendor ICD dependencies must stay loaded across isolated driver namespaces.
    static const auto jpeg = preload({"/system/lib64/libjpeg.so", "/system_ext/lib64/libjpeg.so", "libjpeg.so"});
    static const auto crypto = preload({"libcrypto.so"});
    auto directory = paths.c_str() + first + 1;
    std::string temp = std::string(directory) + "temp";
    // HookImplParams copies all paths into owning strings during this call.
    return Library(adrenotools_open_libvulkan(flags, ADRENOTOOLS_DRIVER_CUSTOM, temp.c_str(),
            paths.c_str(), directory, paths.c_str() + second + 1, nullptr, nullptr));
}

template<class T>
T resolve(void* loader, const char* name) {
    return reinterpret_cast<T>(dlsym(loader, name));
}

bool appendExtensions(std::string& result, VkPhysicalDevice gpu,
                      PFN_vkEnumerateDeviceExtensionProperties enumerate) {
    if (!enumerate) return false;
    std::vector<VkExtensionProperties> entries;
    for (int attempt = 0; attempt < 4; ++attempt) {
        uint32_t count = 0;
        if (enumerate(gpu, nullptr, &count, nullptr) != VK_SUCCESS || count > 65536) return false;
        if (!count) return true;
        entries.resize(count);
        auto status = enumerate(gpu, nullptr, &count, entries.data());
        if (status == VK_INCOMPLETE) continue;
        if (status != VK_SUCCESS || count > entries.size()) return false;
        size_t bytes = result.size();
        for (uint32_t i = 0; i < count; ++i) {
            auto& name = entries[i].extensionName;
            size_t length = strnlen(name, sizeof(name));
            if (!length || length == sizeof(name)) return false;
            bytes += length + 1;
        }
        result.reserve(bytes);
        for (uint32_t i = 0; i < count; ++i) {
            result.push_back('\0');
            result.append(entries[i].extensionName);
        }
        return true;
    }
    return false;
}

std::string query(void* loader, bool negotiate) {
    auto proc = resolve<PFN_vkGetInstanceProcAddr>(loader, "vkGetInstanceProcAddr");
    auto create = resolve<PFN_vkCreateInstance>(loader, "vkCreateInstance");
    auto destroy = resolve<PFN_vkDestroyInstance>(loader, "vkDestroyInstance");
    if (!proc || !create || !destroy) return {};
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = app.pEngineName = "Winlator";
    app.applicationVersion = app.engineVersion = app.apiVersion = VK_API_VERSION_1_0;
    if (negotiate) {
        auto version = resolve<PFN_vkEnumerateInstanceVersion>(loader, "vkEnumerateInstanceVersion");
        uint32_t api{};
        if (version && version(&api) == VK_SUCCESS && api >= VK_API_VERSION_1_0) app.apiVersion = api;
    }
    VkInstanceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &app;
    VkInstance instance{};
    if (create(&info, nullptr, &instance) != VK_SUCCESS || !instance) return {};
    auto release = [destroy](VkInstance value) { destroy(value, nullptr); };
    std::unique_ptr<VkInstance_T, decltype(release)> owned(instance, release);
    auto devices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(proc(instance, "vkEnumeratePhysicalDevices"));
    auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(proc(instance, "vkGetPhysicalDeviceProperties"));
    if (!devices || !properties) return {};
    // The renderer uses the first device. A one-element buffer suffices even on multi-GPU systems.
    uint32_t count = 1;
    VkPhysicalDevice gpu{};
    auto status = devices(instance, &count, &gpu);
    if ((status != VK_SUCCESS && status != VK_INCOMPLETE) || count != 1 || !gpu) return {};
    VkPhysicalDeviceProperties p{};
    properties(gpu, &p);
    auto length = strnlen(p.deviceName, sizeof(p.deviceName));
    if (!length || length == sizeof(p.deviceName)) return {};
    char header[64];
    std::snprintf(header, sizeof(header), "1%u.%u.%u", VK_API_VERSION_MAJOR(p.apiVersion),
                  VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion));
    std::string result(header);
    result.push_back('\0');
    result += std::to_string(p.vendorID);
    result.push_back('\0');
    result.append(p.deviceName, length);
    auto extensions = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
            proc(instance, "vkEnumerateDeviceExtensionProperties"));
    if (!appendExtensions(result, gpu, extensions)) result[0] = '0';
    return result;
}
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_com_winlator_cmod_core_GPUInformation_probe(
        JNIEnv* env, jclass, jbyteArray config, jboolean negotiate) {
    try {
        auto loader = openLoader(env, config);
        if (!loader) return nullptr;
        auto data = query(loader.get(), negotiate);
        if (data.empty()) return nullptr;
        auto size = static_cast<jsize>(data.size());
        auto bytes = env->NewByteArray(size);
        if (bytes) env->SetByteArrayRegion(bytes, 0, size, reinterpret_cast<const jbyte*>(data.data()));
        return bytes;
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}
