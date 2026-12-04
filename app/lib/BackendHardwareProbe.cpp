#include "BackendHardwareProbe.hpp"
#include "WindowsCudaProbe.hpp"
#ifdef __APPLE__
#include "MacMetalProbe.hpp"
#endif
#include <QLibrary>
#include <QScopeGuard>
#include <cstdint>

#ifdef _WIN32
#include <windows.h>
#define AIFS_VK_CALL WINAPI
#else
#define AIFS_VK_CALL
#endif

#if defined(_WIN32) || defined(__linux__)
namespace {
// Vulkan's stable C ABI permits driver probing without a build-time Vulkan SDK.
struct VulkanApplicationInfo {
    std::int32_t type;
    const void* next;
    const char* application_name;
    std::uint32_t application_version;
    const char* engine_name;
    std::uint32_t engine_version;
    std::uint32_t api_version;
};
struct VulkanInstanceCreateInfo {
    std::int32_t type;
    const void* next;
    std::uint32_t flags;
    const VulkanApplicationInfo* application;
    std::uint32_t layer_count;
    const char* const* layers;
    std::uint32_t extension_count;
    const char* const* extensions;
};

bool has_vulkan_device()
{
#ifdef _WIN32
    HMODULE library = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) {
        return false;
    }
    const auto close_library = qScopeGuard([&] { FreeLibrary(library); });
    const auto resolve = [library](const char* name) { return GetProcAddress(library, name); };
#else
    QLibrary library(QStringLiteral("vulkan"), 1);
    if (!library.load()) return false;
    const auto resolve = [&library](const char* name) { return library.resolve(name); };
#endif
    using CreateInstance = std::int32_t (AIFS_VK_CALL*)(const VulkanInstanceCreateInfo*, const void*, void**);
    using EnumerateDevices = std::int32_t (AIFS_VK_CALL*)(void*, std::uint32_t*, void**);
    using DestroyInstance = void (AIFS_VK_CALL*)(void*, const void*);
    const auto create = reinterpret_cast<CreateInstance>(resolve("vkCreateInstance"));
    const auto enumerate = reinterpret_cast<EnumerateDevices>(resolve("vkEnumeratePhysicalDevices"));
    const auto destroy = reinterpret_cast<DestroyInstance>(resolve("vkDestroyInstance"));
    if (!create || !enumerate || !destroy || !resolve("vkGetPhysicalDeviceFeatures2")) {
        return false;
    }
    constexpr std::uint32_t kVulkanApiVersion12 = (1u << 22) | (2u << 12);
    const VulkanApplicationInfo application{0, nullptr, "AI File Sorter", 0, nullptr, 0, kVulkanApiVersion12};
    const VulkanInstanceCreateInfo info{1, nullptr, 0, &application, 0, nullptr, 0, nullptr};
    void* instance = nullptr;
    if (create(&info, nullptr, &instance) != 0 || !instance) {
        return false;
    }
    const auto close_instance = qScopeGuard([&] { destroy(instance, nullptr); });
    std::uint32_t count = 0;
    return enumerate(instance, &count, nullptr) == 0 && count > 0;
}
} // namespace
#endif

BackendHardwareSupport detect_backend_hardware()
{
    BackendHardwareSupport support;
#if defined(__APPLE__)
    support.metal = has_usable_metal_device();
#elif defined(_WIN32)
    const auto driver = WindowsCudaProbe::probe_driver();
    support.cuda = driver.driver_initialized && driver.device_count > 0;
    support.cuda_driver_version = driver.driver_version;
    support.vulkan = has_vulkan_device();
#elif defined(__linux__)
    QLibrary driver(QStringLiteral("cuda"), 1);
    if (driver.load()) {
        const auto init = reinterpret_cast<int(*)(unsigned)>(driver.resolve("cuInit"));
        const auto count = reinterpret_cast<int(*)(int*)>(driver.resolve("cuDeviceGetCount"));
        const auto version = reinterpret_cast<int(*)(int*)>(driver.resolve("cuDriverGetVersion"));
        int devices = 0;
        support.cuda = init && count && version && init(0) == 0 && count(&devices) == 0 && devices > 0
            && version(&support.cuda_driver_version) == 0;
    }
    support.vulkan = has_vulkan_device();
#endif
    return support;
}
