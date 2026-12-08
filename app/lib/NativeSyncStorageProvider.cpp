#include "NativeSyncStorageProvider.hpp"

#include "Logger.hpp"
#include "LocalFileTransfer.hpp"
#include "ProtectedProjectDetector.hpp"

#ifdef __linux__
#include "DropboxLinuxPlatform.hpp"
#endif

#ifdef __APPLE__
#include "MacDatalessFiles.hpp"
#include "OneDriveMacMutations.hpp"
#endif

#include <QFileInfo>

#include <filesystem>
#include <chrono>
#include <thread>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace {

namespace fs = std::filesystem;
using one_drive::PathInspection;
using one_drive::PlatformFileInfo;
using one_drive::PlatformProbe;
using one_drive::SyncProvider;
using one_drive::inspect_sync_path;
using one_drive::path_from_qstring;
using one_drive::path_to_qstring;

constexpr std::string_view kOneDrivePrefix = "onedrive:";
constexpr int kInstalledProviderConfidenceBonus = 20;

const char* provider_id(SyncProvider provider)
{
    return provider == SyncProvider::Dropbox ? NativeSyncStorageProvider::dropbox_provider_id() : "onedrive";
}

std::string_view token_prefix(SyncProvider provider)
{
    return provider == SyncProvider::Dropbox ? "dropbox:" : kOneDrivePrefix;
}

std::string qualified_native_token(const QString& value, SyncProvider provider)
{
    auto token = value.toStdString();
    // Preserve the existing OneDrive record format used by the platform primitives.
    if (provider == SyncProvider::Dropbox && token.starts_with(kOneDrivePrefix)) {
        token.replace(0, kOneDrivePrefix.size(), token_prefix(provider));
    }
    return token;
}

fs::path native_path(const std::string& path)
{
    if (path.find('\0') != std::string::npos) {
        return {};
    }
    return path_from_qstring(QString::fromStdString(path));
}

bool is_protected_project(const ProtectedProjectDetector& detector, const fs::path& path)
{
    const auto project = detector.detect(path);
    if (!project || !ProtectedProjectDetector::should_skip(*project)) {
        return false;
    }
    if (const auto logger = Logger::get_logger("core_logger")) {
        logger->info("Skipping protected {} at '{}': {}", project->name,
                     path_to_qstring(project->root).toStdString(), project->reason);
    }
    return true;
}

bool append_scan_entry(std::vector<FileEntry>& entries, const fs::path& path,
                       FileScanOptions options, const ProtectedProjectDetector& detector, SyncProvider provider)
{
    if (provider == SyncProvider::Dropbox && one_drive::is_dropbox_metadata_name(path_to_qstring(path.filename()))) {
        return false;
    }
    const auto info = one_drive::scan_entry_info(path);
    if (info.hidden && !has_flag(options, FileScanOptions::HiddenFiles)) {
        return false;
    }
    if (info.directory && is_protected_project(detector, path)) {
        return false;
    }
    const bool include = info.directory ? has_flag(options, FileScanOptions::Directories)
        : info.regular_file && has_flag(options, FileScanOptions::Files);
    if (include) {
        const auto text = path_to_qstring(path);
#ifdef __APPLE__
        if (path_from_qstring(text) != path) {
            throw fs::filesystem_error("Cannot encode filename as UTF-8", path,
                                       std::make_error_code(std::errc::illegal_byte_sequence));
        }
#endif
        entries.push_back({
            .full_path = text.toStdString(),
            .file_name = path_to_qstring(path.filename()).toStdString(),
            .type = info.directory ? FileType::Directory : FileType::File
        });
    }
    return info.directory;
}

#ifdef __APPLE__
void scan_macos_directory(std::vector<FileEntry>& entries, std::vector<fs::path>& pending,
                          const fs::path& directory, FileScanOptions options,
                          const ProtectedProjectDetector& detector, SyncProvider provider)
{
    const bool recursive = has_flag(options, FileScanOptions::Recursive);
    std::error_code ec;
    fs::directory_iterator it(directory, ec), end;
    while (!ec && it != end) {
        if (append_scan_entry(entries, it->path(), options, detector, provider) && recursive) {
            pending.push_back(it->path());
        }
        it.increment(ec);
    }
    if (mac_dataless::materialization_blocked(ec)) {
        if (const auto logger = Logger::get_logger("core_logger")) {
            logger->warn("Skipping online-only directory '{}'", path_to_qstring(directory).toStdString());
        }
    } else if (ec) {
        throw fs::filesystem_error("Read synced directory", directory, ec);
    }
}
#endif

std::string revision_token(const PlatformFileInfo& platform, SyncProvider provider)
{
    if (platform.revision_suffix.isEmpty()) {
        return {};
    }
    return std::string(token_prefix(provider)) + platform.revision_suffix.toStdString();
}

StoragePathStatus make_status(const PathInspection& inspection, SyncProvider provider)
{
    const auto& state = inspection.state;
    return {
        .exists = inspection.exists,
        .hydration_required = state.hydration_required,
        .sync_locked = state.sync_locked,
        .conflict_copy = state.conflict_copy,
        .should_retry = state.should_retry,
        .retry_after_ms = state.retry_after_ms,
        .stable_identity = qualified_native_token(state.stable_identity, provider),
        .revision_token = inspection.exists ? revision_token(state, provider) : std::string{},
        .message = state.message.toStdString()
    };
}

StorageMovePreflight preflight(const fs::path& source, const fs::path& destination,
                               const PlatformProbe& platform, SyncProvider provider)
{
    const auto source_info = inspect_sync_path(source, platform, provider);
    const auto destination_info = inspect_sync_path(destination, platform, provider);
    const auto* state = &source_info.state;
    std::string message;
    if (source_info.state.move_blocked) {
        message = source_info.state.message.toStdString();
    } else if (!source_info.exists) {
        message = "Source path is missing.";
    } else if (destination_info.exists) {
        message = "Destination path already exists.";
    } else if (destination_info.state.move_blocked) {
        state = &destination_info.state;
        message = state->message.toStdString();
    } else if (source_info.state.sync_locked) {
        message = state->message.toStdString();
    }

    const bool allowed = source_info.exists && !destination_info.exists && !source_info.state.sync_locked &&
                         !source_info.state.move_blocked && !destination_info.state.move_blocked;
    return {
        .allowed = allowed,
        .skipped = !allowed,
        .hydration_required = state->hydration_required,
        .sync_locked = state->sync_locked,
        .destination_conflict = destination_info.exists,
        .should_retry = state->should_retry,
        .retry_after_ms = state->retry_after_ms,
        .source_status = make_status(source_info, provider),
        .destination_status = make_status(destination_info, provider),
        .message = std::move(message)
    };
}

StorageEntryMetadata moved_metadata(const fs::path& path, const PathInspection& inspection,
                                   bool capture_content, SyncProvider provider)
{
    const auto& state = inspection.state;
    auto revision = revision_token(state, provider);
#ifdef _WIN32
    const bool can_capture = state.stable_identity.startsWith(QStringLiteral("onedrive:fileid:")) &&
        state.revision_suffix.startsWith(QStringLiteral("write-v1:")) && QFileInfo(path_to_qstring(path)).isFile();
#else
    const bool can_capture = state.can_capture_content_revision;
#endif
    if (capture_content && can_capture && !state.hydration_required) {
        const auto snapshot = one_drive::local_content_revision(path, state.stable_identity, state.revision_suffix);
        if (!snapshot.isEmpty()) {
            revision = qualified_native_token(snapshot, provider);
        }
    }
    return {
        .size_bytes = static_cast<std::uintmax_t>(inspection.size_bytes),
        .mtime = static_cast<std::time_t>(inspection.mtime),
        .stable_identity = qualified_native_token(state.stable_identity, provider),
        .revision_token = std::move(revision)
    };
}

#if defined(_WIN32) || defined(__linux__)
struct CopiedSyncEntry {
    fs::path path;
    PathInspection inspection;
    bool directory;
    fs::path copied_path;
};

bool copied_source_changed(const CopiedSyncEntry& entry, const PathInspection& current)
{
    const auto& original = entry.inspection;
    if (current.state.stable_identity != original.state.stable_identity) return true;
    if (entry.directory) return false;
    if (current.size_bytes != original.size_bytes ||
        current.state.revision_suffix != original.state.revision_suffix) return true;
#ifdef __linux__
    // Linux timestamps can repeat for a same-size edit within one clock tick.
    return !one_drive::linux_file_contents_match(entry.path, entry.copied_path);
#else
    return false;
#endif
}

void remove_copied_sync_entries(const std::vector<CopiedSyncEntry>& entries,
                                const PlatformProbe& platform, bool& source_changed,
                                std::error_code& error)
{
    for (auto entry = entries.rbegin(); entry != entries.rend(); ++entry) {
        const auto current = inspect_sync_path(entry->path, platform, SyncProvider::Dropbox);
        if (current.state.move_blocked) {
            error = std::make_error_code(std::errc::operation_not_permitted);
            return;
        }
        if (!current.exists) {
            continue;
        }
        if (current.state.sync_locked) {
            error = std::make_error_code(std::errc::device_or_resource_busy);
            return;
        }
        if (copied_source_changed(*entry, current)) {
            source_changed = true;
            error = std::make_error_code(std::errc::operation_canceled);
            return;
        }
        // Remove only entries that were copied. New arrivals keep their directory nonempty.
        fs::remove(entry->path, error);
        if (error) {
            return;
        }
    }
    error.clear();
}

template <typename Operation>
void retry_sync_operation(const Operation& operation, std::error_code& error)
{
    constexpr int kTransferAttempts = 3;
    for (int attempt = 0; attempt < kTransferAttempts; ++attempt) {
        operation(error);
        if (!one_drive::is_retryable_move_error(error) || attempt + 1 == kTransferAttempts) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(one_drive::kLockRetryAfterMs));
    }
}

StorageMutationResult move_local_dropbox_path(const fs::path& source, const fs::path& destination,
                                             const PlatformProbe& platform)
{
    StorageMutationResult blocked;
    std::vector<CopiedSyncEntry> copied_entries;
    bool source_changed = false;
    std::error_code rename_error;
    std::error_code copy_error;
    LocalFileTransfer::Operations operations;
#ifdef _WIN32
    operations.rename = [&](const fs::path& from, const fs::path& to, std::error_code& error) {
        error = one_drive::rename_windows_dropbox_path(from, to);
        rename_error = error;
    };
#endif
    operations.validate_copy = [&](const fs::path& entry, std::error_code& error) {
        const auto inspection = inspect_sync_path(entry, platform, SyncProvider::Dropbox);
        if (!inspection.exists) {
            error = std::make_error_code(std::errc::no_such_file_or_directory);
            return;
        }
        if (inspection.state.move_blocked || inspection.state.sync_locked) {
            blocked = {.skipped = true, .message = inspection.state.message.toStdString()};
            error = std::make_error_code(std::errc::operation_not_permitted);
            return;
        }
        try {
            const auto info = one_drive::scan_entry_info(entry);
            if (!info.regular_file && !info.directory) {
                error = std::make_error_code(std::errc::operation_not_supported);
                return;
            }
            copied_entries.push_back({entry, inspection, info.directory,
                entry == source ? destination : destination / entry.lexically_relative(source)});
        } catch (const fs::filesystem_error& failure) {
            error = failure.code();
        }
    };
#ifdef _WIN32
    operations.copy_file = [&](const fs::path& from, const fs::path& to, std::error_code& error) {
        one_drive::copy_windows_local_file(from, to, error);
        copy_error = error;
    };
#endif
    operations.remove = [&](const fs::path&, std::error_code& error) {
        retry_sync_operation([&](std::error_code& failure) {
            remove_copied_sync_entries(copied_entries, platform, source_changed, failure);
        }, error);
    };
#ifdef _WIN32
    operations.publish = [](const fs::path& from, const fs::path& to, std::error_code& error) {
        retry_sync_operation([&](std::error_code& failure) {
            failure = one_drive::rename_windows_dropbox_path(from, to);
        }, error);
    };
#endif
    const auto result = LocalFileTransfer{std::move(operations)}.move(source, destination);
    if (blocked.skipped) {
        return blocked;
    }
    if (source_changed) {
        return {.message = "Source changed during the move. Complete copy retained at '" +
                           path_to_qstring(destination).toStdString() + "'."};
    }
    if (!result.success && (one_drive::is_retryable_move_error(rename_error) ||
                            one_drive::is_retryable_move_error(copy_error))) {
        return {.skipped = true, .message = one_drive::move_lock_message().toStdString()};
    }
    return result;
}
#endif

#ifndef __APPLE__
void remove_empty_directories(const std::vector<std::string>& directories)
{
    for (auto it = directories.rbegin(); it != directories.rend(); ++it) {
        const auto path = native_path(*it);
        std::error_code error;
        if (fs::is_directory(path, error) && !error && fs::is_empty(path, error) && !error) {
            fs::remove(path, error);
        }
    }
}
#endif

} // namespace

NativeSyncStorageProvider::NativeSyncStorageProvider(SyncProvider provider, bool requires_installation)
    : NativeSyncStorageProvider(provider, requires_installation, one_drive::default_platform_probe(provider))
{
}

NativeSyncStorageProvider::NativeSyncStorageProvider(
    SyncProvider provider, bool requires_installation, const PlatformProbe& platform)
    : provider_(provider), requires_installation_(requires_installation), platform_(platform)
{
}

std::string NativeSyncStorageProvider::id() const
{
    const std::string id = provider_id(provider_);
    return requires_installation_ ? id + "_detector" : id;
}

StorageProviderDetection NativeSyncStorageProvider::detect(const std::string& root_path) const
{
    const auto root = native_path(root_path);
    if (root.empty()) {
        return {};
    }
    const bool dropbox = provider_ == SyncProvider::Dropbox;
    const auto detection = dropbox ? platform_.detect_sync_root(root) : one_drive::detect_onedrive_root(root, platform_);
    if (!detection.matched || detection.vetoed || (dropbox && !detection.authoritative)) {
        return {};
    }
    return {
        .provider_id = provider_id(provider_),
        .matched = true,
        .needs_additional_support = requires_installation_,
        .confidence = detection.confidence + (requires_installation_ ? 0 : kInstalledProviderConfidenceBonus),
        .detection_source = detection.source.toStdString(),
        .message = detection.message.toStdString()
    };
}

StorageProviderCapabilities NativeSyncStorageProvider::capabilities() const
{
    return {
#ifdef __linux__
        .supports_online_only_files = false,
#else
        .supports_online_only_files = true,
#endif
        .supports_atomic_rename = false,
        .should_skip_reparse_points = true
    };
}

std::vector<FileEntry> NativeSyncStorageProvider::list_directory(
    const std::string& directory, FileScanOptions options) const
{
    auto root = native_path(directory);
    if (root.empty()) {
        throw std::invalid_argument("Invalid synced directory path.");
    }
#ifdef __APPLE__
    // Keep the selected root spelling even if the directory is reached through a symlink.
    root = fs::absolute(root);
    const mac_dataless::DisableMaterialization no_downloads;
    if (!no_downloads.active()) {
        throw fs::filesystem_error("Disable automatic downloads for scan", root,
                                   std::make_error_code(std::errc::operation_not_supported));
    }
    if (mac_dataless::needs_materialization(root)) {
        if (const auto logger = Logger::get_logger("core_logger")) {
            logger->info("Skipping online-only scan root '{}'", directory);
        }
        return {};
    }
#endif
    std::vector<FileEntry> entries;
    const ProtectedProjectDetector detector;
    if ((provider_ == SyncProvider::Dropbox && one_drive::is_dropbox_metadata_path(root)) ||
        is_protected_project(detector, root)) {
        return entries;
    }
#ifdef __APPLE__
    std::vector<fs::path> pending{root};
    while (!pending.empty()) {
        auto current = std::move(pending.back());
        pending.pop_back();
        scan_macos_directory(entries, pending, current, options, detector, provider_);
    }
#else
    if (has_flag(options, FileScanOptions::Recursive)) {
        for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
            if (!append_scan_entry(entries, it->path(), options, detector, provider_)) {
                it.disable_recursion_pending();
            }
        }
    } else {
        for (const auto& entry : fs::directory_iterator(root)) {
            append_scan_entry(entries, entry.path(), options, detector, provider_);
        }
    }
#endif
    return entries;
}

StoragePathStatus NativeSyncStorageProvider::inspect_path(const std::string& path) const
{
    return make_status(inspect_sync_path(native_path(path), platform_, provider_), provider_);
}

StorageUndoCheck NativeSyncStorageProvider::inspect_for_undo(
    const std::string& path, const std::string& expected_revision) const
{
    const auto native = native_path(path);
    StorageUndoCheck result{make_status(inspect_sync_path(native, platform_, provider_), provider_), std::nullopt};
    const auto content_prefix = std::string(token_prefix(provider_)) + "sha256:";
    if (!expected_revision.starts_with(content_prefix)) {
        return result;
    }
    const auto revision = one_drive::local_content_revision(native, {}, {});
    result.content_matches = qualified_native_token(revision, provider_) == expected_revision;
    const auto name = provider_ == SyncProvider::Dropbox ? "Dropbox" : "OneDrive";
    if (revision.isEmpty()) {
        result.status.message = QStringLiteral("Could not verify %1 contents. Make sure the file is available locally and retry.")
                                    .arg(QString::fromLatin1(name)).toStdString();
    } else if (!*result.content_matches) {
        result.status.message = QStringLiteral("%1 file contents changed since the move.")
                                    .arg(QString::fromLatin1(name)).toStdString();
    }
    return result;
}

StorageMovePreflight NativeSyncStorageProvider::preflight_move(
    const std::string& source, const std::string& destination) const
{
    return preflight(native_path(source), native_path(destination), platform_, provider_);
}

bool NativeSyncStorageProvider::path_exists(const std::string& path) const
{
    const auto native = native_path(path);
#ifdef __APPLE__
    return platform_.inspect_path(native).exists;
#else
    std::error_code error;
    return fs::exists(native, error) && !error;
#endif
}

bool NativeSyncStorageProvider::ensure_directory(const std::string& path, std::string* error) const
{
    const auto native = native_path(path);
    if (provider_ == SyncProvider::Dropbox) {
        const auto inspection = inspect_sync_path(native, platform_, provider_);
        if (inspection.state.move_blocked) {
            if (error) {
                *error = inspection.state.message.toStdString();
            }
            return false;
        }
    }
#ifdef __APPLE__
    const auto result = one_drive::ensure_macos_directory(native);
    if (!result.error_code.isEmpty()) {
        if (error) {
            *error = result.message.toStdString();
        }
        return false;
    }
#else
    std::error_code filesystem_error;
    fs::create_directories(native, filesystem_error);
    if (filesystem_error) {
        if (error) {
            *error = filesystem_error.message();
        }
        return false;
    }
#endif
    return true;
}

StorageMutationResult NativeSyncStorageProvider::move_entry(const std::string& source, const std::string& destination) const
{
    return rename_path(native_path(source), native_path(destination), {}, true);
}

StorageMutationResult NativeSyncStorageProvider::undo_move(const std::string& source, const std::string& destination) const
{
    return undo_move(source, destination, {});
}

StorageMutationResult NativeSyncStorageProvider::undo_move(
    const std::string& source, const std::string& destination, const std::vector<std::string>& created_directories) const
{
    return rename_path(native_path(destination), native_path(source), created_directories, false);
}

StorageMutationResult NativeSyncStorageProvider::rename_path(
    const fs::path& source, const fs::path& destination, const std::vector<std::string>& created_directories,
    bool capture_content) const
{
    const auto check = preflight(source, destination, platform_, provider_);
    if (!check.allowed) {
        return {.skipped = check.skipped, .message = check.message};
    }
#ifdef __APPLE__
    std::vector<fs::path> paths;
    paths.reserve(created_directories.size());
    for (const auto& path : created_directories) {
        paths.push_back(native_path(path));
    }
    const auto result = one_drive::move_macos_path(source, destination, paths);
    if (!result.moved_metadata) {
        return {.skipped = result.skipped, .message = result.message.toStdString()};
    }
    return {.success = true, .metadata = moved_metadata(destination, *result.moved_metadata, capture_content, provider_)};
#else
    std::error_code error;
    if (const auto parent = destination.parent_path(); !parent.empty()) {
        fs::create_directories(parent, error);
        if (error) {
            return {.message = error.message()};
        }
    }
#if defined(_WIN32) || defined(__linux__)
    if (provider_ == SyncProvider::Dropbox) {
        const auto result = move_local_dropbox_path(source, destination, platform_);
        if (!result.success) {
            return result;
        }
    } else
#endif
    {
        fs::rename(source, destination, error);
    }
    if (one_drive::is_retryable_move_error(error)) {
        return {.skipped = true, .message = one_drive::move_lock_message().toStdString()};
    }
    if (error) {
        return {.message = error.message()};
    }
    remove_empty_directories(created_directories);
    return {.success = true,
            .metadata = moved_metadata(destination, inspect_sync_path(destination, platform_, provider_),
                                       capture_content, provider_)};
#endif
}
