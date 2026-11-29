#include "LinuxGgmlRuntime.hpp"
#if defined(__linux__) && defined(AI_FILE_SORTER_LIGHT)
#include "BackendInstallPaths.hpp"
#include "BackendPackCatalog.hpp"
#include "BackendHardwarePolicy.hpp"
#include "Logger.hpp"
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <array>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
std::vector<void*> libraries;
bool loaded = false;
int installation_lock = -1;

bool load_runtime(const std::filesystem::path& directory, const std::filesystem::path& manifest)
{
    if (!BackendPackCatalog::matches_runtime(directory, manifest)) return false;
    constexpr std::array names = {"libggml-base.so.0", "libggml-cpu.so", "libggml.so.0", "libllama.so.0", "libmtmd.so.0", "libaifs-chat.so"};
    std::vector<void*> opened;
    for (const auto* name : names) {
        void* library = dlopen((directory / name).c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!library) {
            if (auto logger = Logger::get_logger("core_logger")) logger->warn("Cannot load optional Linux backend '{}': {}", (directory / name).string(), dlerror());
            for (auto handle = opened.rbegin(); handle != opened.rend(); ++handle) dlclose(*handle);
            return false;
        }
        opened.push_back(library);
    }
    libraries = std::move(opened);
    setenv("AI_FILE_SORTER_GGML_DIR", directory.c_str(), 1);
    loaded = true;
    if (auto logger = Logger::get_logger("core_logger")) logger->info("Loaded Linux local runtime from '{}'", directory.string());
    return true;
}

bool load_supported_gpu(const std::filesystem::path& application, const std::filesystem::path& root,
                        const std::string& requested)
{
    if (requested == "cpu" || (!std::filesystem::exists(root / "wcuda") && !std::filesystem::exists(root / "wvulkan"))) return false;
    const BackendPackCatalog catalog(application);
    const auto supported = BackendHardwarePolicy::supported(catalog, detect_backend_hardware());
    for (const auto& backend : supported) {
        if (backend == "cpu") continue;
        if (!requested.empty() && backend.toStdString() != requested) continue;
        const auto runtime = backend == "cuda" ? "wcuda" : "wvulkan";
        if (load_runtime(root / runtime, application / "BackendPacks.json")) return true;
    }
    return false;
}
}

void LinuxGgmlRuntime::initialize(const std::filesystem::path& directory)
{
    if (loaded) return;
    lock_installation(BackendInstallPaths::root(directory));
    const auto root = BackendInstallPaths::root(directory) / "lib/ggml";
    const auto manifest = directory / "BackendPacks.json";
    const char* requested = std::getenv("AI_FILE_SORTER_GPU_BACKEND");
    const std::string backend = requested ? requested : "";
    if (load_supported_gpu(directory, root, backend)) return;
    if (load_runtime(root / "wocuda", manifest)) {
        setenv("AI_FILE_SORTER_GPU_BACKEND", "cpu", 1);
        setenv("GGML_DISABLE_CUDA", "1", 1);
        setenv("LLAMA_ARG_DEVICE", "cpu", 1);
    }
}

bool LinuxGgmlRuntime::available() { return loaded; }

void LinuxGgmlRuntime::lock_installation(const std::filesystem::path& directory)
{
    if (installation_lock >= 0) return;
    std::filesystem::create_directories(directory);
    const int descriptor = open((directory / "backend-install.lock").c_str(), O_CREAT | O_RDONLY | O_CLOEXEC, 0600);
    if (descriptor < 0) throw std::runtime_error("Cannot open the local backend installation lock.");
    if (flock(descriptor, LOCK_SH | LOCK_NB) != 0) {
        close(descriptor);
        throw std::runtime_error("Local backend setup is in progress. Restart the app after installation completes.");
    }
    installation_lock = descriptor;
}

bool LinuxGgmlRuntime::unlock_for_installation()
{
    if (loaded) return false;
    if (installation_lock >= 0) {
        close(installation_lock);
        installation_lock = -1;
    }
    return true;
}

void* LinuxGgmlRuntime::symbol(const char* name)
{
    for (auto library : libraries) {
        if (void* address = dlsym(library, name)) return address;
    }
    throw std::runtime_error(std::string("Local backend API unavailable: ") + name + ". Install a matching backend pack and restart AI File Sorter.");
}
#endif
