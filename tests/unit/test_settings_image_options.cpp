#include <catch2/catch_test_macros.hpp>

#include "Settings.hpp"
#include "TestHelpers.hpp"
#include "Utils.hpp"

#include <QSettings>

#include <filesystem>
#include <fstream>

namespace {

void create_visual_llm_files()
{
    const std::string model_url = "https://example.com/llava-model.gguf";
    const std::string mmproj_url = "https://example.com/mmproj-model-f16.gguf";

    const std::filesystem::path model_path =
        Utils::make_default_path_to_file_from_download_url(model_url);
    const std::filesystem::path mmproj_path =
        Utils::make_default_path_to_file_from_download_url(mmproj_url);

    std::filesystem::create_directories(model_path.parent_path());
    std::ofstream(model_path.string(), std::ios::binary).put('x');
    std::ofstream(mmproj_path.string(), std::ios::binary).put('x');
}

} // namespace

TEST_CASE("Settings defaults image analysis off even when visual LLM files exist") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());
    EnvVarGuard model_guard("LLAVA_MODEL_URL", std::string("https://example.com/llava-model.gguf"));
    EnvVarGuard mmproj_guard("LLAVA_MMPROJ_URL", std::string("https://example.com/mmproj-model-f16.gguf"));

    create_visual_llm_files();

    Settings settings;
    const bool loaded = settings.load();
    REQUIRE_FALSE(loaded);
    REQUIRE_FALSE(settings.get_analyze_images_by_content());
    REQUIRE_FALSE(settings.get_offer_rename_images());
}

TEST_CASE("Settings defaults image analysis off when visual LLM files are missing") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());
    EnvVarGuard model_guard("LLAVA_MODEL_URL", std::string("https://example.com/llava-model.gguf"));
    EnvVarGuard mmproj_guard("LLAVA_MMPROJ_URL", std::string("https://example.com/mmproj-model-f16.gguf"));

    Settings settings;
    const bool loaded = settings.load();
    REQUIRE_FALSE(loaded);
    REQUIRE_FALSE(settings.get_analyze_images_by_content());
    REQUIRE_FALSE(settings.get_offer_rename_images());
}

TEST_CASE("Settings persists recent network locations") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    settings.load();
    settings.set_recent_network_locations({
        "\\\\server\\share",
        "",
        "\\\\server\\share",
        "\\\\server-two\\archive"
    });
    REQUIRE(settings.save());

    Settings loaded;
    REQUIRE(loaded.load());
    REQUIRE(loaded.get_recent_network_locations().size() == 2);
    CHECK(loaded.get_recent_network_locations().at(0) == "\\\\server\\share");
    CHECK(loaded.get_recent_network_locations().at(1) == "\\\\server-two\\archive");
}

TEST_CASE("Settings defaults use subcategories on when config key is missing") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    const std::filesystem::path config_path =
        std::filesystem::path(settings.get_config_dir()) / "config.ini";

    QSettings config(QString::fromStdString(config_path.string()), QSettings::IniFormat);
    config.beginGroup("Settings");
    config.setValue("CategorizeFiles", true);
    config.endGroup();
    config.sync();

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_use_subcategories());
}

TEST_CASE("Settings persists existing folder-tree sorting mode") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(true);
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_sorting_mode() == SortingMode::ExistingFolderTree);
    REQUIRE(reloaded.get_suggest_new_folders());
}

TEST_CASE("Settings defaults to existing folders while retaining an explicit sorting choice", "[sorting-rules]") {
    TempDir temp;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());
    Settings defaults;
    CHECK(defaults.get_sorting_mode() == SortingMode::ExistingFolderTree);
    CHECK_FALSE(defaults.get_suggest_new_folders());

    const auto path = std::filesystem::path(defaults.get_config_dir()) / "config.ini";
    for (const auto* value : {"missing", "", "invalid", "ExistingFolderTree", "GeneratedCategories"}) {
        QSettings config(QString::fromStdString(path.string()), QSettings::IniFormat);
        config.clear();
        config.setValue("Settings/CategorizeFiles", true);
        if (std::string(value) != "missing") config.setValue("Settings/SortingMode", value);
        config.sync();

        Settings loaded;
        REQUIRE(loaded.load());
        CHECK(loaded.get_sorting_mode() == (std::string(value) == "GeneratedCategories"
            ? SortingMode::GeneratedCategories : SortingMode::ExistingFolderTree));
        REQUIRE(loaded.save());
        Settings reloaded;
        REQUIRE(reloaded.load());
        CHECK(reloaded.get_sorting_mode() == loaded.get_sorting_mode());
    }
}

TEST_CASE("Settings persists Johnny.Decimal plugin suggestion suppression") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    REQUIRE_FALSE(settings.get_hide_johnny_decimal_plugin_suggestion());
    settings.set_hide_johnny_decimal_plugin_suggestion(true);
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_hide_johnny_decimal_plugin_suggestion());
}

TEST_CASE("Settings persists destination folder separately from analyzed folder") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    const std::string source = (temp.path() / "source").string();
    const std::string destination = (temp.path() / "destination").string();

    Settings settings;
    settings.set_sort_folder(source);
    settings.set_destination_folder(destination);
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    CHECK(reloaded.get_sort_folder() == source);
    CHECK(reloaded.get_destination_folder() == destination);
    CHECK(reloaded.get_effective_destination_folder(source) == destination);

    reloaded.set_destination_folder(std::string());
    CHECK(reloaded.get_effective_destination_folder(source) == source);
}

TEST_CASE("Settings enforces rename-only implies offer rename") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());
    EnvVarGuard model_guard("LLAVA_MODEL_URL", std::string("https://example.com/llava-model.gguf"));
    EnvVarGuard mmproj_guard("LLAVA_MMPROJ_URL", std::string("https://example.com/mmproj-model-f16.gguf"));

    Settings settings;
    settings.set_analyze_images_by_content(true);
    settings.set_offer_rename_images(false);
    settings.set_rename_images_only(true);
    settings.set_process_images_only(true);
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_offer_rename_images());
    REQUIRE(reloaded.get_rename_images_only());
    REQUIRE(reloaded.get_process_images_only());
}

TEST_CASE("Settings persists options group expansion state") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    settings.set_image_options_expanded(true);
    settings.set_document_options_expanded(false);
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_image_options_expanded());
    REQUIRE_FALSE(reloaded.get_document_options_expanded());
}

TEST_CASE("Settings persists review auto-approve operation options") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    settings.set_review_auto_approve_filename_changes(true);
    settings.set_review_auto_approve_categorization(true);
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_review_auto_approve_filename_changes());
    REQUIRE(reloaded.get_review_auto_approve_categorization());
}

TEST_CASE("Settings persists What's New shown version independently of updater skip state") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    settings.set_skipped_version("9.9.9");
    settings.set_whats_new_version_shown("1.9.0");
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_skipped_version() == "9.9.9");
    REQUIRE(reloaded.get_whats_new_version_shown() == "1.9.0");
}

TEST_CASE("Settings persists image EXIF date/place rename toggle") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    settings.set_offer_rename_images(true);
    settings.set_add_image_date_place_to_filename(true);
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_offer_rename_images());
    REQUIRE(reloaded.get_add_image_date_place_to_filename());
}

TEST_CASE("Settings defaults audio/video metadata rename toggle to enabled") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    const bool loaded = settings.load();
    REQUIRE_FALSE(loaded);
    REQUIRE(settings.get_add_audio_video_metadata_to_filename());
}

TEST_CASE("Settings persists audio/video metadata rename toggle") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    settings.set_add_audio_video_metadata_to_filename(false);
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE_FALSE(reloaded.get_add_audio_video_metadata_to_filename());
}

TEST_CASE("Settings persists image date-to-category toggle") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    settings.set_analyze_images_by_content(true);
    settings.set_add_image_date_to_category(true);
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_analyze_images_by_content());
    REQUIRE(reloaded.get_add_image_date_to_category());
}

TEST_CASE("Settings persists selected visual model backend") {
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings settings;
    settings.set_visual_model_id("gemma-3-4b-it");
    REQUIRE(settings.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    REQUIRE(reloaded.get_visual_model_id() == "gemma-3-4b-it");
}

TEST_CASE("Settings makes whole-folder sorting nonrecursive") {
    TempDir temp;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());
    for (unsigned flags = 0; flags < 4; ++flags) {
        Settings settings;
        const bool folders = (flags & 1) != 0;
        const bool recursive = (flags & 2) != 0;
        settings.set_categorize_directories(false);
        settings.set_include_subdirectories(recursive);
        settings.set_categorize_directories(folders);
        settings.set_include_subdirectories(recursive);
        CHECK(settings.get_categorize_directories() == folders);
        CHECK(settings.get_include_subdirectories() == (recursive && !folders));
        REQUIRE(settings.save());
        Settings reloaded;
        REQUIRE(reloaded.load());
        CHECK(reloaded.get_categorize_directories() == folders);
        CHECK(reloaded.get_include_subdirectories() == (recursive && !folders));
    }
    Settings stored;
    const auto path = Utils::utf8_to_path(stored.get_config_dir()) / "config.ini";
    { std::ofstream legacy(path); legacy << "[Settings]\nCategorizeDirectories=true\nIncludeSubdirectories=true\n"; }
    Settings legacy;
    REQUIRE(legacy.load());
    CHECK(legacy.get_categorize_directories());
    CHECK_FALSE(legacy.get_include_subdirectories());
}

TEST_CASE("Settings clamps and persists parallel concurrency worker counts",
          "[settings-concurrency]")
{
    TempDir temp;
    EnvVarGuard home_guard("HOME", temp.path().string());
#ifdef _WIN32
    EnvVarGuard appdata_guard("APPDATA", temp.path().string());
#endif
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", temp.path().string());

    Settings defaults;
    CHECK(defaults.get_visual_concurrent_workers() == 0);
    CHECK(defaults.get_llm_concurrent_requests() == 0);

    defaults.set_visual_concurrent_workers(-5);
    defaults.set_llm_concurrent_requests(-2);
    CHECK(defaults.get_visual_concurrent_workers() == 0);
    CHECK(defaults.get_llm_concurrent_requests() == 0);

    defaults.set_visual_concurrent_workers(99);
    defaults.set_llm_concurrent_requests(42);
    CHECK(defaults.get_visual_concurrent_workers() == 8);
    CHECK(defaults.get_llm_concurrent_requests() == 8);

    defaults.set_visual_concurrent_workers(3);
    defaults.set_llm_concurrent_requests(6);
    REQUIRE(defaults.save());

    Settings reloaded;
    REQUIRE(reloaded.load());
    CHECK(reloaded.get_visual_concurrent_workers() == 3);
    CHECK(reloaded.get_llm_concurrent_requests() == 6);

    const auto path = std::filesystem::path(defaults.get_config_dir()) / "config.ini";
    QSettings config(QString::fromStdString(Utils::path_to_utf8(path)), QSettings::IniFormat);
    config.beginGroup("Settings");
    config.setValue("VisualConcurrentWorkers", 15);
    config.setValue("LlmConcurrentRequests", -3);
    config.endGroup();
    config.sync();

    Settings clamped;
    REQUIRE(clamped.load());
    CHECK(clamped.get_visual_concurrent_workers() == 8);
    CHECK(clamped.get_llm_concurrent_requests() == 0);
}
