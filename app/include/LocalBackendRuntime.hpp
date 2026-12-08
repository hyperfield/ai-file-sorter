#pragma once
#include <filesystem>

/** @brief Platform-neutral availability checks for optional local inference. */
namespace LocalBackendRuntime {
/** @brief Returns whether the current process can run local inference. */
bool available();
/** @brief Checks installed CPU fallback against the bundled manifest.
 * @param application_directory Directory containing the bundled manifest.
 */
bool installed(const std::filesystem::path& application_directory);
/** @brief Rejects local inference before optional runtime calls when setup is missing. */
void require_available();
}
