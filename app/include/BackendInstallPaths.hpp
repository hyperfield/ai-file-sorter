#pragma once
#include <filesystem>

/** @brief Resolves writable, build-specific storage for optional local runtimes. */
namespace BackendInstallPaths {
/** @brief Returns the application or per-user backend installation root.
 * @param application_directory Directory containing the bundled backend manifest.
 */
std::filesystem::path root(const std::filesystem::path& application_directory);
}
