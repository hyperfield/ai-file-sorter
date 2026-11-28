#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>

/** @brief Loads the selected Windows runtime after backend validation. */
namespace WindowsGgmlRuntime {

/** @brief Returns whether local inference is ready in this process. */
bool available();

/** @brief Returns whether a compatible CPU fallback is installed for the next app start. */
bool installed(const std::filesystem::path& application_directory);

/**
 * @brief Checks core DLL identities against the Light build's optional manifest.
 * @param directory Runtime directory to check.
 * @param manifest_path Manifest shipped beside the application executable.
 * @return True for matching core libraries or layouts without a Light manifest.
 */
bool matches_manifest(const std::filesystem::path& directory,
                      const std::filesystem::path& manifest_path);

/**
 * @brief Rejects local inference before any delayed DLL call in a Light build.
 * @throws std::runtime_error When local backends have not been installed and loaded.
 */
inline void require_available()
{
#ifdef AI_FILE_SORTER_LIGHT
    if (!available()) {
        throw std::runtime_error("Local backends are not installed. Close the app, run "
                                 "Install-LocalBackends.ps1 with a matching backend pack, then restart the app.");
    }
#endif
}

/** @brief Identifies a runtime DLL that Windows could not load. */
struct LoadError {
    std::filesystem::path library_path;
    std::uint32_t code;
};

/**
 * @brief Holds a shared installation lock for the process lifetime in Light builds.
 * @param directory Application directory containing the shipped installer lock file.
 * @return The lock file and Win32 error if a backend installer has exclusive access.
 */
std::optional<LoadError> lock_installation(const std::filesystem::path& directory);

/**
 * @brief Releases this process's installation lock while local DLLs are still unloaded.
 * @return True when GUI backend installation can safely acquire exclusive access.
 */
bool unlock_for_installation();

/**
 * @brief Preloads the app's delayed GGML/llama imports from one runtime directory.
 *
 * Uses an absolute path and searches the runtime directory before other DLL
 * locations. Successful modules stay loaded for the process lifetime, as normal
 * executable imports would. Call after validating/preloading the Vulkan loader
 * and applying any CPU fallback, before calling a GGML or llama function.
 *
 * @param directory Selected runtime directory, including its dependencies.
 * @return The first failed DLL and Win32 error, or std::nullopt on success.
 */
std::optional<LoadError> preload(const std::filesystem::path& directory);

} // namespace WindowsGgmlRuntime
