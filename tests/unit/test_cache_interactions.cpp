#include <openssl/evp.h>
#include <spdlog/fmt/fmt.h>
#include <zip.h>

#include <QCryptographicHash>
#include <QEventLoop>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>

#include "CategorizationService.hpp"
#include "ChatCompletionTestServer.hpp"
#include "CloudCompatibilityProvider.hpp"
#include "CloudPathDetectorProvider.hpp"
#include "DatabaseManager.hpp"
#include "DocumentTextAnalyzer.hpp"
#include "ExternalProcessStorageProvider.hpp"
#include "FolderTreeCatalog.hpp"
#include "ILLMClient.hpp"
#include "LocalFsProvider.hpp"
#include "NativeSyncStorageProvider.hpp"
#include "PluginBuildConfig.hpp"
#include "ResultsCoordinator.hpp"
#include "Settings.hpp"
#include "StoragePluginDialog.hpp"
#include "StoragePluginLoader.hpp"
#include "StoragePluginManager.hpp"
#include "StoragePluginPackageSignature.hpp"
#include "StorageProviderRegistry.hpp"
#include "TestHelpers.hpp"
#include "UndoManager.hpp"
#include "Utils.hpp"

namespace {
constexpr std::array<unsigned char, 32> kStoragePackageTestPrivateKey{
    0x9d, 0x61, 0xb1, 0x9d, 0xef, 0xfd, 0x5a, 0x60, 0xba, 0x84, 0x4a, 0xf4, 0x92, 0xec, 0x2c, 0xc4,
    0x44, 0x49, 0xc5, 0x69, 0x7b, 0x32, 0x69, 0x19, 0x70, 0x3b, 0xac, 0x03, 0x1c, 0xae, 0x7f, 0x60};

constexpr std::array<unsigned char, 32> kStoragePackageTestPublicKey{
    0xd7, 0x5a, 0x98, 0x01, 0x82, 0xb1, 0x0a, 0xb7, 0xd5, 0x4b, 0xfe, 0xd3, 0xc9, 0x64, 0x07, 0x3a,
    0x0e, 0xe1, 0x72, 0xf3, 0xda, 0xa6, 0x23, 0x25, 0xaf, 0x02, 0x1a, 0x68, 0xf7, 0x07, 0x51, 0x1a};

constexpr char kStoragePackageTestKeyId[] = "test-storage-package-key";

void write_file(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path);
    out << "data";
}

class FixedDetectionStorageProvider final : public LocalFsProvider {
public:
    explicit FixedDetectionStorageProvider(StorageProviderDetection detection)
        : detection_(std::move(detection)) {}

    std::string id() const override {
        return detection_.provider_id + (detection_.needs_additional_support ? "_detector" : "");
    }

    StorageProviderDetection detect(const std::string&) const override {
        return detection_;
    }

private:
    StorageProviderDetection detection_;
};

StoragePluginPackagePublicKey storage_package_test_key() {
    return StoragePluginPackagePublicKey{kStoragePackageTestKeyId, kStoragePackageTestPublicKey};
}

std::vector<StoragePluginPackagePublicKey> storage_package_test_keys() {
    return {storage_package_test_key()};
}

void copy_file_with_permissions(const std::filesystem::path& source, const std::filesystem::path& destination) {
    std::filesystem::create_directories(destination.parent_path());
    std::filesystem::copy_file(source, destination, std::filesystem::copy_options::overwrite_existing);
    std::filesystem::permissions(destination, std::filesystem::status(source).permissions(),
                                 std::filesystem::perm_options::replace);
}

std::string read_binary_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string utf8_string(const char8_t* value) {
    return std::string(reinterpret_cast<const char*>(value));
}

std::string sha256_hex(std::string_view payload) {
    const QByteArray bytes(payload.data(), static_cast<qsizetype>(payload.size()));
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
}

void create_zip_archive(const std::filesystem::path& archive_path,
                        const std::vector<std::pair<std::string, std::string>>& entries) {
    int error_code = 0;
    zip_t* archive = zip_open(Utils::path_to_utf8(archive_path).c_str(), ZIP_CREATE | ZIP_TRUNCATE, &error_code);
    REQUIRE(archive != nullptr);

    for (const auto& [name, payload] : entries) {
        zip_source_t* source = zip_source_buffer(archive, payload.data(), static_cast<zip_uint64_t>(payload.size()), 0);
        REQUIRE(source != nullptr);
        const zip_int64_t index = zip_file_add(archive, name.c_str(), source, ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8);
        REQUIRE(index >= 0);
    }

    REQUIRE(zip_close(archive) == 0);
}

std::string string_from_bytes(const QByteArray& bytes) {
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

QByteArray sign_storage_package_payload(const QByteArray& payload) {
    EVP_PKEY* key = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, kStoragePackageTestPrivateKey.data(),
                                                 kStoragePackageTestPrivateKey.size());
    REQUIRE(key != nullptr);

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    REQUIRE(ctx != nullptr);

    QByteArray signature;
    signature.resize(64);
    std::size_t signature_size = static_cast<std::size_t>(signature.size());
    REQUIRE(EVP_DigestSignInit(ctx, nullptr, nullptr, nullptr, key) == 1);
    REQUIRE(EVP_DigestSign(ctx, reinterpret_cast<unsigned char*>(signature.data()), &signature_size,
                           reinterpret_cast<const unsigned char*>(payload.constData()),
                           static_cast<std::size_t>(payload.size())) == 1);
    signature.resize(static_cast<qsizetype>(signature_size));

    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(key);
    return signature;
}

std::vector<std::pair<std::string, std::string>> signed_storage_plugin_entries(
    const std::string& manifest, std::vector<std::pair<std::string, std::string>> payload_entries,
    const std::string& key_id = kStoragePackageTestKeyId) {
    std::vector<std::pair<std::string, std::string>> signed_files{{"manifest.json", manifest}};
    signed_files.insert(signed_files.end(), payload_entries.begin(), payload_entries.end());

    std::string signature_manifest = std::string("{\n") + "  \"schema_version\": 1,\n" +
                                     "  \"algorithm\": \"ed25519\",\n" + "  \"key_id\": \"" + key_id + "\",\n" +
                                     "  \"files\": [\n";
    for (std::size_t index = 0; index < signed_files.size(); ++index) {
        const auto& [path, payload] = signed_files[index];
        signature_manifest += "    {\"path\":\"" + path + "\",\"sha256\":\"" + sha256_hex(payload) + "\"}";
        signature_manifest += index + 1 == signed_files.size() ? "\n" : ",\n";
    }
    signature_manifest += "  ]\n}\n";

    const QByteArray signature_payload = QByteArray::fromStdString(signature_manifest);
    std::vector<std::pair<std::string, std::string>> entries = signed_files;
    entries.push_back({"plugin-signature.json", signature_manifest});
    entries.push_back({"plugin-signature.sig", string_from_bytes(sign_storage_package_payload(signature_payload))});
    return entries;
}

void create_signed_storage_plugin_archive(const std::filesystem::path& archive_path, const std::string& manifest,
                                          std::vector<std::pair<std::string, std::string>> payload_entries,
                                          const std::string& key_id = kStoragePackageTestKeyId) {
    create_zip_archive(archive_path, signed_storage_plugin_entries(manifest, std::move(payload_entries), key_id));
}

std::filesystem::path storage_plugin_stub_path() {
#ifdef AIFS_STORAGE_PLUGIN_STUB_NAME
    return std::filesystem::path(QApplication::applicationDirPath().toStdString()) / AIFS_STORAGE_PLUGIN_STUB_NAME;
#else
    return {};
#endif
}

std::string alternate_platform_name() {
    const auto current = storage_plugin_current_platform();
    if (current != "windows") {
        return "windows";
    }
    if (current != "linux") {
        return "linux";
    }
    return "macos";
}

std::string alternate_architecture_name() {
    const auto current = storage_plugin_current_architecture();
    if (current != "arm64") {
        return "arm64";
    }
    if (current != "x86_64") {
        return "x86_64";
    }
    return "x86";
}

std::string packaged_stub_entry_point() {
    return "bin/" + storage_plugin_stub_path().filename().string();
}

std::filesystem::path create_signed_stub_storage_plugin_archive(const std::filesystem::path& archive_dir,
                                                                const std::string& plugin_id,
                                                                const std::string& plugin_name,
                                                                const std::string& provider_id,
                                                                const std::string& version) {
    const auto archive_path = archive_dir / (plugin_id + ".aifsplugin");
    const auto entry_point = packaged_stub_entry_point();
    const auto payload = read_binary_file(storage_plugin_stub_path());
    const std::string manifest = fmt::format(R"json({{
  "id": "{}",
  "name": "{}",
  "description": "Signed test package backed by the external-process storage connector stub.",
  "version": "{}",
  "provider_ids": ["{}"],
  "entry_point_kind": "external_process",
  "entry_point": "{}",
  "package_paths": ["{}"]
}})json",
                                             plugin_id, plugin_name, version, provider_id, entry_point, entry_point);
    create_signed_storage_plugin_archive(archive_path, manifest, {{entry_point, payload}});
    return archive_path;
}

class CountingLLM : public ILLMClient {
   public:
    CountingLLM(std::shared_ptr<int> calls, std::string response)
        : CountingLLM(std::move(calls), std::vector<std::string>{std::move(response)}) {}

    CountingLLM(std::shared_ptr<int> calls, std::vector<std::string> responses)
        : calls_(std::move(calls)), responses_(std::move(responses)) {}

    std::string categorize_file(const std::string&, const std::string&, FileType, const std::string&) override {
        return next_response();
    }

    std::string complete_prompt(const std::string&, int) override {
        return next_response();
    }

    void set_prompt_logging_enabled(bool) override {}

   private:
    std::shared_ptr<int> calls_;
    std::vector<std::string> responses_;
    std::size_t next_{0};

    std::string next_response() {
        ++(*calls_);
        return responses_.at(std::min(next_++, responses_.size() - 1));
    }
};

class PromptCapturingLLM : public ILLMClient {
   public:
    std::string categorize_file(const std::string&, const std::string&, FileType, const std::string&) override {
        return std::string();
    }

    std::string complete_prompt(const std::string& prompt, int) override {
        last_prompt = prompt;
        return utf8_string(u8R"({"summary":"Quarterly summary","filename":"시장 분석"})");
    }

    void set_prompt_logging_enabled(bool) override {}

    std::string last_prompt;
};
}  // namespace

TEST_CASE("CategorizationService uses cached categorization without calling LLM") {
    TempDir config_dir;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config_dir.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    DatabaseManager db(settings.get_config_dir());

    TempDir data_dir;
    const std::string dir_path = data_dir.path().string();
    const std::string file_name = "cached.png";
    const auto resolved = db.resolve_category("Images", "Photos");
    REQUIRE(resolved.taxonomy_id > 0);
    REQUIRE(
        db.insert_or_update_file_with_categorization(file_name, "F", dir_path, resolved, false, std::string(), false));

    CategorizationService service(settings, db, nullptr);
    std::atomic<bool> stop_flag{false};
    auto calls = std::make_shared<int>(0);
    auto factory = [calls]() { return std::make_unique<CountingLLM>(calls, "Documents : Reports"); };

    const auto full_path = (data_dir.path() / file_name).string();
    const std::vector<FileEntry> files = {FileEntry{full_path, file_name, FileType::File}};

    const auto categorized = service.categorize_entries(files, true, stop_flag, {}, {}, {}, {}, factory);

    REQUIRE(categorized.size() == 1);
    CHECK(categorized.front().category == "Images");
    CHECK(categorized.front().subcategory == "Photos");
    CHECK(*calls == 0);
}

TEST_CASE("CategorizationService reuses native Unicode cache entries without extra LLM calls", "[storage-cache]") {
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    DatabaseManager db(settings.get_config_dir());
    TempDir source;
    const auto directory = source.path() / Utils::utf8_to_path("cafe\xcc\x81");
    const std::string filename = "cafe\xcc\x81.png";
    write_file(directory / Utils::utf8_to_path(filename));
    const auto cached_directory = Utils::path_to_utf8(source.path() / Utils::utf8_to_path("caf\xc3\xa9"));
    const auto resolved = db.resolve_category("Images", "Photos");
    REQUIRE(db.insert_or_update_file_with_categorization("caf\xc3\xa9.png", "F", cached_directory, resolved, false));
    CategorizationService service(settings, db, nullptr);
    auto calls = std::make_shared<int>(0);
    auto factory = [calls]() { return std::make_unique<CountingLLM>(calls, "Documents : Reports"); };
    const std::vector<FileEntry> files = {
        FileEntry{Utils::path_to_utf8(directory / Utils::utf8_to_path(filename)), filename, FileType::File}};
    std::atomic<bool> stop{false};
    const auto result = service.categorize_entries(files, true, stop, {}, {}, {}, {}, factory);
    REQUIRE(result.size() == 1);
    CHECK(result.front().file_name == filename);
#if defined(__APPLE__)
    CHECK(service.load_cached_entries(Utils::path_to_utf8(directory)).size() == 1);
    CHECK(result.front().category == "Images");
    CHECK(*calls == 0);
#else
    CHECK(*calls == 1);
#endif
}

TEST_CASE("CategorizationService uses cached folder-tree target without calling LLM") {
    TempDir config_dir;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config_dir.path().string());
    Settings settings;

    TempDir data_dir;
    const std::string dir_path = data_dir.path().string();
    REQUIRE(std::filesystem::create_directories(data_dir.path() / "Documents" / "Invoices"));
    settings.set_sort_folder(dir_path);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(false);

    DatabaseManager db(settings.get_config_dir());
    const std::string file_name = "invoice_q2_2026.pdf";
    const auto resolved = db.resolve_category("Documents", "Invoices");
    REQUIRE(resolved.taxonomy_id > 0);
    REQUIRE(
        db.insert_or_update_file_with_categorization(file_name, "F", dir_path, resolved, false, std::string(), false));
    const auto catalog = FolderTreeCatalog::Catalog::scan(data_dir.path());
    DatabaseManager::FolderTreeRoutingRecord route;
    route.destination_root = dir_path;
    route.tree_fingerprint = catalog.fingerprint();
    route.allow_new_folders = false;
    route.semantic_category = "Documents";
    route.semantic_subcategory = "Invoices";
    route.semantic_target_folder = "Documents/Invoices";
    route.best_existing_folder = "Documents/Invoices";
    route.best_existing_score = 20;
    route.target_folder_relative_path = "Documents/Invoices";
    route.target_folder_exists = true;
    REQUIRE(db.insert_or_update_folder_tree_routing(file_name, "F", dir_path, route));

    CategorizationService service(settings, db, nullptr);
    std::atomic<bool> stop_flag{false};
    auto calls = std::make_shared<int>(0);
    auto factory = [calls]() {
        return std::make_unique<CountingLLM>(calls,
                                             "{\"targetFolder\":\"Other/Unsorted Review\",\"createFolder\":false}");
    };

    const auto full_path = (data_dir.path() / file_name).string();
    const std::vector<FileEntry> files = {FileEntry{full_path, file_name, FileType::File}};

    const auto categorized = service.categorize_entries(files, true, stop_flag, {}, {}, {}, {}, factory);

    REQUIRE(categorized.size() == 1);
    CHECK(categorized.front().folder_tree_mode);
    CHECK(categorized.front().target_folder_relative_path == "Documents/Invoices");
    CHECK(categorized.front().target_folder_exists);
    CHECK_FALSE(categorized.front().target_folder_suggested_new);
    CHECK(categorized.front().category == "Documents");
    CHECK(categorized.front().subcategory == "Invoices");
    CHECK(*calls == 0);
}

TEST_CASE("CategorizationService honors model-selected new folders despite semantic cache") {
    TempDir config_dir;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config_dir.path().string());
    Settings settings;

    TempDir data_dir;
    const std::string dir_path = data_dir.path().string();
    REQUIRE(std::filesystem::create_directories(data_dir.path() / "Images" / "Screenshots"));
    REQUIRE(std::filesystem::create_directories(data_dir.path() / "Other" / "Unsorted Review"));
    settings.set_sort_folder(dir_path);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(true);

    DatabaseManager db(settings.get_config_dir());
    const std::string file_name = "invoice_q3_2026.pdf";
    const auto resolved = db.resolve_category("Documents", "Invoices");
    REQUIRE(resolved.taxonomy_id > 0);
    REQUIRE(
        db.insert_or_update_file_with_categorization(file_name, "F", dir_path, resolved, false, std::string(), false));

    CategorizationService service(settings, db, nullptr);
    std::atomic<bool> stop_flag{false};
    auto calls = std::make_shared<int>(0);
    auto factory = [calls]() {
        return std::make_unique<CountingLLM>(calls, std::vector<std::string>{
            R"({"targetFolder":null,"createFolder":false})",
            R"({"targetFolder":"Documents/Invoices","createFolder":true})"});
    };

    const auto full_path = (data_dir.path() / file_name).string();
    const std::vector<FileEntry> files = {FileEntry{full_path, file_name, FileType::File}};

    const auto categorized = service.categorize_entries(files, true, stop_flag, {}, {}, {}, {}, factory);

    REQUIRE(categorized.size() == 1);
    CHECK(categorized.front().folder_tree_mode);
    CHECK(categorized.front().target_folder_relative_path == "Documents/Invoices");
    CHECK(categorized.front().target_folder_suggested_new);
    CHECK_FALSE(categorized.front().target_folder_exists);
    CHECK(categorized.front().category == "Documents");
    CHECK(categorized.front().subcategory == "Invoices");
    CHECK(*calls == 2);
}

TEST_CASE("CategorizationService falls back to LLM when cache is empty") {
    TempDir config_dir;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config_dir.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    DatabaseManager db(settings.get_config_dir());

    TempDir data_dir;
    const std::string dir_path = data_dir.path().string();
    const std::string file_name = "uncached.pdf";
    DatabaseManager::ResolvedCategory empty{0, "", ""};
    REQUIRE(db.insert_or_update_file_with_categorization(file_name, "F", dir_path, empty, false, std::string(), false));

    CategorizationService service(settings, db, nullptr);
    std::atomic<bool> stop_flag{false};
    auto calls = std::make_shared<int>(0);
    auto factory = [calls]() { return std::make_unique<CountingLLM>(calls, "Documents : Reports"); };

    const auto full_path = (data_dir.path() / file_name).string();
    const std::vector<FileEntry> files = {FileEntry{full_path, file_name, FileType::File}};

    const auto categorized = service.categorize_entries(files, true, stop_flag, {}, {}, {}, {}, factory);

    REQUIRE(categorized.size() == 1);
    CHECK(categorized.front().category == "Documents");
    CHECK(categorized.front().subcategory == "Reports");
    CHECK(*calls == 1);

    const auto cached = db.get_categorization_from_db(dir_path, file_name, FileType::File);
    REQUIRE(cached.size() == 2);
    CHECK(cached[0] == "Documents");
    CHECK(cached[1] == "Reports");
}

TEST_CASE("CategorizationService invokes completion callback per entry") {
    TempDir config_dir;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config_dir.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    DatabaseManager db(settings.get_config_dir());
    CategorizationService service(settings, db, nullptr);

    TempDir data_dir;
    const auto first_path = (data_dir.path() / "first.txt").string();
    const auto second_path = (data_dir.path() / "second.txt").string();
    const std::vector<FileEntry> files = {FileEntry{first_path, "first.txt", FileType::File},
                                          FileEntry{second_path, "second.txt", FileType::File}};

    std::atomic<bool> stop_flag{false};
    auto calls = std::make_shared<int>(0);
    auto factory = [calls]() { return std::make_unique<CountingLLM>(calls, "Documents : Reports"); };

    std::size_t queued_count = 0;
    std::size_t completed_count = 0;
    const auto categorized = service.categorize_entries(
        files, true, stop_flag, {}, [&queued_count](const FileEntry&) { ++queued_count; },
        [&completed_count](const FileEntry&) { ++completed_count; }, {}, factory);

    REQUIRE(categorized.size() == files.size());
    CHECK(queued_count == files.size());
    CHECK(completed_count == files.size());
    CHECK(*calls == static_cast<int>(files.size()));
}

TEST_CASE("CategorizationService loads cached entries recursively for analysis") {
    TempDir config_dir;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config_dir.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    DatabaseManager db(settings.get_config_dir());
    CategorizationService service(settings, db, nullptr);

    TempDir data_dir;
    const std::string root_path = data_dir.path().string();
    const std::string child_path = (data_dir.path() / "child").string();

    const auto resolved = db.resolve_category("Images", "Photos");
    REQUIRE(resolved.taxonomy_id > 0);

    REQUIRE(db.insert_or_update_file_with_categorization("root.png", "F", root_path, resolved, false, std::string(),
                                                         false));
    DatabaseManager::ResolvedCategory empty{0, "", ""};
    REQUIRE(db.insert_or_update_file_with_categorization("suggested.png", "F", child_path, empty, false,
                                                         "rename_me.png", true));

    settings.set_include_subdirectories(false);
    auto cached_root_only = service.load_cached_entries(root_path);
    REQUIRE(cached_root_only.size() == 1);
    CHECK(cached_root_only.front().file_name == "root.png");

    settings.set_include_subdirectories(true);
    auto cached_recursive = service.load_cached_entries(root_path);
    REQUIRE(cached_recursive.size() == 2);
    const auto it = std::find_if(cached_recursive.begin(), cached_recursive.end(),
                                 [](const CategorizedFile& entry) { return entry.file_name == "suggested.png"; });
    REQUIRE(it != cached_recursive.end());
    CHECK(it->suggested_name == "rename_me.png");
    CHECK(it->file_path == child_path);
}

TEST_CASE("Recursive recategorization clears stale subtree cache entries") {
    TempDir config_dir;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config_dir.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    DatabaseManager db(settings.get_config_dir());
    CategorizationService service(settings, db, nullptr);

    TempDir data_dir;
    const std::string root_path = data_dir.path().string();
    const std::string child_path = (data_dir.path() / "child").string();

    const auto resolved = db.resolve_category("Documents", "Reports");
    REQUIRE(resolved.taxonomy_id > 0);

    // Simulate a partially re-categorized subtree: the root entry already uses the
    // new style while a nested entry is still cached with the old style.
    REQUIRE(
        db.insert_or_update_file_with_categorization("root.txt", "F", root_path, resolved, true, std::string(), false));
    REQUIRE(db.insert_or_update_file_with_categorization("child.txt", "F", child_path, resolved, false, std::string(),
                                                         false));

    CHECK(db.has_categorization_style_conflict(root_path, true, true));

    REQUIRE(db.clear_directory_categorizations(root_path, true));

    settings.set_include_subdirectories(true);
    CHECK(service.load_cached_entries(root_path).empty());
}

TEST_CASE("ResultsCoordinator respects full-path cache keys for recursive scans") {
    TempDir data_dir;
    const auto root_file = data_dir.path() / "sample.txt";
    const auto nested_file = data_dir.path() / "nested" / "sample.txt";
    write_file(root_file);
    write_file(nested_file);

    LocalFsProvider provider;
    ResultsCoordinator coordinator(provider);
    const auto options = FileScanOptions::Files | FileScanOptions::Recursive;

    std::unordered_set<std::string> cached_by_name{"sample.txt"};
    auto uncached_by_name =
        coordinator.find_files_to_categorize(data_dir.path().string(), options, cached_by_name, false);
    CHECK(uncached_by_name.empty());

    std::unordered_set<std::string> cached_by_path{root_file.string()};
    auto uncached_by_path =
        coordinator.find_files_to_categorize(data_dir.path().string(), options, cached_by_path, true);
    REQUIRE(uncached_by_path.size() == 1);
    CHECK(uncached_by_path.front().full_path == nested_file.string());
}

TEST_CASE("ResultsCoordinator preserves UTF-8 full paths during recursive matching") {
    TempDir data_dir;
    const auto unicode_name = utf8_string(u8"旅行.txt");
    const auto root_file = data_dir.path() / Utils::utf8_to_path(unicode_name);
    const auto nested_file = data_dir.path() / "nested" / Utils::utf8_to_path(unicode_name);
    write_file(root_file);
    write_file(nested_file);

    LocalFsProvider provider;
    ResultsCoordinator coordinator(provider);
    const auto options = FileScanOptions::Files | FileScanOptions::Recursive;
    const std::string root_dir = Utils::path_to_utf8(data_dir.path());
    const std::string root_file_utf8 = Utils::path_to_utf8(root_file);
    const std::string nested_file_utf8 = Utils::path_to_utf8(nested_file);

    const std::vector<CategorizedFile> categorized = {CategorizedFile{Utils::path_to_utf8(root_file.parent_path()),
                                                                      Utils::path_to_utf8(root_file.filename()),
                                                                      FileType::File, "Documents", "Travel", 0}};

    const auto cached_paths = coordinator.extract_file_names(categorized, true);
    CHECK(cached_paths.contains(root_file_utf8));

    const auto uncached = coordinator.find_files_to_categorize(root_dir, options, cached_paths, true);
    REQUIRE(uncached.size() == 1);
    CHECK(uncached.front().full_path == nested_file_utf8);

    const auto actual_files = coordinator.list_directory(root_dir, options);
    const auto files_to_sort = coordinator.compute_files_to_sort(root_dir, options, actual_files, categorized, true);
    REQUIRE(files_to_sort.size() == 1);
    CHECK(files_to_sort.front().file_path == Utils::path_to_utf8(root_file.parent_path()));
    CHECK(files_to_sort.front().file_name == Utils::path_to_utf8(root_file.filename()));
}

TEST_CASE("ResultsCoordinator respects filesystem Unicode equivalence without changing filenames") {
    TempDir root;
    const std::string cached_name = "caf\xc3\xa9.txt";
    const std::string disk_name = "cafe\xcc\x81.txt";
    write_file(root.path() / Utils::utf8_to_path(disk_name));
    LocalFsProvider provider;
    ResultsCoordinator coordinator(provider);
    const auto directory = Utils::path_to_utf8(root.path());
    const auto options = FileScanOptions::Files;
    const auto actual = coordinator.list_directory(directory, options);
    REQUIRE(actual.size() == 1);
    const std::vector<CategorizedFile> categorized = {
        CategorizedFile{directory, cached_name, FileType::File, "Documents", "Notes", 0}};

    for (bool full_paths : {false, true}) {
        const auto cached = coordinator.extract_file_names(categorized, full_paths);
        const auto uncached = coordinator.find_files_to_categorize(directory, options, cached, full_paths);
        const auto matched = coordinator.compute_files_to_sort(directory, options, actual, categorized, full_paths);
#if defined(__APPLE__)
        CHECK(uncached.empty());
        REQUIRE(matched.size() == 1);
        CHECK(matched.front().file_name == actual.front().file_name);
#else
        CHECK(uncached.size() == 1);
        CHECK(matched.empty());
#endif
    }
}

TEST_CASE("ResultsCoordinator matches Unicode cache names for cloud filesystem providers") {
    TempDir root;
    const std::string cached_name = "caf\xc3\xa9.txt";
    const std::string disk_name = "cafe\xcc\x81.txt";
    write_file(root.path() / Utils::utf8_to_path(disk_name));
    write_file(root.path() / "nested" / Utils::utf8_to_path(disk_name));
    const auto directory = Utils::path_to_utf8(root.path());
    const std::vector<CategorizedFile> categorized = {
        CategorizedFile{directory, cached_name, FileType::File, "Documents", "Notes", 0}};
    std::vector<std::unique_ptr<IStorageProvider>> providers;
    for (const std::string id : {"dropbox", "pcloud", "custom_sync"}) {
        providers.push_back(std::make_unique<CloudCompatibilityProvider>(
            id, id, std::vector<std::string>{id}));
    }
    providers.push_back(std::make_unique<CloudPathDetectorProvider>(
        "onedrive_detector", "onedrive", "OneDrive", std::vector<std::string>{"onedrive"}));

    for (const auto& provider : providers) {
        INFO(provider->id());
        ResultsCoordinator coordinator(*provider);
        for (bool full_paths : {false, true}) {
            const auto options = full_paths ? FileScanOptions::Files | FileScanOptions::Recursive
                                            : FileScanOptions::Files;
            const auto actual = coordinator.list_directory(directory, options);
            REQUIRE(actual.size() == (full_paths ? 2 : 1));
            const auto cached = coordinator.extract_file_names(categorized, full_paths);
            const auto uncached = coordinator.find_files_to_categorize(directory, options, cached, full_paths);
            const auto matched = coordinator.compute_files_to_sort(directory, options, actual, categorized, full_paths);
#if defined(__APPLE__)
            REQUIRE(uncached.size() == (full_paths ? 1 : 0));
            REQUIRE(matched.size() == 1);
            CHECK(matched.front().file_name == disk_name);
            CHECK(matched.front().file_path == directory);
            if (full_paths) {
                CHECK(Utils::utf8_to_path(uncached.front().full_path).parent_path() == root.path() / "nested");
            }
#else
            CHECK(uncached.size() == actual.size());
            CHECK(matched.empty());
#endif
        }
    }
}

TEST_CASE("ResultsCoordinator preserves literal Unicode identity for external providers") {
    ExternalProcessStorageProvider remote(StoragePluginManifest{}, "remote", "remote_instance", false);
    CloudCompatibilityProvider cloud("custom_sync", "Sync", {"sync"});
    ResultsCoordinator coordinator(cloud);
    coordinator.set_storage_provider(remote);
    const std::string composed = "caf\xc3\xa9.txt";
    const std::string decomposed = "cafe\xcc\x81.txt";
    CHECK(coordinator.cache_key(composed) == composed);
    CHECK(coordinator.cache_key(decomposed) == decomposed);
    const std::vector<CategorizedFile> categorized = {
        CategorizedFile{"/remote", composed, FileType::File, "Documents", "Notes", 0},
        CategorizedFile{"/remote", decomposed, FileType::File, "Documents", "Notes", 0}};
    CHECK(coordinator.extract_file_names(categorized, false).size() == 2);
    CHECK(coordinator.extract_file_names(categorized, true).size() == 2);
    coordinator.set_storage_provider(cloud);
#if defined(__APPLE__)
    CHECK(coordinator.cache_key(composed) == coordinator.cache_key(decomposed));
#else
    CHECK(coordinator.cache_key(composed) != coordinator.cache_key(decomposed));
#endif
}

TEST_CASE("DocumentTextAnalyzer handles UTF-8 filenames") {
    TempDir data_dir;
    const auto unicode_name = utf8_string(u8"東京_보고서.txt");
    const auto document_path = data_dir.path() / Utils::utf8_to_path(unicode_name);
    write_file(document_path);

    PromptCapturingLLM llm;
    DocumentTextAnalyzer analyzer;

    const auto result = analyzer.analyze(document_path, llm);

    CHECK(llm.last_prompt.find(unicode_name) != std::string::npos);
    CHECK(result.suggested_name == utf8_string(u8"시장_분석.txt"));
}

TEST_CASE("StorageProviderRegistry resolves the local filesystem provider by default") {
    StorageProviderRegistry registry;
    auto local_provider = std::make_shared<LocalFsProvider>();
    registry.register_builtin(local_provider);

    const auto detection = registry.detect(std::string());
    REQUIRE(detection.matched);
    CHECK(detection.provider_id == "local_fs");

    const auto resolved = registry.resolve_for(std::string());
    REQUIRE(resolved);
    CHECK(resolved->id() == "local_fs");
}

TEST_CASE("StorageProviderRegistry prefers available providers when confidence ties", "[storage-registry]") {
    constexpr int kSharedConfidence = 85;
    auto detector = std::make_shared<FixedDetectionStorageProvider>(StorageProviderDetection{
        .provider_id = "onedrive",
        .matched = true,
        .needs_additional_support = true,
        .confidence = kSharedConfidence,
        .detection_source = "installation_detector"
    });
    auto installed = std::make_shared<FixedDetectionStorageProvider>(StorageProviderDetection{
        .provider_id = "onedrive",
        .matched = true,
        .needs_additional_support = false,
        .confidence = kSharedConfidence,
        .detection_source = "installed_provider"
    });
    StorageProviderRegistry registry;
    registry.register_builtin(std::make_shared<LocalFsProvider>());
    SECTION("detector is registered first") {
        registry.register_builtin(detector);
        registry.register_builtin(installed);
    }
    SECTION("installed provider is registered first") {
        registry.register_builtin(installed);
        registry.register_builtin(detector);
    }
    const auto detection = registry.detect("fixture");
    REQUIRE(detection.matched);
    CHECK_FALSE(detection.needs_additional_support);
    CHECK(detection.provider_id == "onedrive");
    CHECK(detection.confidence == kSharedConfidence);
    CHECK(detection.detection_source == "installed_provider");
    CHECK(registry.resolve_for("fixture") == installed);
}

TEST_CASE("StorageProviderRegistry preserves confidence priority over availability", "[storage-registry]") {
    constexpr int kLowerConfidence = 85;
    constexpr int kHigherConfidence = 95;
    StorageProviderDetection detector_detection{
        .provider_id = "cloud",
        .matched = true,
        .needs_additional_support = true,
        .confidence = kLowerConfidence,
        .detection_source = "installation_detector"
    };
    StorageProviderDetection installed_detection{
        .provider_id = "cloud",
        .matched = true,
        .needs_additional_support = false,
        .confidence = kLowerConfidence,
        .detection_source = "installed_provider"
    };
    bool expect_available = false;
    SECTION("detector has higher confidence") {
        detector_detection.confidence = kHigherConfidence;
    }
    SECTION("installed provider has higher confidence") {
        installed_detection.confidence = kHigherConfidence;
        expect_available = true;
    }
    SECTION("higher-confidence installed provider does not match") {
        installed_detection.confidence = kHigherConfidence;
        installed_detection.matched = false;
    }
    StorageProviderRegistry registry;
    registry.register_builtin(std::make_shared<FixedDetectionStorageProvider>(installed_detection));
    registry.register_builtin(std::make_shared<FixedDetectionStorageProvider>(detector_detection));
    const auto expected = expect_available ? installed_detection : detector_detection;
    const auto detection = registry.detect("fixture");
    REQUIRE(detection.matched);
    CHECK(detection.needs_additional_support == expected.needs_additional_support);
    CHECK(detection.confidence == expected.confidence);
    CHECK(detection.detection_source == expected.detection_source);
}

TEST_CASE("StorageProviderRegistry detects cloud folders while resolving local fallback") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    StorageProviderRegistry registry;
    StoragePluginLoader loader;
    for (auto& provider : loader.create_detection_providers()) {
        registry.register_builtin(std::move(provider));
    }
    auto local_provider = std::make_shared<LocalFsProvider>();
    registry.register_builtin(local_provider);

    const std::string folder_path = "/Users/example/Dropbox - Work/Documents";
    const auto detection = registry.detect(folder_path);
    REQUIRE(detection.matched);
    CHECK(detection.provider_id == "dropbox");
    CHECK(detection.needs_additional_support);

    const auto resolved = registry.resolve_for(folder_path);
    REQUIRE(resolved);
    CHECK(resolved->id() == "local_fs");
}

TEST_CASE("StoragePluginManager persists installed plugins") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = create_signed_stub_storage_plugin_archive(
        archive_dir.path(), "mockcloud_compat", "MockCloud Compatibility", "mockcloud", "0.1.0");

    StoragePluginManager writer(config_dir.path().string(), {}, storage_package_test_keys());
    CHECK_FALSE(writer.is_installed("mockcloud_compat"));
    REQUIRE(writer.install_from_archive(archive_path));
    const auto manifest_path =
        StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string()) / "mockcloud_compat.json";
    CHECK(std::filesystem::exists(manifest_path));

    StoragePluginManager reader(config_dir.path().string());
    CHECK(reader.is_installed("mockcloud_compat"));
    const auto installed_ids = reader.installed_plugin_ids();
    REQUIRE(installed_ids.size() == 1);
    CHECK(installed_ids.front() == "mockcloud_compat");

    const auto plugin = reader.find_plugin_for_provider("mockcloud");
    REQUIRE(plugin.has_value());
    CHECK(plugin->id == "mockcloud_compat");
    CHECK(plugin->version == "0.1.0");
    CHECK(plugin->entry_point_kind == "external_process");
    CHECK(std::filesystem::exists(plugin->entry_point));
    CHECK(plugin->entry_point.find("packages/mockcloud_compat/0.1.0/") != std::string::npos);
}

TEST_CASE("StoragePluginLoader discovers plugin manifests from disk") {
    TempDir plugin_dir;

    const StoragePluginManifest manifest{.id = "network_drive_compat",
                                         .name = "Network Drive Compatibility",
                                         .description = "Adds compatibility helpers for mounted SMB and NFS shares.",
                                         .version = "0.2.0",
                                         .provider_ids = {"smb", "nfs"},
                                         .entry_point_kind = "external_process",
                                         .entry_point = "network_drive_compat"};
    REQUIRE(save_storage_plugin_manifest_to_file(manifest, plugin_dir.path() / "network_drive_compat.json"));

    StoragePluginLoader loader(plugin_dir.path());
    const auto discovered = loader.find_plugin("network_drive_compat");
    REQUIRE(discovered.has_value());
    CHECK(discovered->name == "Network Drive Compatibility");
    CHECK(discovered->version == "0.2.0");
    CHECK_FALSE(loader.supports_plugin(*discovered));

    const auto provider_manifest = loader.find_plugin_for_provider("smb");
    REQUIRE(provider_manifest.has_value());
    CHECK(provider_manifest->id == "network_drive_compat");
}

TEST_CASE("StoragePluginLoader backfills builtin entry points for legacy manifests") {
    TempDir plugin_dir;
    const auto legacy_manifest_path = plugin_dir.path() / "cloud_storage_compat.json";
    std::ofstream out(legacy_manifest_path);
    out << R"json({
  "id": "cloud_storage_compat",
  "name": "Cloud Storage Compatibility",
  "description": "Legacy manifest without entry point metadata.",
  "version": "1.0.0",
  "provider_ids": ["onedrive", "dropbox", "pcloud"]
})json";
    out.close();

    StoragePluginLoader loader(plugin_dir.path());
    const auto manifest = loader.find_plugin("cloud_storage_compat");
    REQUIRE(manifest.has_value());
    CHECK(manifest->entry_point_kind == "builtin_bundle");
    CHECK(manifest->entry_point == "cloud_storage_compat_bundle");
    CHECK(loader.supports_plugin(*manifest));
}

TEST_CASE("StoragePluginManager keeps legacy compatibility installations manageable without advertising them",
          "[storage-catalog]") {
    TempDir config_dir;
    StoragePluginManager manager(config_dir.path().string());
    const auto listed = [](const StoragePluginManager& current, const std::string& id) {
        const auto manifests = current.available_plugins();
        return std::any_of(manifests.begin(), manifests.end(), [&id](const auto& manifest) {
            return manifest.id == id;
        });
    };
    const bool commercial = PluginBuildConfig::commercial_plugin_actions_enabled();
    CHECK(listed(manager, "onedrive_storage_support") == commercial);
    CHECK(listed(manager, "cloud_storage_compat") == !commercial);
    REQUIRE(manager.find_plugin("cloud_storage_compat"));

    // Existing profiles still resolve and expose their installed compatibility
    // bundle for management, including after the app reloads its saved state.
    REQUIRE(manager.install("cloud_storage_compat"));
    CHECK(listed(manager, "cloud_storage_compat"));
    StoragePluginManager reloaded(config_dir.path().string());
    CHECK(reloaded.is_installed("cloud_storage_compat"));
    CHECK(listed(reloaded, "cloud_storage_compat"));
    const auto installed = reloaded.installed_plugin_manifests();
    REQUIRE(installed.size() == 1);
    CHECK(installed.front().id == "cloud_storage_compat");
    const auto providers = StoragePluginLoader().create_providers_for_installed_plugins(installed);
    CHECK(std::any_of(providers.begin(), providers.end(), [](const auto& provider) {
        return provider->id() == "dropbox";
    }));
    CHECK(std::any_of(providers.begin(), providers.end(), [](const auto& provider) {
        return provider->id() == "pcloud";
    }));

    REQUIRE(reloaded.uninstall("cloud_storage_compat"));
    CHECK(listed(reloaded, "cloud_storage_compat") == !commercial);
    CHECK(listed(reloaded, "onedrive_storage_support") == commercial);
}

TEST_CASE("StoragePluginManager rejects unsupported directory-backed plugin manifests") {
    TempDir config_dir;
    const auto manifest_dir = StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string());

    const StoragePluginManifest manifest{.id = "network_drive_compat",
                                         .name = "Network Drive Compatibility",
                                         .description = "Adds compatibility helpers for mounted SMB and NFS shares.",
                                         .version = "0.2.0",
                                         .provider_ids = {"smb", "nfs"},
                                         .entry_point_kind = "external_process",
                                         .entry_point = "network_drive_compat"};
    REQUIRE(save_storage_plugin_manifest_to_file(manifest, manifest_dir / "network_drive_compat.json"));

    StoragePluginManager plugin_manager(config_dir.path().string());
    const auto discovered = plugin_manager.find_plugin("network_drive_compat");
    REQUIRE(discovered.has_value());
    CHECK(discovered->version == "0.2.0");

    std::string error;
    CHECK_FALSE(plugin_manager.install("network_drive_compat", &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(plugin_manager.is_installed("network_drive_compat"));
}

TEST_CASE("StoragePluginManager installs supported external-process plugins") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir source_dir;
    const auto manifest_dir = StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string());
    const auto staged_binary = source_dir.path() / "mockcloud_compat";
    copy_file_with_permissions(storage_plugin_stub_path(), staged_binary);

    const StoragePluginManifest manifest{.id = "mockcloud_compat",
                                         .name = "MockCloud Compatibility",
                                         .description = "Test plugin backed by an external process stub.",
                                         .version = "0.1.0",
                                         .provider_ids = {"mockcloud"},
                                         .entry_point_kind = "external_process",
                                         .entry_point = staged_binary.string()};
    REQUIRE(save_storage_plugin_manifest_to_file(manifest, manifest_dir / "mockcloud_compat.json"));

    StoragePluginManager plugin_manager(config_dir.path().string());
    REQUIRE(plugin_manager.supports_plugin("mockcloud_compat"));
    REQUIRE(plugin_manager.install("mockcloud_compat"));
    CHECK(plugin_manager.is_installed("mockcloud_compat"));

    const auto installed_manifest = plugin_manager.find_plugin("mockcloud_compat");
    REQUIRE(installed_manifest.has_value());
    CHECK(installed_manifest->entry_point != staged_binary.string());
    CHECK(std::filesystem::exists(installed_manifest->entry_point));

    const auto package_dir = StoragePluginManager::package_directory_for_config_dir(config_dir.path().string()) /
                             "mockcloud_compat" / "0.1.0";
    CHECK(std::filesystem::exists(package_dir));
    CHECK(std::filesystem::exists(package_dir / staged_binary.filename()));
}

TEST_CASE("StoragePluginManager installs .aifsplugin archives with manifest and assets") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = archive_dir.path() / "mockcloud_compat.aifsplugin";
    const auto stub_payload = read_binary_file(storage_plugin_stub_path());
    const std::string manifest = R"json({
  "id": "mockcloud_archive",
  "name": "MockCloud Archive Plugin",
  "description": "Archive-installed plugin backed by the storage plugin stub.",
  "version": "0.2.0",
  "provider_ids": ["mockcloud"],
  "entry_point_kind": "external_process",
  "entry_point": "bin/mockcloud_plugin",
  "package_paths": ["bin/mockcloud_plugin"]
})json";
    create_signed_storage_plugin_archive(archive_path, manifest, {{"bin/mockcloud_plugin", stub_payload}});

    StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
    std::string installed_plugin_id;
    REQUIRE(plugin_manager.install_from_archive(archive_path, &installed_plugin_id));
    CHECK(installed_plugin_id == "mockcloud_archive");
    CHECK(plugin_manager.is_installed("mockcloud_archive"));

    const auto plugin = plugin_manager.find_plugin("mockcloud_archive");
    REQUIRE(plugin.has_value());
    CHECK(std::filesystem::exists(plugin->entry_point));
    CHECK(plugin->entry_point.find("packages/mockcloud_archive/0.2.0/bin/mockcloud_plugin") != std::string::npos);
    CHECK(plugin->verified_signer_key_id == kStoragePackageTestKeyId);

    StoragePluginLoader loader(StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string()));
    StorageProviderRegistry registry;
    registry.register_builtin(std::make_shared<LocalFsProvider>());
    for (auto& provider : loader.create_detection_providers()) {
        registry.register_builtin(std::move(provider));
    }
    for (auto& provider : loader.create_providers_for_installed_plugins(plugin_manager.installed_plugin_manifests())) {
        registry.register_builtin(std::move(provider));
    }

    TempDir data_dir;
    const auto cloud_dir = data_dir.path() / "MockCloud Archive";
    write_file(cloud_dir / "sample.txt");
    const auto resolved = registry.resolve_for(cloud_dir.string());
    REQUIRE(resolved);
    CHECK(resolved->id() == "mockcloud");
}

TEST_CASE("StoragePluginManager selects signed runtime-specific storage package paths and entitlement metadata") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = archive_dir.path() / "mockcloud_runtime.aifsplugin";
    const auto stub_payload = read_binary_file(storage_plugin_stub_path());
    const auto runtime_entry = std::string("bin/") + storage_plugin_current_platform() + "/" +
                               storage_plugin_current_architecture() + "/mockcloud_plugin";
    const std::string manifest = fmt::format(R"json({{
  "id": "mockcloud_runtime",
  "name": "MockCloud Runtime Plugin",
  "description": "Archive-installed plugin with runtime-specific connector paths.",
  "version": "0.3.0",
  "provider_ids": ["mockcloud"],
  "entry_point_kind": "external_process",
  "license_required": true,
  "product_id": "mockcloud_storage_support",
  "purchase_url": "https://plugins.example.invalid/mockcloud/buy",
  "runtimes": [
    {{
      "platforms": ["{}"],
      "architectures": ["{}"],
      "entry_point": "{}",
      "package_paths": ["{}"]
    }}
  ]
}})json",
                                             storage_plugin_current_platform(), storage_plugin_current_architecture(),
                                             runtime_entry, runtime_entry);
    create_signed_storage_plugin_archive(archive_path, manifest, {{runtime_entry, stub_payload}});

    StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
    std::string installed_plugin_id;
    REQUIRE(plugin_manager.install_from_archive(archive_path, &installed_plugin_id));
    CHECK(installed_plugin_id == "mockcloud_runtime");

    const auto plugin = plugin_manager.find_plugin("mockcloud_runtime");
    REQUIRE(plugin.has_value());
    CHECK(plugin->entry_point.find(runtime_entry) != std::string::npos);
    CHECK(plugin->license_required);
    CHECK(plugin->product_id == "mockcloud_storage_support");
    CHECK(plugin->purchase_url == "https://plugins.example.invalid/mockcloud/buy");
    CHECK(plugin->verified_signer_key_id == kStoragePackageTestKeyId);
}

#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
TEST_CASE("StoragePluginDialog activates Cloud Folder Tools before installation", "[onedrive][plugin-activation]") {
    if (!PluginBuildConfig::commercial_plugin_actions_enabled() || !PluginBuildConfig::remote_catalogs_enabled()) {
        SKIP("In-app licensed plugin activation or catalog installation is disabled in this build.");
    }

    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;
    ChatCompletionTestServer activation_server;
    const std::string catalog_url = "https://plugins.example.invalid/storage/catalog.json";
    const std::string package_url = "https://plugins.example.invalid/storage/cloud-folder-tools.aifsplugin";
    EnvVarGuard activation_url("AI_FILE_SORTER_PLUGIN_ACTIVATION_URL", activation_server.url());
    EnvVarGuard catalog_url_guard("AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL", catalog_url);
    const auto archive = archive_dir.path() / "cloud-folder-tools.aifsplugin";
    constexpr auto plugin_id = "onedrive_storage_support";
    const auto entitlement_service = std::make_shared<PluginEntitlementService>(
        config_dir.path(), std::vector<PluginEntitlementPublicKey>{
            {kStoragePackageTestKeyId, kStoragePackageTestPublicKey}});
    const auto manifest = find_storage_plugin_manifest(plugin_id);
    REQUIRE(manifest);
    const auto manifest_path = archive_dir.path() / "manifest.json";
    REQUIRE(save_storage_plugin_manifest_to_file(*manifest, manifest_path));
    auto manifest_json = QJsonDocument::fromJson(QByteArray::fromStdString(read_binary_file(manifest_path))).object();
    manifest_json.remove("remote_manifest_url");
    create_signed_storage_plugin_archive(archive, QJsonDocument(manifest_json).toJson().toStdString(), {});
    const auto package_bytes = read_binary_file(archive);
    manifest_json["package_download_url"] = QString::fromStdString(package_url);
    manifest_json["package_sha256"] = QString::fromStdString(sha256_hex(package_bytes));
    const auto catalog = QJsonDocument(QJsonObject{{"plugins", QJsonArray{manifest_json}}}).toJson().toStdString();
    auto download = [&](const std::string& url, const std::filesystem::path& destination,
                        StoragePluginPackageFetcher::ProgressCallback, StoragePluginPackageFetcher::CancelCheck) {
        if (url != catalog_url && url != package_url) {
            throw std::runtime_error("Unexpected storage plugin URL");
        }
        const auto& bytes = url == catalog_url ? catalog : package_bytes;
        std::ofstream output(destination, std::ios::binary);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };

    const auto device_id = QString::fromStdString(entitlement_service->device_id());
    const auto payload = QJsonDocument(QJsonObject{
        {"version", "aifs.entitlement.v1"}, {"license_id", "lic_test"}, {"device_id", device_id},
        {"issued_at", "2026-09-13T00:00:00Z"},
        {"entitlements", QJsonArray{QJsonObject{
            {"plugin_id", plugin_id}, {"product_id", plugin_id}, {"status", "active"}}}},
    }).toJson(QJsonDocument::Compact);
    const auto encoded = [](const QByteArray& bytes) {
        return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    };
    const auto receipt = QJsonDocument(QJsonObject{{"payload", encoded(payload)},
        {"signature", encoded(sign_storage_package_payload(payload))}, {"key_id", kStoragePackageTestKeyId}}).toJson();
    activation_server.respond = [&](const auto& request) -> ChatCompletionTestServer::Reply {
        if (request.json.value("license_key") == QStringLiteral("test-valid-key")) {
            return {200, receipt};
        }
        return {400, R"({"message":"The test key is invalid."})"};
    };

    const auto wait_until = [](const auto& complete) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!complete() && std::chrono::steady_clock::now() < deadline) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return complete();
    };
    auto manager = std::make_shared<StoragePluginManager>(
        config_dir.path().string(), download, storage_package_test_keys(), entitlement_service);
    StoragePluginDialog dialog(manager);
    auto* activate = dialog.findChild<QPushButton*>(QStringLiteral("activateStoragePluginLicense"));
    REQUIRE(activate);
    REQUIRE(wait_until([&] { return activate->isEnabled(); }));
    auto* obtain = dialog.findChild<QPushButton*>(QStringLiteral("obtainStoragePlugin"));
    REQUIRE(obtain);
    CHECK_FALSE(obtain->isHidden());
    CHECK(obtain->isEnabled());
    CHECK(obtain->text() == QStringLiteral("Get It"));
    CHECK_FALSE(obtain->icon().isNull());
    QPushButton* install = nullptr;
    for (auto* button : dialog.findChildren<QPushButton*>()) {
        if (button->text() == QStringLiteral("Install")) {
            install = button;
            break;
        }
    }
    REQUIRE(install);
    CHECK_FALSE(activate->isHidden());
    CHECK_FALSE(install->isEnabled());

    const auto enter_key = [&](const QString& key) {
        QTimer::singleShot(0, &dialog, [&dialog, key] {
            if (auto* prompt = dialog.findChild<QInputDialog*>()) {
                prompt->setTextValue(key);
                prompt->accept();
            }
        });
        activate->click();
    };
    QString rejection_message;
    QTimer dismiss_warning;
    QObject::connect(&dismiss_warning, &QTimer::timeout, &dialog, [&] {
        if (auto* warning = dialog.findChild<QMessageBox*>(); warning && warning->isVisible()) {
            rejection_message = warning->text();
            warning->accept();
        }
    });
    dismiss_warning.start(10);

    enter_key(QStringLiteral("test-invalid-key"));
    REQUIRE(wait_until([&] { return !rejection_message.isEmpty(); }));
    CHECK(rejection_message.contains(QStringLiteral("The test key is invalid.")));
    CHECK(activate->isEnabled());
    CHECK_FALSE(install->isEnabled());

    enter_key(QStringLiteral("  test-valid-key  "));
    REQUIRE(wait_until([&] { return install->isEnabled(); }));
    CHECK(activate->isHidden());
    CHECK_FALSE(obtain->isHidden());
    CHECK(obtain->isEnabled());
    CHECK(obtain->text() == QStringLiteral("Read more"));
    CHECK(obtain->icon().isNull());
    REQUIRE(activation_server.requests.size() == 2);
    const auto& request = activation_server.requests.back().json;
    CHECK(request.value("license_key") == QStringLiteral("test-valid-key"));
    CHECK(request.value("product_id") == QString::fromLatin1(plugin_id));
    CHECK(request.value("device_id") == device_id);
    CHECK(manager->has_required_entitlement(*manifest));

    install->click();
    REQUIRE(manager->is_installed(plugin_id));
    CHECK(manager->installed_plugin_manifests().size() == 1);
    CHECK(obtain->text() == QStringLiteral("Read more"));
}

TEST_CASE("StoragePluginManager activates a signed declarative OneDrive package", "[onedrive]") {
    TempDir config_dir;
    TempDir archive_dir;
    const auto archive = archive_dir.path() / "onedrive.aifsplugin";
    const std::string manifest = R"json({
  "id": "onedrive_storage_support",
  "name": "Cloud Folder Tools",
  "version": "1.0.0",
  "provider_ids": ["onedrive"],
  "entry_point_kind": "builtin_bundle",
  "entry_point": "onedrive_storage_bundle",
  "license_required": true,
  "product_id": "onedrive_storage_support",
  "platforms": ["macos", "windows", "linux"]
})json";
    constexpr auto plugin_id = "onedrive_storage_support";
    auto entitlement_service = std::make_shared<PluginEntitlementService>(
        config_dir.path(), std::vector<PluginEntitlementPublicKey>{
            {kStoragePackageTestKeyId, kStoragePackageTestPublicKey}});
    StoragePluginManager manager(config_dir.path().string(), {}, storage_package_test_keys(), entitlement_service);
    create_signed_storage_plugin_archive(archive, manifest, {});
    std::string error;
    CHECK_FALSE(manager.install_from_archive(archive, nullptr, &error));
    CHECK_THAT(error, Catch::Matchers::ContainsSubstring("entitlement"));
    CHECK(manager.installed_plugin_manifests().empty());

    const QByteArray entitlement = QJsonDocument(QJsonObject{
        {"version", "aifs.entitlement.v1"},
        {"license_id", "lic_test"},
        {"device_id", QString::fromStdString(entitlement_service->device_id())},
        {"issued_at", "2026-09-13T00:00:00Z"},
        {"offline_until", "2999-01-01T00:00:00Z"},
        {"entitlements", QJsonArray{QJsonObject{
            {"plugin_id", plugin_id}, {"product_id", plugin_id}, {"status", "active"}
        }}}
    }).toJson(QJsonDocument::Compact);
    REQUIRE(entitlement_service->store_receipt(entitlement, sign_storage_package_payload(entitlement),
                                               kStoragePackageTestKeyId));

#ifdef __linux__
    SECTION("Windows and macOS signed packages remain platform restricted") {
        auto restricted = QJsonDocument::fromJson(QByteArray::fromStdString(manifest)).object();
        restricted["platforms"] = QJsonArray{"windows", "macos"};
        create_signed_storage_plugin_archive(
            archive, QJsonDocument(restricted).toJson(QJsonDocument::Compact).toStdString(), {});
        CHECK_FALSE(manager.install_from_archive(archive, nullptr, &error));
        CHECK_THAT(error, Catch::Matchers::ContainsSubstring("platform"));
        CHECK(manager.installed_plugin_manifests().empty());
    }
#endif

    SECTION("additional signed files are rejected") {
        create_signed_storage_plugin_archive(archive, manifest, {{"connector", "unexpected payload"}});
        CHECK_FALSE(manager.install_from_archive(archive, nullptr, &error));
        CHECK_THAT(error, Catch::Matchers::ContainsSubstring("only its manifest"));
        CHECK(manager.installed_plugin_manifests().empty());
    }

    SECTION("only the authenticated package activates the in-app provider") {
        REQUIRE_FALSE(manager.is_installed(plugin_id));
        REQUIRE(manager.install_from_archive(archive, nullptr, &error));
        CHECK(manager.is_installed(plugin_id));
        const auto package_dir =
            StoragePluginManager::package_directory_for_config_dir(config_dir.path().string()) / plugin_id / "1.0.0";
        CHECK(std::filesystem::is_regular_file(package_dir / "bundle.aifsplugin"));
        CHECK(std::distance(std::filesystem::directory_iterator(package_dir), std::filesystem::directory_iterator()) == 1);

        StoragePluginManager reloaded(config_dir.path().string(), {}, storage_package_test_keys(), entitlement_service);
        const auto installed = reloaded.find_plugin(plugin_id);
        REQUIRE(installed.has_value());
        CHECK(installed->verified_signer_key_id == kStoragePackageTestKeyId);
        CHECK(installed->entry_point == "onedrive_storage_bundle");
        const auto providers = StoragePluginLoader().create_providers_for_installed_plugins(
            reloaded.installed_plugin_manifests());
        REQUIRE(providers.size() == 1);
        CHECK(providers.front()->id() == "onedrive");
        CHECK(dynamic_cast<NativeSyncStorageProvider*>(providers.front().get()) != nullptr);

        // Replacing the installed archive with a zip of the same manifest cannot unlock the provider.
        create_zip_archive(package_dir / "bundle.aifsplugin", {{"manifest.json", manifest}});
        REQUIRE(reloaded.reload());
        CHECK_FALSE(reloaded.is_installed(plugin_id));
        CHECK(reloaded.installed_plugin_manifests().empty());
    }

    SECTION("the new manifest enables Dropbox alongside the existing compatibility provider") {
        auto both = QJsonDocument::fromJson(QByteArray::fromStdString(manifest)).object();
        both["provider_ids"] = QJsonArray{NativeSyncStorageProvider::dropbox_provider_id(), "onedrive"};
        create_signed_storage_plugin_archive(
            archive, QJsonDocument(both).toJson(QJsonDocument::Compact).toStdString(), {});
        REQUIRE(manager.install("cloud_storage_compat"));
        REQUIRE(manager.install_from_archive(archive, nullptr, &error));

        const auto native_dropbox = manager.find_plugin_for_provider(NativeSyncStorageProvider::dropbox_provider_id());
        REQUIRE(native_dropbox);
        CHECK(native_dropbox->id == plugin_id);
        StorageProviderRegistry registry;
        for (auto& provider : StoragePluginLoader().create_providers_for_installed_plugins(
                 manager.installed_plugin_manifests())) {
            registry.register_builtin(std::move(provider));
        }
        CHECK(dynamic_cast<NativeSyncStorageProvider*>(registry.find_by_id("onedrive").get()) != nullptr);
        CHECK(dynamic_cast<NativeSyncStorageProvider*>(
                  registry.find_by_id(NativeSyncStorageProvider::dropbox_provider_id()).get()) != nullptr);
        CHECK(dynamic_cast<CloudCompatibilityProvider*>(registry.find_by_id("dropbox").get()) != nullptr);
    }
}
#endif

TEST_CASE("StoragePluginManager rejects unsigned and tampered storage plugin archives") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = archive_dir.path() / "mockcloud_invalid.aifsplugin";
    const auto stub_payload = read_binary_file(storage_plugin_stub_path());
    const std::string manifest = R"json({
  "id": "mockcloud_invalid",
  "name": "MockCloud Invalid Plugin",
  "description": "Invalid archive-installed plugin.",
  "version": "0.2.0",
  "provider_ids": ["mockcloud"],
  "entry_point_kind": "external_process",
  "entry_point": "bin/mockcloud_plugin",
  "package_paths": ["bin/mockcloud_plugin"]
})json";

    SECTION("unsigned") {
        create_zip_archive(archive_path, {{"manifest.json", manifest}, {"bin/mockcloud_plugin", stub_payload}});
        StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
        std::string error;
        CHECK_FALSE(plugin_manager.install_from_archive(archive_path, nullptr, &error));
        CHECK(error.find("signature") != std::string::npos);
    }

    SECTION("tampered manifest") {
        auto entries = signed_storage_plugin_entries(manifest, {{"bin/mockcloud_plugin", stub_payload}});
        for (auto& [name, payload] : entries) {
            if (name == "manifest.json") {
                payload += "\n ";
            }
        }
        create_zip_archive(archive_path, entries);
        StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
        std::string error;
        CHECK_FALSE(plugin_manager.install_from_archive(archive_path, nullptr, &error));
        CHECK(error.find("hash") != std::string::npos);
    }

    SECTION("tampered payload") {
        auto entries = signed_storage_plugin_entries(manifest, {{"bin/mockcloud_plugin", stub_payload}});
        for (auto& [name, payload] : entries) {
            if (name == "bin/mockcloud_plugin") {
                payload += "tampered";
            }
        }
        create_zip_archive(archive_path, entries);
        StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
        std::string error;
        CHECK_FALSE(plugin_manager.install_from_archive(archive_path, nullptr, &error));
        CHECK(error.find("hash") != std::string::npos);
    }

    SECTION("unknown key id") {
        create_signed_storage_plugin_archive(archive_path, manifest, {{"bin/mockcloud_plugin", stub_payload}},
                                             "unknown-storage-package-key");
        StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
        std::string error;
        CHECK_FALSE(plugin_manager.install_from_archive(archive_path, nullptr, &error));
        CHECK(error.find("untrusted") != std::string::npos);
    }
}

TEST_CASE("StoragePluginManager rejects unsafe storage plugin archive paths") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = archive_dir.path() / "unsafe_storage_plugin.aifsplugin";
    const auto stub_payload = read_binary_file(storage_plugin_stub_path());
    const std::string traversal_manifest = R"json({
  "id": "unsafe_storage_plugin",
  "name": "Unsafe Storage Plugin",
  "description": "Invalid archive path.",
  "version": "0.1.0",
  "provider_ids": ["mockcloud"],
  "entry_point_kind": "external_process",
  "entry_point": "../bin/mockcloud_plugin",
  "package_paths": ["bin/mockcloud_plugin"]
})json";
    create_signed_storage_plugin_archive(archive_path, traversal_manifest, {{"bin/mockcloud_plugin", stub_payload}});

    StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
    std::string error;
    CHECK_FALSE(plugin_manager.install_from_archive(archive_path, nullptr, &error));
    CHECK(error.find("relative path") != std::string::npos);
}

TEST_CASE("StoragePluginManager rejects signed storage plugin archives with missing entry points") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = archive_dir.path() / "missing_entry_point.aifsplugin";
    const std::string manifest = R"json({
  "id": "missing_entry_point",
  "name": "Missing Entry Point",
  "description": "Signed manifest without the referenced connector file.",
  "version": "0.1.0",
  "provider_ids": ["mockcloud"],
  "entry_point_kind": "external_process",
  "entry_point": "bin/missing_connector",
  "package_paths": ["bin/missing_connector"]
})json";
    create_signed_storage_plugin_archive(archive_path, manifest, {});

    StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
    std::string error;
    CHECK_FALSE(plugin_manager.install_from_archive(archive_path, nullptr, &error));
    CHECK(error.find("entry point") != std::string::npos);
}

TEST_CASE("StoragePluginManager installs plugins from remote manifests and archives") {
    if (!PluginBuildConfig::remote_catalogs_enabled()) {
        SUCCEED("Remote plugin catalogs are disabled for this build.");
        return;
    }

    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    const auto manifest_dir = StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string());

    const auto archive_path = config_dir.path() / "remotecloud_support.aifsplugin";
    const auto stub_payload = read_binary_file(storage_plugin_stub_path());
    const std::string package_manifest_url = "https://plugins.example.invalid/remotecloud/manifest.json";
    const std::string package_archive_url = "https://plugins.example.invalid/remotecloud/package.aifsplugin";
    const std::string remote_manifest = R"json({
  "id": "remotecloud_support",
  "name": "RemoteCloud Storage Support",
  "description": "Remote-installed plugin backed by an external helper.",
  "version": "1.2.0",
  "provider_ids": ["mockcloud"],
  "package_download_url": "https://plugins.example.invalid/remotecloud/package.aifsplugin",
  "package_sha256": "__PACKAGE_SHA__",
  "entry_point_kind": "external_process",
  "entry_point": "bin/remotecloud_plugin",
  "package_paths": ["bin/remotecloud_plugin"]
})json";
    std::string package_manifest = R"json({
  "id": "remotecloud_support",
  "name": "RemoteCloud Storage Support",
  "description": "Remote-installed plugin backed by an external helper.",
  "version": "1.2.0",
  "provider_ids": ["mockcloud"],
  "entry_point_kind": "external_process",
  "entry_point": "bin/remotecloud_plugin",
  "package_paths": ["bin/remotecloud_plugin"]
})json";
    create_signed_storage_plugin_archive(archive_path, package_manifest, {{"bin/remotecloud_plugin", stub_payload}});
    const auto archive_payload = read_binary_file(archive_path);
    const auto package_sha = sha256_hex(archive_payload);
    std::string resolved_remote_manifest = remote_manifest;
    const auto sha_marker = resolved_remote_manifest.find("__PACKAGE_SHA__");
    REQUIRE(sha_marker != std::string::npos);
    resolved_remote_manifest.replace(sha_marker, std::string("__PACKAGE_SHA__").size(), package_sha);

    const StoragePluginManifest seed_manifest{.id = "remotecloud_support",
                                              .name = "RemoteCloud Storage Support",
                                              .description = "Seed manifest that resolves to a remote package source.",
                                              .version = "0.0.0",
                                              .provider_ids = {"mockcloud"},
                                              .remote_manifest_url = package_manifest_url,
                                              .entry_point_kind = "external_process",
                                              .entry_point = "remotecloud_plugin"};
    REQUIRE(save_storage_plugin_manifest_to_file(seed_manifest, manifest_dir / "remotecloud_support.json"));

    auto download_fn = [package_manifest_url, package_archive_url, resolved_remote_manifest, archive_payload](
                           const std::string& url, const std::filesystem::path& destination,
                           StoragePluginPackageFetcher::ProgressCallback, StoragePluginPackageFetcher::CancelCheck) {
        std::filesystem::create_directories(destination.parent_path());
        std::ofstream out(destination, std::ios::binary | std::ios::trunc);
        if (url == package_manifest_url) {
            out << resolved_remote_manifest;
            return;
        }
        if (url == package_archive_url) {
            out.write(archive_payload.data(), static_cast<std::streamsize>(archive_payload.size()));
            return;
        }
        throw std::runtime_error("Unexpected remote plugin URL");
    };

    StoragePluginManager plugin_manager(config_dir.path().string(), download_fn, storage_package_test_keys());
    REQUIRE(plugin_manager.supports_plugin("remotecloud_support"));
    REQUIRE(plugin_manager.install("remotecloud_support"));
    CHECK(plugin_manager.is_installed("remotecloud_support"));

    const auto plugin = plugin_manager.find_plugin("remotecloud_support");
    REQUIRE(plugin.has_value());
    CHECK(plugin->version == "1.2.0");
    CHECK(std::filesystem::exists(plugin->entry_point));
    CHECK(plugin->entry_point.find("packages/remotecloud_support/1.2.0/bin/remotecloud_plugin") != std::string::npos);
}

TEST_CASE("StoragePluginManager installs builtin plugin ids from local archives") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = archive_dir.path() / "onedrive_storage_support.aifsplugin";
    const auto entry_point = packaged_stub_entry_point();
    const auto plugin_payload = read_binary_file(storage_plugin_stub_path());
    const std::string manifest = R"json({
  "id": "onedrive_storage_support",
  "name": "Cloud Folder Tools",
  "description": "Local archive install for the builtin OneDrive plugin id.",
  "version": "9.9.9",
  "provider_ids": ["onedrive"],
  "entry_point_kind": "external_process",
  "entry_point": ")json" + entry_point +
                                 R"json(",
  "package_paths": [")json" + entry_point +
                                 R"json("]
})json";
    create_signed_storage_plugin_archive(archive_path, manifest, {{entry_point, plugin_payload}});

    StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
    std::string installed_plugin_id;
    REQUIRE(plugin_manager.install_from_archive(archive_path, &installed_plugin_id));
    CHECK(installed_plugin_id == "onedrive_storage_support");

    const auto plugin = plugin_manager.find_plugin("onedrive_storage_support");
    REQUIRE(plugin.has_value());
    CHECK(plugin->version == "9.9.9");
    CHECK(std::filesystem::exists(plugin->entry_point));
}

TEST_CASE("StoragePluginManager rejects archive plugins for another runtime") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = archive_dir.path() / "foreign_runtime_plugin.aifsplugin";
    const auto stub_payload = read_binary_file(storage_plugin_stub_path());
    const std::string manifest = fmt::format(R"json({{
  "id": "foreign_runtime_plugin",
  "name": "Foreign Runtime Plugin",
  "description": "Archive install that targets a different runtime.",
  "version": "1.0.0",
  "provider_ids": ["mockcloud"],
  "platforms": ["{}"],
  "architectures": ["{}"],
  "entry_point_kind": "external_process",
  "entry_point": "bin/foreign_runtime_plugin",
  "package_paths": ["bin/foreign_runtime_plugin"]
}})json",
                                             alternate_platform_name(), alternate_architecture_name());
    create_signed_storage_plugin_archive(archive_path, manifest, {{"bin/foreign_runtime_plugin", stub_payload}});

    StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
    std::string error;
    CHECK_FALSE(plugin_manager.install_from_archive(archive_path, nullptr, &error));
    CHECK((error == "Plugin targets a different platform." || error == "Plugin targets a different CPU architecture."));
}

TEST_CASE("StoragePluginManager refreshes available plugins from a remote catalog") {
    if (!PluginBuildConfig::remote_catalogs_enabled()) {
        SUCCEED("Remote plugin catalogs are disabled for this build.");
        return;
    }

    TempDir config_dir;
    const std::string catalog_url = "https://plugins.example.invalid/storage/catalog.json";
    EnvVarGuard catalog_guard("AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL", catalog_url);
    const auto current_platform = storage_plugin_current_platform();
    const auto current_architecture = storage_plugin_current_architecture();
    const std::string catalog_json =
        fmt::format(R"json({{
  "plugins": [
    {{
      "id": "servercloud_support",
      "name": "ServerCloud Storage Support",
      "description": "Generic catalog entry.",
      "version": "1.5.0",
      "provider_ids": ["servercloud"],
      "remote_manifest_url": "https://plugins.example.invalid/storage/servercloud/generic-manifest.json",
      "entry_point_kind": "external_process",
      "entry_point": "servercloud_plugin"
    }},
    {{
      "id": "servercloud_support",
      "name": "ServerCloud Storage Support",
      "description": "Delivered from the remote plugin catalog.",
      "version": "2.0.0",
      "provider_ids": ["servercloud"],
      "platforms": ["{}"],
      "architectures": ["{}"],
      "remote_manifest_url": "https://plugins.example.invalid/storage/servercloud/manifest.json",
      "entry_point_kind": "external_process",
      "entry_point": "servercloud_plugin"
    }},
    {{
      "id": "servercloud_support",
      "name": "ServerCloud Storage Support",
      "description": "Wrong runtime variant.",
      "version": "9.9.9",
      "provider_ids": ["servercloud"],
      "platforms": ["{}"],
      "architectures": ["{}"],
      "remote_manifest_url": "https://plugins.example.invalid/storage/servercloud/foreign-manifest.json",
      "entry_point_kind": "external_process",
      "entry_point": "servercloud_plugin"
    }}
  ]
}})json",
                    current_platform, current_architecture, alternate_platform_name(), alternate_architecture_name());

    auto download_fn = [catalog_url, catalog_json](const std::string& url, const std::filesystem::path& destination,
                                                   StoragePluginPackageFetcher::ProgressCallback,
                                                   StoragePluginPackageFetcher::CancelCheck) {
        if (url != catalog_url) {
            throw std::runtime_error("Unexpected remote catalog URL");
        }
        std::filesystem::create_directories(destination.parent_path());
        std::ofstream out(destination, std::ios::binary | std::ios::trunc);
        out << catalog_json;
    };

    StoragePluginManager manager(config_dir.path().string(), download_fn);
    REQUIRE(manager.remote_catalog_configured());
    REQUIRE(manager.refresh_remote_catalog());

    const auto plugin = manager.find_plugin("servercloud_support");
    REQUIRE(plugin.has_value());
    CHECK(plugin->name == "ServerCloud Storage Support");
    CHECK(plugin->version == "2.0.0");
    CHECK(plugin->platforms == std::vector<std::string>{current_platform});
    CHECK(plugin->architectures == std::vector<std::string>{current_architecture});

    StoragePluginManager reloaded(config_dir.path().string(), download_fn);
    const auto cached_plugin = reloaded.find_plugin("servercloud_support");
    REQUIRE(cached_plugin.has_value());
    CHECK(cached_plugin->version == "2.0.0");
}

TEST_CASE("StoragePluginManager reports when a remote catalog lacks a matching runtime") {
    if (!PluginBuildConfig::remote_catalogs_enabled()) {
        SUCCEED("Remote plugin catalogs are disabled for this build.");
        return;
    }

    TempDir config_dir;
    const std::string catalog_url = "https://plugins.example.invalid/storage/catalog.json";
    EnvVarGuard catalog_guard("AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL", catalog_url);
    const std::string catalog_json = fmt::format(R"json({{
  "plugins": [
    {{
      "id": "servercloud_support",
      "name": "ServerCloud Storage Support",
      "description": "Only published for a foreign runtime.",
      "version": "2.0.0",
      "provider_ids": ["servercloud"],
      "platforms": ["{}"],
      "architectures": ["{}"],
      "remote_manifest_url": "https://plugins.example.invalid/storage/servercloud/manifest.json",
      "entry_point_kind": "external_process",
      "entry_point": "servercloud_plugin"
    }}
  ]
}})json",
                                                 alternate_platform_name(), alternate_architecture_name());

    auto download_fn = [catalog_url, catalog_json](const std::string& url, const std::filesystem::path& destination,
                                                   StoragePluginPackageFetcher::ProgressCallback,
                                                   StoragePluginPackageFetcher::CancelCheck) {
        if (url != catalog_url) {
            throw std::runtime_error("Unexpected remote catalog URL");
        }
        std::filesystem::create_directories(destination.parent_path());
        std::ofstream out(destination, std::ios::binary | std::ios::trunc);
        out << catalog_json;
    };

    StoragePluginManager manager(config_dir.path().string(), download_fn);
    REQUIRE(manager.remote_catalog_configured());

    std::string error;
    CHECK_FALSE(manager.refresh_remote_catalog(&error));
    CHECK(error == fmt::format("Plugin catalog does not contain any entries for this runtime ({}/{}).",
                               storage_plugin_current_platform(), storage_plugin_current_architecture()));
}

TEST_CASE("StoragePluginManager installs catalog plugins on demand") {
    if (!PluginBuildConfig::remote_catalogs_enabled()) {
        SUCCEED("Remote plugin catalogs are disabled for this build.");
        return;
    }

    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    const std::string catalog_url = "https://plugins.example.invalid/storage/catalog.json";
    const std::string manifest_url = "https://plugins.example.invalid/storage/servercloud/manifest.json";
    const std::string archive_url = "https://plugins.example.invalid/storage/servercloud/package.aifsplugin";
    EnvVarGuard catalog_guard("AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL", catalog_url);

    const auto archive_path = config_dir.path() / "servercloud_support.aifsplugin";
    const auto stub_payload = read_binary_file(storage_plugin_stub_path());
    const std::string archive_manifest = R"json({
  "id": "servercloud_support",
  "name": "ServerCloud Storage Support",
  "description": "Delivered from the remote plugin catalog.",
  "version": "2.1.0",
  "provider_ids": ["mockcloud"],
  "entry_point_kind": "external_process",
  "entry_point": "bin/servercloud_plugin",
  "package_paths": ["bin/servercloud_plugin"]
})json";
    create_signed_storage_plugin_archive(archive_path, archive_manifest, {{"bin/servercloud_plugin", stub_payload}});
    const auto archive_payload = read_binary_file(archive_path);
    const auto archive_sha = sha256_hex(archive_payload);

    const std::string catalog_json =
        fmt::format(R"json({{
  "plugins": [
    {{
      "id": "servercloud_support",
      "name": "ServerCloud Storage Support",
      "description": "Delivered from the remote plugin catalog.",
      "version": "2.1.0",
      "provider_ids": ["mockcloud"],
      "platforms": ["{}"],
      "architectures": ["{}"],
      "remote_manifest_url": "{}",
      "entry_point_kind": "external_process",
      "entry_point": "servercloud_plugin"
    }},
    {{
      "id": "servercloud_support",
      "name": "ServerCloud Storage Support",
      "description": "Foreign runtime variant.",
      "version": "3.0.0",
      "provider_ids": ["mockcloud"],
      "platforms": ["{}"],
      "architectures": ["{}"],
      "remote_manifest_url": "https://plugins.example.invalid/storage/servercloud/foreign-manifest.json",
      "entry_point_kind": "external_process",
      "entry_point": "servercloud_plugin"
    }}
  ]
}})json",
                    storage_plugin_current_platform(), storage_plugin_current_architecture(), manifest_url,
                    alternate_platform_name(), alternate_architecture_name());
    const std::string remote_manifest =
        fmt::format(R"json({{
  "id": "servercloud_support",
  "name": "ServerCloud Storage Support",
  "description": "Delivered from the remote plugin catalog.",
  "version": "2.1.0",
  "provider_ids": ["mockcloud"],
  "platforms": ["{}"],
  "architectures": ["{}"],
  "remote_manifest_url": "{}",
  "package_download_url": "{}",
  "package_sha256": "{}",
  "entry_point_kind": "external_process",
  "entry_point": "bin/servercloud_plugin",
  "package_paths": ["bin/servercloud_plugin"]
}})json",
                    storage_plugin_current_platform(), storage_plugin_current_architecture(), manifest_url, archive_url,
                    archive_sha);

    auto download_fn = [catalog_url, manifest_url, archive_url, catalog_json, remote_manifest, archive_payload](
                           const std::string& url, const std::filesystem::path& destination,
                           StoragePluginPackageFetcher::ProgressCallback, StoragePluginPackageFetcher::CancelCheck) {
        std::filesystem::create_directories(destination.parent_path());
        std::ofstream out(destination, std::ios::binary | std::ios::trunc);
        if (url == catalog_url) {
            out << catalog_json;
            return;
        }
        if (url == manifest_url) {
            out << remote_manifest;
            return;
        }
        if (url == archive_url) {
            out.write(archive_payload.data(), static_cast<std::streamsize>(archive_payload.size()));
            return;
        }
        throw std::runtime_error("Unexpected remote catalog/plugin URL");
    };

    StoragePluginManager manager(config_dir.path().string(), download_fn, storage_package_test_keys());
    REQUIRE(manager.refresh_remote_catalog());
    REQUIRE(manager.install("servercloud_support"));
    CHECK(manager.is_installed("servercloud_support"));

    const auto plugin = manager.find_plugin("servercloud_support");
    REQUIRE(plugin.has_value());
    CHECK(plugin->version == "2.1.0");
    CHECK(std::filesystem::exists(plugin->entry_point));
}

TEST_CASE("StoragePluginManager updates installed plugins from remote manifests") {
    if (!PluginBuildConfig::remote_catalogs_enabled()) {
        SUCCEED("Remote plugin catalogs are disabled for this build.");
        return;
    }

    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    const auto manifest_dir = StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string());

    const std::string package_manifest_url = "https://plugins.example.invalid/remotecloud/manifest.json";
    const std::string archive_v1_url = "https://plugins.example.invalid/remotecloud/package-v1.aifsplugin";
    const std::string archive_v2_url = "https://plugins.example.invalid/remotecloud/package-v2.aifsplugin";

    const auto archive_v1_path = config_dir.path() / "remotecloud_support-v1.aifsplugin";
    const auto archive_v2_path = config_dir.path() / "remotecloud_support-v2.aifsplugin";
    const auto stub_payload = read_binary_file(storage_plugin_stub_path());
    create_signed_storage_plugin_archive(archive_v1_path,
                                         R"json({
  "id": "remotecloud_support",
  "name": "RemoteCloud Storage Support",
  "description": "Version 1.0.0",
  "version": "1.0.0",
  "provider_ids": ["mockcloud"],
  "entry_point_kind": "external_process",
  "entry_point": "bin/remotecloud_plugin",
  "package_paths": ["bin/remotecloud_plugin"]
})json",
                                         {{"bin/remotecloud_plugin", stub_payload}});
    create_signed_storage_plugin_archive(archive_v2_path,
                                         R"json({
  "id": "remotecloud_support",
  "name": "RemoteCloud Storage Support",
  "description": "Version 1.3.0",
  "version": "1.3.0",
  "provider_ids": ["mockcloud"],
  "entry_point_kind": "external_process",
  "entry_point": "bin/remotecloud_plugin",
  "package_paths": ["bin/remotecloud_plugin"]
})json",
                                         {{"bin/remotecloud_plugin", stub_payload + "v2"}});
    const auto archive_v1_payload = read_binary_file(archive_v1_path);
    const auto archive_v2_payload = read_binary_file(archive_v2_path);
    const auto archive_v1_sha = sha256_hex(archive_v1_payload);
    const auto archive_v2_sha = sha256_hex(archive_v2_payload);

    const StoragePluginManifest seed_manifest{.id = "remotecloud_support",
                                              .name = "RemoteCloud Storage Support",
                                              .description = "Seed manifest that resolves to a remote package source.",
                                              .version = "0.0.0",
                                              .provider_ids = {"mockcloud"},
                                              .remote_manifest_url = package_manifest_url,
                                              .entry_point_kind = "external_process",
                                              .entry_point = "remotecloud_plugin"};
    REQUIRE(save_storage_plugin_manifest_to_file(seed_manifest, manifest_dir / "remotecloud_support.json"));

    std::string current_remote_manifest = fmt::format(R"json({{
  "id": "remotecloud_support",
  "name": "RemoteCloud Storage Support",
  "description": "Version 1.0.0",
  "version": "1.0.0",
  "provider_ids": ["mockcloud"],
  "package_download_url": "{}",
  "package_sha256": "{}",
  "entry_point_kind": "external_process",
  "entry_point": "bin/remotecloud_plugin",
  "package_paths": ["bin/remotecloud_plugin"]
}})json",
                                                      archive_v1_url, archive_v1_sha);

    auto download_fn = [&current_remote_manifest, package_manifest_url, archive_v1_url, archive_v2_url,
                        archive_v1_payload, archive_v2_payload](
                           const std::string& url, const std::filesystem::path& destination,
                           StoragePluginPackageFetcher::ProgressCallback, StoragePluginPackageFetcher::CancelCheck) {
        std::filesystem::create_directories(destination.parent_path());
        std::ofstream out(destination, std::ios::binary | std::ios::trunc);
        if (url == package_manifest_url) {
            out << current_remote_manifest;
            return;
        }
        if (url == archive_v1_url) {
            out.write(archive_v1_payload.data(), static_cast<std::streamsize>(archive_v1_payload.size()));
            return;
        }
        if (url == archive_v2_url) {
            out.write(archive_v2_payload.data(), static_cast<std::streamsize>(archive_v2_payload.size()));
            return;
        }
        throw std::runtime_error("Unexpected remote plugin URL");
    };

    StoragePluginManager plugin_manager(config_dir.path().string(), download_fn, storage_package_test_keys());
    REQUIRE(plugin_manager.install("remotecloud_support"));
    REQUIRE(plugin_manager.is_installed("remotecloud_support"));
    CHECK(plugin_manager.can_check_for_updates());
    CHECK_FALSE(plugin_manager.can_update("remotecloud_support"));

    current_remote_manifest = fmt::format(R"json({{
  "id": "remotecloud_support",
  "name": "RemoteCloud Storage Support",
  "description": "Version 1.3.0",
  "version": "1.3.0",
  "provider_ids": ["mockcloud"],
  "package_download_url": "{}",
  "package_sha256": "{}",
  "entry_point_kind": "external_process",
  "entry_point": "bin/remotecloud_plugin",
  "package_paths": ["bin/remotecloud_plugin"]
}})json",
                                          archive_v2_url, archive_v2_sha);

    REQUIRE(plugin_manager.refresh_remote_catalog());
    CHECK(plugin_manager.can_update("remotecloud_support"));

    REQUIRE(plugin_manager.update("remotecloud_support"));
    const auto plugin = plugin_manager.find_plugin("remotecloud_support");
    REQUIRE(plugin.has_value());
    CHECK(plugin->version == "1.3.0");
    CHECK(std::filesystem::exists(plugin->entry_point));
    CHECK(plugin->entry_point.find("packages/remotecloud_support/1.3.0/bin/remotecloud_plugin") != std::string::npos);
}

TEST_CASE("StoragePluginManager rejects plugin archives without manifest.json") {
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = archive_dir.path() / "broken_plugin.aifsplugin";
    create_zip_archive(archive_path, {{"README.txt", "missing manifest"}});

    StoragePluginManager plugin_manager(config_dir.path().string());
    std::string error;
    CHECK_FALSE(plugin_manager.install_from_archive(archive_path, nullptr, &error));
    CHECK(error.find("manifest.json") != std::string::npos);
}

TEST_CASE("StorageProviderRegistry resolves installed cloud provider ahead of local fallback") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;

    const auto archive_path = create_signed_stub_storage_plugin_archive(
        archive_dir.path(), "mockcloud_compat", "MockCloud Compatibility", "mockcloud", "0.1.0");
    StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
    REQUIRE(plugin_manager.install_from_archive(archive_path));
    StoragePluginLoader loader(StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string()));

    StorageProviderRegistry registry;
    auto local_provider = std::make_shared<LocalFsProvider>();
    registry.register_builtin(local_provider);
    for (auto& provider : loader.create_detection_providers()) {
        registry.register_builtin(std::move(provider));
    }
    for (auto& provider : loader.create_providers_for_installed_plugins(plugin_manager.installed_plugin_manifests())) {
        registry.register_builtin(std::move(provider));
    }

    const std::string folder_path = "/Users/example/MockCloud Documents";
    const auto detection = registry.detect(folder_path);
    REQUIRE(detection.matched);
    CHECK(detection.provider_id == "mockcloud");
    CHECK_FALSE(detection.needs_additional_support);
    CHECK(detection.detection_source == "path_heuristic");

    const auto resolved = registry.resolve_for(folder_path);
    REQUIRE(resolved);
    CHECK(resolved->id() == "mockcloud");
}

TEST_CASE("UndoManager rejects external-process restores when revision metadata changed") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    EnvVarGuard revision_guard("AIFS_STORAGE_STUB_OMIT_REVISION", std::nullopt);
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;
    TempDir data_dir;

    const auto archive_path = create_signed_stub_storage_plugin_archive(
        archive_dir.path(), "mockcloud_compat", "MockCloud Compatibility", "mockcloud", "0.1.0");
    StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
    REQUIRE(plugin_manager.install_from_archive(archive_path));

    StoragePluginLoader loader(StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string()));
    StorageProviderRegistry registry;
    registry.register_builtin(std::make_shared<LocalFsProvider>());
    for (auto& provider : loader.create_detection_providers()) {
        registry.register_builtin(std::move(provider));
    }
    for (auto& provider : loader.create_providers_for_installed_plugins(plugin_manager.installed_plugin_manifests())) {
        registry.register_builtin(std::move(provider));
    }

    const auto cloud_dir = data_dir.path() / "MockCloud Documents";
    const auto source = cloud_dir / "report.docx";
    const auto destination = cloud_dir / "Sorted" / "report.docx";
    write_file(source);
    std::ofstream(source, std::ios::binary) << "original";

    auto provider = registry.resolve_for(cloud_dir.string());
    REQUIRE(provider);
    REQUIRE(provider->id() == "mockcloud");

    const auto move_result = provider->move_entry(source.string(), destination.string());
    REQUIRE(move_result.success);
    const auto moved_status = provider->inspect_path(destination.string());
    REQUIRE_FALSE(moved_status.revision_token.empty());
    REQUIRE(moved_status.revision_token == move_result.metadata.revision_token);

    const auto undo_dir = (cloud_dir / ".undo").string();
    UndoManager writer(undo_dir, &registry);
    REQUIRE(writer.save_plan(cloud_dir.string(), provider->id(),
                             {UndoManager::Entry{source.string(), destination.string(), move_result.metadata.size_bytes,
                                                 move_result.metadata.mtime, moved_status.stable_identity,
                                                 move_result.metadata.revision_token}},
                             nullptr));

    UndoManager reader(undo_dir, &registry);
    const auto plan_path = reader.latest_plan_path();
    REQUIRE(plan_path.has_value());

    SECTION("Same-size edit changes the revision") {
        const auto old_time = std::filesystem::last_write_time(destination);
        std::ofstream(destination, std::ios::binary) << "modified";
        std::filesystem::last_write_time(destination, old_time + std::chrono::seconds(10));

        const auto undo_result = reader.undo_plan(*plan_path);
        CHECK(undo_result.restored == 0);
        CHECK(undo_result.skipped == 1);
        CHECK(undo_result.details.join('\n').contains("Revision mismatch"));
        CHECK(std::filesystem::exists(destination));
    }

    SECTION("Previously recorded revision becomes unavailable") {
        EnvVarGuard unavailable_revision("AIFS_STORAGE_STUB_OMIT_REVISION", std::string("1"));
        const auto undo_result = reader.undo_plan(*plan_path);
        CHECK(undo_result.restored == 0);
        CHECK(undo_result.skipped == 1);
        CHECK(undo_result.details.join('\n').contains("Could not verify revision"));
        CHECK(std::filesystem::exists(destination));
    }

    SECTION("Unchanged revision allows undo") {
        const auto undo_result = reader.undo_plan(*plan_path);
        CHECK(undo_result.restored == 1);
        CHECK(std::filesystem::exists(source));
    }
}

TEST_CASE("External storage undo verifies contents after hydration changes metadata", "[storage-plugin]") {
    QtAppContext qt;
    TempDir temp;
    EnvVarGuard content_mode("AIFS_STORAGE_STUB_CONTENT_REVISIONS", std::string("capture"));
    auto provider = std::make_shared<ExternalProcessStorageProvider>(
        StoragePluginManifest{.entry_point = Utils::path_to_utf8(storage_plugin_stub_path())},
        "mockcloud", "mockcloud", false);
    StorageProviderRegistry registry;
    registry.register_builtin(provider);

    const auto source = temp.path() / "source.txt";
    const auto destination = temp.path() / "destination.txt";
    const auto source_text = Utils::path_to_utf8(source);
    const auto destination_text = Utils::path_to_utf8(destination);
    std::ofstream(source, std::ios::binary) << "original";
    const auto moved = provider->move_entry(source_text, destination_text);
    REQUIRE(moved.success);
    REQUIRE(moved.metadata.revision_token.starts_with("fixture:sha256:"));
    CHECK_FALSE(provider->capabilities().should_relax_undo_mtime_validation);

    UndoManager manager(Utils::path_to_utf8(temp.path() / "undo"), &registry);
    REQUIRE(manager.save_plan(Utils::path_to_utf8(temp.path()), provider->id(),
                              {UndoManager::Entry{source_text, destination_text, moved.metadata.size_bytes,
                                                  moved.metadata.mtime, moved.metadata.stable_identity,
                                                  moved.metadata.revision_token}}, nullptr));
    const auto plan = manager.latest_plan_path();
    REQUIRE(plan.has_value());
    const auto moved_time = std::filesystem::last_write_time(destination);

    SECTION("Rehydration with the same contents permits undo") {
        EnvVarGuard rehydrated("AIFS_STORAGE_STUB_CONTENT_REVISIONS", std::string("rehydrated"));
        std::filesystem::last_write_time(destination, moved_time + std::chrono::seconds(10));
        CHECK(provider->inspect_path(destination_text).stable_identity != moved.metadata.stable_identity);
        CHECK(manager.undo_plan(*plan).restored == 1);
        CHECK(read_binary_file(source) == "original");
    }
    SECTION("An equal-length edit with a preserved write time blocks undo") {
        std::ofstream(destination, std::ios::binary) << "modified";
        std::filesystem::last_write_time(destination, moved_time);
        CHECK(manager.undo_plan(*plan).skipped == 1);
        CHECK(read_binary_file(destination) == "modified");
    }
    SECTION("Unavailable contents block undo") {
        EnvVarGuard unavailable("AIFS_STORAGE_STUB_CONTENT_REVISIONS", std::string("unavailable"));
        CHECK(manager.undo_plan(*plan).skipped == 1);
        CHECK(read_binary_file(destination) == "original");
    }
    SECTION("A legacy connector cannot validate a saved content token") {
        EnvVarGuard legacy("AIFS_STORAGE_STUB_CONTENT_REVISIONS", std::nullopt);
        CHECK(manager.undo_plan(*plan).skipped == 1);
        CHECK(read_binary_file(destination) == "original");
    }
}

TEST_CASE("External storage listings preserve project protection and scan errors", "[storage-plugin]") {
    QtAppContext qt;
    TempDir temp;
    ExternalProcessStorageProvider provider(
        StoragePluginManifest{.entry_point = Utils::path_to_utf8(storage_plugin_stub_path())},
        "mockcloud", "mockcloud", false);
    const auto root = temp.path();
    const auto repo = root / "nested" / "repository";
    write_file(repo / ".git" / "config");
    write_file(repo / "README.txt");
    write_file(root / "python" / "pyproject.toml");
    write_file(root / "python" / "module.py");
    write_file(root / "nested" / "ordinary.txt");
    std::filesystem::create_directory(root / "empty");

    const auto files = FileScanOptions::Files | FileScanOptions::Recursive | FileScanOptions::HiddenFiles;
    const auto entries = provider.list_directory(Utils::path_to_utf8(root), files);
    REQUIRE(entries.size() == 1);
    CHECK(entries.front().file_name == "ordinary.txt");
    CHECK(provider.list_directory(Utils::path_to_utf8(repo), files).empty());
    CHECK(provider.list_directory(Utils::path_to_utf8(root / "empty"), files).empty());

    const auto directories = provider.list_directory(
        Utils::path_to_utf8(repo.parent_path()), FileScanOptions::Directories);
    CHECK(directories.empty());
    for (const auto& path : {root / "missing", repo / "README.txt"}) {
        CHECK_THROWS_WITH(provider.list_directory(Utils::path_to_utf8(path), files),
                          Catch::Matchers::ContainsSubstring("scan_failed: Fixture directory cannot be enumerated."));
    }
}

TEST_CASE("StorageProviderRegistry resolves installed external process provider") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir source_dir;
    const auto manifest_dir = StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string());
    const auto staged_binary = source_dir.path() / "mockcloud_compat";
    copy_file_with_permissions(storage_plugin_stub_path(), staged_binary);

    const StoragePluginManifest manifest{.id = "mockcloud_compat",
                                         .name = "MockCloud Compatibility",
                                         .description = "Test plugin backed by an external process stub.",
                                         .version = "0.1.0",
                                         .provider_ids = {"mockcloud"},
                                         .entry_point_kind = "external_process",
                                         .entry_point = staged_binary.string()};
    REQUIRE(save_storage_plugin_manifest_to_file(manifest, manifest_dir / "mockcloud_compat.json"));

    StoragePluginLoader loader(manifest_dir);
    StoragePluginManager plugin_manager(config_dir.path().string());
    REQUIRE(plugin_manager.install("mockcloud_compat"));
    std::filesystem::remove(staged_binary);

    TempDir data_dir;
    const auto cloud_dir = data_dir.path() / "MockCloud Documents";
    write_file(cloud_dir / "sample.txt");

    StorageProviderRegistry registry;
    registry.register_builtin(std::make_shared<LocalFsProvider>());
    for (auto& provider : loader.create_detection_providers()) {
        registry.register_builtin(std::move(provider));
    }
    for (auto& provider : loader.create_providers_for_installed_plugins(plugin_manager.installed_plugin_manifests())) {
        registry.register_builtin(std::move(provider));
    }

    const auto detection = registry.detect(cloud_dir.string());
    REQUIRE(detection.matched);
    CHECK(detection.provider_id == "mockcloud");
    CHECK_FALSE(detection.needs_additional_support);

    const auto resolved = registry.resolve_for(cloud_dir.string());
    REQUIRE(resolved);
    CHECK(resolved->id() == "mockcloud");

    const auto entries = resolved->list_directory(cloud_dir.string(), FileScanOptions::Files);
    REQUIRE(entries.size() == 1);
    CHECK(entries.front().file_name == "sample.txt");

    const auto original_path = cloud_dir / "sample.txt";
    const auto moved_path = cloud_dir / "sorted" / "sample.txt";
    const auto move_result = resolved->move_entry(original_path.string(), moved_path.string());
    CHECK(move_result.success);
    CHECK(std::filesystem::exists(moved_path));

    const auto undo_result = resolved->undo_move(original_path.string(), moved_path.string());
    CHECK(undo_result.success);
    CHECK(std::filesystem::exists(original_path));
}

TEST_CASE("StorageProviderRegistry resolves installed OneDrive external connector", "[onedrive][storage-registry]") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir archive_dir;
    TempDir onedrive_root;
    EnvVarGuard onedrive_guard("OneDrive", onedrive_root.path().string());

    const auto archive_path = create_signed_stub_storage_plugin_archive(
        archive_dir.path(), "onedrive_storage_support", "Cloud Folder Tools", "onedrive", "9.9.9");
    StoragePluginManager plugin_manager(config_dir.path().string(), {}, storage_package_test_keys());
    REQUIRE(plugin_manager.install_from_archive(archive_path));

    const auto plugin = plugin_manager.find_plugin("onedrive_storage_support");
    REQUIRE(plugin.has_value());
    CHECK(plugin->entry_point_kind == "external_process");
    CHECK(std::filesystem::exists(plugin->entry_point));
    CHECK(plugin->entry_point.find("packages/onedrive_storage_support/9.9.9/") != std::string::npos);

    StoragePluginLoader loader(StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string()));
    StorageProviderRegistry registry;
    registry.register_builtin(std::make_shared<LocalFsProvider>());
    for (auto& provider : loader.create_detection_providers()) {
        registry.register_builtin(std::move(provider));
    }
    for (auto& provider : loader.create_providers_for_installed_plugins(plugin_manager.installed_plugin_manifests())) {
        registry.register_builtin(std::move(provider));
    }

    const auto detection = registry.detect(onedrive_root.path().string());
    REQUIRE(detection.matched);
    CHECK(detection.provider_id == "onedrive");
    CHECK_FALSE(detection.needs_additional_support);
    CHECK(detection.detection_source == "path_heuristic");

    const auto resolved = registry.resolve_for(onedrive_root.path().string());
    REQUIRE(resolved);
    CHECK(resolved->id() == "onedrive");

    const auto locked_file = onedrive_root.path() / "~$draft.docx";
    const auto destination = onedrive_root.path() / "Sorted" / "draft.docx";
    write_file(locked_file);
    const auto preflight = resolved->preflight_move(locked_file.string(), destination.string());
    CHECK_FALSE(preflight.allowed);
    CHECK(preflight.sync_locked);
    CHECK(preflight.should_retry);
    const auto failed = resolved->move_entry(locked_file.string(), destination.string());
    CHECK_FALSE(failed.success);
    CHECK(failed.skipped);
    CHECK(failed.message == "Fixture file is still locked.");
}

TEST_CASE("StoragePluginManager uninstalls packaged external-process plugins") {
    EnvVarGuard platform_guard("QT_QPA_PLATFORM", std::string("offscreen"));
    QtAppContext qt;
    TempDir config_dir;
    TempDir source_dir;
    const auto manifest_dir = StoragePluginManager::manifest_directory_for_config_dir(config_dir.path().string());
    const auto staged_binary = source_dir.path() / "mockcloud_compat";
    copy_file_with_permissions(storage_plugin_stub_path(), staged_binary);

    const StoragePluginManifest manifest{.id = "mockcloud_compat",
                                         .name = "MockCloud Compatibility",
                                         .description = "Test plugin backed by an external process stub.",
                                         .version = "0.1.0",
                                         .provider_ids = {"mockcloud"},
                                         .entry_point_kind = "external_process",
                                         .entry_point = staged_binary.string()};
    REQUIRE(save_storage_plugin_manifest_to_file(manifest, manifest_dir / "mockcloud_compat.json"));

    StoragePluginManager plugin_manager(config_dir.path().string());
    REQUIRE(plugin_manager.install("mockcloud_compat"));

    const auto package_root =
        StoragePluginManager::package_directory_for_config_dir(config_dir.path().string()) / "mockcloud_compat";
    REQUIRE(std::filesystem::exists(manifest_dir / "mockcloud_compat.json"));
    REQUIRE(std::filesystem::exists(package_root));

    REQUIRE(plugin_manager.uninstall("mockcloud_compat"));
    CHECK_FALSE(plugin_manager.is_installed("mockcloud_compat"));
    CHECK_FALSE(std::filesystem::exists(manifest_dir / "mockcloud_compat.json"));
    CHECK_FALSE(std::filesystem::exists(package_root));
}

TEST_CASE("Storage plugin installation and process execution preserve Unicode native paths", "[unicode-boundaries]")
{
    QtAppContext qt;
    TempDir temp;
    const auto root = temp.path() / Utils::utf8_to_path("profil été Иван 東京");
    const auto config = root / "configuration";
    const auto archives = root / "archives";
    const auto cloud = root / "MockCloud Documents";
    std::filesystem::create_directories(archives);
    const auto archive = create_signed_stub_storage_plugin_archive(
        archives, "mockcloud_compat", "MockCloud Compatibility", "mockcloud", "0.1.0");
    StoragePluginManager manager(Utils::path_to_utf8(config), {}, storage_package_test_keys());
    std::string error;
    REQUIRE(manager.install_from_archive(archive, nullptr, &error));
    const auto installed = manager.find_plugin("mockcloud_compat");
    REQUIRE(installed);
    CHECK(std::filesystem::is_regular_file(Utils::utf8_to_path(installed->entry_point)));
    CHECK(std::filesystem::is_regular_file(
        StoragePluginManager::manifest_directory_for_config_dir(Utils::path_to_utf8(config)) / "mockcloud_compat.json"));
    const auto source = cloud / Utils::utf8_to_path("contrat_Счета.txt");
    const auto destination = cloud / Utils::utf8_to_path("trié") / source.filename();
    write_file(source);
    ExternalProcessStorageProvider provider(*installed, "mockcloud", "unicode-test", false);
    const auto moved = provider.move_entry(Utils::path_to_utf8(source), Utils::path_to_utf8(destination));
    INFO(moved.message);
    CHECK(moved.success);
    CHECK(std::filesystem::is_regular_file(destination));
    CHECK_FALSE(std::filesystem::exists(source));
}
