#pragma once
#include <filesystem>

/** @brief Loads an optional Unix runtime without linking local inference libraries at startup. */
namespace UnixGgmlRuntime {
/** @brief Loads a verified GPU runtime or its CPU fallback, if installed.
 * @param application_directory Executable directory used to resolve the release manifest.
 */
void initialize(const std::filesystem::path& application_directory);
/** @brief Reports whether a local runtime was loaded at process startup. */
bool available();
/** @brief Acquires the shared installation lock for this process.
 * @param directory Runtime installation root.
 */
void lock_installation(const std::filesystem::path& directory);
/** @brief Releases the installation lock only while local libraries are unloaded. */
bool unlock_for_installation();
/** @brief Resolves an API from the loaded runtime or reports missing backend setup.
 * @param name Exported C API name.
 */
void* symbol(const char* name);
/** @brief Resolves an API using its original header declaration for type checking.
 * @tparam Function Original function pointer type.
 * @param name Exported C API name.
 */
template<class Function> Function function(const char* name)
{
    return reinterpret_cast<Function>(symbol(name));
}
}
