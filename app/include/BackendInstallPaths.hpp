#pragma once
#include <filesystem>

/** @brief Resolves writable, build-specific storage for optional local runtimes. */
namespace BackendInstallPaths {
/** @brief Locates the release manifest beside loose executables or in macOS bundle Resources.
 * @param application_directory Executable directory, including Contents/MacOS for bundles.
 * @return Manifest path; the caller validates its existence and contents.
 */
std::filesystem::path manifest_path(const std::filesystem::path& application_directory);
/** @brief Returns the application or per-user backend installation root.
 * @param application_directory Executable directory for the release.
 */
std::filesystem::path root(const std::filesystem::path& application_directory);
}
