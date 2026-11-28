#include "LocalBackendRuntime.hpp"
#include "BackendInstallPaths.hpp"
#include "BackendPackCatalog.hpp"
#include "LinuxGgmlRuntime.hpp"
#include "WindowsGgmlRuntime.hpp"
#include <stdexcept>

bool LocalBackendRuntime::available()
{
#if defined(AI_FILE_SORTER_LIGHT) && defined(__linux__)
    return LinuxGgmlRuntime::available();
#elif defined(AI_FILE_SORTER_LIGHT) && defined(_WIN32)
    return WindowsGgmlRuntime::available();
#else
    return true;
#endif
}

bool LocalBackendRuntime::installed(const std::filesystem::path& directory)
{
#if defined(AI_FILE_SORTER_LIGHT) && defined(__linux__)
    return BackendPackCatalog::matches_runtime(BackendInstallPaths::root(directory) / "lib/ggml/wocuda", directory / "BackendPacks.json");
#elif defined(AI_FILE_SORTER_LIGHT) && defined(_WIN32)
    return WindowsGgmlRuntime::installed(directory);
#else
    (void)directory;
    return true;
#endif
}

void LocalBackendRuntime::require_available()
{
    if (!available()) {
        throw std::runtime_error("Local backends are not installed. Open local backend setup in the LLM selection dialog, install a matching backend pack, then restart the app. CLI setup is available through Install-LocalBackends.ps1 on Windows or install_local_backends.py on Linux.");
    }
}
