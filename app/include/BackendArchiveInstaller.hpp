#pragma once

#include <QString>
#include <atomic>
#include <filesystem>

/** @brief Prepares a verified backend ZIP for deferred publication without external tools. */
namespace BackendArchiveInstaller {
/** @brief Streams exact manifest entries into an empty maintenance staging directory.
 * @param archive Release-matched backend ZIP.
 * @param manifest Bundled release manifest, including signed-file hashes.
 * @param staging Empty directory reserved by BackendMaintenance.
 * @param backend CPU or a platform-supported GPU pack, including CPU fallback.
 * @param cancelled Cancellation flag checked between streamed blocks.
 * @throws std::runtime_error When metadata, archive contents, or checksums are invalid.
 */
void prepare(const std::filesystem::path& archive, const std::filesystem::path& manifest,
             const std::filesystem::path& staging, const QString& backend,
             const std::atomic<bool>& cancelled);
}
