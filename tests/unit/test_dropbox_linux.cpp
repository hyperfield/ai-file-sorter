#ifdef __linux__

#include "DropboxLinuxPlatform.hpp"
#include "LocalFsProvider.hpp"
#include "NativeSyncStorageProvider.hpp"
#include "PluginBuildConfig.hpp"
#include "StoragePluginLoader.hpp"
#include "StorageProviderRegistry.hpp"
#include "TestHelpers.hpp"
#include "UndoManager.hpp"

#include <catch2/catch_test_macros.hpp>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <thread>
#include <sys/stat.h>
#include <sys/xattr.h>

namespace {
namespace fs = std::filesystem;
using one_drive::SyncProvider;

std::string path_text(const fs::path &path) {
  return one_drive::path_to_qstring(path).toStdString();
}

void write_file(const fs::path &path, const std::string &bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream stream(path, std::ios::binary);
  stream << bytes;
  REQUIRE(stream.good());
}

std::string contents(const fs::path &path) {
  std::ifstream stream(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(stream), {});
}

void write_configuration(const fs::path &configuration, const fs::path &personal, const fs::path &business = {}) {
  QJsonObject accounts{{"personal", QJsonObject{{"path", one_drive::path_to_qstring(personal)}}}};
  if (!business.empty()) accounts["business"] = QJsonObject{{"path", one_drive::path_to_qstring(business)}};
  write_file(configuration, QJsonDocument(accounts).toJson().toStdString());
}

class LinuxProbe final : public one_drive::PlatformProbe {
public:
  std::function<void(const fs::path &)> before_inspect;
  std::function<void(const fs::path &)> after_inspect;
  QString fixed_revision;
  one_drive::SyncRootDetection detect_sync_root(const fs::path &) const override { return {}; }
  one_drive::PathInspection inspect_path(const fs::path &path) const override {
    if (before_inspect) before_inspect(path);
    auto result = one_drive::inspect_linux_sync_path(path);
    if (!fixed_revision.isEmpty()) result.state.revision_suffix = fixed_revision;
    if (after_inspect) after_inspect(path);
    return result;
  }
};

struct CrossVolumeFixture {
  QTemporaryDir source;
  QTemporaryDir destination{QStringLiteral("/dev/shm/aifs-dropbox-test-XXXXXX")};

  CrossVolumeFixture() {
    REQUIRE(source.isValid());
    if (!destination.isValid()) SKIP("A writable /dev/shm is required for cross-filesystem fixtures.");
    struct stat source_info {}, destination_info {};
    REQUIRE(stat(one_drive::path_from_qstring(source.path()).c_str(), &source_info) == 0);
    REQUIRE(stat(one_drive::path_from_qstring(destination.path()).c_str(), &destination_info) == 0);
    if (source_info.st_dev == destination_info.st_dev) SKIP("Fixture directories must be on different filesystems.");
  }
};

void check_persisted_undo(const fs::path &source, const fs::path &destination,
                          const StorageMutationResult &moved, const fs::path &undo_directory) {
  QtAppContext qt;
  StorageProviderRegistry registry;
  registry.register_builtin(std::make_shared<NativeSyncStorageProvider>(SyncProvider::Dropbox));
  UndoManager undo(path_text(undo_directory), &registry);
  REQUIRE(undo.save_plan(path_text(destination.parent_path()), NativeSyncStorageProvider::dropbox_provider_id(),
      {UndoManager::Entry{path_text(source), path_text(destination),
                          moved.metadata.size_bytes, moved.metadata.mtime,
                          moved.metadata.stable_identity, moved.metadata.revision_token}}, nullptr));
  const auto plan = undo.latest_plan_path();
  REQUIRE(plan);
  const auto result = undo.undo_plan(*plan);
  INFO(result.details.join(", ").toStdString());
  REQUIRE(result.restored == 1);
  CHECK(result.skipped == 0);
  CHECK(fs::exists(source));
  CHECK_FALSE(fs::exists(destination));
}

} // namespace

TEST_CASE("Dropbox Linux detects configured roots with case and symlink boundaries", "[dropbox][linux]") {
  TempDir fixture;
  const auto base = fixture.path();
  const auto personal = base / one_drive::path_from_qstring(QStringLiteral("Archive 資料"));
  const auto business = base / "Work";
  const auto sibling = base / "Work-copy";
  const auto different_case = base / "work";
  const auto lookalike = base / "Dropbox";
  const auto configuration = base / "info.json";
  for (const auto &directory : {personal / "Nested", business, sibling, different_case, lookalike}) {
    fs::create_directories(directory);
  }
  fs::create_directory_symlink(personal, base / "alias");
  fs::create_directory_symlink(lookalike, personal / "escape");
  write_configuration(configuration, personal, business);
  for (const auto &path : {personal, personal / "Nested", business, base / "alias" / "Nested"}) {
    const auto detection = one_drive::detect_linux_dropbox_root(path, configuration);
    CHECK(detection.matched);
    CHECK(detection.authoritative);
    CHECK(detection.source == "dropbox_info_json");
  }
  for (const auto &path : {base, sibling, different_case, lookalike, personal / "escape"}) {
    CHECK_FALSE(one_drive::detect_linux_dropbox_root(path, configuration).matched);
  }
}

TEST_CASE("Dropbox Linux rejects missing and invalid root configuration", "[dropbox][linux]") {
  TempDir fixture;
  const auto root = fixture.path() / "Dropbox";
  const auto configuration = fixture.path() / "info.json";
  fs::create_directory(root);
  CHECK_FALSE(one_drive::detect_linux_dropbox_root(root, configuration).matched);
  for (const auto &bytes : {"{", "[]", "{}", "{\"personal\":null}",
                            "{\"personal\":{\"path\":\"relative/Dropbox\"}}",
                            "{\"personal\":{\"path\":\"/\"}}"}) {
    write_file(configuration, bytes);
    CHECK_FALSE(one_drive::detect_linux_dropbox_root(root, configuration).matched);
  }
  write_configuration(configuration, fixture.path() / "missing");
  CHECK_FALSE(one_drive::detect_linux_dropbox_root(root, configuration).matched);
  write_file(fixture.path() / "file.txt", "data");
  write_configuration(configuration, fixture.path() / "file.txt");
  CHECK_FALSE(one_drive::detect_linux_dropbox_root(root, configuration).matched);
}

TEST_CASE("Dropbox Linux resolves native plugin detection before and after installation", "[dropbox][linux]") {
  TempDir fixture;
  const EnvVarGuard home("HOME", path_text(fixture.path()));
  const auto root = fixture.path() / "Relocated Archive";
  const auto standard = fixture.path() / "Dropbox";
  fs::create_directory(root);
  fs::create_directory(standard);
  write_configuration(fixture.path() / ".dropbox" / "info.json", root, standard);
  StoragePluginLoader loader;
  StorageProviderRegistry registry;
  registry.register_builtin(std::make_shared<LocalFsProvider>());
  for (auto &provider : loader.create_detection_providers()) registry.register_builtin(std::move(provider));
  const auto detection = registry.detect(path_text(root));
  CHECK(detection.provider_id == NativeSyncStorageProvider::dropbox_provider_id());
  CHECK(detection.needs_additional_support);

  const auto compatibility = loader.find_plugin("cloud_storage_compat");
  REQUIRE(compatibility);
  for (auto &provider : loader.create_providers_for_installed_plugins({*compatibility})) {
    registry.register_builtin(std::move(provider));
  }
  CHECK(registry.detect(path_text(standard)).provider_id == "dropbox");
  CHECK_FALSE(registry.detect(path_text(standard)).needs_additional_support);

  StoragePluginManifest manifest;
  manifest.id = "onedrive_storage_support";
  manifest.product_id = manifest.id;
  manifest.provider_ids = {"onedrive", NativeSyncStorageProvider::dropbox_provider_id()};
  manifest.entry_point_kind = "builtin_bundle";
  manifest.entry_point = "onedrive_storage_bundle";
  manifest.license_required = true;
  REQUIRE(loader.supports_plugin(manifest));
  for (auto &provider : loader.create_providers_for_installed_plugins({manifest})) {
    registry.register_builtin(std::move(provider));
  }
  CHECK_FALSE(registry.detect(path_text(root)).needs_additional_support);
  CHECK(registry.detect(path_text(standard)).provider_id == NativeSyncStorageProvider::dropbox_provider_id());
  REQUIRE(registry.resolve_for(path_text(root)));
  CHECK(registry.resolve_for(path_text(root))->id() == NativeSyncStorageProvider::dropbox_provider_id());
  CHECK_FALSE(registry.resolve_for(path_text(root))->capabilities().supports_online_only_files);
  if (PluginBuildConfig::commercial_plugin_actions_enabled()) {
    const auto available = loader.find_plugin_for_provider(NativeSyncStorageProvider::dropbox_provider_id());
    REQUIRE(available);
    CHECK(available->version == "1.0.0");
    CHECK(storage_plugin_manifest_matches_current_runtime(*available));
  }
}

TEST_CASE("Dropbox Linux moves preserve identity and guard undo against changed contents", "[dropbox][linux]") {
  TempDir fixture;
  const auto source = fixture.path() / "source.txt";
  const auto destination = fixture.path() / "Sorted" / "source.txt";
  write_file(source, "before");
  const NativeSyncStorageProvider provider(SyncProvider::Dropbox);
  const auto original = provider.inspect_path(path_text(source));
  const auto moved = provider.move_entry(path_text(source), path_text(destination));
  REQUIRE(moved.success);
  CHECK(moved.metadata.stable_identity == original.stable_identity);
  CHECK(moved.metadata.stable_identity.starts_with("dropbox:linux-fileid:"));
  REQUIRE(moved.metadata.revision_token.starts_with("dropbox:sha256:"));
  const auto write_time = fs::last_write_time(destination);
  const auto native = provider.inspect_path(path_text(destination));
  CHECK(one_drive::linux_content_revision(destination, QStringLiteral("wrong-identity"), {}).isEmpty());
  CHECK(one_drive::linux_content_revision(destination, {}, QStringLiteral("wrong-revision")).isEmpty());
  constexpr auto kMetadataTickDelay = std::chrono::milliseconds(20);
  std::this_thread::sleep_for(kMetadataTickDelay);
  write_file(destination, "edited");
  fs::last_write_time(destination, write_time);
  CHECK(provider.inspect_path(path_text(destination)).revision_token != native.revision_token);
  CHECK(provider.inspect_for_undo(path_text(destination), moved.metadata.revision_token).content_matches == false);
  write_file(destination, "before");
  CHECK(provider.inspect_for_undo(path_text(destination), moved.metadata.revision_token).content_matches == true);
  check_persisted_undo(source, destination, moved, fixture.path() / "undo");
  CHECK(contents(source) == "before");
}

TEST_CASE("Dropbox Linux rejects links special files and destinations created after preflight", "[dropbox][linux]") {
  TempDir fixture;
  const auto source = fixture.path() / "source.txt";
  const auto destination = fixture.path() / "destination.txt";
  write_file(source, "source");
  const NativeSyncStorageProvider provider(SyncProvider::Dropbox);
  const auto link = fixture.path() / "link";
  fs::create_symlink(source, link);
  const auto fifo = fixture.path() / "fifo";
  REQUIRE(mkfifo(fifo.c_str(), S_IRUSR | S_IWUSR) == 0);
  for (const auto &path : {link, fifo}) {
    CHECK_FALSE(provider.preflight_move(path_text(path), path_text(destination)).allowed);
    CHECK(one_drive::linux_content_revision(path, {}, {}).isEmpty());
  }
  const auto cache = fixture.path() / ".dropbox.cache";
  write_file(cache / "private.txt", "private");
  const auto alias = fixture.path() / "cache-alias";
  fs::create_directory_symlink(cache, alias);
  CHECK_FALSE(provider.preflight_move(path_text(alias / "private.txt"), path_text(destination)).allowed);
  CHECK_FALSE(provider.ensure_directory(path_text(alias / "sorted")));
  CHECK(provider.list_directory(path_text(alias), FileScanOptions::Files).empty());
  LinuxProbe probe;
  probe.after_inspect = [&](const fs::path &path) {
    if (path == destination) {
      // The inspection observes no destination; another process creates it immediately afterwards.
      write_file(destination, "arrived");
    }
  };
  const NativeSyncStorageProvider racing(SyncProvider::Dropbox, false, probe);
  CHECK_FALSE(racing.move_entry(path_text(source), path_text(destination)).success);
  CHECK(contents(source) == "source");
  CHECK(contents(destination) == "arrived");
}

TEST_CASE("Dropbox Linux folder undo tolerates sync extended attributes", "[dropbox][linux]") {
  TempDir fixture;
  const auto source = fixture.path() / "Folder";
  const auto destination = fixture.path() / "Sorted" / "Folder";
  write_file(source / "nested" / "report.txt", "preserve directory contents");
  const NativeSyncStorageProvider provider(SyncProvider::Dropbox);
  const auto moved = provider.move_entry(path_text(source), path_text(destination));
  REQUIRE(moved.success);
  const auto original_write_time = fs::last_write_time(destination);
  const auto before = provider.inspect_path(path_text(destination));
  constexpr auto kMetadataTickDelay = std::chrono::milliseconds(20);
  std::this_thread::sleep_for(kMetadataTickDelay);
  constexpr char kSyncState[] = "synthetic sync state";
  REQUIRE(setxattr(destination.c_str(), "user.com.dropbox.attrs", kSyncState, sizeof(kSyncState) - 1, 0) == 0);
  CHECK(fs::last_write_time(destination) == original_write_time);
  CHECK(provider.inspect_path(path_text(destination)).revision_token == before.revision_token);

  SECTION("metadata-only sync updates allow persisted undo") {
    check_persisted_undo(source, destination, moved, fixture.path() / "undo");
    CHECK(contents(source / "nested" / "report.txt") == "preserve directory contents");
  }
  SECTION("directory entry changes remain guarded") {
    write_file(destination / "arrived.txt", "new directory entry");
    fs::last_write_time(destination, original_write_time + std::chrono::seconds(1));
    CHECK(provider.inspect_path(path_text(destination)).revision_token != before.revision_token);
    QtAppContext qt;
    StorageProviderRegistry registry;
    registry.register_builtin(std::make_shared<NativeSyncStorageProvider>(SyncProvider::Dropbox));
    UndoManager undo(path_text(fixture.path() / "undo"), &registry);
    REQUIRE(undo.save_plan(path_text(destination.parent_path()), provider.id(),
        {UndoManager::Entry{path_text(source), path_text(destination), moved.metadata.size_bytes,
            moved.metadata.mtime, moved.metadata.stable_identity, moved.metadata.revision_token}}, nullptr));
    const auto plan = undo.latest_plan_path();
    REQUIRE(plan);
    const auto result = undo.undo_plan(*plan);
    CHECK(result.restored == 0);
    CHECK(result.skipped == 1);
    CHECK_FALSE(fs::exists(source));
    CHECK(contents(destination / "arrived.txt") == "new directory entry");
  }
}

TEST_CASE("Dropbox Linux moves files and folders across filesystems with persisted undo", "[dropbox][linux][cross-volume]") {
  CrossVolumeFixture fixture;
  const auto source_root = one_drive::path_from_qstring(fixture.source.path());
  const auto destination_root = one_drive::path_from_qstring(fixture.destination.path());
  const auto name = one_drive::path_from_qstring(QStringLiteral("Résumé 文件"));
  const auto source = source_root / name;
  const auto destination = destination_root / "Sorted" / name;
  bool directory = false;
  SECTION("regular file") { write_file(source, "cross-filesystem data"); }
  SECTION("folder with nested hidden and empty entries") {
    directory = true;
    write_file(source / "nested" / "report.txt", "cross-filesystem data");
    write_file(source / ".hidden", "hidden");
    fs::create_directories(source / "empty");
  }
  const auto payload = directory ? source / "nested" / "report.txt" : source;
  const auto copied = directory ? destination / "nested" / "report.txt" : destination;
  const auto write_time = fs::file_time_type::clock::now() - std::chrono::hours(24);
  fs::last_write_time(payload, write_time);
  const NativeSyncStorageProvider provider(SyncProvider::Dropbox);
  const auto original = provider.inspect_path(path_text(source));
  const auto moved = provider.move_entry(path_text(source), path_text(destination));
  INFO(moved.message);
  REQUIRE(moved.success);
  CHECK_FALSE(fs::exists(source));
  CHECK(contents(copied) == "cross-filesystem data");
  CHECK(fs::last_write_time(copied) == write_time);
  CHECK(moved.metadata.stable_identity != original.stable_identity);
  if (directory) {
    CHECK(fs::is_empty(destination / "empty"));
    CHECK(contents(destination / ".hidden") == "hidden");
  } else {
    CHECK(moved.metadata.revision_token.starts_with("dropbox:sha256:"));
  }
  for (const auto &entry : fs::directory_iterator(destination.parent_path())) {
    CHECK_FALSE(entry.path().filename().string().starts_with(".aifs-move-"));
  }
  check_persisted_undo(source, destination, moved, source_root / "undo");
  CHECK(contents(payload) == "cross-filesystem data");
  CHECK(fs::last_write_time(payload) == write_time);
}

TEST_CASE("Dropbox Linux cross-filesystem copies preserve blocked descendants", "[dropbox][linux][cross-volume]") {
  CrossVolumeFixture fixture;
  const auto source = one_drive::path_from_qstring(fixture.source.path()) / "Folder";
  const auto destination = one_drive::path_from_qstring(fixture.destination.path()) / "Folder";
  write_file(source / "keep.txt", "keep");
  SECTION("client metadata") { write_file(source / ".dropbox.cache" / "state", "private"); }
  SECTION("conflict copy") { write_file(source / "notes (conflicted copy).txt", "conflict"); }
  SECTION("symlink") { fs::create_symlink(source / "keep.txt", source / "link"); }
  SECTION("special file") { REQUIRE(mkfifo((source / "fifo").c_str(), S_IRUSR | S_IWUSR) == 0); }
  const NativeSyncStorageProvider provider(SyncProvider::Dropbox);
  CHECK_FALSE(provider.move_entry(path_text(source), path_text(destination)).success);
  CHECK(contents(source / "keep.txt") == "keep");
  CHECK_FALSE(fs::exists(destination));
  CHECK(fs::directory_iterator(destination.parent_path()) == fs::directory_iterator{});
}

TEST_CASE("Dropbox Linux retains a complete copy when the source changes during transfer", "[dropbox][linux][cross-volume]") {
  CrossVolumeFixture fixture;
  const auto source = one_drive::path_from_qstring(fixture.source.path()) / "source.txt";
  const auto destination = one_drive::path_from_qstring(fixture.destination.path()) / "destination.txt";
  write_file(source, "source");
  LinuxProbe probe;
  int inspections = 0;
  constexpr int kRemovalInspection = 3;
  // Force the native revision to repeat even if the kernel clock advances.
  probe.fixed_revision = QStringLiteral("same-timestamp-revision");
  probe.before_inspect = [&](const fs::path &path) {
    if (path == source && ++inspections == kRemovalInspection) write_file(source, "edited");
  };
  const NativeSyncStorageProvider provider(SyncProvider::Dropbox, false, probe);
  const auto result = provider.move_entry(path_text(source), path_text(destination));
  CHECK_FALSE(result.success);
  CHECK(result.message.find("Source changed") != std::string::npos);
  CHECK(contents(source) == "edited");
  CHECK(contents(destination) == "source");
}

#endif
