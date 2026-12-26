#include "AnalysisControlRules.hpp"

namespace AnalysisControlRules {
namespace {

/**
 * @brief Determine whether a saved file type restriction currently applies.
 * @param settings Analysis and filtering choices for one file type.
 * @return True when analysis and the corresponding filter are both selected.
 */
bool filter_active(const TypeSettings& settings)
{
    return settings.analyze && settings.process_only;
}

/**
 * @brief Apply a file type filter to the dependent controls for one group.
 * @param settings Choices for this group.
 * @param allowed Whether the current filter includes this file type.
 * @return Availability and visibility of the group and its options.
 */
TypeControls type_controls(const TypeSettings& settings, bool allowed)
{
    const bool enabled = allowed && settings.analyze;
    return {allowed, enabled, enabled && settings.expanded, enabled && !settings.rename_only};
}

} // namespace

Controls evaluate(const Settings& settings)
{
    const bool images_only = filter_active(settings.images);
    const bool documents_only = filter_active(settings.documents);
    const bool unrestricted = !images_only && !documents_only;
    const auto images = type_controls(settings.images, unrestricted || images_only);
    const auto documents = type_controls(settings.documents, unrestricted || documents_only);

    // Other file types can still be categorized when neither filter is active.
    const bool categorize_files = unrestricted || images.categorization_enabled || documents.categorization_enabled;
    const bool category_options = categorize_files && !settings.existing_folder_mode;
    return {
        .images = images,
        .documents = documents,
        .categorize_files = categorize_files,
        .categorize_directories = unrestricted,
        .include_subdirectories = !settings.categorize_directories,
        .category_options = category_options,
        .whitelist_selector = category_options && settings.use_whitelist,
        .suggest_new_folders = categorize_files && settings.existing_folder_mode,
        .folder_structure_visible = settings.existing_folder_mode,
        .folder_structure_enabled = settings.existing_folder_mode && !settings.analysis_in_progress,
        .audio_video_metadata = unrestricted,
        .image_filename_metadata = images.options_enabled && settings.offer_image_rename,
    };
}

} // namespace AnalysisControlRules
