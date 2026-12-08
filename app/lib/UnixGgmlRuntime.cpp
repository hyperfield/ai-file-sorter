#include "UnixGgmlRuntime.hpp"
#if (defined(__linux__) || defined(__APPLE__)) && defined(AI_FILE_SORTER_LIGHT)
#include "BackendInstallPaths.hpp"
#include "BackendPackCatalog.hpp"
#include "BackendHardwarePolicy.hpp"
#include "BackendMaintenance.hpp"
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
#ifdef __APPLE__
constexpr const char* kPlatformName = "macOS";
constexpr std::array kRuntimeLibraries = {"libggml-base.dylib", "libggml-cpu.dylib", "libggml.dylib", "libllama.dylib", "libmtmd.dylib", "libaifs-chat.dylib"};
#else
constexpr const char* kPlatformName = "Linux";
constexpr std::array kRuntimeLibraries = {"libggml-base.so.0", "libggml-cpu.so", "libggml.so.0", "libllama.so.0", "libmtmd.so.0", "libaifs-chat.so"};
#endif
std::vector<void*> libraries;
bool loaded = false;
int installation_lock = -1;

bool load_runtime(const std::filesystem::path& directory, const std::filesystem::path& manifest)
{
    if (!BackendPackCatalog::matches_runtime(directory, manifest)) return false;
    std::vector<void*> opened;
    for (const auto* name : kRuntimeLibraries) {
        void* library = dlopen((directory / name).c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!library) {
            if (auto logger = Logger::get_logger("core_logger")) logger->warn("Cannot load optional {} backend '{}': {}", kPlatformName, (directory / name).string(), dlerror());
            for (auto handle = opened.rbegin(); handle != opened.rend(); ++handle) dlclose(*handle);
            return false;
        }
        opened.push_back(library);
    }
    libraries = std::move(opened);
    setenv("AI_FILE_SORTER_GGML_DIR", directory.c_str(), 1);
#ifdef __APPLE__
    setenv("GGML_METAL_PATH_RESOURCES", directory.c_str(), 1);
#endif
    loaded = true;
    if (auto logger = Logger::get_logger("core_logger")) logger->info("Loaded {} local runtime from '{}'", kPlatformName, directory.string());
    return true;
}

bool load_supported_gpu(const std::filesystem::path& application, const std::filesystem::path& root,
                        const std::string& requested)
{
    if (requested == "cpu") return false;
    if (!std::filesystem::exists(root / "wcuda") && !std::filesystem::exists(root / "wvulkan") && !std::filesystem::exists(root / "wmetal")) return false;
    const BackendPackCatalog catalog(application);
    const auto supported = BackendHardwarePolicy::supported(catalog, detect_backend_hardware());
    for (const auto& backend : supported) {
        if (backend == "cpu") continue;
        if (!requested.empty() && backend.toStdString() != requested) continue;
        const auto runtime = backend == "metal" ? "wmetal" : (backend == "cuda" ? "wcuda" : "wvulkan");
        if (load_runtime(root / runtime, BackendInstallPaths::manifest_path(application))) {
            setenv("AI_FILE_SORTER_GPU_BACKEND", backend.toStdString().c_str(), 1);
            return true;
        }
    }
    return false;
}
}

void UnixGgmlRuntime::initialize(const std::filesystem::path& directory)
{
    if (loaded) return;
    const auto manifest = BackendInstallPaths::manifest_path(directory);
    if (!std::filesystem::is_regular_file(manifest))
        throw std::runtime_error("Cannot read the bundled BackendPacks.json manifest. Reinstall the matching Light application.");
    lock_installation(BackendInstallPaths::root(directory));
    const auto root = BackendInstallPaths::root(directory) / "lib/ggml";
    const char* requested = std::getenv("AI_FILE_SORTER_GPU_BACKEND");
    const std::string backend = requested ? requested : "";
    if (BackendPackCatalog::matches_runtime(root / "wocuda", manifest) && load_supported_gpu(directory, root, backend)) return;
    if (load_runtime(root / "wocuda", manifest)) {
        setenv("AI_FILE_SORTER_GPU_BACKEND", "cpu", 1);
        setenv("GGML_DISABLE_CUDA", "1", 1);
        setenv("LLAMA_ARG_DEVICE", "cpu", 1);
    }
}

bool UnixGgmlRuntime::available() { return loaded; }

void UnixGgmlRuntime::lock_installation(const std::filesystem::path& directory)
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

bool UnixGgmlRuntime::unlock_for_installation()
{
    if (loaded) return false;
    if (installation_lock >= 0) {
        close(installation_lock);
        installation_lock = -1;
    }
    return true;
}

void* UnixGgmlRuntime::symbol(const char* name)
{
    for (auto library : libraries) {
        if (void* address = dlsym(library, name)) return address;
    }
    throw std::runtime_error(std::string("Local backend API unavailable: ") + name + ". Install a matching backend pack and restart AI File Sorter.");
}
#endif
