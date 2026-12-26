#pragma once

namespace AnalysisControlRules {

/** @brief Saved or live choices for one file type, including currently disabled choices. */
struct TypeSettings {
    bool analyze = false;
    bool process_only = false;
    bool rename_only = false;
    bool expanded = true;
};

/** @brief Inputs used to determine which analysis and categorization controls are available. */
struct Settings {
    TypeSettings images;
    TypeSettings documents;
    bool offer_image_rename = false;
    bool existing_folder_mode = false;
    bool categorize_directories = false;
    bool use_whitelist = false;
    bool analysis_in_progress = false;
};

/** @brief Availability of a file type and its dependent analysis options. */
struct TypeControls {
    bool allowed;
    bool options_enabled;
    bool options_visible;
    bool categorization_enabled;
};

/** @brief Enabled and visible states shared by controls with identical rules. */
struct Controls {
    TypeControls images;
    TypeControls documents;
    bool categorize_files;
    bool categorize_directories;
    bool include_subdirectories;
    bool category_options;
    bool whitelist_selector;
    bool suggest_new_folders;
    bool folder_structure_visible;
    bool folder_structure_enabled;
    bool audio_video_metadata;
    bool image_filename_metadata;
};

/**
 * @brief Determine control availability from a snapshot of the analysis settings.
 * @param settings Current choices, including options retained while analysis is off.
 * @return Control states for both analysis groups and the shared sorting options.
 */
[[nodiscard]] Controls evaluate(const Settings& settings);

} // namespace AnalysisControlRules
