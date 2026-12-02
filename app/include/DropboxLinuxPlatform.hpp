#pragma once

#ifdef __linux__

#include "OneDrivePlatform.hpp"

namespace one_drive {

/**
 * @brief Detects Dropbox roots registered in the Linux desktop client's info.json.
 * @param path Selected path, resolved through symlinks before matching.
 * @param configuration Explicit info.json path, or empty for ~/.dropbox/info.json.
 * @return Authoritative match for a configured root or its descendants.
 */
SyncRootDetection detect_linux_dropbox_root(const std::filesystem::path &path,
                                           const std::filesystem::path &configuration = {});

/**
 * @brief Inspects local Linux metadata without following a leaf symlink or opening contents.
 * @param path Entry to inspect, including an unoccupied move destination.
 * @return Device/inode identity and nanosecond revision, with unsafe entries blocked.
 * @note Directory revisions ignore ctime-only sync attribute updates and retain entry modification times.
 */
PathInspection inspect_linux_sync_path(const std::filesystem::path &path);

/**
 * @brief Hashes a local regular file while checking that its metadata remains stable.
 * @param path File to hash without following a leaf symlink.
 * @param expected_identity Native move identity, or empty when checking undo contents.
 * @param expected_revision Native move revision, or empty when checking undo contents.
 * @return Content revision, or empty when the file changes or cannot be read safely.
 */
QString linux_content_revision(const std::filesystem::path &path,
                               const QString &expected_identity,
                               const QString &expected_revision);

/**
 * @brief Compares file contents before removing a cross-filesystem move's source.
 * @param source Original regular file, hashed last to minimize the cleanup race.
 * @param copy Published regular file containing the completed copy.
 * @return True only if both files have matching, stable content snapshots.
 * @note Transfer verification reads complete files without the undo hash time budget.
 */
bool linux_file_contents_match(const std::filesystem::path &source, const std::filesystem::path &copy);

} // namespace one_drive

#endif
