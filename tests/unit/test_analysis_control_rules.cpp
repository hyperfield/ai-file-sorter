#include "AnalysisControlRules.hpp"

#include <catch2/catch_test_macros.hpp>

using AnalysisControlRules::Settings;
using AnalysisControlRules::evaluate;

TEST_CASE("Inactive analysis ignores saved filters and rename choices", "[analysis-controls]")
{
    Settings settings;
    settings.images = {.process_only = true, .rename_only = true};
    settings.documents = settings.images;
    settings.offer_image_rename = true;
    const auto controls = evaluate(settings);

    CHECK(controls.images.allowed);
    CHECK(controls.documents.allowed);
    CHECK_FALSE(controls.images.options_enabled);
    CHECK_FALSE(controls.documents.options_visible);
    CHECK_FALSE(controls.image_filename_metadata);
    CHECK(controls.categorize_files);
    CHECK(controls.categorize_directories);
    CHECK(controls.audio_video_metadata);
}

TEST_CASE("File type filters and rename choices determine categorization", "[analysis-controls]")
{
    Settings settings;
    settings.images.analyze = true;
    settings.documents.analyze = true;

    SECTION("Unrestricted rename choices leave other files available") {
        settings.images.rename_only = true;
        settings.documents.rename_only = true;
        const auto controls = evaluate(settings);
        CHECK(controls.categorize_files);
        CHECK(controls.categorize_directories);
        CHECK(controls.audio_video_metadata);
        CHECK_FALSE(controls.images.categorization_enabled);
        CHECK_FALSE(controls.documents.categorization_enabled);
    }
    SECTION("Images alone exclude document controls and other media") {
        settings.images.process_only = true;
        settings.images.rename_only = true;
        const auto controls = evaluate(settings);
        CHECK(controls.images.options_enabled);
        CHECK_FALSE(controls.documents.allowed);
        CHECK_FALSE(controls.documents.options_enabled);
        CHECK_FALSE(controls.documents.options_visible);
        CHECK_FALSE(controls.categorize_files);
        CHECK_FALSE(controls.categorize_directories);
        CHECK_FALSE(controls.audio_video_metadata);
    }
    SECTION("Documents alone exclude image controls and filename metadata") {
        settings.documents.process_only = true;
        settings.offer_image_rename = true;
        const auto controls = evaluate(settings);
        CHECK_FALSE(controls.images.allowed);
        CHECK_FALSE(controls.image_filename_metadata);
        CHECK(controls.documents.categorization_enabled);
        CHECK(controls.categorize_files);
        settings.documents.rename_only = true;
        CHECK_FALSE(evaluate(settings).categorize_files);
    }
    SECTION("Both filters permit categorization until both types are rename-only") {
        settings.images.process_only = true;
        settings.documents.process_only = true;
        settings.images.rename_only = true;
        const auto mixed = evaluate(settings);
        CHECK(mixed.images.options_enabled);
        CHECK(mixed.documents.options_enabled);
        CHECK_FALSE(mixed.images.categorization_enabled);
        CHECK(mixed.documents.categorization_enabled);
        CHECK(mixed.categorize_files);
        CHECK_FALSE(mixed.categorize_directories);

        settings.documents.rename_only = true;
        CHECK_FALSE(evaluate(settings).categorize_files);
        settings.images.rename_only = false;
        CHECK(evaluate(settings).categorize_files);
    }
}

TEST_CASE("Collapsing analysis options preserves enabled choices", "[analysis-controls]")
{
    Settings settings;
    settings.images.analyze = true;
    settings.documents.analyze = true;
    settings.documents.expanded = false;
    const auto controls = evaluate(settings);
    CHECK(controls.images.options_visible);
    CHECK_FALSE(controls.documents.options_visible);
    CHECK(controls.documents.options_enabled);
    CHECK_FALSE(controls.image_filename_metadata);

    settings.images.expanded = false;
    settings.offer_image_rename = true;
    CHECK_FALSE(evaluate(settings).images.options_visible);
    CHECK(evaluate(settings).image_filename_metadata);
}

TEST_CASE("Sorting mode and scan settings govern shared controls", "[analysis-controls]")
{
    Settings settings;
    settings.categorize_directories = true;
    CHECK_FALSE(evaluate(settings).whitelist_selector);
    settings.use_whitelist = true;
    const auto categories = evaluate(settings);
    CHECK(categories.category_options);
    CHECK(categories.whitelist_selector);
    CHECK_FALSE(categories.include_subdirectories);
    CHECK_FALSE(categories.folder_structure_visible);
    CHECK_FALSE(categories.folder_structure_enabled);
    CHECK_FALSE(categories.suggest_new_folders);

    settings.existing_folder_mode = true;
    const auto folders = evaluate(settings);
    CHECK_FALSE(folders.category_options);
    CHECK_FALSE(folders.whitelist_selector);
    CHECK(folders.suggest_new_folders);
    CHECK(folders.folder_structure_visible);
    CHECK(folders.folder_structure_enabled);

    settings.analysis_in_progress = true;
    settings.images = {.analyze = true, .process_only = true, .rename_only = true};
    const auto running = evaluate(settings);
    CHECK_FALSE(running.suggest_new_folders);
    CHECK(running.folder_structure_visible);
    CHECK_FALSE(running.folder_structure_enabled);
    CHECK_FALSE(running.include_subdirectories);
}
